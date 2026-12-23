# SPDX-License-Identifier: MPL-2.0
# ui_bench: per-phase frame times on a realistic screen (needs a GPU, like the sandbox).
# Run the release build for meaningful numbers:  ./build/release/bench/ui_bench [rows] [frames]
add_executable(ui_bench ui_bench.cpp)
target_link_libraries(ui_bench PRIVATE plum_assets plum_dev plum_ecs plum_platform plum_render plum_profile_memory)
target_compile_definitions(ui_bench PRIVATE PLUM_BENCH_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets")
plum_target_defaults(ui_bench)
plum_add_shaders(ui_bench shaders)

# template_bench: templates, their instances and changes; no GPU or window:
#   ./build/release/bench/template_bench [repeats]
add_executable(template_bench template_bench.cpp)
target_link_libraries(template_bench PRIVATE plum_ecs plum_render_batching)
plum_target_defaults(template_bench)
