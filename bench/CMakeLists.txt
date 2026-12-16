# ui_bench: per-phase frame times on a realistic screen (needs a GPU, like the sandbox).
# Run the release build for meaningful numbers:  ./build/release/bench/ui_bench [rows] [frames]
add_executable(ui_bench ui_bench.cpp)
target_link_libraries(ui_bench PRIVATE engine_assets engine_ecs engine_platform engine_render engine_profile_memory)
target_compile_definitions(ui_bench PRIVATE ENGINE_BENCH_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
engine_target_defaults(ui_bench)
