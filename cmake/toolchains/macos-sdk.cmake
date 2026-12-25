# SPDX-License-Identifier: MPL-2.0
# Builds PLUM's SDK for macOS on Apple Silicon with the compiler of the installed Xcode or
# command line tools, for projects that use the same without nix. Used by the "macos-sdk"
# CMake preset only: projects that use the SDK need no toolchain file.
#
# DEVELOPER_DIR: an environment variable of Apple's tools; which Xcode (default: the one
# `xcode-select` names).
set(PLUM_MACOS_SDK ON)

# Not cc or c++ from the PATH: in a nix shell they may be nix's.
if(NOT CMAKE_CXX_COMPILER)
  foreach(_language C CXX)
    set(_name clang)
    if(_language STREQUAL "CXX")
      set(_name clang++)
    endif()
    execute_process(COMMAND /usr/bin/xcrun --sdk macosx --find ${_name}
      OUTPUT_VARIABLE _compiler OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
      message(FATAL_ERROR "no Apple compiler: install Xcode or its command line tools (xcode-select --install)")
    endif()
    set(CMAKE_${_language}_COMPILER "${_compiler}")
  endforeach()
  set(CMAKE_OBJC_COMPILER "${CMAKE_C_COMPILER}")
  set(CMAKE_OBJCXX_COMPILER "${CMAKE_CXX_COMPILER}")
endif()
if(NOT CMAKE_OSX_SYSROOT)
  execute_process(COMMAND /usr/bin/xcrun --sdk macosx --show-sdk-path
    OUTPUT_VARIABLE _sdk OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  set(CMAKE_OSX_SYSROOT "${_sdk}" CACHE PATH "")
endif()
# PLUM needs structured binding packs (C++26).
execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpversion
  OUTPUT_VARIABLE _version OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(_version VERSION_LESS 21)
  message(FATAL_ERROR "${CMAKE_CXX_COMPILER} is Apple's clang ${_version}: PLUM needs 21 (Xcode 26.4) or newer")
endif()

set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "")

# No C++ modules are used, so no dependency scan.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
