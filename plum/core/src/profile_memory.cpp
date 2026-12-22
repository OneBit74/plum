// SPDX-License-Identifier: MPL-2.0
// Reports every global new/delete to Tracy (its Memory window and the "Memory" plot).
// Linked into programs only with PLUM_PROFILE_MEMORY=ON: each allocation then costs a
// Tracy event. Memory flecs, FreeType, HarfBuzz or bgfx get from malloc is not seen.
#include <cstddef>
#include <cstdlib>
#include <new>

#include "plum/core/profiling.hpp"

namespace {

void* allocate(std::size_t size) {
  void* pointer = std::malloc(size == 0 ? 1 : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  PLUM_ALLOC(pointer, size);
  return pointer;
}

void* allocateAligned(std::size_t size, std::align_val_t alignment) {
  const auto align = static_cast<std::size_t>(alignment);
  // aligned_alloc needs a size that is a multiple of the alignment.
  const std::size_t rounded = ((size == 0 ? 1 : size) + align - 1) / align * align;
  void* pointer = std::aligned_alloc(align, rounded);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  PLUM_ALLOC(pointer, size);
  return pointer;
}

void release(void* pointer) noexcept {
  if (pointer != nullptr) {
    PLUM_FREE(pointer);
    std::free(pointer);
  }
}

}  // namespace

// NOLINTBEGIN(misc-new-delete-overloads)
void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void* operator new(std::size_t size, std::align_val_t alignment) { return allocateAligned(size, alignment); }
void* operator new[](std::size_t size, std::align_val_t alignment) { return allocateAligned(size, alignment); }
void operator delete(void* pointer) noexcept { release(pointer); }
void operator delete[](void* pointer) noexcept { release(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { release(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { release(pointer); }
void operator delete(void* pointer, std::align_val_t) noexcept { release(pointer); }
void operator delete[](void* pointer, std::align_val_t) noexcept { release(pointer); }
void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept { release(pointer); }
void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept { release(pointer); }
// NOLINTEND(misc-new-delete-overloads)
