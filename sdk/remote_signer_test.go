package sdk_test

import (
	"context"
	"encoding/json"
	"errors"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"

	"github.com/beilunyang/openhongguo/adapters/httptransport"
	"github.com/beilunyang/openhongguo/adapters/memstore"
	"github.com/beilunyang/openhongguo/internal/protocol"
	"github.com/beilunyang/openhongguo/sdk"
)

// fakeAPI 应答设备注册和搜索，并记下搜索请求的签名头。
func fakeAPI(t *testing.T) (*httptest.Server, func() http.Header) {
	var mu sync.Mutex
	var searched http.Header
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch {
		case strings.Contains(r.URL.Path, "device_register"):
			w.Write(fixture(t, "register-response.json"))
		case strings.Contains(r.URL.Path, "search"):
			mu.Lock()
			searched = r.Header.Clone()
			mu.Unlock()
			w.Write(fixture(t, "search-response.json"))
		default:
			t.Errorf("unexpected request %s", r.URL.Path)
		}
	}))
	t.Cleanup(srv.Close)
	return srv, func() http.Header { mu.Lock(); defer mu.Unlock(); return searched }
}

func TestSignerURLReplacesSignatureHeaders(t *testing.T) {
	api, searched := fakeAPI(t)
	var in map[string]string
	var token string
	signer := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/feature-hash" {
			t.Errorf("signer path = %s", r.URL.Path)
		}
		token = r.Header.Get("X-Signer-Token")
		json.NewDecoder(r.Body).Decode(&in)
		w.Write([]byte(`{"headers":{"X-Medusa":"emu-medusa","X-Gorgon":"emu-gorgon","X-Khronos":"123"}}`))
	}))
	t.Cleanup(signer.Close)

	client, err := sdk.NewClient(sdk.Options{
		Transport: httptransport.New(), ProfileStore: memstore.New(),
		APIOrigin: api.URL, RegisterOrigin: api.URL,
		SignerURL: signer.URL + "/", SignerToken: "secret", SignerScope: "all",
	})
	if err != nil {
		t.Fatal(err)
	}
	if _, err := client.Search(context.Background(), "短剧", sdk.SearchOptions{}); err != nil {
		t.Fatal(err)
	}
	if !strings.HasPrefix(in["url"], api.URL+"/") || !strings.Contains(in["url"], "device_id=") {
		t.Errorf("signer got url %q", in["url"])
	}
	if token != "secret" {
		t.Errorf("X-Signer-Token = %q", token)
	}
	h := searched()
	if h.Get("X-Medusa") != "emu-medusa" || h.Get("X-Gorgon") != "emu-gorgon" || h.Get("X-Khronos") != "123" {
		t.Errorf("search headers = %v", h)
	}
	// 签名服务没返回的签名头不能留着内置实现算的旧值。
	if h.Get("X-Argus") != "" || h.Get("X-Helios") != "" {
		t.Errorf("stale signature headers kept: %v", h)
	}
}

func TestSignerURLErrors(t *testing.T) {
	for _, tc := range []struct {
		name, body string
		status     int
		want       string
	}{
		{"refused", `{"error":"openhongguo-signer: signer refused the request","neptune":"-7"}`, 422, "refused the request (X-Neptune -7)"},
		{"unauthorized", `{"error":"openhongguo-signer: unauthorized"}`, 401, "openhongguo-signer: unauthorized"},
		{"no json", `oops`, 502, "HTTP 502"},
		{"no medusa", `{"headers":{}}`, 200, "no signature returned"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			api, searched := fakeAPI(t)
			signer := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				w.WriteHeader(tc.status)
				w.Write([]byte(tc.body))
			}))
			t.Cleanup(signer.Close)

			client, err := sdk.NewClient(sdk.Options{
				Transport: httptransport.New(), ProfileStore: memstore.New(),
				APIOrigin: api.URL, RegisterOrigin: api.URL, SignerURL: signer.URL,
				SignerScope: "all",
			})
			if err != nil {
				t.Fatal(err)
			}
			_, err = client.Search(context.Background(), "短剧", sdk.SearchOptions{})
			// SDK 不能把签名服务的错误吞成笼统的传输错误。
			if !errors.Is(err, sdk.ErrSignerUnavailable) || !strings.Contains(err.Error(), tc.want) {
				t.Fatalf("err = %v", err)
			}
			if searched() != nil {
				t.Fatal("search sent despite signing failure")
			}
		})
	}
}

func TestSignerURLMustBeHTTP(t *testing.T) {
	for _, u := range []string{"signer.example.com", "ftp://x", "http://"} {
		_, err := sdk.NewClient(sdk.Options{
			Transport: httptransport.New(), ProfileStore: memstore.New(), SignerURL: u,
		})
		if !errors.Is(err, sdk.ErrInvalidOptions) {
			t.Errorf("SignerURL %q: err = %v", u, err)
		}
	}
}

// 默认（playback）范围下，目录类请求不经过签名服务，继续用内置签名。
func TestSignerScopePlaybackSkipsCatalog(t *testing.T) {
	api, searched := fakeAPI(t)
	called := false
	signer := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		called = true
		w.Write([]byte(`{"headers":{"X-Medusa":"emu"}}`))
	}))
	t.Cleanup(signer.Close)

	client, err := sdk.NewClient(sdk.Options{
		Transport: httptransport.New(), ProfileStore: memstore.New(),
		APIOrigin: api.URL, RegisterOrigin: api.URL, SignerURL: signer.URL,
	})
	if err != nil {
		t.Fatal(err)
	}
	if _, err := client.Search(context.Background(), "短剧", sdk.SearchOptions{}); err != nil {
		t.Fatal(err)
	}
	if called {
		t.Fatal("catalog request went to the signer")
	}
	if searched().Get("X-Medusa") == "" {
		t.Fatal("built-in signature missing on catalog request")
	}
}

// 默认范围下，播放取址仍然交给签名服务。
func TestSignerScopePlaybackSignsPlayback(t *testing.T) {
	reg := fixture(t, "register-response.json")
	clear := fixture(t, "clear-playback.json")
	signedPath := ""
	var got http.Header
	api := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch r.URL.Path {
		case protocol.PathRegister:
			_, _ = w.Write(reg)
		case protocol.PathPlayback:
			got = r.Header.Clone()
			_, _ = w.Write(clear)
		default:
			http.NotFound(w, r)
		}
	}))
	t.Cleanup(api.Close)

	signer := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		var in map[string]string
		_ = json.NewDecoder(r.Body).Decode(&in)
		signedPath = in["url"]
		w.Write([]byte(`{"headers":{"X-Medusa":"emu-medusa","X-Khronos":"123"}}`))
	}))
	t.Cleanup(signer.Close)

	client, err := sdk.NewClient(sdk.Options{
		Transport: httptransport.New(), ProfileStore: memstore.New(),
		APIOrigin: api.URL, RegisterOrigin: api.URL, LegacyOrigin: api.URL,
		SignerURL: signer.URL, DeviceResets: sdk.Int(0),
	})
	if err != nil {
		t.Fatal(err)
	}
	if _, err := client.ResolvePlayback(context.Background(), "7100000000000201", sdk.PlaybackOptions{Channel: "legacy"}); err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(signedPath, protocol.PathPlayback) {
		t.Fatalf("signer got %q", signedPath)
	}
	if got.Get("X-Medusa") != "emu-medusa" {
		t.Fatalf("playback headers = %v", got)
	}
}
