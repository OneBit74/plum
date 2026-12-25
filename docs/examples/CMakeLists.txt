# SPDX-License-Identifier: MIT-0
# The guide's example pictures: the examples (also built into the tests, which check that
# docs/GUIDE.md shows their code) and guide_images, which renders them and updates the guide.
add_library(plum_guide_examples STATIC guide_examples.cpp showcase.cpp)
target_include_directories(plum_guide_examples PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(plum_guide_examples PUBLIC plum_ecs)
plum_add_shaders(plum_guide_examples shaders NAME guide_shaders)  # the recipe with materials
plum_target_defaults(plum_guide_examples)

# Needs a GPU and a window system, like the sandbox: run it by hand after changing an
# example or how things look:  ./build/debug/docs/examples/guide_images
# It writes compressed PNGs with zlib (which FreeType brings into the nix environments).
find_package(ZLIB)
if(NOT EMSCRIPTEN AND PLUM_BUILD_SANDBOX AND ZLIB_FOUND)
  add_library(plum_example_pictures STATIC example_pictures.cpp)  # tutorial_images uses it too
  target_link_libraries(plum_example_pictures PUBLIC plum_guide_examples
                        PRIVATE plum_assets plum_ecs plum_platform plum_render ZLIB::ZLIB)
  target_compile_definitions(plum_example_pictures PRIVATE PLUM_GUIDE_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  plum_target_defaults(plum_example_pictures)
  add_executable(guide_images generate_guide_images.cpp)
  target_link_libraries(guide_images PRIVATE plum_example_pictures)
  target_compile_definitions(guide_images PRIVATE
    PLUM_GUIDE_PATH="${PROJECT_SOURCE_DIR}/docs/GUIDE.md"
    PLUM_GUIDE_EXAMPLES_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/guide_examples.cpp")
  plum_target_defaults(guide_images)
endif()
