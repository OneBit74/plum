if(EMSCRIPTEN)
  # The web build compiles its dependencies from source (see EngineWebDependencies.cmake).
  include(EngineWebDependencies)
  return()
endif()

find_package(glfw3 3.4 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(flecs CONFIG REQUIRED)   # engine code assumes the flecs v4 API
if(ENGINE_BUILD_TESTS)
  find_package(GTest CONFIG REQUIRED)
endif()
find_package(Freetype REQUIRED)       # glyph outlines for the Slug text pipeline
find_package(harfbuzz CONFIG REQUIRED)  # text shaping (kerning, ligatures, complex scripts)

# Fruit installs neither a CMake package nor a pkg-config file, so locate it by hand.
find_path(FRUIT_INCLUDE_DIR fruit/fruit.h REQUIRED)
find_library(FRUIT_LIBRARY fruit REQUIRED)
add_library(Fruit::fruit UNKNOWN IMPORTED GLOBAL)
set_target_properties(Fruit::fruit PROPERTIES
  IMPORTED_LOCATION "${FRUIT_LIBRARY}"
  INTERFACE_INCLUDE_DIRECTORIES "${FRUIT_INCLUDE_DIR}")
if(APPLE)
  # Fruit 3.7.1's meta/wrappers.h uses std::is_abstract without including <type_traits>;
  # libstdc++ pulls it in indirectly, libc++ (macOS, like the web build) does not.
  set_property(TARGET Fruit::fruit PROPERTY INTERFACE_COMPILE_OPTIONS "SHELL:-include type_traits")
endif()

# Tracy is optional: if it is missing the profiling macros compile to nothing.
if(ENGINE_ENABLE_PROFILING)
  find_package(Tracy CONFIG QUIET)
  if(NOT Tracy_FOUND)
    message(WARNING "Tracy CMake package not found, profiling disabled")
    set(ENGINE_ENABLE_PROFILING OFF)
  endif()
endif()

# bgfx, bx, bimg and the shaderc tool come from nix/bgfx.nix (built via bgfx.cmake).
# The package also provides bgfxToolUtils.cmake (bgfx_compile_shaders) for the shader step.
find_package(bgfx CONFIG REQUIRED)
