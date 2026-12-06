#include "include/openhongguo/openhongguo_plugin.h"

#include <flutter_linux/flutter_linux.h>

#include <atomic>
#include <climits>
#include <memory>
#include <string>
#include <utility>

#include "openhongguo_bridge.h"
#include "openhongguo_go_library.h"
#include "openhongguo_pending_call.h"

namespace {

using openhongguo::linux_bridge::Bridge;
using openhongguo::linux_bridge::ErrorJson;
using openhongguo::linux_bridge::GoLibrary;
using openhongguo::linux_bridge::PendingCall;
using openhongguo::linux_bridge::ReleasedClientJson;
using openhongguo::linux_bridge::ResultSink;

// 把完成回调送回 GTK 主上下文。Post 可以从任意 worker 线程调用。
class GlibResultSink final : public ResultSink {
 public:
  explicit GlibResultSink(GMainContext* context)
      : context_(g_main_context_ref(context)) {}

  ~GlibResultSink() override { g_main_context_unref(context_); }

  void Post(std::function<void()> fn) override {
    auto* payload = new std::function<void()>(std::move(fn));
    g_main_context_invoke_full(context_, G_PRIORITY_DEFAULT, Invoke, payload,
                               Destroy);
  }

 private:
  static gboolean Invoke(gpointer data) {
    auto* fn = static_cast<std::function<void()>*>(data);
    try {
      (*fn)();
    } catch (...) {
      // 异常不能越过 GLib 主循环的 C 边界。
      g_warning("openhongguo: result callback threw an exception");
    }
    return G_SOURCE_REMOVE;
  }

  static void Destroy(gpointer data) {
    delete static_cast<std::function<void()>*>(data);
  }

  GMainContext* context_;
};

// 通道关闭时置位；已在主上下文排队的回调据此丢弃应答。
struct ShutdownFlag {
  std::atomic<bool> closing{false};
};

struct PluginState {
  std::shared_ptr<Bridge> bridge;
  std::shared_ptr<ShutdownFlag> flag;
  GMainContext* context = nullptr;

  ~PluginState() {
    if (flag != nullptr) {
      flag->closing.store(true);
    }
    if (bridge != nullptr) {
      bridge->Shutdown();
    }
    if (context != nullptr) {
      g_main_context_unref(context);
    }
  }
};

struct HandlerHolder {
  std::shared_ptr<PluginState> state;
};

std::string GetStringArg(FlValue* args, const char* key) {
  if (args == nullptr || fl_value_get_type(args) != FL_VALUE_TYPE_MAP) {
    return std::string();
  }
  FlValue* value = fl_value_lookup_string(args, key);
  if (value == nullptr || fl_value_get_type(value) != FL_VALUE_TYPE_STRING) {
    return std::string();
  }
  return std::string(fl_value_get_string(value));
}

int GetIntArg(FlValue* args, const char* key) {
  if (args == nullptr || fl_value_get_type(args) != FL_VALUE_TYPE_MAP) {
    return 0;
  }
  FlValue* value = fl_value_lookup_string(args, key);
  if (value == nullptr || fl_value_get_type(value) != FL_VALUE_TYPE_INT) {
    return 0;
  }
  const int64_t number = fl_value_get_int(value);
  if (number < 0 || number > INT_MAX) {
    return 0;
  }
  return static_cast<int>(number);
}

// 与 Windows 端等价：应用私有数据目录下的 openhongguo/anonymous.json。
// 目录由 Go 侧 filestore 在首次保存时创建。
std::string DefaultProfilePath() {
  const gchar* base = g_get_user_data_dir();
  if (base == nullptr || *base == '\0') {
    base = g_get_home_dir();
  }
  const gchar* app = g_get_prgname();
  g_autofree gchar* dir =
      app != nullptr && *app != '\0'
          ? g_build_filename(base, app, "openhongguo", nullptr)
          : g_build_filename(base, "openhongguo", nullptr);
  if (dir == nullptr) {
    return std::string();
  }
  g_autofree gchar* path = g_build_filename(dir, "anonymous.json", nullptr);
  return path != nullptr ? std::string(path) : std::string();
}

void RespondJson(FlMethodCall* call, const std::string& json) {
  g_autoptr(FlValue) value = fl_value_new_string(json.c_str());
  g_autoptr(FlMethodResponse) response =
      FL_METHOD_RESPONSE(fl_method_success_response_new(value));
  GError* error = nullptr;
  if (!fl_method_call_respond(call, response, &error)) {
    g_warning("openhongguo: failed to respond: %s",
              error != nullptr ? error->message : "unknown error");
    g_clear_error(&error);
  }
}

void RespondNull(FlMethodCall* call) {
  g_autoptr(FlMethodResponse) response =
      FL_METHOD_RESPONSE(fl_method_success_response_new(nullptr));
  GError* error = nullptr;
  if (!fl_method_call_respond(call, response, &error)) {
    g_warning("openhongguo: failed to respond: %s",
              error != nullptr ? error->message : "unknown error");
    g_clear_error(&error);
  }
}

void RespondUnavailable(FlMethodCall* call) {
  RespondJson(call, ErrorJson("UNKNOWN",
                              "openhongguo Linux bridge: native library is "
                              "unavailable"));
}

void MethodCallHandler(FlMethodChannel* channel, FlMethodCall* method_call,
                       gpointer user_data) {
  (void)channel;
  auto* holder = static_cast<HandlerHolder*>(user_data);
  if (holder == nullptr || holder->state == nullptr) {
    RespondUnavailable(method_call);
    return;
  }
  const std::shared_ptr<PluginState> state = holder->state;
  const std::shared_ptr<Bridge> bridge = state->bridge;
  const gchar* name = fl_method_call_get_name(method_call);
  FlValue* args = fl_method_call_get_args(method_call);
  if (bridge == nullptr || !bridge->available()) {
    // release 没有原生资源可释放，保持 Dart 端 await release() 的正常语义。
    if (g_strcmp0(name, "releaseClient") == 0) {
      RespondNull(method_call);
    } else {
      RespondUnavailable(method_call);
    }
    return;
  }

  if (g_strcmp0(name, "createClient") == 0) {
    auto pending = std::make_shared<PendingCall>(method_call, state->context);
    auto flag = state->flag;
    std::string profile = GetStringArg(args, "profilePath");
    if (profile.empty()) {
      profile = DefaultProfilePath();
    }
    bridge->CreateClient(
        std::move(profile), GetStringArg(args, "config"),
        [pending, flag](std::string json) {
          if (!flag->closing.load()) {
            RespondJson(pending->call(), json);
          }
        });
    return;
  }

  if (g_strcmp0(name, "call") == 0) {
    auto pending = std::make_shared<PendingCall>(method_call, state->context);
    auto flag = state->flag;
    bridge->Call(GetIntArg(args, "client"), GetStringArg(args, "method"),
                 GetStringArg(args, "args"),
                 [pending, flag](std::string json) {
                   if (!flag->closing.load()) {
                     RespondJson(pending->call(), json);
                   }
                 });
    return;
  }

  if (g_strcmp0(name, "releaseClient") == 0) {
    auto pending = std::make_shared<PendingCall>(method_call, state->context);
    auto flag = state->flag;
    bridge->ReleaseClient(GetIntArg(args, "client"), [pending, flag] {
      if (!flag->closing.load()) {
        RespondNull(pending->call());
      }
    });
    return;
  }

  fl_method_call_respond_not_implemented(method_call, nullptr);
}

void DestroyHolder(gpointer data) {
  delete static_cast<HandlerHolder*>(data);
}

}  // namespace

void openhongguo_plugin_register_with_registrar(
    FlPluginRegistrar* registrar) {
  std::string load_error;
  const std::shared_ptr<GoLibrary> library = GoLibrary::Load(&load_error);

  std::shared_ptr<Bridge> bridge;
  GMainContext* context = nullptr;
  if (library != nullptr && library->available()) {
    context = g_main_context_ref_thread_default();
    if (context == nullptr) {
      context = g_main_context_ref(g_main_context_default());
    }
    auto sink = std::make_shared<GlibResultSink>(context);
    bridge = Bridge::Create(library->Api(), std::move(sink), library, 4);
  } else {
    g_warning("openhongguo: %s", load_error.c_str());
  }

  auto state = std::make_shared<PluginState>();
  state->bridge = std::move(bridge);
  state->flag = std::make_shared<ShutdownFlag>();
  state->context = context;

  auto* holder = new HandlerHolder{state};
  g_autoptr(FlStandardMethodCodec) codec = fl_standard_method_codec_new();
  FlMethodChannel* channel = fl_method_channel_new(
      fl_plugin_registrar_get_messenger(registrar), "dev.openhongguo/flutter",
      FL_METHOD_CODEC(codec));
  if (channel == nullptr) {
    delete holder;
    return;
  }
  fl_method_channel_set_method_call_handler(channel, MethodCallHandler, holder,
                                            DestroyHolder);
  // messenger 持有 channel 的引用；这里释放创建时的那一份。
  g_object_unref(channel);
}
