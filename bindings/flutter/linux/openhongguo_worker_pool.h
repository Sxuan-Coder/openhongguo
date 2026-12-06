#ifndef OPENHONGGUO_LINUX_WORKER_POOL_H_
#define OPENHONGGUO_LINUX_WORKER_POOL_H_

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace openhongguo {
namespace linux_bridge {

enum class PostResult {
  kAccepted,
  kQueueFull,
  kStopped,
};

// 固定大小 worker 线程池，带显式等待队列上限。Stop 后不再接受新任务，
// 排队任务由 worker 排空（调用方需先置 closing，任务据此走取消分支）。
class WorkerPool {
 public:
  using Task = std::function<void()>;
  WorkerPool(int worker_count, size_t max_pending);
  ~WorkerPool();
  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;

  void Start();
  PostResult Post(Task task);
  void Stop();

 private:
  struct State {
    void Run();
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Task> queue;
    size_t max_pending = 1;
    bool stopping = false;
  };
  std::shared_ptr<State> state_;
  std::vector<std::thread> threads_;
  const int worker_count_;
};

}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_WORKER_POOL_H_
