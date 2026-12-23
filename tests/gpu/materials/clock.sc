// SPDX-License-Identifier: MPL-2.0
#define MATERIAL_USES_TIME
vec4 material(Element element) { return vec4(element.time / 10.0, 0.25, 0.0, 1.0); }
