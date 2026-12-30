package sdk

import (
	"context"
	"fmt"

	"github.com/beilunyang/openhongguo/internal/protocol"
	"github.com/beilunyang/openhongguo/internal/protocol/sign"
	"github.com/beilunyang/openhongguo/sdk/model"
)

// CommentOptions 选择一页短剧剧评或单集评论。
//
// Cursor 是上一页给出的游标，为空时读取第一页。
// PageSize 是一页请求的条数，0 取默认值（20）。
type CommentOptions struct {
	Cursor   string
	PageSize int
}

// ReplyOptions 选择一条评论下的一页楼中楼回复。
//
// Cursor 是上一页给出的游标，为空时读取第一页。
// PageSize 是一页请求的条数，0 取默认值（20）。
type ReplyOptions struct {
	Cursor   string
	PageSize int
}

// ListSeriesComments 加载一部短剧的整剧剧评，一次一页。seriesID 是短剧 id。
func (c *Client) ListSeriesComments(ctx context.Context, seriesID string, opts CommentOptions) (*model.CommentPage, error) {
	return withFreshDevice(ctx, c, false, func(ctx context.Context) (*model.CommentPage, error) {
		if !validID(seriesID) {
			return nil, fmt.Errorf("invalid series ID")
		}
		if opts.PageSize < 0 {
			return nil, fmt.Errorf("%w: PageSize is negative", ErrInvalidOptions)
		}
		body, err := protocol.SeriesCommentBody(seriesID, opts.PageSize, opts.Cursor)
		if err != nil {
			return nil, err
		}
		p, err := c.ensureSearchGuest(ctx)
		if err != nil {
			return nil, err
		}
		path := fmt.Sprintf(protocol.PathCommentList, seriesID)
		ticket := c.clock().UnixMilli()
		rawQuery, headers := sign.SignPOST(path, protocol.DeviceQueryPairs(c.identity(p)), ticket, p.DeviceID, protocol.VersionName, body, nil)
		raw, _, err := c.doRaw(ctx, "POST", c.apiOrigin+path+"?"+rawQuery, anonymousHeaders(c, p, ticket, headers), body)
		if err != nil {
			return nil, err
		}
		page, err := protocol.ParseComments(raw)
		if err != nil {
			return nil, err
		}
		if !page.HasMore || page.Cursor == "" || page.Cursor == opts.Cursor {
			page.HasMore = false
			page.Cursor = ""
		}
		return page, nil
	})
}

// ListEpisodeComments 加载一集短剧的单集评论，一次一页。seriesID 是短剧 id，
// episodeID 是分集 id（Episode.ID）。
func (c *Client) ListEpisodeComments(ctx context.Context, seriesID, episodeID string, opts CommentOptions) (*model.CommentPage, error) {
	return withFreshDevice(ctx, c, false, func(ctx context.Context) (*model.CommentPage, error) {
		if !validID(seriesID) {
			return nil, fmt.Errorf("invalid series ID")
		}
		if !validID(episodeID) {
			return nil, fmt.Errorf("invalid episode ID")
		}
		if opts.PageSize < 0 {
			return nil, fmt.Errorf("%w: PageSize is negative", ErrInvalidOptions)
		}
		body, err := protocol.EpisodeCommentBody(seriesID, episodeID, opts.PageSize, opts.Cursor)
		if err != nil {
			return nil, err
		}
		p, err := c.ensureSearchGuest(ctx)
		if err != nil {
			return nil, err
		}
		path := fmt.Sprintf(protocol.PathCommentList, episodeID)
		ticket := c.clock().UnixMilli()
		rawQuery, headers := sign.SignPOST(path, protocol.DeviceQueryPairs(c.identity(p)), ticket, p.DeviceID, protocol.VersionName, body, nil)
		raw, _, err := c.doRaw(ctx, "POST", c.apiOrigin+path+"?"+rawQuery, anonymousHeaders(c, p, ticket, headers), body)
		if err != nil {
			return nil, err
		}
		page, err := protocol.ParseComments(raw)
		if err != nil {
			return nil, err
		}
		if !page.HasMore || page.Cursor == "" || page.Cursor == opts.Cursor {
			page.HasMore = false
			page.Cursor = ""
		}
		return page, nil
	})
}

// ListCommentReplies 加载一条剧评或单集评论下的楼中楼回复，一次一页。
// seriesID 是所属短剧 id，commentID 是父评论 id（Comment.ID）。
func (c *Client) ListCommentReplies(ctx context.Context, seriesID, commentID string, opts ReplyOptions) (*model.CommentReplyPage, error) {
	return withFreshDevice(ctx, c, false, func(ctx context.Context) (*model.CommentReplyPage, error) {
		if !validID(seriesID) {
			return nil, fmt.Errorf("invalid series ID")
		}
		if !validID(commentID) {
			return nil, fmt.Errorf("invalid comment ID")
		}
		if opts.PageSize < 0 {
			return nil, fmt.Errorf("%w: PageSize is negative", ErrInvalidOptions)
		}
		body, err := protocol.CommentReplyBody(seriesID, commentID, opts.PageSize, opts.Cursor)
		if err != nil {
			return nil, err
		}
		p, err := c.ensureSearchGuest(ctx)
		if err != nil {
			return nil, err
		}
		path := fmt.Sprintf(protocol.PathCommentReply, commentID)
		ticket := c.clock().UnixMilli()
		rawQuery, headers := sign.SignPOST(path, protocol.DeviceQueryPairs(c.identity(p)), ticket, p.DeviceID, protocol.VersionName, body, nil)
		raw, _, err := c.doRaw(ctx, "POST", c.apiOrigin+path+"?"+rawQuery, anonymousHeaders(c, p, ticket, headers), body)
		if err != nil {
			return nil, err
		}
		page, err := protocol.ParseCommentReplies(raw)
		if err != nil {
			return nil, err
		}
		if !page.HasMore || page.Cursor == "" || page.Cursor == opts.Cursor {
			page.HasMore = false
			page.Cursor = ""
		}
		return page, nil
	})
}
