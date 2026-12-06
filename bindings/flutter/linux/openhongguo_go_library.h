#ifndef OPENHONGGUO_LINUX_GO_LIBRARY_H_
#define OPENHONGGUO_LINUX_GO_LIBRARY_H_

#include <memory>
#include <string>

#include "openhongguo_bridge.h"

namespace openhongguo {
namespace linux_bridge {

// 加载随 Flutter bundle 分发的 libopenhongguo.so，并解析 OHG_* 导出。
// 库保持加载到进程退出（Go c-shared 运行时不适合 dlclose）。
class GoLibrary {
 public:
  struct RealGo {
    using VersionFn = char* (*)();
    using CreateClientFn = char* (*)(const char* profile_path,
                                     const char* config_json);
    using CallFn = char* (*)(int client, const char* method,
                             const char* args_json);
    using ReleaseClientFn = void (*)(int client);
    using FreeStringFn = void (*)(char* value);

    VersionFn version = nullptr;
    CreateClientFn create_client = nullptr;
    CallFn call = nullptr;
    ReleaseClientFn release_client = nullptr;
    FreeStringFn free_string = nullptr;
  };

  static std::shared_ptr<GoLibrary> Load(std::string* error);

  ~GoLibrary();
  GoLibrary(const GoLibrary&) = delete;
  GoLibrary& operator=(const GoLibrary&) = delete;

  bool available() const;
  GoApi Api() const;
  const std::string& load_error() const { return error_; }

 private:
  GoLibrary() = default;
  bool Open();

  RealGo real_;
  void* handle_ = nullptr;
  std::string error_;
};

}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_GO_LIBRARY_H_
