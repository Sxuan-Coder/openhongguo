package sdk

import (
	"context"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/beilunyang/openhongguo/internal/drm"
	"github.com/beilunyang/openhongguo/internal/protocol"
	"github.com/beilunyang/openhongguo/internal/protocol/sign"
	"github.com/beilunyang/openhongguo/sdk/model"
)

// PlaybackOptions 选择取址通道。
//
// 服务端对播放接口的放行是按通道、按时间窗切换的：某一轮可能只有 V5 通，
// 下一轮只有 video_tab 通。客户端因此保留全部通道，并允许调用方（App 的
// 远程配置）指定走哪一条，不必等 SDK 重新发版。
type PlaybackOptions struct {
	// Channel 指定取址通道，空值与 "auto" 等价：
	//   "" / "auto"  回退链：V5 → video_tab → 旧播放接口
	//   "v5"         只用 V5 手机端接口
	//   "video_tab"  只用 video_tab 通道
	// 其它取值按 auto 处理：配置写错时宁可回退，也不要一集都播不了。
	Channel string
}

// 取址通道的规范化取值。
const (
	playbackChannelAuto     = "auto"
	playbackChannelV5       = "v5"
	playbackChannelVideoTab = "video_tab"
	// playbackChannelLegacy 走旧播放接口 /novel/player/video_model/v1/，
	// 主机是 reading.snssdk.com（官方客户端 2026-12-02 实际在用的一条）。
	playbackChannelLegacy = "legacy"
)

// channel 把调用方写的通道名规范化；未知值一律按 auto。
func (o PlaybackOptions) channel() string {
	switch strings.ToLower(strings.TrimSpace(o.Channel)) {
	case playbackChannelV5:
		return playbackChannelV5
	case playbackChannelVideoTab, "videotab", "tab":
		return playbackChannelVideoTab
	case playbackChannelLegacy, "video_model", "videoModel":
		return playbackChannelLegacy
	default:
		return playbackChannelAuto
	}
}

// ResolvePlayback 加载一集的各清晰度地址、编码和码率。
// 默认（auto）优先使用 V5 手机端协议，空响应或接口不支持时依次回退
// video_tab 与旧播放接口；PlaybackOptions.Channel 可以强制只走某一条。
// 受保护的模型与 ErrDRMProtected 一起返回，可继续交给 ContentKey。
func (c *Client) ResolvePlayback(ctx context.Context, episodeID string, opts PlaybackOptions) (*model.Playback, error) {
	if !validID(episodeID) {
		return nil, fmt.Errorf("invalid episode ID")
	}
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	body, err := protocol.PlaybackV5Body(episodeID)
	if err != nil {
		return nil, err
	}
	return withFreshDevice(ctx, c, true, func(ctx context.Context) (*model.Playback, error) {
		p, err := c.ensureSearchGuest(ctx)
		if err != nil {
			return nil, err
		}
		var raw []byte
		switch opts.channel() {
		case playbackChannelV5:
			raw, err = c.resolvePlaybackV5(ctx, p, body)
		case playbackChannelVideoTab:
			raw, err = c.resolveVideoTab(ctx, p, episodeID)
		case playbackChannelLegacy:
			raw, err = c.resolvePlaybackLegacy(ctx, p, episodeID)
		default:
			raw, err = c.resolvePlaybackAuto(ctx, p, episodeID, body)
		}
		if err != nil {
			return nil, err
		}
		playback, err := protocol.ParsePlayback(raw, episodeID)
		if err != nil {
			return nil, err
		}
		if playback.Protected {
			return playback, ErrDRMProtected
		}
		return playback, nil
	})
}

// resolvePlaybackV5 发一次 V5 取址（空响应时原地重签再试一次）。
func (c *Client) resolvePlaybackV5(ctx context.Context, p *DeviceProfile, body []byte) ([]byte, error) {
	var raw []byte
	var err error
	for attempt := 0; attempt < 2; attempt++ {
		if err = ctx.Err(); err != nil {
			return nil, err
		}
		var query string
		var headers map[string]string
		query, headers, err = c.playbackSigner.Sign(protocol.PlaybackV5Pairs(c.identity(p)), c.clock().UnixMilli(), body, nil)
		if err != nil {
			return nil, err
		}
		headers = anonymousHeaders(c, p, c.clock().UnixMilli(), headers)
		headers["User-Agent"] = protocol.PlaybackUserAgent(c.deviceOf(p))
		headers["Accept"] = "application/json; charset=utf-8,application/x-protobuf"
		headers["x-xs-from-web"] = "0"
		headers["Content-Encoding"] = "gzip"
		raw, _, err = c.doRaw(ctx, "POST", c.apiOrigin+protocol.PathPlaybackV5+"?"+query, headers, body)
		if ctxErr := ctx.Err(); ctxErr != nil {
			return nil, ctxErr
		}
		if !errors.Is(err, ErrAnonymousLimited) || attempt == 1 {
			break
		}
		if err = sleepContext(ctx, 300*time.Millisecond); err != nil {
			return nil, err
		}
	}
	return raw, err
}

// resolvePlaybackLegacy 走旧播放接口：reading.snssdk.com + 官方那套
// gzip 全量 body，请求用 V5 的签名器签（签名档与官方的 legacy 档仍有差异，
// 这条通道先接进来，方便随线上情况随时切换与继续对齐）。
func (c *Client) resolvePlaybackLegacy(ctx context.Context, p *DeviceProfile, episodeID string) ([]byte, error) {
	body, err := protocol.LegacyPlaybackBody(episodeID)
	if err != nil {
		return nil, err
	}
	ticket := c.clock().UnixMilli()
	query, signed, err := c.playbackSigner.Sign(protocol.DeviceQueryPairs(c.identity(p)), ticket, body, nil)
	if err != nil {
		return nil, err
	}
	headers := anonymousHeaders(c, p, ticket, signed)
	headers["User-Agent"] = protocol.PlaybackUserAgent(c.deviceOf(p))
	headers["Accept"] = "application/json; charset=utf-8,application/x-protobuf"
	headers["x-xs-from-web"] = "0"
	headers["Content-Encoding"] = "gzip"
	headers["lc"] = "101"
	raw, _, err := c.doRaw(ctx, "POST", c.legacyOrigin+protocol.PathPlayback+"?"+query, headers, body)
	return raw, err
}

// resolvePlaybackAuto 是默认回退链：V5 → video_tab → 旧播放接口。
func (c *Client) resolvePlaybackAuto(ctx context.Context, p *DeviceProfile, episodeID string, body []byte) ([]byte, error) {
	raw, err := c.resolvePlaybackV5(ctx, p, body)
	if err == nil {
		return raw, nil
	}
	if !errors.Is(err, ErrAnonymousLimited) && !playbackRouteUnavailable(err) {
		return nil, err
	}
	v5Err := err
	// video_tab 回退（fork 自 PR#16 移植）：V5 主路径空响应时，
	// 这条无请求体的 GET 通道仍可能返回完整模型。2026-12-02 起该通道
	// 也可能整体关闭，所以它只是回退，不是保底。
	tabRaw, tabErr := c.resolveVideoTab(ctx, p, episodeID)
	if tabErr == nil && len(tabRaw) > 0 {
		return tabRaw, nil
	}
	if ctxErr := ctx.Err(); ctxErr != nil {
		return nil, ctxErr
	}
	if tabErr != nil && !errors.Is(tabErr, ErrAnonymousLimited) && !playbackRouteUnavailable(tabErr) {
		return nil, tabErr
	}
	legacyBody, bodyErr := protocol.PlaybackBody(episodeID)
	if bodyErr != nil {
		return nil, bodyErr
	}
	ticket := c.clock().UnixMilli()
	query, headers := sign.SignPlaybackPOST(protocol.PathPlayback, protocol.DeviceQueryPairs(c.identity(p)), ticket, p.DeviceID, protocol.VersionName, legacyBody, nil)
	raw, _, err = c.doRaw(ctx, "POST", c.apiOrigin+protocol.PathPlayback+"?"+query, anonymousHeaders(c, p, ticket, headers), legacyBody)
	if ctxErr := ctx.Err(); ctxErr != nil {
		return nil, ctxErr
	}
	if err != nil {
		if playbackRouteUnavailable(err) {
			return nil, v5Err
		}
		return nil, err
	}
	return raw, nil
}

func playbackRouteUnavailable(err error) bool {
	var api *APIError
	return errors.As(err, &api) && (api.HTTPStatus == 404 || api.HTTPStatus == 405)
}

// resolveVideoTab 向无请求体的 video_tab 通道请求分集模型。它是 V5 播放
// 接口空响应时的回退；响应与 V5 同为 TTVideoEngine 模型形状。
func (c *Client) resolveVideoTab(ctx context.Context, p *DeviceProfile, episodeID string) ([]byte, error) {
	query, signed, err := c.playbackSigner.Sign(protocol.VideoTabPairs(episodeID, c.identity(p)), c.clock().UnixMilli(), nil, nil)
	if err != nil {
		return nil, err
	}
	headers := map[string]string{
		"User-Agent": protocol.VideoTabUserAgent,
		"Accept":     "application/json",
	}
	for name, value := range signed {
		headers[name] = value
	}
	raw, _, err := c.doRaw(ctx, "GET", c.apiOrigin+protocol.PathVideoTab+"?"+query, headers, nil)
	return raw, err
}

// ContentKey 从播放模型算出加密分集的内容密钥。
// 播放模型就是 ResolvePlayback 连同 ErrDRMProtected 一起返回的那个。这是纯本地计算：
// 按官方播放器的方式从模型的 KeyMaterial 解包出密钥，不再发出任何请求。
// 模型的所有流共用这个密钥（同一集的每种清晰度都带有相同的 spade_a 和 kid，
// 2026-10-24 观察）。
//
// 未加密的模型返回 ErrNotProtected；当前版本无法解包的密钥材料返回
// ErrDRMProtected。
func ContentKey(pb *model.Playback) (model.ContentKey, error) {
	if pb == nil {
		return model.ContentKey{}, fmt.Errorf("playback model is missing")
	}
	if !pb.Protected {
		return model.ContentKey{}, ErrNotProtected
	}
	k, err := drm.Derive(pb.KeyMaterial)
	if err != nil {
		return model.ContentKey{}, fmt.Errorf("%w: %v", ErrDRMProtected, err)
	}
	return model.ContentKey{Hex: k.Hex, Version: k.Version}, nil
}
