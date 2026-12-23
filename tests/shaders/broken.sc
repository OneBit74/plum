// SPDX-License-Identifier: MPL-2.0
// Does not compile: check_shader_errors.cmake.
vec4 material(Element element) { return vec4(element.uv, no_such_name, 1.0); }
