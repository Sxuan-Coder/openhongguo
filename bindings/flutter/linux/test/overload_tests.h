#ifndef OPENHONGGUO_LINUX_TEST_OVERLOAD_TESTS_H_
#define OPENHONGGUO_LINUX_TEST_OVERLOAD_TESTS_H_

#include "test/harness.h"

namespace openhongguo {
namespace linux_bridge {
namespace test {

void TestQueueOverload(Fixture& fixture);
void TestReleaseWhileQueueFull(Fixture& fixture);

}  // namespace test
}  // namespace linux_bridge
}  // namespace openhongguo

#endif  // OPENHONGGUO_LINUX_TEST_OVERLOAD_TESTS_H_
