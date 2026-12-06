#include "openhongguo_bridge_json.h"

#include <climits>
#include <cstdlib>

namespace openhongguo {
namespace linux_bridge {

namespace {

const char kReleasedClientJson[] =
    "{\"error\":{\"code\":\"INVALID_OPTIONS\",\"message\":\"openhongguo: "
    "client was released\",\"retryable\":false,\"retryAfterMs\":0}}";

}  // namespace

std::string JsonEscape(const std::string& value) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(value.size() + 8);
  for (const unsigned char c : value) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          out += "\\u00";
          out += kHex[c >> 4];
          out += kHex[c & 0x0f];
        } else {
          out += static_cast<char>(c);
        }
        break;
    }
  }
  return out;
}

int ClientIdOf(const std::string& json) {
  const std::string marker = "\"id\":";
  const size_t at = json.find(marker);
  if (at == std::string::npos) {
    return -1;
  }
  const size_t begin = at + marker.size();
  char* end = nullptr;
  const long value = std::strtol(json.c_str() + begin, &end, 10);
  if (end == json.c_str() + begin || value <= 0 || value > INT_MAX) {
    return -1;
  }
  return static_cast<int>(value);
}

std::string ReleasedClientJson() { return std::string(kReleasedClientJson); }

std::string ErrorJson(const std::string& code, const std::string& message) {
  return "{\"error\":{\"code\":\"" + JsonEscape(code) + "\",\"message\":\"" +
         JsonEscape(message) +
         "\",\"retryable\":false,\"retryAfterMs\":0}}";
}

std::string OverloadJson() {
  return "{\"error\":{\"code\":\"RATE_LIMITED\",\"message\":\"openhongguo: "
         "request queue is full\",\"retryable\":true,\"retryAfterMs\":100}}";
}

}  // namespace linux_bridge
}  // namespace openhongguo
