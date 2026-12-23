# SPDX-License-Identifier: MPL-2.0
# What a portable Linux program installs for the desktop's menu (plum_package): built with
# this machine's compiler, since only the install rules are looked at. cmake -P with
# PLUM_SOURCE_DIR, WORK_DIR, GENERATOR, CXX_COMPILER.
file(REMOVE_RECURSE "${WORK_DIR}")
execute_process(COMMAND ${CMAKE_COMMAND} -S "${PLUM_SOURCE_DIR}/tests/program" -B "${WORK_DIR}/build" -G "${GENERATOR}"
  "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}" "-DPLUM_SOURCE_DIR=${PLUM_SOURCE_DIR}" -DPLUM_LINUX_PORTABLE=ON
  -DCMAKE_BUILD_TYPE=Debug COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}/build" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND ${CMAKE_COMMAND} --install "${WORK_DIR}/build" --prefix "${WORK_DIR}/prefix"
  COMMAND_ERROR_IS_FATAL ANY)

file(READ "${WORK_DIR}/prefix/share/applications/my-program.desktop" entry)
set(expected "[Desktop Entry]
Type=Application
Name=My program
Comment=Tests; and more
Exec=my-program
Icon=my-program
Categories=Graphics;2DGraphics;
Terminal=false
StartupWMClass=my-program
")
if(NOT entry STREQUAL expected)
  message(FATAL_ERROR "my-program.desktop is\n${entry}\nexpected\n${expected}")
endif()
foreach(icon 16x16/apps/my-program.png 32x32/apps/my-program.png 48x48/apps/my-program.png
    256x256/apps/my-program.png scalable/apps/my-program.svg)
  if(NOT EXISTS "${WORK_DIR}/prefix/share/icons/hicolor/${icon}")
    message(FATAL_ERROR "the icon ${icon} was not installed")
  endif()
endforeach()
# The assets it names, an image with its @2x file.
file(GLOB_RECURSE assets RELATIVE "${WORK_DIR}/prefix/lib/my-program/assets" "${WORK_DIR}/prefix/lib/my-program/assets/*")
list(SORT assets)
if(NOT assets STREQUAL "images/density.png;images/density@2x.png;images/rope.png")
  message(FATAL_ERROR "the installed assets are ${assets}")
endif()
# The command the entry names, and the ID the program's windows get.
execute_process(COMMAND "${WORK_DIR}/prefix/bin/my-program" OUTPUT_VARIABLE id COMMAND_ERROR_IS_FATAL ANY)
if(NOT id STREQUAL "my-program\n")
  message(FATAL_ERROR "PLUM_APP_ID is ${id}")
endif()
