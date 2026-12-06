#ifndef OPENHONGGUO_LINUX_CONTROL_WORKER_H_
#define OPENHONGGUO_LINUX_CONTROL_WORKER_H_

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace openhongguo {
namespace linux_bridge {

// 单线程控制通道：专门执行 release 等控制操作，独立于请求队列，
// 不会被请求过载拒绝。Stop 后仍会把已入队任务执行完再退出。
class ControlWorker {
 public:
  using Task = std::function<void()>;
  ControlWorker();
  ~ControlWorker();
  ControlWorker(const ControlWorker&) = delete;
  ControlWorker& operator=(const ControlWorker&) = delete;

  void Start();
  bool Post(Task task);
  void Stop();

 private:
  struct State {
    void Run();
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Task> queue;
    bool stopping = false;
  };
  std::shared_ptr<State> state_;
  std::thread thread_;
  bool started_ = false;
};

}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_CONTROL_WORKER_H_
