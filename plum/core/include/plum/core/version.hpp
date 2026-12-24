// SPDX-License-Identifier: MPL-2.0
#pragma once

// PLUM's version, the one of find_package(Plum): CMakeLists.txt reads it here. While the major
// number is 0, a new minor number may change the API; a new patch number does not.
#define PLUM_VERSION_MAJOR 0
#define PLUM_VERSION_MINOR 2
#define PLUM_VERSION_PATCH 0

/// For comparisons: `#if PLUM_VERSION >= PLUM_MAKE_VERSION(0, 2, 0)`.
#define PLUM_MAKE_VERSION(major, minor, patch) (((major) * 10000) + ((minor) * 100) + (patch))
#define PLUM_VERSION PLUM_MAKE_VERSION(PLUM_VERSION_MAJOR, PLUM_VERSION_MINOR, PLUM_VERSION_PATCH)

#define PLUM_DETAIL_TEXT_(x) #x
#define PLUM_DETAIL_TEXT(x) PLUM_DETAIL_TEXT_(x)
/// "0.2.0"
#define PLUM_VERSION_STRING            \
  PLUM_DETAIL_TEXT(PLUM_VERSION_MAJOR) \
  "." PLUM_DETAIL_TEXT(PLUM_VERSION_MINOR) "." PLUM_DETAIL_TEXT(PLUM_VERSION_PATCH)
