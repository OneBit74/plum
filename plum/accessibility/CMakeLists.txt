# SPDX-License-Identifier: MPL-2.0
# Screen readers. The interface (types, IAccessibility) is what the ECS and tests use; the
# implementation binds it to the window: AccessKit's adapter where the build has it, a
# hidden copy of the tree in the page on the web, otherwise one that is never active.
add_library(plum_accessibility_api INTERFACE)
target_include_directories(plum_accessibility_api INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_accessibility_api INTERFACE plum_core)

add_library(plum_accessibility STATIC src/accessibility.cpp)
target_link_libraries(plum_accessibility PUBLIC plum_accessibility_api plum_platform_api)
if(PLUM_ACCESSKIT AND TARGET accesskit::accesskit)
  target_link_libraries(plum_accessibility PRIVATE accesskit::accesskit)
  target_compile_definitions(plum_accessibility PRIVATE PLUM_HAS_ACCESSKIT)
endif()
if(EMSCRIPTEN)
  # The browser side: a hidden copy of the tree in the page.
  # Installed with the package (share/plum), where the installed target finds it.
  set(PLUM_ACCESSIBILITY_JS ${CMAKE_CURRENT_SOURCE_DIR}/src/accessibility_web.js)
  target_link_options(plum_accessibility PUBLIC
    "$<BUILD_INTERFACE:--js-library=${PLUM_ACCESSIBILITY_JS}>"
    "$<INSTALL_INTERFACE:--js-library=$<INSTALL_PREFIX>/share/plum/accessibility_web.js>")
  set_property(TARGET plum_accessibility APPEND PROPERTY INTERFACE_LINK_DEPENDS
    "$<BUILD_INTERFACE:${PLUM_ACCESSIBILITY_JS}>")
endif()
plum_target_defaults(plum_accessibility)
