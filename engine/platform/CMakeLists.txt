# Interface only: what other modules (and tests) depend on.
add_library(engine_platform_api INTERFACE)
target_include_directories(engine_platform_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_platform_api INTERFACE engine_core)  # engine_core brings glm

# GLFW implementation of IWindow.
add_library(engine_platform STATIC src/glfw_window.cpp src/glfw_native.cpp src/glfw_keys.cpp)
target_link_libraries(engine_platform PUBLIC engine_platform_api PRIVATE glfw)
engine_target_defaults(engine_platform)
