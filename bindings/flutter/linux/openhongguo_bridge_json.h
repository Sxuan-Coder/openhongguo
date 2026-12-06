#ifndef OPENHONGGUO_LINUX_BRIDGE_JSON_H_
#define OPENHONGGUO_LINUX_BRIDGE_JSON_H_

#include <string>

namespace openhongguo {
namespace linux_bridge {

// 与 Kotlin / Windows 插件相同的错误 JSON 文案。
std::string ReleasedClientJson();
std::string ErrorJson(const std::string& code, const std::string& message);

// 请求队列满时的可重试错误；与 Dart 的 ErrorCode.rateLimited 对应。
std::string OverloadJson();

// 内部辅助：转义 JSON 字符串、从 {"id":N} 取客户端编号。
std::string JsonEscape(const std::string& value);
int ClientIdOf(const std::string& json);

}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_BRIDGE_JSON_H_
