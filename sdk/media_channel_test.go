package sdk_test

import (
	"context"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"sync/atomic"
	"testing"

	"github.com/beilunyang/openhongguo/adapters/httptransport"
	"github.com/beilunyang/openhongguo/adapters/memstore"
	"github.com/beilunyang/openhongguo/internal/protocol"
	"github.com/beilunyang/openhongguo/sdk"
)

// 显式指定 v5 时只打 V5，不触发 video_tab 与旧接口回退。
func TestPlaybackChannelV5SkipsFallbacks(t *testing.T) {
	reg := fixture(t, "register-response.json")
	var v5, tab, legacy int32
	client, _ := testClient(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		switch r.URL.Path {
		case protocol.PathRegister:
			_, _ = w.Write(reg)
		case protocol.PathPlaybackV5:
			atomic.AddInt32(&v5, 1)
			w.WriteHeader(http.StatusOK)
		case protocol.PathVideoTab:
			atomic.AddInt32(&tab, 1)
			w.WriteHeader(http.StatusOK)
		case protocol.PathPlayback:
			atomic.AddInt32(&legacy, 1)
			w.WriteHeader(http.StatusOK)
		default:
			http.NotFound(w, r)
		}
	}))

	_, err := client.ResolvePlayback(context.Background(), "7100000000000201", sdk.PlaybackOptions{Channel: "v5"})
	if !errors.Is(err, sdk.ErrAnonymousLimited) {
		t.Fatalf("err = %v", err)
	}
	if atomic.LoadInt32(&v5) == 0 {
		t.Fatal("V5 was not requested")
	}
	if atomic.LoadInt32(&tab) != 0 || atomic.LoadInt32(&legacy) != 0 {
		t.Fatalf("fallbacks were requested: tab=%d legacy=%d", tab, legacy)
	}
}

// 显式指定 video_tab 时不打 V5。
func TestPlaybackChannelVideoTabSkipsV5(t *testing.T) {
	reg := fixture(t, "register-response.json")
	var v5, tab int32
	client, _ := testClient(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		switch r.URL.Path {
		case protocol.PathRegister:
			_, _ = w.Write(reg)
		case protocol.PathPlaybackV5:
			atomic.AddInt32(&v5, 1)
			_, _ = w.Write([]byte(`{"data":{}}`))
		case protocol.PathVideoTab:
			atomic.AddInt32(&tab, 1)
			w.WriteHeader(http.StatusOK)
		default:
			http.NotFound(w, r)
		}
	}))

	_, _ = client.ResolvePlayback(context.Background(), "7100000000000201", sdk.PlaybackOptions{Channel: "video_tab"})
	if atomic.LoadInt32(&v5) != 0 {
		t.Fatalf("V5 was requested %d times", v5)
	}
	if atomic.LoadInt32(&tab) == 0 {
		t.Fatal("video_tab was not requested")
	}
}

// 未知通道名按 auto 处理：V5 空、video_tab 空，最终落到旧接口并成功。
func TestPlaybackChannelUnknownFallsBackToAuto(t *testing.T) {
	reg := fixture(t, "register-response.json")
	clear := fixture(t, "clear-playback.json")
	var legacy int32
	client, _ := testClient(t, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		switch r.URL.Path {
		case protocol.PathRegister:
			_, _ = w.Write(reg)
		case protocol.PathPlaybackV5, protocol.PathVideoTab:
			w.WriteHeader(http.StatusOK)
		case protocol.PathPlayback:
			atomic.AddInt32(&legacy, 1)
			_, _ = w.Write(clear)
		default:
			http.NotFound(w, r)
		}
	}))

	playback, err := client.ResolvePlayback(context.Background(), "7100000000000201", sdk.PlaybackOptions{Channel: "does-not-exist"})
	if err != nil {
		t.Fatalf("auto fallback failed: %v", err)
	}
	if playback == nil || len(playback.Streams) == 0 {
		t.Fatalf("playback = %+v", playback)
	}
	if atomic.LoadInt32(&legacy) == 0 {
		t.Fatal("legacy fallback was not requested")
	}
}

// legacy 通道打旧接口，且走独立主机（官方客户端这轮用的 reading.snssdk.com，
// 测试里用 httptest 的地址代替）。
func TestPlaybackChannelLegacyUsesLegacyOrigin(t *testing.T) {
	reg := fixture(t, "register-response.json")
	clear := fixture(t, "clear-playback.json")
	var v5, legacy int32
	var encoding string
	var gzipped bool
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		switch r.URL.Path {
		case protocol.PathRegister:
			_, _ = w.Write(reg)
		case protocol.PathPlaybackV5:
			atomic.AddInt32(&v5, 1)
			w.WriteHeader(http.StatusOK)
		case protocol.PathPlayback:
			atomic.AddInt32(&legacy, 1)
			encoding = r.Header.Get("Content-Encoding")
			body, _ := io.ReadAll(r.Body)
			gzipped = len(body) > 2 && body[0] == 0x1f && body[1] == 0x8b
			_, _ = w.Write(clear)
		default:
			http.NotFound(w, r)
		}
	}))
	t.Cleanup(srv.Close)

	client, err := sdk.NewClient(sdk.Options{
		Transport:      httptransport.New(),
		ProfileStore:   memstore.New(),
		APIOrigin:      srv.URL,
		RegisterOrigin: srv.URL,
		LegacyOrigin:   srv.URL,
	})
	if err != nil {
		t.Fatal(err)
	}
	playback, err := client.ResolvePlayback(context.Background(), "7100000000000201", sdk.PlaybackOptions{Channel: "legacy"})
	if err != nil {
		t.Fatalf("legacy channel failed: %v", err)
	}
	if playback == nil || len(playback.Streams) == 0 {
		t.Fatalf("playback = %+v", playback)
	}
	if atomic.LoadInt32(&v5) != 0 {
		t.Fatalf("V5 was requested %d times", v5)
	}
	if atomic.LoadInt32(&legacy) == 0 {
		t.Fatal("legacy endpoint was not requested")
	}
	if encoding != "gzip" || !gzipped {
		t.Fatalf("legacy body is not gzipped: encoding=%q gzip=%v", encoding, gzipped)
	}
}
