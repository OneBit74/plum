add_executable(sandbox main.cpp)
target_link_libraries(sandbox PRIVATE engine_app engine_platform engine_render)
engine_target_defaults(sandbox)
install(TARGETS sandbox RUNTIME DESTINATION bin)
