# SPDX-License-Identifier: MPL-2.0
# Fails when BINARY (built without PLUM_DEV_TOOLS) contains dev tools' code: the Inspector
# (plum/dev/src) or UiSystem's dev hook. The empty inline stubs of plum/dev/dev_mode.hpp may
# remain as symbols in unoptimized builds; they are not looked for.
execute_process(COMMAND ${NM} -C ${BINARY} OUTPUT_VARIABLE symbols RESULT_VARIABLE result)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "${NM} failed on ${BINARY}")
endif()
string(REGEX MATCHALL "[^\n]*(plum::dev::[^\n]*Inspector|plum::DevHooks|setDevHooks)[^\n]*" found "${symbols}")
if(found)
  list(JOIN found "\n" lines)
  message(FATAL_ERROR "dev tools in a build without PLUM_DEV_TOOLS:\n${lines}")
endif()
message(STATUS "no dev tools in ${BINARY}")
