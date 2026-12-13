# Where the sandbox finds fonts at runtime. Dev builds read the source tree; packaged
# builds (see flake.nix) point it at the installed copy.
set(ENGINE_SANDBOX_ASSETS_DIR "${PROJECT_SOURCE_DIR}/assets" CACHE PATH "Assets directory used by the sandbox")

add_executable(sandbox main.cpp)
target_link_libraries(sandbox PRIVATE engine_app engine_assets engine_ecs engine_platform engine_render)
target_compile_definitions(sandbox PRIVATE ENGINE_SANDBOX_ASSETS_DIR="${ENGINE_SANDBOX_ASSETS_DIR}")
engine_target_defaults(sandbox)
install(TARGETS sandbox RUNTIME DESTINATION bin)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/assets/ DESTINATION share/engine/assets)
