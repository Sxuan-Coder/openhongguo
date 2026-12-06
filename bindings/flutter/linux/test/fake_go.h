#ifndef OPENHONGGUO_LINUX_TEST_FAKE_GO_H_
#define OPENHONGGUO_LINUX_TEST_FAKE_GO_H_

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "openhongguo_bridge.h"

namespace openhongguo {
namespace linux_bridge {
namespace test {

// 完全本地的 Go C ABI 假实现：不联网、不读写设备档案，只记录调用并
// 返回预置 JSON。字符串用 strdup 分配、由 OHGFreeString 对应释放，
// 和真实 cgo ABI 的所有权规则一致。
struct FakeGo {
  std::mutex mutex;
  std::condition_variable cv;

  std::string create_reply = "{\"id\":7}";
  std::string call_reply = "{\"result\":{\"ok\":true}}";
  bool block_calls = false;
  bool gate_open = true;

  int calls_started = 0;
  int active_calls = 0;
  int max_active_calls = 0;
  int live_strings = 0;

  std::vector<std::string> profiles;
  std::vector<std::string> configs;
  std::vector<std::string> methods;
  std::vector<std::string> args;
  std::vector<int> released;
  std::vector<std::string> events;
  std::vector<std::thread::id> create_threads;
  std::vector<std::thread::id> call_threads;
  std::vector<std::thread::id> release_threads;

  char* MakeString(const std::string& value) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      ++live_strings;
    }
    char* out = static_cast<char*>(std::malloc(value.size() + 1));
    if (out == nullptr) {
      return nullptr;
    }
    std::memcpy(out, value.c_str(), value.size() + 1);
    return out;
  }

  void DropString(char* value) {
    if (value == nullptr) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(mutex);
      --live_strings;
    }
    std::free(value);
  }

  static char* Create(void* context, const char* profile, const char* config) {
    auto* self = static_cast<FakeGo*>(context);
    std::string reply;
    {
      std::lock_guard<std::mutex> lock(self->mutex);
      self->profiles.emplace_back(profile != nullptr ? profile : "");
      self->configs.emplace_back(config != nullptr ? config : "");
      self->events.emplace_back("create");
      self->create_threads.push_back(std::this_thread::get_id());
      reply = self->create_reply;
    }
    return self->MakeString(reply);
  }

  static char* Call(void* context, int /*client*/, const char* method,
                    const char* call_args) {
    auto* self = static_cast<FakeGo*>(context);
    std::string reply;
    {
      std::unique_lock<std::mutex> lock(self->mutex);
      ++self->calls_started;
      self->methods.emplace_back(method != nullptr ? method : "");
      self->args.emplace_back(call_args != nullptr ? call_args : "");
      self->events.emplace_back("call-start");
      self->call_threads.push_back(std::this_thread::get_id());
      ++self->active_calls;
      self->max_active_calls =
          std::max(self->max_active_calls, self->active_calls);
      self->cv.notify_all();
      if (self->block_calls) {
        self->cv.wait(lock, [self] { return self->gate_open; });
      }
      --self->active_calls;
      self->events.emplace_back("call-end");
      self->cv.notify_all();
      reply = self->call_reply;
    }
    return self->MakeString(reply);
  }

  static void Release(void* context, int client) {
    auto* self = static_cast<FakeGo*>(context);
    {
      std::lock_guard<std::mutex> lock(self->mutex);
      self->released.push_back(client);
      self->events.emplace_back("release");
      self->release_threads.push_back(std::this_thread::get_id());
    }
    self->cv.notify_all();
  }

  static void Free(void* context, char* value) {
    static_cast<FakeGo*>(context)->DropString(value);
  }

  void SetBlocked(bool blocked) {
    std::lock_guard<std::mutex> lock(mutex);
    block_calls = blocked;
    gate_open = !blocked;
  }

  void OpenGate() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      gate_open = true;
    }
    cv.notify_all();
  }

  bool WaitForActive(int expected,
                     std::chrono::milliseconds timeout =
                         std::chrono::milliseconds(5000)) {
    std::unique_lock<std::mutex> lock(mutex);
    return cv.wait_for(lock, timeout,
                       [self = this, expected] {
                         return self->active_calls == expected;
                       });
  }

  bool WaitForCallsStarted(
      int expected, std::chrono::milliseconds timeout =
                        std::chrono::milliseconds(5000)) {
    std::unique_lock<std::mutex> lock(mutex);
    return cv.wait_for(lock, timeout, [self = this, expected] {
      return self->calls_started >= expected;
    });
  }

  bool WaitForReleased(
      size_t expected, std::chrono::milliseconds timeout =
                           std::chrono::milliseconds(5000)) {
    std::unique_lock<std::mutex> lock(mutex);
    return cv.wait_for(lock, timeout, [self = this, expected] {
      return self->released.size() >= expected;
    });
  }

  int CallsStarted() {
    std::lock_guard<std::mutex> lock(mutex);
    return calls_started;
  }

  int MaxActiveCalls() {
    std::lock_guard<std::mutex> lock(mutex);
    return max_active_calls;
  }

  int LiveStrings() {
    std::lock_guard<std::mutex> lock(mutex);
    return live_strings;
  }

  std::vector<std::string> Profiles() {
    std::lock_guard<std::mutex> lock(mutex);
    return profiles;
  }

  std::vector<std::string> Methods() {
    std::lock_guard<std::mutex> lock(mutex);
    return methods;
  }

  std::vector<std::string> Args() {
    std::lock_guard<std::mutex> lock(mutex);
    return args;
  }

  std::vector<int> Released() {
    std::lock_guard<std::mutex> lock(mutex);
    return released;
  }

  std::vector<std::string> Events() {
    std::lock_guard<std::mutex> lock(mutex);
    return events;
  }

  std::vector<std::thread::id> CreateThreads() {
    std::lock_guard<std::mutex> lock(mutex);
    return create_threads;
  }

  std::vector<std::thread::id> CallThreads() {
    std::lock_guard<std::mutex> lock(mutex);
    return call_threads;
  }

  std::vector<std::thread::id> ReleaseThreads() {
    std::lock_guard<std::mutex> lock(mutex);
    return release_threads;
  }
};

inline GoApi MakeApi(FakeGo* fake) {
  GoApi api;
  api.user_data = fake;
  api.create_client = &FakeGo::Create;
  api.call = &FakeGo::Call;
  api.release_client = &FakeGo::Release;
  api.free_string = &FakeGo::Free;
  return api;
}

}  // namespace test
}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_TEST_FAKE_GO_H_
