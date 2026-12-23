# SPDX-License-Identifier: MPL-2.0
# A shader that does not compile fails the build with its file's name, the message of the
# compiler and, for the time, what to write (cmake/PlumCompileShader.cmake). cmake -P with ROOT,
# SHADERC, BGFX (its shader include directory) and WORK_DIR.
function(check name)
  execute_process(COMMAND ${CMAKE_COMMAND} "-DSHADERC=${SHADERC}" "-DFILE=${ROOT}/tests/shaders/${name}.sc"
      "-DDIRECTORY=${ROOT}/tests/shaders" "-DENGINE=${ROOT}/plum/render/shaders" "-DBGFX=${BGFX}"
      -DPROFILES=430:linux -DMATERIAL=${name} -DFUNCTION=shader "-DOUT=${WORK_DIR}/${name}"
      -P "${ROOT}/cmake/PlumCompileShader.cmake"
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
  if(result EQUAL 0)
    message(FATAL_ERROR "${name}.sc compiled")
  endif()
  if(EXISTS "${WORK_DIR}/${name}.cpp")
    message(FATAL_ERROR "${name}.sc left a C++ file")
  endif()
  # message() breaks long lines, where depends on how long the path is.
  string(REGEX REPLACE "[ \n]+" " " log "${log}")
  foreach(expected IN LISTS ARGN)
    string(FIND "${log}" "${expected}" at)
    if(at EQUAL -1)
      message(FATAL_ERROR "${name}.sc: no \"${expected}\" in:\n${log}")
    endif()
  endforeach()
endfunction()

file(REMOVE_RECURSE "${WORK_DIR}")
check(broken "tests/shaders/broken.sc" "does not compile" "no_such_name")
check(undeclared_time "tests/shaders/undeclared_time.sc" "does not compile" "#define MATERIAL_USES_TIME")
