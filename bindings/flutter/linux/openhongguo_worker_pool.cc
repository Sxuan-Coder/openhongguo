#include "openhongguo_worker_pool.h"

#include <utility>

namespace openhongguo {
namespace linux_bridge {

WorkerPool::WorkerPool(int worker_count, size_t max_pending)
    : state_(std::make_shared<State>()),
      worker_count_(worker_count > 0 ? worker_count : 1) {
  state_->max_pending = max_pending > 0 ? max_pending : 1;
}

WorkerPool::~WorkerPool() { Stop(); }

void WorkerPool::State::Run() {
  for (;;) {
    Task task;
    {
      std::unique_lock<std::mutex> lock(mutex);
      ready.wait(lock, [this] { return stopping || !queue.empty(); });
      if (queue.empty()) {
        if (stopping) {
          return;
        }
        continue;
      }
      task = std::move(queue.front());
      queue.pop_front();
    }
    try {
      task();
    } catch (...) {
      // 单个任务异常不应拖垮 worker；错误 JSON 由调用方负责。
    }
  }
}

void WorkerPool::Start() {
  if (!threads_.empty()) {
    return;
  }
  threads_.reserve(static_cast<size_t>(worker_count_));
  for (int i = 0; i < worker_count_; ++i) {
    threads_.emplace_back([state = state_] { state->Run(); });
  }
  for (auto& thread : threads_) {
    thread.detach();
  }
}

PostResult WorkerPool::Post(Task task) {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->stopping) {
      return PostResult::kStopped;
    }
    if (state_->queue.size() >= state_->max_pending) {
      return PostResult::kQueueFull;
    }
    state_->queue.push_back(std::move(task));
  }
  state_->ready.notify_one();
  return PostResult::kAccepted;
}

void WorkerPool::Stop() {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->stopping) {
      return;
    }
    state_->stopping = true;
  }
  state_->ready.notify_all();
  // 队列不在这里清空：调用方在 Stop 前已置 closing，排队任务被 worker
  // 取出后会直接走取消分支（不发起 Go 调用），并归还各自的在途计数。
}

}  // namespace linux_bridge
}  // namespace openhongguo
