$input v_color0, v_texcoord0, v_texcoord1, v_texcoord2, v_texcoord3
// SPDX-License-Identifier: MPL-2.0 AND MIT

// Slug glyph coverage. Port of the reference pixel shader (SlugPixelShader.hlsl) to bgfx's
// shader language; keep it in step with the CPU port in tests/slug_reference.hpp.
// Slug shader code Copyright 2017 by Eric Lengyel, MIT License
// (licenses/Slug-LICENSE-MIT.txt). https://github.com/EricLengyel/Slug

#include <bgfx_shader.sh>

#if BGFX_SHADER_LANGUAGE_ESSL
// shaderc defaults ESSL fragment shaders to mediump floats; the bit tricks and the root
// solving below need full precision. Integer samplers have no default precision in ESSL.
precision highp float;
precision highp int;
precision highp usampler2D;
#endif

#include "clip.sh"

SAMPLER2D(s_curves, 0);   // RGBA16F control points (x1, y1, x2, y2)
USAMPLER2D(s_bands, 1);   // RG16UI band headers and curve locations

// The curve and band textures use a fixed width of 4096 texels.
#define kLogBandTextureWidth 12

uint calcRootCode(float y1, float y2, float y3)
{
	// Root eligibility code for a sample-relative quadratic Bezier curve, from the signs
	// of the y coordinates of its three control points. Eligibility is in bits 0 and 8.
	uint i1 = floatBitsToUint(y1) >> 31U;
	uint i2 = floatBitsToUint(y2) >> 30U;
	uint i3 = floatBitsToUint(y3) >> 29U;

	uint shift = (i2 & 2U) | (i1 & ~2U);
	shift = (i3 & 4U) | (shift & ~4U);
	return (0x2E74U >> shift) & 0x0101U;
}

vec2 solveHorizPoly(vec4 p12, vec2 p3)
{
	// x coordinates where the curve crosses y = 0. The quadratic in t is a t^2 - 2b t + c
	// with a = p1.y - 2 p2.y + p3.y, b = p1.y - p2.y, c = p1.y. A negative discriminant is
	// clamped to zero (double root at the minimum).
	vec2 a = p12.xy - p12.zw * 2.0 + p3;
	vec2 b = p12.xy - p12.zw;
	float ra = 1.0 / a.y;
	float rb = 0.5 / b.y;

	float d = sqrt(max(b.y * b.y - a.y * p12.y, 0.0));
	float t1 = (b.y - d) * ra;
	float t2 = (b.y + d) * ra;

	// Nearly linear: solve -2b t + c = 0.
	if (abs(a.y) < 1.0 / 65536.0)
	{
		t1 = p12.y * rb;
		t2 = t1;
	}
	return vec2((a.x * t1 - b.x * 2.0) * t1 + p12.x, (a.x * t2 - b.x * 2.0) * t2 + p12.x);
}

vec2 solveVertPoly(vec4 p12, vec2 p3)
{
	// y coordinates where the curve crosses x = 0.
	vec2 a = p12.xy - p12.zw * 2.0 + p3;
	vec2 b = p12.xy - p12.zw;
	float ra = 1.0 / a.x;
	float rb = 0.5 / b.x;

	float d = sqrt(max(b.x * b.x - a.x * p12.x, 0.0));
	float t1 = (b.x - d) * ra;
	float t2 = (b.x + d) * ra;

	if (abs(a.x) < 1.0 / 65536.0)
	{
		t1 = p12.x * rb;
		t2 = t1;
	}
	return vec2((a.y * t1 - b.y * 2.0) * t1 + p12.y, (a.y * t2 - b.y * 2.0) * t2 + p12.y);
}

ivec2 calcBandLoc(ivec2 glyphLoc, uint offset)
{
	// Wrap to the next row if the offset runs past the texture width.
	ivec2 bandLoc = ivec2(glyphLoc.x + int(offset), glyphLoc.y);
	bandLoc.y += bandLoc.x >> kLogBandTextureWidth;
	bandLoc.x &= (1 << kLogBandTextureWidth) - 1;
	return bandLoc;
}

float calcCoverage(float xcov, float ycov, float xwgt, float ywgt)
{
	// Combine both rays by their weights; abs() accepts either winding convention.
	float coverage = max(abs(xcov * xwgt + ycov * ywgt) / max(xwgt + ywgt, 1.0 / 65536.0),
	                     min(abs(xcov), abs(ycov)));
	return saturate(coverage);  // nonzero fill rule
}

float slugRender(vec2 renderCoord, vec4 bandTransform, ivec4 glyphData)
{
	// Pixel size of the em square, independently in x and y.
	vec2 emsPerPixel = fwidth(renderCoord);
	vec2 pixelsPerEm = 1.0 / emsPerPixel;

	ivec2 bandMax = glyphData.zw;
	ivec2 bandIndex = clamp(ivec2(renderCoord * bandTransform.xy + bandTransform.zw),
	                        ivec2(0, 0), bandMax);
	ivec2 glyphLoc = glyphData.xy;

	// Horizontal ray: curves of the horizontal band, sorted by descending max x.
	float xcov = 0.0;
	float xwgt = 0.0;
	uvec2 hbandData = texelFetch(s_bands, ivec2(glyphLoc.x + bandIndex.y, glyphLoc.y), 0).xy;
	ivec2 hbandLoc = calcBandLoc(glyphLoc, hbandData.y);

	for (int curveIndex = 0; curveIndex < int(hbandData.x); curveIndex++)
	{
		ivec2 curveLoc = ivec2(texelFetch(s_bands, ivec2(hbandLoc.x + curveIndex, hbandLoc.y), 0).xy);
		vec4 p12 = texelFetch(s_curves, curveLoc, 0) - vec4(renderCoord, renderCoord);
		vec2 p3 = texelFetch(s_curves, ivec2(curveLoc.x + 1, curveLoc.y), 0).xy - renderCoord;

		// No later curve can reach this pixel.
		if (max(max(p12.x, p12.z), p3.x) * pixelsPerEm.x < -0.5) break;

		uint code = calcRootCode(p12.y, p12.w, p3.y);
		if (code != 0U)
		{
			vec2 r = solveHorizPoly(p12, p3) * pixelsPerEm.x;
			if ((code & 1U) != 0U)
			{
				xcov += saturate(r.x + 0.5);
				xwgt = max(xwgt, saturate(1.0 - abs(r.x) * 2.0));
			}
			if (code > 1U)
			{
				xcov -= saturate(r.y + 0.5);
				xwgt = max(xwgt, saturate(1.0 - abs(r.y) * 2.0));
			}
		}
	}

	// Vertical ray: the vertical band headers follow the horizontal ones.
	float ycov = 0.0;
	float ywgt = 0.0;
	uvec2 vbandData = texelFetch(s_bands, ivec2(glyphLoc.x + bandMax.y + 1 + bandIndex.x, glyphLoc.y), 0).xy;
	ivec2 vbandLoc = calcBandLoc(glyphLoc, vbandData.y);

	for (int curveIndex = 0; curveIndex < int(vbandData.x); curveIndex++)
	{
		ivec2 curveLoc = ivec2(texelFetch(s_bands, ivec2(vbandLoc.x + curveIndex, vbandLoc.y), 0).xy);
		vec4 p12 = texelFetch(s_curves, curveLoc, 0) - vec4(renderCoord, renderCoord);
		vec2 p3 = texelFetch(s_curves, ivec2(curveLoc.x + 1, curveLoc.y), 0).xy - renderCoord;

		if (max(max(p12.y, p12.w), p3.y) * pixelsPerEm.y < -0.5) break;

		uint code = calcRootCode(p12.x, p12.z, p3.x);
		if (code != 0U)
		{
			vec2 r = solveVertPoly(p12, p3) * pixelsPerEm.y;
			if ((code & 1U) != 0U)
			{
				ycov -= saturate(r.x + 0.5);
				ywgt = max(ywgt, saturate(1.0 - abs(r.x) * 2.0));
			}
			if (code > 1U)
			{
				ycov += saturate(r.y + 0.5);
				ywgt = max(ywgt, saturate(1.0 - abs(r.y) * 2.0));
			}
		}
	}

	return calcCoverage(xcov, ycov, xwgt, ywgt);
}

float darken(float coverage, float amount)
{
	// Stem darkening of small text (stemDarkening() in text_layout.hpp): partly covered
	// pixels gain, empty and full ones do not. Path fills have amount 0: exactly unchanged.
	return coverage + amount * coverage * (1.0 - coverage);
}

void main()
{
	float clip = clipCoverage(v_texcoord3);
	// Per-glyph integers travel as floats; round in case the rasterizer is inexact.
	ivec4 glyphData = ivec4(v_texcoord2 + 0.5);
	float coverage = darken(slugRender(v_texcoord0, v_texcoord1, glyphData), v_texcoord3.w);
	gl_FragColor = v_color0 * (coverage * clip);  // premultiplied color times coverage
}
