// SPDX-License-Identifier: MPL-2.0
// Uses the time without saying so (MATERIAL_USES_TIME): check_shader_errors.cmake.
vec4 material(Element element) { return vec4_splat(element.time); }
