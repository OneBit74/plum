# SPDX-License-Identifier: MPL-2.0
add_library(plum_core INTERFACE)
target_include_directories(plum_core INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(plum_core INTERFACE cxx_std_26)
target_link_libraries(plum_core INTERFACE glm::glm Fruit::fruit)

# 1 or 0 for every target using PLUM, so the engine's libraries and the application agree
# on UiSystem's layout (its dev hook exists only with dev tools).
if(PLUM_DEV_TOOLS)
  target_compile_definitions(plum_core INTERFACE PLUM_DEV_TOOLS=1)
else()
  target_compile_definitions(plum_core INTERFACE PLUM_DEV_TOOLS=0)
endif()

if(PLUM_ENABLE_PROFILING)
  target_compile_definitions(plum_core INTERFACE PLUM_PROFILING)
  target_link_libraries(plum_core INTERFACE Tracy::TracyClient)
endif()

# Optional allocation tracking for Tracy: programs link plum_profile_memory, which is
# empty unless PLUM_PROFILE_MEMORY is on (and profiling is available).
add_library(plum_profile_memory INTERFACE)
if(PLUM_ENABLE_PROFILING AND PLUM_PROFILE_MEMORY)
  target_sources(plum_profile_memory INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/profile_memory.cpp)
  target_link_libraries(plum_profile_memory INTERFACE plum_core)
endif()

if(PLUM_LINUX_PORTABLE)
  # The libraries are built with libc++; clang on Linux takes libstdc++ unless asked.
  target_compile_options(plum_core INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++>")
  # Static: programs run where there is no libc++, and Debian 13 pairs clang 22 with the
  # shared libc++ 19, which lacks functions of 22's headers.
  target_link_options(plum_core INTERFACE -stdlib=libc++ -static-libstdc++)
endif()

if(PLUM_MACOS_SDK)
  # Static libraries that need each other are named twice, which Apple's linker mentions at
  # every link.
  target_link_options(plum_core INTERFACE -Wl,-no_warn_duplicate_libraries)
endif()

if(EMSCRIPTEN)
  # Emscripten's default stack is 64 KiB; the recursive scene passes, image decoding and
  # large composition roots overflowed it (heap corruption, not a clean error, in release
  # builds). Every program linking the engine gets 1 MiB.
  target_link_options(plum_core INTERFACE -sSTACK_SIZE=1MB)
  # PLUM throws and catches C++ exceptions; Emscripten disables them unless every object
  # and the link ask for them, so programs using PLUM get the flag too.
  target_compile_options(plum_core INTERFACE -fexceptions)
  target_link_options(plum_core INTERFACE -fexceptions)
endif()
