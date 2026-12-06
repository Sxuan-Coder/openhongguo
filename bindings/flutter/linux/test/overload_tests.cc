// 请求队列过载与控制线程释放的本地测试。
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <utility>

#include "test/harness.h"
#include "test/overload_tests.h"

namespace openhongguo {
namespace linux_bridge {
namespace test {

using openhongguo::linux_bridge::OverloadJson;

void TestQueueOverload(Fixture& fixture) {
  CreateDefaultClient(fixture);
  fixture.fake->SetBlocked(true);
  fixture.bridge->Call(
      7, "first", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.fake->WaitForActive(1));
  fixture.bridge->Call(
      7, "second", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  fixture.bridge->Call(
      7, "third", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(2));
  CHECK(fixture.collected.At(1) == OverloadJson());
  CHECK(fixture.fake->CallsStarted() == 1);

  fixture.fake->OpenGate();
  CHECK(fixture.collected.WaitFor(4, std::chrono::milliseconds(10000)));
  CHECK(fixture.fake->CallsStarted() == 2);
  CHECK(WaitUntil([&fixture] { return fixture.fake->LiveStrings() == 0; }));
}

void TestReleaseWhileQueueFull(Fixture& fixture) {
  CreateDefaultClient(fixture);
  {
    std::lock_guard<std::mutex> lock(fixture.fake->mutex);
    fixture.fake->create_reply = "{\"id\":8}";
  }
  fixture.bridge->CreateClient(
      "/tmp/ohg-linux-smoke/second.json", "{}",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(2));
  CHECK(fixture.collected.At(1) == "{\"id\":8}");

  fixture.fake->SetBlocked(true);
  fixture.bridge->Call(
      7, "first", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.fake->WaitForActive(1));
  fixture.bridge->Call(
      7, "second", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  fixture.bridge->Call(
      7, "third", "[]",
      [&fixture](std::string json) { fixture.collected.Add(std::move(json)); });
  CHECK(fixture.collected.WaitFor(3));
  CHECK(fixture.collected.At(2) == OverloadJson());

  std::atomic<bool> released{false};
  fixture.bridge->ReleaseClient(8, [&released] { released.store(true); });
  CHECK(WaitUntil([&released] { return released.load(); }));
  CHECK(fixture.fake->WaitForReleased(1));
  CHECK(fixture.fake->Released().at(0) == 8);

  fixture.fake->OpenGate();
  CHECK(fixture.collected.WaitFor(5, std::chrono::milliseconds(10000)));
}

}  // namespace test
}  // namespace linux_bridge
}  // namespace openhongguo
