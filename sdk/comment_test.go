package sdk_test

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"testing"

	"github.com/beilunyang/openhongguo/adapters/httptransport"
	"github.com/beilunyang/openhongguo/adapters/memstore"
	"github.com/beilunyang/openhongguo/sdk"
)

func TestListSeriesAndEpisodeCommentsAndReplies(t *testing.T) {
	var paths []string
	var bodies []map[string]any
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		if r.URL.Path == "/service/2/device_register/" {
			_, _ = w.Write([]byte(`{"device_id":7100000000000001,"install_id":7100000000000002,"device_id_str":"7100000000000001","install_id_str":"7100000000000002"}`))
			return
		}
		raw, _ := io.ReadAll(r.Body)
		var m map[string]any
		_ = json.Unmarshal(raw, &m)
		paths = append(paths, r.URL.Path)
		bodies = append(bodies, m)
		switch r.URL.Path {
		case "/novel/commentapi/comment/list/7100000000000101/v1/":
			_, _ = w.Write([]byte(`{"code":0,"data":{"common_list_info":{"cursor":"c2","has_more":true,"total":12},"data_list":[{"comment":{"comment_id":"7100000000003001","common":{"content":{"text":"整剧很好看"},"create_timestamp":1788011048,"user_info":{"base_info":{"user_name":"评委A","expand_user_avatar":"https://img.invalid/a.png"}}},"expand":{"score":"10","score_suffix_text":"观看2小时后点评"},"stat":{"digg_count":88,"reply_count":3}}}]}}`))
		case "/novel/commentapi/comment/list/7100000000000201/v1/":
			_, _ = w.Write([]byte(`{"code":0,"data":{"common_list_info":{"cursor":"e2","has_more":true,"total":99},"data_list":[{"comment":{"comment_id":"7100000000003002","common":{"content":{"text":"第一集开局炸裂"},"create_timestamp":1788011099,"user_info":{"base_info":{"user_name":"观众B"}}},"stat":{"digg_count":42,"reply_count":5}}}]}}`))
		case "/novel/commentapi/reply/list/7100000000003002/v1/":
			_, _ = w.Write([]byte(`{"code":0,"data":{"comment_list_info":{"cursor":"5","has_more":false,"total":1},"reply_list":[{"reply_id":"7100000000004001","Common":{"content":{"text":"同感"},"create_timestamp":1788012000,"user_info":{"base_info":{"user_name":"观众C"}}},"stat":{"digg_count":7}}]}}`))
		default:
			http.NotFound(w, r)
		}
	}))
	defer srv.Close()

	client, err := sdk.NewClient(sdk.Options{
		Transport:      httptransport.New(),
		ProfileStore:   memstore.New(),
		APIOrigin:      srv.URL,
		RegisterOrigin: srv.URL,
		RetryAttempts:  1,
	})
	if err != nil {
		t.Fatal(err)
	}
	ctx := context.Background()

	sp, err := client.ListSeriesComments(ctx, "7100000000000101", sdk.CommentOptions{PageSize: 10})
	if err != nil {
		t.Fatalf("ListSeriesComments: %v", err)
	}
	if len(sp.Items) != 1 || sp.Items[0].Score != "10" || sp.Total != 12 || !sp.HasMore || sp.Cursor != "c2" {
		t.Fatalf("unexpected series comments: %+v", sp)
	}

	ep, err := client.ListEpisodeComments(ctx, "7100000000000101", "7100000000000201", sdk.CommentOptions{PageSize: 15})
	if err != nil {
		t.Fatalf("ListEpisodeComments: %v", err)
	}
	if len(ep.Items) != 1 || ep.Items[0].Text != "第一集开局炸裂" || ep.Total != 99 || ep.Cursor != "e2" {
		t.Fatalf("unexpected episode comments: %+v", ep)
	}

	rp, err := client.ListCommentReplies(ctx, "7100000000000101", "7100000000003002", sdk.ReplyOptions{PageSize: 10})
	if err != nil {
		t.Fatalf("ListCommentReplies: %v", err)
	}
	if len(rp.Items) != 1 || rp.Items[0].Text != "同感" || rp.HasMore || rp.Cursor != "" {
		t.Fatalf("unexpected replies: %+v", rp)
	}

	if len(paths) != 3 {
		t.Fatalf("expected 3 calls, got %d", len(paths))
	}
	if bodies[0]["comment_source"] != float64(1) || bodies[0]["server_channel"] != float64(46) {
		t.Fatalf("bad series body: %v", bodies[0])
	}
	if bodies[1]["comment_source"] != float64(4) || bodies[1]["server_channel"] != float64(18) {
		t.Fatalf("bad episode body: %v", bodies[1])
	}
	if bodies[2]["comment_source"] != float64(505) {
		t.Fatalf("bad reply body: %v", bodies[2])
	}

	if _, err := client.ListSeriesComments(ctx, "../bad", sdk.CommentOptions{}); err == nil {
		t.Fatal("expected error for invalid series ID")
	}
	if _, err := client.ListEpisodeComments(ctx, "7100000000000101", "7100000000000201", sdk.CommentOptions{PageSize: -1}); !errors.Is(err, sdk.ErrInvalidOptions) {
		t.Fatalf("expected ErrInvalidOptions, got %v", err)
	}
	if _, err := client.ListCommentReplies(ctx, "7100000000000101", "bad", sdk.ReplyOptions{}); err == nil {
		t.Fatal("expected error for invalid comment ID")
	}
}
