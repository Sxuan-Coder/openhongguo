#define _GNU_SOURCE 1

#include "openhongguo_go_library.h"

#include <dlfcn.h>

#include <utility>

namespace openhongguo {
namespace linux_bridge {

namespace {

char* TrampolineVersion(void* user_data) {
  auto* real = static_cast<GoLibrary::RealGo*>(user_data);
  return real != nullptr && real->version != nullptr ? real->version()
                                                     : nullptr;
}

char* TrampolineCreateClient(void* user_data, const char* profile_path,
                             const char* config_json) {
  auto* real = static_cast<GoLibrary::RealGo*>(user_data);
  return real != nullptr && real->create_client != nullptr
             ? real->create_client(profile_path, config_json)
             : nullptr;
}

char* TrampolineCall(void* user_data, int client, const char* method,
                     const char* args_json) {
  auto* real = static_cast<GoLibrary::RealGo*>(user_data);
  return real != nullptr && real->call != nullptr
             ? real->call(client, method, args_json)
             : nullptr;
}

void TrampolineReleaseClient(void* user_data, int client) {
  auto* real = static_cast<GoLibrary::RealGo*>(user_data);
  if (real != nullptr && real->release_client != nullptr) {
    real->release_client(client);
  }
}

void TrampolineFreeString(void* user_data, char* value) {
  auto* real = static_cast<GoLibrary::RealGo*>(user_data);
  if (real != nullptr && real->free_string != nullptr) {
    real->free_string(value);
  }
}

// 插件 .so 所在目录；libopenhongguo.so 由 CMake bundled_libraries
// 拷到同一目录（Flutter bundle 的 lib/）。
std::string PluginDirectory() {
  static const char kAnchor = 0;
  Dl_info info{};
  if (dladdr(&kAnchor, &info) != 0 && info.dli_fname != nullptr) {
    const std::string path(info.dli_fname);
    const size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) {
      return path.substr(0, slash);
    }
  }
  return std::string(".");
}

}  // namespace

GoLibrary::~GoLibrary() = default;

bool GoLibrary::Open() {
  const std::string sibling = PluginDirectory() + "/libopenhongguo.so";
  handle_ = dlopen(sibling.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (handle_ == nullptr) {
    const char* detail = dlerror();
    error_ = "cannot load " + sibling;
    if (detail != nullptr) {
      error_ += ": ";
      error_ += detail;
    }
    return false;
  }

  real_.version =
      reinterpret_cast<RealGo::VersionFn>(dlsym(handle_, "OHGVersion"));
  real_.create_client = reinterpret_cast<RealGo::CreateClientFn>(
      dlsym(handle_, "OHGCreateClient"));
  real_.call = reinterpret_cast<RealGo::CallFn>(dlsym(handle_, "OHGCall"));
  real_.release_client = reinterpret_cast<RealGo::ReleaseClientFn>(
      dlsym(handle_, "OHGReleaseClient"));
  real_.free_string = reinterpret_cast<RealGo::FreeStringFn>(
      dlsym(handle_, "OHGFreeString"));

  if (real_.create_client == nullptr || real_.call == nullptr ||
      real_.release_client == nullptr || real_.free_string == nullptr) {
    error_ = "libopenhongguo.so is missing OHG_* exports";
    return false;
  }
  return true;
}

std::shared_ptr<GoLibrary> GoLibrary::Load(std::string* error) {
  auto library = std::shared_ptr<GoLibrary>(new GoLibrary());
  if (!library->Open()) {
    if (error != nullptr) {
      *error = library->load_error();
    }
    return nullptr;
  }
  return library;
}

bool GoLibrary::available() const {
  return real_.create_client != nullptr && real_.call != nullptr &&
         real_.release_client != nullptr && real_.free_string != nullptr;
}

GoApi GoLibrary::Api() const {
  GoApi api;
  api.user_data = const_cast<RealGo*>(&real_);
  api.version = &TrampolineVersion;
  api.create_client = &TrampolineCreateClient;
  api.call = &TrampolineCall;
  api.release_client = &TrampolineReleaseClient;
  api.free_string = &TrampolineFreeString;
  return api;
}

}  // namespace linux_bridge
}  // namespace openhongguo
