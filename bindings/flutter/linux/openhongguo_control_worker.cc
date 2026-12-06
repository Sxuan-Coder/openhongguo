#include "openhongguo_control_worker.h"

#include <utility>

namespace openhongguo {
namespace linux_bridge {

ControlWorker::ControlWorker() : state_(std::make_shared<State>()) {}

ControlWorker::~ControlWorker() { Stop(); }

void ControlWorker::State::Run() {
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
      // 控制任务不应抛出；异常不能越过 GLib 主循环边界。
    }
  }
}

void ControlWorker::Start() {
  if (started_) {
    return;
  }
  started_ = true;
  thread_ = std::thread([state = state_] { state->Run(); });
  thread_.detach();
}

bool ControlWorker::Post(Task task) {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->stopping) {
      return false;
    }
    state_->queue.push_back(std::move(task));
  }
  state_->ready.notify_one();
  return true;
}

void ControlWorker::Stop() {
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->stopping) {
      return;
    }
    state_->stopping = true;
  }
  state_->ready.notify_all();
}

}  // namespace linux_bridge
}  // namespace openhongguo
