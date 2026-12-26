# SPDX-License-Identifier: MIT-0
# Small, complete programs that show how the engine is used (the sandbox shows every
# feature at once; these show one app each).
add_subdirectory(calculator)
add_subdirectory(clock)
if(NOT EMSCRIPTEN)
  add_subdirectory(embedded)  # its window is GLFW's own, its handle the system's
endif()
add_subdirectory(gravity)
add_subdirectory(paint)
add_subdirectory(plum)
add_subdirectory(tasks)
add_subdirectory(todo)
