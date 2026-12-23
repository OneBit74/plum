# SPDX-License-Identifier: MPL-2.0
# Fails when CORE, a program that links plum_ui_core alone, contains code of the widgets or the
# templates. ALL is the same program with plum_ecs: there the names have to be, so that the
# test does not go on passing when they change.
#   cmake -DNM=<nm> -DCORE=<program> -DALL=<program> -P tests/check_core_program.cmake
set(kinds widgets templates)
set(widgets "plum::(detail::)?(updateWidgets|registerWidgetComponents|makeWindow|syncInPageWindows|linkWidgets)\\(")
set(templates "plum::(detail::)?(syncTemplates|readTemplate|updateBehaviors|describeTemplates|linkTemplates)\\(")

foreach(program CORE ALL)
  execute_process(COMMAND ${NM} -C ${${program}} OUTPUT_VARIABLE symbols_${program} RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "${NM} failed on ${${program}}")
  endif()
endforeach()
foreach(kind IN LISTS kinds)
  string(REGEX MATCHALL "[^\n]*${${kind}}[^\n]*" found "${symbols_CORE}")
  if(found)
    list(JOIN found "\n" lines)
    message(FATAL_ERROR "code of the ${kind} in a program that links plum_ui_core alone:\n${lines}")
  endif()
  if(NOT symbols_ALL MATCHES "${${kind}}")
    message(FATAL_ERROR "no code of the ${kind} in ${ALL}, which links plum_ecs: stripped, or the names in "
      "tests/check_core_program.cmake are not theirs any more")
  endif()
endforeach()
message(STATUS "no widgets and no templates in ${CORE}")
