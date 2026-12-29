// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace plum {

/// Stores values under 32-bit ids made of a slot index (low 16 bits) and a generation
/// (high 16 bits). Removing a value bumps its slot's generation, so an id kept after
/// removal no longer finds anything, even once the slot holds a new value. `Id`: what the
/// ids are, a number or an enum of 32 bits.
template <typename T, typename Id = std::uint32_t>
class SlotMap {
 public:
  static constexpr std::uint32_t kMaxSlots = 0xFFFF;  // so no id is 0xFFFFFFFF (kNoImage)

  /// nullopt when all 65535 slots are in use.
  std::optional<Id> insert(T value) {
    std::uint32_t index = 0;
    if (!free_.empty()) {
      index = free_.back();
      free_.pop_back();
    } else if (slots_.size() < kMaxSlots) {
      index = static_cast<std::uint32_t>(slots_.size());
      slots_.push_back({});
    } else {
      return std::nullopt;
    }
    Slot& slot = slots_[index];
    slot.value = std::move(value);
    return static_cast<Id>((std::uint32_t{slot.generation} << 16U) | index);
  }

  [[nodiscard]] T* find(Id key) {
    const auto id = static_cast<std::uint32_t>(key);
    const std::uint32_t index = id & 0xFFFFU;
    if (index >= slots_.size()) {
      return nullptr;
    }
    Slot& slot = slots_[index];
    return slot.value && slot.generation == (id >> 16U) ? &*slot.value : nullptr;
  }
  [[nodiscard]] const T* find(Id id) const {
    return const_cast<SlotMap*>(this)->find(id);
  }

  /// Removes and returns the value, or nullopt if the id is stale or unknown.
  std::optional<T> remove(Id key) {
    const auto id = static_cast<std::uint32_t>(key);
    T* value = find(key);
    if (value == nullptr) {
      return std::nullopt;
    }
    Slot& slot = slots_[id & 0xFFFFU];
    std::optional<T> removed = std::move(slot.value);
    slot.value.reset();
    slot.generation = static_cast<std::uint16_t>(slot.generation + 1);
    free_.push_back(id & 0xFFFFU);
    return removed;
  }

  template <typename F>
  void forEach(F&& f) const {
    for (const Slot& slot : slots_) {
      if (slot.value) {
        f(*slot.value);
      }
    }
  }

 private:
  struct Slot {
    std::optional<T> value;
    std::uint16_t generation{0};
  };
  std::vector<Slot> slots_;
  std::vector<std::uint32_t> free_;
};

}  // namespace plum
