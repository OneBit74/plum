# SPDX-License-Identifier: MIT-0
add_executable(calculator main.cpp)
target_link_libraries(calculator PRIVATE plum_app plum_assets plum_ecs plum_platform plum_render)
plum_program(calculator ICON ${PROJECT_SOURCE_DIR}/logo/icon)
plum_add_assets(calculator ${PROJECT_SOURCE_DIR}/assets FILES fonts/Inter-Regular.ttf fonts/LICENSE.txt)
plum_target_defaults(calculator)
