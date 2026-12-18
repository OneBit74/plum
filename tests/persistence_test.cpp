#include <limits>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "engine/ecs/components.hpp"
#include "engine/ecs/frames.hpp"
#include "engine/ecs/ui.hpp"
#include "engine/settings/settings_store.hpp"
#include "mocks.hpp"

namespace engine {
namespace {

using ::testing::NiceMock;
using ::testing::Return;

// Saves into a map, after `delay` seconds.
class MapBackend final : public ISettingsBackend {
 public:
  MapBackend(SettingsValues* saved, double delay) : saved_(saved), delay_(delay) {}
  SettingsValues load() override { return *saved_; }
  void save(const SettingsValues& values) override { *saved_ = values; }
  [[nodiscard]] double flushDelay() const override { return delay_; }
  [[nodiscard]] std::string location() const override { return "map"; }

 private:
  SettingsValues* saved_;
  double delay_;
};

class PersistenceTest : public ::testing::Test {
 protected:
  void SetUp() override { ON_CALL(renderer, viewportSize()).WillByDefault(Return(glm::vec2{800, 600})); }

  void frame(float seconds) { ui.update(root, {.seconds = seconds}, renderer); }

  flecs::world world;
  UiSystem ui{world};
  NiceMock<testing_support::MockRenderer> renderer;
  flecs::entity root = world.entity().set<Transform2D>({});
  SettingsValues saved;
};

TEST_F(PersistenceTest, UpdateSavesPersistentStatesAfterTheBackendsDelay) {
  SettingsStore store(std::make_unique<MapBackend>(&saved, 1.0));
  ui.setSettings(&store);
  const State<int> detail = persistent(store, "detail", 1);
  frame(0.0F);
  (void)UiSystem::nextFrameIn(world);
  detail.set(2);
  frame(5.0F);
  EXPECT_EQ(store.value("detail"), "2");
  EXPECT_TRUE(saved.empty());  // waits a second
  EXPECT_FLOAT_EQ(UiSystem::nextFrameIn(world), 1.0F);  // asks for the frame that writes
  frame(5.5F);
  EXPECT_TRUE(saved.empty());
  EXPECT_FLOAT_EQ(UiSystem::nextFrameIn(world), 0.5F);
  frame(6.0F);
  EXPECT_EQ(saved.at("detail"), "2");
  EXPECT_EQ(UiSystem::nextFrameIn(world), std::numeric_limits<float>::infinity());
}

}  // namespace
}  // namespace engine
