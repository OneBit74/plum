// SPDX-License-Identifier: MPL-2.0
// The image, moved by p0 (in its size) and tinted: what an image shows without a move.
vec4 material(Element element) { return elementImage(element, element.uv + element.p0.xy) * element.color; }
