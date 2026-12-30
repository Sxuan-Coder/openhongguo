package protocol

import (
	"encoding/json"
	"fmt"
	"strings"
	"time"

	"github.com/beilunyang/openhongguo/sdk/model"
)

// CommentPageSize is the default count requested for a page of comments or replies.
const CommentPageSize = 20

// SeriesCommentBody builds the request body for whole-series reviews
// (comment_source=1, server_channel=46, comment_type=2, group_type=1).
func SeriesCommentBody(seriesID string, count int, cursor string) ([]byte, error) {
	if count <= 0 {
		count = CommentPageSize
	}
	return jsonMarshal(map[string]any{
		"aid":               json.Number(AID),
		"comment_source":    1,
		"server_channel":    46,
		"comment_type":      2,
		"compliance_status": 0,
		"count":             count,
		"cursor":            cursor,
		"group_id":          seriesID,
		"group_type":        1,
		"sort":              0,
		"business_param": map[string]any{
			"book_id":    seriesID,
			"need_count": false,
		},
	})
}

// EpisodeCommentBody builds the request body for single-episode comments
// (comment_source=4, server_channel=18, comment_type=4, group_type=30).
func EpisodeCommentBody(seriesID, episodeID string, count int, cursor string) ([]byte, error) {
	if count <= 0 {
		count = CommentPageSize
	}
	return jsonMarshal(map[string]any{
		"aid":               json.Number(AID),
		"comment_source":    4,
		"server_channel":    18,
		"comment_type":      4,
		"compliance_status": 0,
		"count":             count,
		"cursor":            cursor,
		"group_id":          episodeID,
		"group_type":        30,
		"sort":              0,
		"business_param": map[string]any{
			"book_id": seriesID,
		},
	})
}

// CommentReplyBody builds the request body for sub-replies under a comment
// (comment_source=505 works for both series reviews and episode comments).
func CommentReplyBody(seriesID, commentID string, count int, cursor string) ([]byte, error) {
	if count <= 0 {
		count = CommentPageSize
	}
	return jsonMarshal(map[string]any{
		"aid":            json.Number(AID),
		"comment_source": 505,
		"comment_id":     commentID,
		"book_id":        seriesID,
		"count":          count,
		"cursor":         cursor,
	})
}

type rawCommentUserInfo struct {
	BaseInfo struct {
		UserName         string `json:"user_name"`
		UserAvatar       string `json:"user_avatar"`
		ExpandUserAvatar string `json:"expand_user_avatar"`
	} `json:"base_info"`
	UserTag struct {
		UserTitleInfo []struct {
			ZhTitle string `json:"zh_title"`
		} `json:"user_title_info"`
	} `json:"user_tag"`
}

type rawCommentCommon struct {
	Content struct {
		Text       string `json:"text"`
		SrcContent string `json:"src_content"`
	} `json:"content"`
	Created  flexInt64          `json:"create_timestamp"`
	UserInfo rawCommentUserInfo `json:"user_info"`
}

type rawCommentEntry struct {
	ID     flexString       `json:"comment_id"`
	Common rawCommentCommon `json:"common"`
	Expand struct {
		Score           flexString `json:"score"`
		ScoreSuffixText string     `json:"score_suffix_text"`
	} `json:"expand"`
	Stat struct {
		DiggCount  flexInt64 `json:"digg_count"`
		ReplyCount flexInt64 `json:"reply_count"`
	} `json:"stat"`
}

type rawCommentListInfo struct {
	Cursor  string    `json:"cursor"`
	HasMore bool      `json:"has_more"`
	Total   flexInt64 `json:"total"`
}

// ParseComments decodes one page of series reviews or episode comments.
func ParseComments(raw []byte) (*model.CommentPage, error) {
	var env struct {
		Code flexString `json:"code"`
		Data struct {
			List []struct {
				Comment *rawCommentEntry `json:"comment"`
				Reply   *rawCommentEntry `json:"reply"`
			} `json:"data_list"`
			Info rawCommentListInfo `json:"common_list_info"`
		} `json:"data"`
	}
	if err := json.Unmarshal(raw, &env); err != nil {
		return nil, err
	}
	if env.Code.String() != "" && env.Code.String() != "0" {
		return nil, fmt.Errorf("comment list code %s", env.Code.String())
	}
	out := &model.CommentPage{
		Items:   []model.Comment{},
		Total:   int64(env.Data.Info.Total),
		HasMore: env.Data.Info.HasMore,
		Cursor:  env.Data.Info.Cursor,
	}
	for _, row := range env.Data.List {
		c := row.Comment
		if c == nil {
			c = row.Reply
		}
		if c == nil {
			continue
		}
		text := cleanCommentText(c.Common.Content.Text)
		if text == "" {
			text = cleanCommentText(c.Common.Content.SrcContent)
		}
		if text == "" {
			continue
		}
		item := model.Comment{
			ID:          c.ID.String(),
			Text:        text,
			UserName:    strings.TrimSpace(c.Common.UserInfo.BaseInfo.UserName),
			UserAvatar:  pickCommentAvatar(c.Common.UserInfo.BaseInfo.ExpandUserAvatar, c.Common.UserInfo.BaseInfo.UserAvatar),
			UserBadge:   pickCommentBadge(c.Common.UserInfo),
			Score:       strings.TrimSpace(c.Expand.Score.String()),
			ScoreSuffix: strings.TrimSpace(c.Expand.ScoreSuffixText),
			Likes:       int64(c.Stat.DiggCount),
			ReplyCount:  int64(c.Stat.ReplyCount),
		}
		if c.Common.Created > 0 {
			item.CreatedAt = time.Unix(int64(c.Common.Created), 0).UTC()
		}
		out.Items = append(out.Items, item)
	}
	return out, nil
}

// ParseCommentReplies decodes one page of sub-replies under a comment.
func ParseCommentReplies(raw []byte) (*model.CommentReplyPage, error) {
	var env struct {
		Code flexString `json:"code"`
		Data struct {
			List []struct {
				ID          flexString          `json:"reply_id"`
				CommonUpper *rawCommentCommon   `json:"Common"`
				CommonLower *rawCommentCommon   `json:"common"`
				ReplyToID   flexString          `json:"reply_to_reply_id"`
				ReplyToUser *rawCommentUserInfo `json:"reply_to_user_info"`
				Stat        struct {
					DiggCount flexInt64 `json:"digg_count"`
				} `json:"stat"`
			} `json:"reply_list"`
			CommentInfo *rawCommentListInfo `json:"comment_list_info"`
			CommonInfo  *rawCommentListInfo `json:"common_list_info"`
		} `json:"data"`
	}
	if err := json.Unmarshal(raw, &env); err != nil {
		return nil, err
	}
	if env.Code.String() != "" && env.Code.String() != "0" {
		return nil, fmt.Errorf("reply list code %s", env.Code.String())
	}
	info := env.Data.CommentInfo
	if info == nil {
		info = env.Data.CommonInfo
	}
	out := &model.CommentReplyPage{
		Items: []model.CommentReply{},
	}
	if info != nil {
		out.Total = int64(info.Total)
		out.HasMore = info.HasMore
		out.Cursor = info.Cursor
	}
	for _, row := range env.Data.List {
		cm := row.CommonUpper
		if cm == nil {
			cm = row.CommonLower
		}
		if cm == nil {
			continue
		}
		text := cleanCommentText(cm.Content.Text)
		if text == "" {
			text = cleanCommentText(cm.Content.SrcContent)
		}
		if text == "" {
			continue
		}
		replyTo := ""
		if row.ReplyToUser != nil {
			replyTo = strings.TrimSpace(row.ReplyToUser.BaseInfo.UserName)
		}
		item := model.CommentReply{
			ID:          row.ID.String(),
			Text:        text,
			UserName:    strings.TrimSpace(cm.UserInfo.BaseInfo.UserName),
			UserAvatar:  pickCommentAvatar(cm.UserInfo.BaseInfo.ExpandUserAvatar, cm.UserInfo.BaseInfo.UserAvatar),
			UserBadge:   pickCommentBadge(cm.UserInfo),
			ReplyToUser: replyTo,
			Likes:       int64(row.Stat.DiggCount),
		}
		if cm.Created > 0 {
			item.CreatedAt = time.Unix(int64(cm.Created), 0).UTC()
		}
		out.Items = append(out.Items, item)
	}
	return out, nil
}

func cleanCommentText(s string) string {
	s = strings.ReplaceAll(s, "\uFFFC", "")
	return strings.TrimSpace(s)
}

func pickCommentBadge(u rawCommentUserInfo) string {
	for _, t := range u.UserTag.UserTitleInfo {
		if s := strings.TrimSpace(t.ZhTitle); s != "" {
			return s
		}
	}
	return ""
}

func pickCommentAvatar(expandURL, userURL string) string {
	expandURL = strings.TrimSpace(expandURL)
	userURL = strings.TrimSpace(userURL)
	isHEIC := func(u string) bool {
		return strings.Contains(strings.ToLower(u), ".heic")
	}
	if expandURL != "" && !isHEIC(expandURL) {
		return expandURL
	}
	if userURL != "" && !isHEIC(userURL) {
		return userURL
	}
	if expandURL != "" {
		return expandURL
	}
	return userURL
}
