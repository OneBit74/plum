// SPDX-License-Identifier: MPL-2.0
#pragma once

// A UI with a screen reader's adapter that a test connects, reads and asks for actions.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/ecs/widgets.hpp"
#include "ui_fixture.hpp"

namespace plum::testing_support {

// A screen-reader adapter that keeps the tree as AccessKit does (nodes by id, replaced
// when sent again) and checks every update: each listed child and the focus must be a
// known node (AccessKit aborts the process otherwise).
class FakeAccessibility final : public IAccessibility {
 public:
  [[nodiscard]] bool active() const override { return active_; }
  [[nodiscard]] std::uint64_t activations() const override { return activations_; }
  void update(const AccessTreeUpdate& changes) override {
    ++updates;
    lastSent = changes.nodes.size();
    for (const AccessNode& node : changes.nodes) {
      const auto known = tree.find(node.id);
      if (known != tree.end() && node.role == AccessRole::TreeItem) {
        EXPECT_EQ(known->second.name, node.name) << "a tree item became another one";
      }
      tree[node.id] = node;
    }
    for (const AccessNode& node : changes.nodes) {
      for (const std::uint64_t child : node.children) {
        EXPECT_TRUE(tree.contains(child)) << "unknown child " << child << " of " << describeAccessNode(node);
      }
    }
    for (const std::uint64_t id : changes.removed) {
      EXPECT_EQ(tree.erase(id), 1U) << "told as gone, but never known";
    }
    EXPECT_TRUE(tree.contains(changes.focus)) << "unknown focus " << changes.focus;
    focus = changes.focus;
  }
  [[nodiscard]] bool takesText() const override { return wantsText; }
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override { return std::exchange(actions, {}); }

  void connect() {
    active_ = true;
    ++activations_;
    tree.clear();
    tree[kAccessWindowNode] = {.id = kAccessWindowNode, .role = AccessRole::Window};
  }

  std::map<std::uint64_t, AccessNode> tree;
  std::vector<AccessActionRequest> actions;
  std::uint64_t focus{0};
  std::size_t lastSent{0};
  int updates{0};
  bool wantsText{true};

 private:
  bool active_{false};
  std::uint64_t activations_{0};
};

class AccessibilityTest : public UiFixture {
 protected:
  void SetUp() override {
    ON_CALL(renderer, contentScale()).WillByDefault(::testing::Return(2.0F));
    ui.setAccessibility(&access);
  }
  void frame(std::vector<InputEvent> events = {}) {
    ui.update(root, {.pointer = {.inside = true}, .events = events}, renderer);
  }
  std::vector<AccessNode> tree() { return buildAccessTree(root, 2.0F, ui.focus().focused()); }
  static const AccessNode& node(const std::vector<AccessNode>& nodes, flecs::entity e) {
    const auto found = std::ranges::find(nodes, e.id(), &AccessNode::id);
    if (found == nodes.end()) {
      throw std::runtime_error("no node");
    }
    return *found;
  }
  static bool has(const std::vector<AccessNode>& nodes, flecs::entity e) {
    return std::ranges::contains(nodes, e.id(), &AccessNode::id);
  }
  flecs::entity add(flecs::entity parent) { return world.entity().child_of(parent); }

  FakeAccessibility access;
  flecs::entity window = makeWindow(root, {.title = "Settings"});
};

}  // namespace plum::testing_support
