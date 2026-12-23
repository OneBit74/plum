// SPDX-License-Identifier: MPL-2.0
#define MATERIAL_USES_TIME
#include "shared.glsl"

vec4 material(Element element) { return mix(element.color, element.p0, stripes(element.uv.x * 8.0 + element.time)); }
