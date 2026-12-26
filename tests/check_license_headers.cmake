# SPDX-License-Identifier: MPL-2.0
# Fails when a source file does not name its licence in its first lines: MPL-2.0 for the
# engine, MIT-0 for the code people copy, the logo's own terms. template/ and widget-template/ have no
# headers on purpose: their files become the project of whoever copies them. Data (.plum, .json) and fonts have none either.
#   cmake -DROOT=<repository> -P tests/check_license_headers.cmake
file(GLOB files RELATIVE ${ROOT} ${ROOT}/CMakeLists.txt ${ROOT}/flake.nix ${ROOT}/.githooks/*
  ${ROOT}/.github/workflows/*.yml)
foreach(directory bench cmake docs examples nix plum sandbox tests tools tutorial)
  foreach(pattern CMakeLists.txt *.cmake *.cmake.in *.cpp *.hpp *.html *.js *.mjs *.nix *.py *.sc *.sh)
    file(GLOB_RECURSE found RELATIVE ${ROOT} ${ROOT}/${directory}/${pattern})
    list(APPEND files ${found})
  endforeach()
endforeach()
file(GLOB_RECURSE logos RELATIVE ${ROOT} ${ROOT}/logo/*.svg)  # reserved, see logo/LICENSE.md
list(APPEND files ${logos})
list(REMOVE_DUPLICATES files)
list(LENGTH files count)
if(count LESS 100)
  message(FATAL_ERROR "only ${count} source files found in '${ROOT}'")
endif()

set(wrong "")
foreach(file IN LISTS files)
  set(license "MPL-2.0")
  if(file MATCHES "^((examples|sandbox|tutorial|docs/examples)/|cmake/PlumWebPage\\.html$)")
    set(license "MIT-0")
  elseif(file MATCHES "^logo/")
    set(license "LicenseRef-PLUM-logo")
  elseif(file MATCHES "^(plum/render/shaders/fs_text\\.sc|tests/slug_reference\\.hpp)$")
    set(license "MPL-2.0 AND MIT")  # ports of the Slug shader
  endif()
  file(READ ${ROOT}/${file} start LIMIT 400)
  string(REGEX MATCH "SPDX-License-Identifier: ([^\r\n]*)" _ "${start}")
  string(REGEX REPLACE " *-->$" "" found "${CMAKE_MATCH_1}")
  if(NOT found STREQUAL license)
    string(APPEND wrong "  ${file}: SPDX-License-Identifier: ${license}\n")
  endif()
endforeach()
if(wrong)
  message(FATAL_ERROR "missing or wrong licence headers; expected in the first lines:\n${wrong}")
endif()
message(STATUS "${count} source files name their licence")
