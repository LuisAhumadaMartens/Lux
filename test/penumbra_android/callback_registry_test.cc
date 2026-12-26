#include "penumbra/android/callback_registry.h"

#include <cstdint>
#include <memory>

#include "gtest/gtest.h"

namespace penumbra::android {
namespace {

TEST(CallbackRegistryTest, FindsARegisteredTargetByItsId) {
  CallbackRegistry<int> registry;
  const auto first = std::make_shared<int>(1);
  const auto second = std::make_shared<int>(2);

  const int64_t first_id = registry.Add(first);
  const int64_t second_id = registry.Add(second);

  EXPECT_NE(first_id, 0);
  EXPECT_NE(first_id, second_id);
  EXPECT_EQ(registry.Find(first_id), first);
  EXPECT_EQ(registry.Find(second_id), second);
}

TEST(CallbackRegistryTest, DoesNotFindARemovedTarget) {
  CallbackRegistry<int> registry;
  const auto target = std::make_shared<int>(1);
  const int64_t id = registry.Add(target);

  registry.Remove(id);

  EXPECT_EQ(registry.Find(id), nullptr);
  EXPECT_NE(registry.Add(target), id);
}

TEST(CallbackRegistryTest, DoesNotFindADestroyedTarget) {
  CallbackRegistry<int> registry;
  auto target = std::make_shared<int>(1);
  const int64_t id = registry.Add(target);

  target.reset();

  EXPECT_EQ(registry.Find(id), nullptr);
}

}
}
