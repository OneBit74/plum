# SPDX-License-Identifier: MPL-2.0
# Screen readers. The interface (types, IAccessibility) is what the ECS and tests use; the
# implementation binds it to the window: AccessKit's adapter where the build has it, a
# hidden copy of the tree in the page on the web, otherwise one that is never active.
add_library(plum_accessibility_api INTERFACE)
target_include_directories(plum_accessibility_api INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(plum_accessibility_api INTERFACE plum_core)

if(EMSCRIPTEN)
  set(per_platform src/accessibility_web.cpp)
elseif(NOT TARGET accesskit::accesskit)
  set(per_platform src/accessibility_none.cpp)
else()
  set(per_platform src/accesskit_nodes.cpp src/accesskit_window.cpp)
  if(APPLE)
    list(APPEND per_platform src/accessibility_cocoa.cpp)
  elseif(WIN32)
    list(APPEND per_platform src/accessibility_win32.cpp)
  else()
    list(APPEND per_platform src/accessibility_unix.cpp)
  endif()
endif()
add_library(plum_accessibility STATIC ${per_platform})
target_link_libraries(plum_accessibility PUBLIC plum_accessibility_api plum_platform_api)
if(TARGET accesskit::accesskit)
  target_link_libraries(plum_accessibility PRIVATE accesskit::accesskit)
endif()
if(WIN32 AND TARGET accesskit::accesskit)
  # The window's messages (win32_window.hpp, which knows GLFW).
  target_include_directories(plum_accessibility PRIVATE ${PROJECT_SOURCE_DIR}/plum/platform/src)
  target_link_libraries(plum_accessibility PRIVATE plum_platform glfw)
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
