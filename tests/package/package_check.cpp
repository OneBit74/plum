// SPDX-License-Identifier: MPL-2.0
// Uses PLUM through its installed package (see CMakeLists.txt next to this file), on the
// CPU only: loads and shapes a font, edits text, registers the ECS components. Prints
// "package check: ok" and exits with 0 when all of it works.

#include <cstdio>
#include <exception>
#include <span>
#include <string>

#include <flecs.h>

#include "plum/ecs/components.hpp"
#include "plum/ecs/advanced.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/template_folder.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/ui.hpp"
#include "plum/render/material.hpp"
#include "plum/text/font_face.hpp"
#include "plum/text/slug_font_data.hpp"
#include "plum/text/text_editor.hpp"
#include "plum/text/text_layout.hpp"

#include "acme/rating/rating.hpp"
#include "package_check_templates.hpp"
#include "price.hpp"
#ifdef PACKAGE_CHECK_SHADERS
#include "package_check_shaders.hpp"
#endif

namespace {

bool check(bool ok, const char* what) {
  if (!ok) {
    std::fprintf(stderr, "package check: %s failed\n", what);
  }
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: package_check <font file>\n");
    return 2;
  }
  try {
    bool ok = true;

    // FreeType and HarfBuzz, linked through the package.
    plum::SlugFont font{plum::FontFace{argv[1]}};
    const plum::TextMetrics metrics = plum::measureText(font, "Hello, PLUM", 16.0F);
    ok &= check(metrics.width > 40.0F && metrics.lineHeight > 10.0F, "measuring text");

    plum::TextEditor editor;
    editor.setText("PLUM");
    editor.moveEnd(false);
    editor.insert("!");
    ok &= check(editor.text() == "PLUM!", "editing text");

    // flecs and the ECS module.
    flecs::world world;
    plum::registerLayoutComponents(world);
    const flecs::entity root = world.entity().set<plum::LayoutContainer>({.gap = 4});
    ok &= check(root.has<plum::LayoutContainer>() && root.get<plum::LayoutContainer>().gap == 4.0F,
                "the ECS components");

    // Template files compiled in with the package's CMake function.
    ok &= check(plum::defineTemplates(world, package_check_templates()).empty(), "defining templates");
    const flecs::entity tag = plum::instantiate(root, plum::findTemplate(world, "Tag"));
    ok &= check(tag.is_valid() && tag.has<package_check::Price>() && tag.get<package_check::Price>().cents == 250 &&
                    plum::part(tag, "name").is_valid(),
                "an instance of a template file");

    // A widget library built against the package, with a template and a behavior of its own.
    flecs::world widgets;
    const plum::UiSystem ui(widgets);
    ok &= check(acme::rating::install(widgets).empty(), "installing a widget library");
    const flecs::entity rating = acme::rating::makeRating(widgets.entity(), {.value = 2, .max = 3});
    plum::updateBindings(widgets);
    int stars = 0;
    rating.children([&](flecs::entity child) { stars += child.has<plum::ImageVisual>() ? 1 : 0; });  // handlers are children too
    ok &= check(stars == 3 && rating.get<acme::rating::Rating>().value == 2, "a widget of a library");

#ifdef PACKAGE_CHECK_SHADERS
    // A shader compiled with the package's CMake function: for the graphics API of the platform.
    const std::span<const plum::MaterialShader> shaders = package_check_shaders();
    ok &= check(shaders.size() == 1 && shaders[0].name == "marks/stripes" && shaders[0].usesTime &&
                    !shaders[0].essl.empty(),
                "a compiled shader");
#endif

    if (ok) {
      std::printf("package check: ok\n");
    }
    return ok ? 0 : 1;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "package check: %s\n", e.what());
    return 1;
  }
}
