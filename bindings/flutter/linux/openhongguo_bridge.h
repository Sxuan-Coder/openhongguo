#ifndef OPENHONGGUO_LINUX_BRIDGE_H_
#define OPENHONGGUO_LINUX_BRIDGE_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "openhongguo_bridge_json.h"
#include "openhongguo_control_worker.h"
#include "openhongguo_worker_pool.h"

namespace openhongguo {
namespace linux_bridge {

// libopenhongguo.so 的 C ABI，与 bindings/windowspoc/main.go 一致。
//
// 加一层 user_data 只是为了测试能注入假实现；生产端把 user_data 指向
// 真实函数表，再在 trampoline 里转调。参数和返回值形状不变：
//   {"id":n} / {"result":...} / {"error":{code,message,retryable,retryAfterMs}}
struct GoApi {
  using VersionFn = char* (*)(void* user_data);
  using CreateClientFn = char* (*)(void* user_data, const char* profile_path,
                                   const char* config_json);
  using CallFn = char* (*)(void* user_data, int client, const char* method,
                           const char* args_json);
  using ReleaseClientFn = void (*)(void* user_data, int client);
  using FreeStringFn = void (*)(void* user_data, char* value);

  void* user_data = nullptr;
  VersionFn version = nullptr;
  CreateClientFn create_client = nullptr;
  CallFn call = nullptr;
  ReleaseClientFn release_client = nullptr;
  FreeStringFn free_string = nullptr;

  bool complete() const {
    return create_client != nullptr && call != nullptr &&
           release_client != nullptr && free_string != nullptr;
  }
};

// 把完成回调送回平台（GTK）主上下文。Post 必须能从任意 worker 线程调用。
class ResultSink {
 public:
  virtual ~ResultSink() = default;
  virtual void Post(std::function<void()> fn) = 0;
};

// 通道协议内核：管理客户端句柄、worker 线程池、在途计数与释放排空。
// 不依赖 Flutter / GTK，便于在 Linux 上单独做并发与关闭冒烟测试。
class Bridge : public std::enable_shared_from_this<Bridge> {
 public:
  using JsonCallback = std::function<void(std::string json)>;
  using Completion = std::function<void()>;

  // keep_alive 用来保证 GoApi::user_data 指向的函数表活到所有在途调用结束。
  // request_queue_limit 是等待队列上限；超过时返回可重试的 RATE_LIMITED。
  static std::shared_ptr<Bridge> Create(GoApi api,
                                        std::shared_ptr<ResultSink> sink,
                                        std::shared_ptr<const void> keep_alive,
                                        int worker_count,
                                        size_t request_queue_limit = 64);

  ~Bridge();
  Bridge(const Bridge&) = delete;
  Bridge& operator=(const Bridge&) = delete;

  bool available() const { return api_.complete(); }
  bool closing() const { return closing_.load(); }

  // 三个方法都可能在 GTK 线程调用；真正的 Go 调用在 worker 线程执行。
  void CreateClient(std::string profile_path, std::string config_json,
                    JsonCallback callback);
  void Call(int client, std::string method, std::string args_json,
            JsonCallback callback);
  void ReleaseClient(int client, Completion completion);

  // 关闭：拒绝新调用、排队任务不再发起 Go 调用、等在途调用结束后
  // 释放客户端。可以从 GTK 线程调用，不阻塞。
  void Shutdown();

 private:
  struct ClientEntry {
    explicit ClientEntry(int client_id) : id(client_id) {}
    const int id;
    std::atomic<int> in_flight{0};
    std::mutex mutex;
    bool pending_release = false;
    Completion release_completion;
  };

  Bridge(GoApi api, std::shared_ptr<ResultSink> sink,
         std::shared_ptr<const void> keep_alive, int worker_count,
         size_t request_queue_limit);

  std::string TakeString(char* value);
  void PostJson(const JsonCallback& callback, std::string json);
  void PostVoid(const Completion& completion);
  void FinishInFlight(const std::shared_ptr<ClientEntry>& entry);
  void PostRelease(int client, Completion completion);

  GoApi api_;
  std::shared_ptr<ResultSink> sink_;
  std::shared_ptr<const void> keep_alive_;
  WorkerPool pool_;
  ControlWorker control_;
  std::atomic<bool> closing_{false};

  std::mutex clients_mutex_;
  std::unordered_map<int, std::shared_ptr<ClientEntry>> clients_;
};

}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_BRIDGE_H_
