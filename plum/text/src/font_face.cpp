// SPDX-License-Identifier: MPL-2.0
#include "plum/text/font_face.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H

#include "plum/core/file.hpp"

namespace plum {
namespace {

struct LibraryDeleter {
  void operator()(FT_Library library) const { FT_Done_FreeType(library); }
};
struct FaceDeleter {
  void operator()(FT_Face face) const { FT_Done_Face(face); }
};

// Collects FT_Outline_Decompose callbacks into em-space quadratic contours.
struct Decomposer {
  float scale{};  // 1 / unitsPerEm
  std::vector<std::vector<QuadCurve>> contours;
  glm::vec2 current{};

  [[nodiscard]] glm::vec2 toEm(const FT_Vector* v) const {
    return {static_cast<float>(v->x) * scale, static_cast<float>(v->y) * scale};
  }

  void add(const QuadCurve& curve) {
    // Zero-length pieces (e.g. the closing line when a contour already ends at its start)
    // contribute nothing and would only cost texture space.
    if (curve.p0 == curve.p2 && curve.p0 == curve.p1) {
      return;
    }
    contours.back().push_back(curve);
  }

  static Decomposer& from(void* user) { return *static_cast<Decomposer*>(user); }
};

GlyphOutline decompose(FT_Outline& outline, float scale) {
  Decomposer decomposer;
  decomposer.scale = scale;

  FT_Outline_Funcs funcs{};
  funcs.move_to = [](const FT_Vector* to, void* user) {
    Decomposer& d = Decomposer::from(user);
    d.contours.emplace_back();
    d.current = d.toEm(to);
    return 0;
  };
  funcs.line_to = [](const FT_Vector* to, void* user) {
    Decomposer& d = Decomposer::from(user);
    const glm::vec2 end = d.toEm(to);
    d.add({d.current, end, end});
    d.current = end;
    return 0;
  };
  funcs.conic_to = [](const FT_Vector* control, const FT_Vector* to, void* user) {
    Decomposer& d = Decomposer::from(user);
    const glm::vec2 end = d.toEm(to);
    d.add({d.current, d.toEm(control), end});
    d.current = end;
    return 0;
  };
  funcs.cubic_to = [](const FT_Vector* c1, const FT_Vector* c2, const FT_Vector* to,
                      void* user) {
    Decomposer& d = Decomposer::from(user);
    const glm::vec2 end = d.toEm(to);
    appendCubicAsQuadratics(d.current, d.toEm(c1), d.toEm(c2), end, kCubicToQuadraticTolerance,
                            d.contours.back());
    d.current = end;
    return 0;
  };

  if (FT_Outline_Decompose(&outline, &funcs, &decomposer) != 0) {
    throw std::runtime_error("FT_Outline_Decompose failed");
  }
  std::erase_if(decomposer.contours, [](const auto& contour) { return contour.empty(); });
  return {.contours = std::move(decomposer.contours)};
}

// The highest point of an outline above the baseline (0 without one).
float outlineTop(const GlyphOutline& outline) {
  float top = 0.0F;
  for (const std::vector<QuadCurve>& contour : outline.contours) {
    for (const QuadCurve& curve : contour) {
      top = std::max(top, curve.p2.y);
    }
  }
  return top;
}

}  // namespace

struct FontFace::Impl {
  std::vector<unsigned char> bytes;  // the file; FreeType reads it in place (destroyed last)
  std::unique_ptr<FT_LibraryRec_, LibraryDeleter> library;
  std::unique_ptr<FT_FaceRec_, FaceDeleter> face;  // declared last: destroyed before library
  FontMetrics metrics;
};

FontFace::FontFace(const std::filesystem::path& path) : impl_(std::make_unique<Impl>()) {
  FT_Library library = nullptr;
  if (FT_Init_FreeType(&library) != 0) {
    throw std::runtime_error("FT_Init_FreeType failed");
  }
  impl_->library.reset(library);

  // C stdio: libc++'s ifstream traps in WebAssembly builds (see loadImage).
  if (std::FILE* file = openFile(path, "rb")) {
    unsigned char chunk[65536];
    std::size_t read = 0;
    while ((read = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
      impl_->bytes.insert(impl_->bytes.end(), chunk, chunk + read);
    }
    std::fclose(file);
  }
  FT_Face face = nullptr;
  if (impl_->bytes.empty() ||
      FT_New_Memory_Face(library, impl_->bytes.data(), static_cast<FT_Long>(impl_->bytes.size()), 0,
                         &face) != 0) {
    throw std::runtime_error("cannot load font: " + pathText(path));
  }
  impl_->face.reset(face);
  if (!FT_IS_SCALABLE(face) || face->units_per_EM == 0) {
    throw std::runtime_error("not an outline font: " + pathText(path));
  }

  const auto unitsPerEm = static_cast<float>(face->units_per_EM);
  FontMetrics& m = impl_->metrics;
  m.unitsPerEm = unitsPerEm;
  m.ascender = static_cast<float>(face->ascender) / unitsPerEm;
  m.descender = static_cast<float>(face->descender) / unitsPerEm;
  m.lineGap = static_cast<float>(face->height - (face->ascender - face->descender)) / unitsPerEm;
  const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
  if (os2 != nullptr && os2->version >= 2 && os2->version != 0xFFFFU) {
    m.capHeight = static_cast<float>(os2->sCapHeight) / unitsPerEm;
    m.xHeight = std::max(static_cast<float>(os2->sxHeight) / unitsPerEm, 0.0F);
  }
  if (const std::uint32_t x = glyphIndex(U'x'); m.xHeight <= 0.0F && x != 0) {
    m.xHeight = outlineTop(loadGlyph(x));
  }
}

FontFace::~FontFace() = default;
FontFace::FontFace(FontFace&&) noexcept = default;
FontFace& FontFace::operator=(FontFace&&) noexcept = default;

const FontMetrics& FontFace::metrics() const { return impl_->metrics; }

std::span<const unsigned char> FontFace::fileData() const { return impl_->bytes; }

std::uint32_t FontFace::glyphIndex(char32_t codepoint) const {
  return FT_Get_Char_Index(impl_->face.get(), codepoint);
}

GlyphOutline FontFace::loadGlyph(std::uint32_t glyphIndex) const {
  FT_Face face = impl_->face.get();
  // NO_SCALE keeps font units (and implies no hinting and no bitmaps).
  if (FT_Load_Glyph(face, glyphIndex, FT_LOAD_NO_SCALE) != 0) {
    throw std::runtime_error("FT_Load_Glyph failed for glyph " + std::to_string(glyphIndex));
  }
  const float scale = 1.0F / impl_->metrics.unitsPerEm;

  GlyphOutline outline;
  if (face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
    outline = decompose(face->glyph->outline, scale);
  }
  outline.advance = static_cast<float>(face->glyph->metrics.horiAdvance) * scale;
  return outline;
}

}  // namespace plum
