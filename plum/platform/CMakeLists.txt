# Interface only: what other modules (and tests) depend on.
add_library(plum_platform_api INTERFACE)
target_include_directories(plum_platform_api INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_platform_api INTERFACE plum_core)  # plum_core brings glm

# GLFW implementation of IWindow.
add_library(plum_platform STATIC src/glfw_window.cpp src/glfw_native.cpp src/glfw_keys.cpp)
target_link_libraries(plum_platform PUBLIC plum_platform_api PRIVATE glfw)
plum_target_defaults(plum_platform)
