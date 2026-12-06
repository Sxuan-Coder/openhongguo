#ifndef OPENHONGGUO_LINUX_TEST_HARNESS_H_
#define OPENHONGGUO_LINUX_TEST_HARNESS_H_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "openhongguo_bridge.h"
#include "test/fake_go.h"

namespace openhongguo {
namespace linux_bridge {
namespace test {

constexpr auto kTimeout = std::chrono::milliseconds(5000);

inline int g_failures = 0;

inline void Check(bool ok, const char* expression, int line) {
  if (!ok) {
    std::fprintf(stderr, "  CHECK failed (line %d): %s\n", line, expression);
    ++g_failures;
  }
}

#define CHECK(expression) Check((expression), #expression, __LINE__)

class QueueSink final : public ResultSink {
 public:
  void Post(std::function<void()> fn) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      queue_.push_back(std::move(fn));
    }
    ready_.notify_all();
  }

  bool Pop(std::function<void()>* out, std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!ready_.wait_for(lock, timeout, [this] {
          return !queue_.empty() || stopped_;
        })) {
      return false;
    }
    if (queue_.empty()) {
      return false;
    }
    *out = std::move(queue_.front());
    queue_.pop_front();
    return true;
  }

  void Stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopped_ = true;
    }
    ready_.notify_all();
  }

 private:
  std::mutex mutex_;
  std::condition_variable ready_;
  std::deque<std::function<void()>> queue_;
  bool stopped_ = false;
};

class MainLoop {
 public:
  explicit MainLoop(std::shared_ptr<QueueSink> sink) : sink_(std::move(sink)) {
    std::promise<std::thread::id> promise;
    auto future = promise.get_future();
    thread_ = std::thread(
        [this, promise = std::move(promise)]() mutable {
          promise.set_value(std::this_thread::get_id());
          Run();
        });
    id_ = future.get();
  }

  ~MainLoop() { Stop(); }

  std::thread::id id() const { return id_; }

  void Stop() {
    if (stopped_.exchange(true)) {
      return;
    }
    sink_->Stop();
    if (thread_.joinable()) {
      thread_.join();
    }
  }

 private:
  void Run() {
    for (;;) {
      std::function<void()> fn;
      if (sink_->Pop(&fn, std::chrono::milliseconds(10))) {
        fn();
        continue;
      }
      if (stopped_.load()) {
        return;
      }
    }
  }

  std::shared_ptr<QueueSink> sink_;
  std::thread thread_;
  std::atomic<bool> stopped_{false};
  std::thread::id id_;
};

struct Collected {
  void Add(std::string value) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      values.push_back(std::move(value));
      threads.push_back(std::this_thread::get_id());
    }
    ready.notify_all();
  }

  bool WaitFor(size_t count,
               std::chrono::milliseconds timeout = kTimeout) {
    std::unique_lock<std::mutex> lock(mutex);
    return ready.wait_for(lock, timeout,
                          [this, count] { return values.size() >= count; });
  }

  size_t Size() {
    std::lock_guard<std::mutex> lock(mutex);
    return values.size();
  }

  std::string At(size_t index) {
    std::lock_guard<std::mutex> lock(mutex);
    return index < values.size() ? values[index] : std::string();
  }

  std::thread::id ThreadAt(size_t index) {
    std::lock_guard<std::mutex> lock(mutex);
    return index < threads.size() ? threads[index] : std::thread::id();
  }

  std::mutex mutex;
  std::condition_variable ready;
  std::vector<std::string> values;
  std::vector<std::thread::id> threads;
};

inline bool WaitUntil(const std::function<bool()>& predicate,
               std::chrono::milliseconds timeout = kTimeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return predicate();
}

struct Fixture {
  // 放在最前面：析构顺序保证 sink/loop 先于它销毁，挂起回调不会引用已亡对象。
  Collected collected;
  std::shared_ptr<FakeGo> fake = std::make_shared<FakeGo>();
  std::shared_ptr<QueueSink> sink = std::make_shared<QueueSink>();
  std::unique_ptr<MainLoop> loop;
  std::shared_ptr<Bridge> bridge;

  explicit Fixture(int workers = 4, size_t queue_limit = 64) {
    loop = std::make_unique<MainLoop>(sink);
    // fake 同时作为 keep_alive：所有在途调用和释放线程都持有它。
    bridge = Bridge::Create(MakeApi(fake.get()), sink, fake, workers,
                            queue_limit);
  }

  ~Fixture() {
    if (bridge != nullptr) {
      bridge->Shutdown();
    }
    loop->Stop();
  }
};

inline void CreateDefaultClient(Fixture& fixture) {
  fixture.bridge->CreateClient(
      "/tmp/ohg-linux-smoke/anonymous.json", "{}",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(1));
  CHECK(fixture.collected.At(0) == "{\"id\":7}");
}

}  // namespace test
}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_TEST_HARNESS_H_
