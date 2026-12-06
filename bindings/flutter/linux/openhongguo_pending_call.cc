#include "openhongguo_pending_call.h"

namespace openhongguo {
namespace linux_bridge {

struct PendingCall::Payload {
  FlMethodCall* call;
  bool released;
};

gboolean PendingCall::ReleaseOnMain(gpointer data) {
  auto* payload = static_cast<Payload*>(data);
  if (!payload->released) {
    payload->released = true;
    g_object_unref(payload->call);
  }
  return G_SOURCE_REMOVE;
}

void PendingCall::DestroyPayload(gpointer data) {
  auto* payload = static_cast<Payload*>(data);
  if (!payload->released) {
    payload->released = true;
    g_object_unref(payload->call);
  }
  delete payload;
}

PendingCall::PendingCall(FlMethodCall* call, GMainContext* context)
    : call_(call),
      context_(context != nullptr ? g_main_context_ref(context) : nullptr) {
  if (call_ != nullptr) {
    g_object_ref(call_);
  }
}

PendingCall::~PendingCall() {
  if (call_ == nullptr) {
    if (context_ != nullptr) {
      g_main_context_unref(context_);
    }
    return;
  }
  if (context_ == nullptr) {
    g_object_unref(call_);
    return;
  }
  if (g_main_context_is_owner(context_)) {
    g_object_unref(call_);
    g_main_context_unref(context_);
    return;
  }
  auto* payload = new Payload{call_, false};
  g_main_context_invoke_full(context_, G_PRIORITY_DEFAULT, ReleaseOnMain,
                             payload, DestroyPayload);
  g_main_context_unref(context_);
}

}  // namespace linux_bridge
}  // namespace openhongguo
