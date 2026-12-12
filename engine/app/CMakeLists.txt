# Depends only on the module interfaces, so tests can run it with mocks and no GPU or window.
add_library(engine_app STATIC src/application.cpp)
target_include_directories(engine_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_app PUBLIC engine_core engine_platform_api engine_render_api)
engine_target_defaults(engine_app)
