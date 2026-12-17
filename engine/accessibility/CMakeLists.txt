# Screen readers. The interface (types, IAccessibility) is what the ECS and tests use; the
# implementation binds it to the window: AccessKit's adapter where the build has it, a
# hidden copy of the tree in the page on the web, otherwise one that is never active.
add_library(engine_accessibility_api INTERFACE)
target_include_directories(engine_accessibility_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(engine_accessibility_api INTERFACE engine_core)

add_library(engine_accessibility STATIC src/accessibility.cpp)
target_link_libraries(engine_accessibility PUBLIC engine_accessibility_api engine_platform_api)
if(ENGINE_ACCESSKIT AND TARGET accesskit::accesskit)
  target_link_libraries(engine_accessibility PRIVATE accesskit::accesskit)
  target_compile_definitions(engine_accessibility PRIVATE ENGINE_HAS_ACCESSKIT)
endif()
if(EMSCRIPTEN)
  # The browser side: a hidden copy of the tree in the page.
  set(ENGINE_ACCESSIBILITY_JS ${CMAKE_CURRENT_SOURCE_DIR}/src/accessibility_web.js)
  target_link_options(engine_accessibility PUBLIC "--js-library=${ENGINE_ACCESSIBILITY_JS}")
  set_property(TARGET engine_accessibility APPEND PROPERTY INTERFACE_LINK_DEPENDS ${ENGINE_ACCESSIBILITY_JS})
endif()
engine_target_defaults(engine_accessibility)
