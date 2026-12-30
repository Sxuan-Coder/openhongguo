package protocol_test

import (
	"encoding/json"
	"testing"

	"github.com/beilunyang/openhongguo/internal/protocol"
)

func TestCommentBodies(t *testing.T) {
	raw, err := protocol.SeriesCommentBody("7100000000000101", 0, "c1")
	if err != nil {
		t.Fatal(err)
	}
	var sb struct {
		AID           int    `json:"aid"`
		CommentSource int    `json:"comment_source"`
		ServerChannel int    `json:"server_channel"`
		CommentType   int    `json:"comment_type"`
		GroupID       string `json:"group_id"`
		GroupType     int    `json:"group_type"`
		Count         int    `json:"count"`
		Cursor        string `json:"cursor"`
		BusinessParam struct {
			BookID string `json:"book_id"`
		} `json:"business_param"`
	}
	if err := json.Unmarshal(raw, &sb); err != nil {
		t.Fatal(err)
	}
	if sb.AID != 8662 || sb.CommentSource != 1 || sb.ServerChannel != 46 || sb.CommentType != 2 ||
		sb.GroupID != "7100000000000101" || sb.GroupType != 1 || sb.Count != protocol.CommentPageSize ||
		sb.Cursor != "c1" || sb.BusinessParam.BookID != "7100000000000101" {
		t.Fatalf("unexpected series comment body: %+v", sb)
	}

	raw, err = protocol.EpisodeCommentBody("7100000000000101", "7100000000000201", 15, "")
	if err != nil {
		t.Fatal(err)
	}
	var eb struct {
		CommentSource int    `json:"comment_source"`
		ServerChannel int    `json:"server_channel"`
		CommentType   int    `json:"comment_type"`
		GroupID       string `json:"group_id"`
		GroupType     int    `json:"group_type"`
		Count         int    `json:"count"`
	}
	if err := json.Unmarshal(raw, &eb); err != nil {
		t.Fatal(err)
	}
	if eb.CommentSource != 4 || eb.ServerChannel != 18 || eb.CommentType != 4 ||
		eb.GroupID != "7100000000000201" || eb.GroupType != 30 || eb.Count != 15 {
		t.Fatalf("unexpected episode comment body: %+v", eb)
	}

	raw, err = protocol.CommentReplyBody("7100000000000101", "7100000000003001", 10, "10")
	if err != nil {
		t.Fatal(err)
	}
	var rb struct {
		CommentSource int    `json:"comment_source"`
		CommentID     string `json:"comment_id"`
		BookID        string `json:"book_id"`
		Count         int    `json:"count"`
		Cursor        string `json:"cursor"`
	}
	if err := json.Unmarshal(raw, &rb); err != nil {
		t.Fatal(err)
	}
	if rb.CommentSource != 505 || rb.CommentID != "7100000000003001" || rb.BookID != "7100000000000101" ||
		rb.Count != 10 || rb.Cursor != "10" {
		t.Fatalf("unexpected reply body: %+v", rb)
	}
}

func TestParseComments(t *testing.T) {
	raw := []byte(`{
		"code": 0,
		"data": {
			"common_list_info": {"cursor": "{\"offset\":10}", "has_more": true, "total": 2992},
			"data_list": [
				{
					"comment": {
						"comment_id": "7100000000003001",
						"common": {
							"content": {"text": "@小果\uFFFC 节奏紧凑，很好看"},
							"create_timestamp": 1788011048,
							"user_info": {
								"base_info": {
									"user_name": "瑾叶剧场",
									"expand_user_avatar": "https://img.invalid/a.png",
									"user_avatar": "https://img.invalid/a.heic"
								},
								"user_tag": {"user_title_info": [{"zh_title": "出品方"}]}
							}
						},
						"expand": {"score": "10", "score_suffix_text": "观看2小时后点评"},
						"stat": {"digg_count": 1001, "reply_count": 62}
					}
				},
				{
					"comment": {
						"comment_id": "7100000000003002",
						"common": {"content": {"text": "   "}}
					}
				}
			]
		}
	}`)
	page, err := protocol.ParseComments(raw)
	if err != nil {
		t.Fatal(err)
	}
	if page.Total != 2992 || !page.HasMore || page.Cursor != `{"offset":10}` || len(page.Items) != 1 {
		t.Fatalf("unexpected page: %+v", page)
	}
	c := page.Items[0]
	if c.ID != "7100000000003001" || c.Text != "@小果 节奏紧凑，很好看" || c.UserName != "瑾叶剧场" ||
		c.UserAvatar != "https://img.invalid/a.png" || c.UserBadge != "出品方" ||
		c.Score != "10" || c.ScoreSuffix != "观看2小时后点评" || c.Likes != 1001 || c.ReplyCount != 62 ||
		c.CreatedAt.Unix() != 1788011048 {
		t.Fatalf("unexpected comment: %+v", c)
	}
}

func TestParseCommentReplies(t *testing.T) {
	raw := []byte(`{
		"code": 0,
		"data": {
			"comment_list_info": {"cursor": "10", "has_more": true, "total": 57},
			"reply_list": [
				{
					"reply_id": "7100000000004001",
					"Common": {
						"content": {"text": "确实不错"},
						"create_timestamp": 1788163188,
						"user_info": {
							"base_info": {
								"user_name": "观众甲",
								"expand_user_avatar": "https://img.invalid/u.png",
								"user_avatar": "https://img.invalid/u.heic"
							}
						}
					},
					"reply_to_reply_id": "7100000000004000",
					"reply_to_user_info": {"base_info": {"user_name": "观众乙"}},
					"stat": {"digg_count": 12}
				}
			]
		}
	}`)
	page, err := protocol.ParseCommentReplies(raw)
	if err != nil {
		t.Fatal(err)
	}
	if page.Total != 57 || !page.HasMore || page.Cursor != "10" || len(page.Items) != 1 {
		t.Fatalf("unexpected reply page: %+v", page)
	}
	r := page.Items[0]
	if r.ID != "7100000000004001" || r.Text != "确实不错" || r.UserName != "观众甲" ||
		r.UserAvatar != "https://img.invalid/u.png" || r.ReplyToUser != "观众乙" ||
		r.Likes != 12 || r.CreatedAt.Unix() != 1788163188 {
		t.Fatalf("unexpected reply: %+v", r)
	}
}
