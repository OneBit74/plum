# The guide's example pictures: the examples (also built into the tests, which check that
# docs/GUIDE.md shows their code) and guide_images, which renders them and updates the guide.
add_library(engine_guide_examples STATIC guide_examples.cpp)
target_include_directories(engine_guide_examples PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(engine_guide_examples PUBLIC engine_ecs)
engine_target_defaults(engine_guide_examples)

# Needs a GPU and a window system, like the sandbox: run it by hand after changing an
# example or how things look:  ./build/debug/docs/examples/guide_images
# It writes compressed PNGs with zlib (which FreeType brings into the nix environments).
find_package(ZLIB)
if(NOT EMSCRIPTEN AND ENGINE_BUILD_SANDBOX AND ZLIB_FOUND)
  add_executable(guide_images generate_guide_images.cpp)
  target_link_libraries(guide_images PRIVATE engine_guide_examples engine_assets engine_ecs engine_platform engine_render ZLIB::ZLIB)
  target_compile_definitions(guide_images PRIVATE
    ENGINE_GUIDE_PATH="${PROJECT_SOURCE_DIR}/docs/GUIDE.md"
    ENGINE_GUIDE_EXAMPLES_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/guide_examples.cpp"
    ENGINE_GUIDE_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
  engine_target_defaults(guide_images)
endif()
