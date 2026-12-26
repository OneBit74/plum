# SPDX-License-Identifier: MIT-0
# The target is not called "plum": that is the library target linking the whole engine.
add_executable(plum_fruit main.cpp)
target_link_libraries(plum_fruit PRIVATE plum_app plum_ecs plum_platform plum_render)
plum_program(plum_fruit ICON ${PROJECT_SOURCE_DIR}/logo/icon)
plum_target_defaults(plum_fruit)
