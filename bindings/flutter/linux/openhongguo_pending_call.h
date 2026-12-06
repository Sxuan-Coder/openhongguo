#ifndef OPENHONGGUO_LINUX_PENDING_CALL_H_
#define OPENHONGGUO_LINUX_PENDING_CALL_H_

#include <flutter_linux/flutter_linux.h>

namespace openhongguo {
namespace linux_bridge {

// 异步应答期间持有 FlMethodCall 的引用。析构时把 unref 排到 GLib 主上下文，
// 避免在 worker/control 线程释放 Flutter 对象。
class PendingCall {
 public:
  PendingCall(FlMethodCall* call, GMainContext* context);
  ~PendingCall();
  PendingCall(const PendingCall&) = delete;
  PendingCall& operator=(const PendingCall&) = delete;

  FlMethodCall* call() const { return call_; }

 private:
  struct Payload;
  static gboolean ReleaseOnMain(gpointer data);
  static void DestroyPayload(gpointer data);

  FlMethodCall* call_;
  GMainContext* context_;
};

}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_PENDING_CALL_H_
