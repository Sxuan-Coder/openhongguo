// Linux bridge 的本地冒烟测试：假 Go ABI + 假主上下文，不联网。
//
// 覆盖：通道方法参数/返回、错误 JSON、有界并发、release 等待在途调用、
// 关闭时排队任务不发起 Go 调用并释放客户端、C 字符串按 ABI 归还、
// 回调回到主上下文、Go 调用不落在主线程。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "test/harness.h"
#include "test/overload_tests.h"

namespace {

using namespace openhongguo::linux_bridge::test;
using openhongguo::linux_bridge::ReleasedClientJson;

void TestCreateCallRelease(Fixture& fixture) {
  fixture.bridge->CreateClient(
      "/tmp/ohg-linux-smoke/profile.json",
      "{\"apiOrigin\":\"http://127.0.0.1:1\"}",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(1));
  CHECK(fixture.collected.At(0) == "{\"id\":7}");
  CHECK(fixture.collected.ThreadAt(0) == fixture.loop->id());
  const auto profiles = fixture.fake->Profiles();
  CHECK(!profiles.empty() && profiles[0] == "/tmp/ohg-linux-smoke/profile.json");
  const auto create_threads = fixture.fake->CreateThreads();
  CHECK(!create_threads.empty() &&
        create_threads[0] != fixture.loop->id());

  fixture.bridge->Call(
      7, "search", "[\"\u77ed\u5267\"]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(2));
  CHECK(fixture.collected.At(1) == "{\"result\":{\"ok\":true}}");
  CHECK(fixture.collected.ThreadAt(1) == fixture.loop->id());
  const auto methods = fixture.fake->Methods();
  const auto args = fixture.fake->Args();
  CHECK(!methods.empty() && methods[0] == "search");
  CHECK(!args.empty() && args[0] == "[\"\u77ed\u5267\"]");
  const auto call_threads = fixture.fake->CallThreads();
  CHECK(!call_threads.empty() && call_threads[0] != fixture.loop->id());

  std::atomic<bool> released{false};
  fixture.bridge->ReleaseClient(7, [&released] { released.store(true); });
  CHECK(WaitUntil([&released] { return released.load(); }));
  CHECK(fixture.fake->WaitForReleased(1));
  const auto released_ids = fixture.fake->Released();
  CHECK(!released_ids.empty() && released_ids[0] == 7);
  const auto release_threads = fixture.fake->ReleaseThreads();
  CHECK(!release_threads.empty() &&
        release_threads[0] != fixture.loop->id());
  CHECK(WaitUntil([&fixture] { return fixture.fake->LiveStrings() == 0; }));
}

void TestUnknownClient(Fixture& fixture) {
  fixture.bridge->Call(
      999, "search", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(1));
  CHECK(fixture.collected.At(0) == ReleasedClientJson());
  CHECK(fixture.fake->CallsStarted() == 0);
}

void TestCreateError(Fixture& fixture) {
  {
    std::lock_guard<std::mutex> lock(fixture.fake->mutex);
    fixture.fake->create_reply =
        "{\"error\":{\"code\":\"INVALID_OPTIONS\",\"message\":\"bad device\"}}";
  }
  fixture.bridge->CreateClient(
      "/tmp/ohg-linux-smoke/anonymous.json", "{}",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(1));
  CHECK(fixture.collected.At(0) ==
        "{\"error\":{\"code\":\"INVALID_OPTIONS\",\"message\":\"bad device\"}}");

  fixture.bridge->Call(
      7, "search", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(2));
  CHECK(fixture.collected.At(1) == ReleasedClientJson());
  CHECK(fixture.fake->CallsStarted() == 0);
  CHECK(WaitUntil([&fixture] { return fixture.fake->LiveStrings() == 0; }));
}

void TestBoundedConcurrency(Fixture& fixture) {
  CreateDefaultClient(fixture);
  fixture.fake->SetBlocked(true);
  for (int i = 0; i < 4; ++i) {
    fixture.bridge->Call(
        7, "work", "[]",
        [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  }
  CHECK(fixture.fake->WaitForActive(4));
  CHECK(fixture.fake->CallsStarted() == 4);

  fixture.bridge->Call(
      7, "queued", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(fixture.fake->CallsStarted() == 4);
  CHECK(fixture.fake->MaxActiveCalls() == 4);

  fixture.fake->OpenGate();
  CHECK(fixture.collected.WaitFor(6, std::chrono::milliseconds(10000)));
  CHECK(fixture.fake->WaitForActive(0));
  CHECK(fixture.fake->MaxActiveCalls() == 4);
  CHECK(fixture.fake->CallsStarted() == 5);
  CHECK(WaitUntil([&fixture] { return fixture.fake->LiveStrings() == 0; }));
}

void TestReleaseWaitsForInFlight(Fixture& fixture) {
  CreateDefaultClient(fixture);
  fixture.fake->SetBlocked(true);
  std::atomic<bool> call_done{false};
  std::atomic<bool> release_done{false};
  fixture.bridge->Call(7, "slow", "[]", [&call_done](std::string) {
    call_done.store(true);
  });
  CHECK(fixture.fake->WaitForActive(1));

  fixture.bridge->ReleaseClient(
      7, [&release_done] { release_done.store(true); });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(!call_done.load());
  CHECK(!release_done.load());
  CHECK(fixture.fake->Released().empty());

  fixture.fake->OpenGate();
  CHECK(WaitUntil([&call_done, &release_done] {
    return call_done.load() && release_done.load();
  }));
  CHECK(fixture.fake->WaitForReleased(1));
  const auto released = fixture.fake->Released();
  CHECK(!released.empty() && released[0] == 7);
  const auto release_threads = fixture.fake->ReleaseThreads();
  CHECK(!release_threads.empty() &&
        release_threads[0] != fixture.loop->id());

  const auto events = fixture.fake->Events();
  CHECK(events.size() >= 3);
  CHECK(events[events.size() - 2] == "call-end");
  CHECK(events.back() == "release");
}

void TestShutdownWithCallsInFlight(Fixture& fixture) {
  CreateDefaultClient(fixture);
  fixture.fake->SetBlocked(true);
  for (int i = 0; i < 5; ++i) {
    fixture.bridge->Call(
        7, "work", "[]",
        [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  }
  CHECK(fixture.fake->WaitForActive(4));
  CHECK(fixture.fake->CallsStarted() == 4);

  fixture.bridge->Shutdown();
  fixture.fake->OpenGate();
  CHECK(fixture.fake->WaitForActive(0));
  CHECK(fixture.fake->WaitForReleased(1));
  CHECK(fixture.fake->CallsStarted() == 4);
  CHECK(fixture.collected.Size() == 1);
  const auto released = fixture.fake->Released();
  CHECK(!released.empty() && released[0] == 7);
  const auto release_threads = fixture.fake->ReleaseThreads();
  CHECK(!release_threads.empty() &&
        release_threads[0] != fixture.loop->id());
}

void TestCallAfterRelease(Fixture& fixture) {
  CreateDefaultClient(fixture);
  std::atomic<bool> released{false};
  fixture.bridge->ReleaseClient(7, [&released] { released.store(true); });
  CHECK(WaitUntil([&released] { return released.load(); }));

  fixture.bridge->Call(
      7, "search", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(2));
  CHECK(fixture.collected.At(1) == ReleasedClientJson());
  CHECK(fixture.fake->CallsStarted() == 0);
}

void TestErrorResultFreesString(Fixture& fixture) {
  CreateDefaultClient(fixture);
  {
    std::lock_guard<std::mutex> lock(fixture.fake->mutex);
    fixture.fake->call_reply =
        "{\"error\":{\"code\":\"TRANSPORT\",\"message\":\"offline\"}}";
  }
  fixture.bridge->Call(
      7, "search", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(2));
  CHECK(fixture.collected.At(1) ==
        "{\"error\":{\"code\":\"TRANSPORT\",\"message\":\"offline\"}}");
  CHECK(WaitUntil([&fixture] { return fixture.fake->LiveStrings() == 0; }));
}

void RunTestWithFixture(const char* name, int workers, size_t queue_limit,
                        void (*test)(Fixture&)) {
  const int before = g_failures;
  Fixture fixture(workers, queue_limit);
  test(fixture);
  std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
}

void RunTest(const char* name, void (*test)(Fixture&)) {
  RunTestWithFixture(name, 4, 64, test);
}

}  // namespace

int main() {
  RunTest("create/call/release", TestCreateCallRelease);
  RunTest("unknown client", TestUnknownClient);
  RunTest("create error", TestCreateError);
  RunTest("bounded concurrency", TestBoundedConcurrency);
  RunTest("release waits for in-flight call", TestReleaseWaitsForInFlight);
  RunTest("shutdown with calls in flight", TestShutdownWithCallsInFlight);
  RunTestWithFixture("queue overload", 1, 1, TestQueueOverload);
  RunTestWithFixture("release while queue full", 1, 1,
                     TestReleaseWhileQueueFull);
  RunTest("call after release", TestCallAfterRelease);
  RunTest("error result frees string", TestErrorResultFreesString);

  if (g_failures == 0) {
    std::printf("all openhongguo Linux bridge smoke tests passed\n");
    return 0;
  }
  std::fprintf(stderr, "%d check(s) failed\n", g_failures);
  return 1;
}
