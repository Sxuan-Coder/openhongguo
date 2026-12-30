package model

import "time"

// Comment 是一条短剧剧评或单集评论。
type Comment struct {
	ID   string `json:"id"`
	Text string `json:"text"`
	// UserName、UserAvatar 和 UserBadge 是发表评论用户的公开展示信息。
	UserName   string `json:"user_name,omitempty"`
	UserAvatar string `json:"user_avatar,omitempty"`
	// UserBadge 是用户的头衔徽标（如 "出品方"），没有时为空。
	UserBadge string `json:"user_badge,omitempty"`
	// Score 和 ScoreSuffix 仅整剧剧评携带（例如 "10"、"观看2小时后点评"）。
	Score       string `json:"score,omitempty"`
	ScoreSuffix string `json:"score_suffix,omitempty"`
	// CreatedAt 是发表时间。
	CreatedAt time.Time `json:"created_at,omitempty"`
	// Likes 是点赞数；ReplyCount 是该条评论下的回复总数。
	Likes      int64 `json:"likes,omitempty"`
	ReplyCount int64 `json:"reply_count,omitempty"`
}

// CommentPage 是一页短剧剧评或单集评论。
type CommentPage struct {
	Items   []Comment `json:"items"`
	Total   int64     `json:"total,omitempty"`
	HasMore bool      `json:"has_more"`
	Cursor  string    `json:"cursor,omitempty"`
}

// CommentReply 是一条评论下的楼中楼回复。
type CommentReply struct {
	ID         string `json:"id"`
	Text       string `json:"text"`
	UserName   string `json:"user_name,omitempty"`
	UserAvatar string `json:"user_avatar,omitempty"`
	UserBadge  string `json:"user_badge,omitempty"`
	// ReplyToUser 是回复另一条楼中楼回复时的被回复人昵称；直接回复主评论时为空。
	ReplyToUser string    `json:"reply_to_user,omitempty"`
	CreatedAt   time.Time `json:"created_at,omitempty"`
	Likes       int64     `json:"likes,omitempty"`
}

// CommentReplyPage 是一条评论下的一页楼中楼回复。
type CommentReplyPage struct {
	Items   []CommentReply `json:"items"`
	Total   int64          `json:"total,omitempty"`
	HasMore bool           `json:"has_more"`
	Cursor  string         `json:"cursor,omitempty"`
}
