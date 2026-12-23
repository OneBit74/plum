// SPDX-License-Identifier: MPL-2.0
// Direct3D 11 joins a vertex and a fragment shader by register: what the one writes and the
// other reads must lie in the same places, or it draws nothing and says so only to a debugger.
// The compiled shaders (plum/render/shaders/dxbc) tell their registers, so this needs neither
// Windows nor a GPU. That they are of the current sources is the test `d3d_shaders`.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "dxbc/fs_box.sc.bin.h"
#include "dxbc/fs_box_linear.sc.bin.h"
#include "dxbc/fs_curve.sc.bin.h"
#include "dxbc/fs_curve_linear.sc.bin.h"
#include "dxbc/fs_image.sc.bin.h"
#include "dxbc/fs_present.sc.bin.h"
#include "dxbc/fs_text.sc.bin.h"
#include "dxbc/missing.sc.bin.h"
#include "dxbc/vs_box.sc.bin.h"
#include "dxbc/vs_curve.sc.bin.h"
#include "dxbc/vs_image.sc.bin.h"
#include "dxbc/vs_material.sc.bin.h"
#include "dxbc/vs_text.sc.bin.h"

namespace {

using Bytes = std::span<const std::uint8_t>;

struct Value {
  std::string name;
  std::uint32_t index{};
  std::uint32_t where{};
  std::uint8_t components{};
  friend bool operator==(const Value&, const Value&) = default;
  friend std::ostream& operator<<(std::ostream& out, const Value& value) {
    return out << value.name << value.index << " in v" << value.where << " mask " << int{value.components};
  }
};

std::uint32_t numberAt(Bytes bytes, std::size_t at) {
  std::uint32_t number = 0;
  std::memcpy(&number, bytes.subspan(at).first(sizeof number).data(), sizeof number);
  return number;
}

// The inputs ("ISGN") or outputs ("OSGN") of a shader. bgfx puts a header of its own before
// Microsoft's container.
std::vector<Value> signature(Bytes shader, std::string_view kind) {
  constexpr std::string_view kMagic = "DXBC";
  const auto start = std::ranges::search(shader, kMagic, {}, [](std::uint8_t byte) { return static_cast<char>(byte); });
  const Bytes container{start.begin(), shader.end()};
  const std::uint32_t chunks = numberAt(container, 28);
  for (std::uint32_t c = 0; c < chunks; ++c) {
    const Bytes chunk = container.subspan(numberAt(container, 32 + (std::size_t{c} * 4)));
    if (std::memcmp(chunk.data(), kind.data(), kind.size()) != 0) {
      continue;
    }
    const Bytes data = chunk.subspan(8, numberAt(chunk, 4));
    std::vector<Value> values(numberAt(data, 0));
    for (std::size_t i = 0; i < values.size(); ++i) {
      const Bytes entry = data.subspan(8 + (i * 24), 24);
      const Bytes name = data.subspan(numberAt(entry, 0));
      values[i].name.assign(name.begin(), std::ranges::find(name, std::uint8_t{0}));
      values[i].index = numberAt(entry, 4);
      values[i].where = numberAt(entry, 16);
      values[i].components = entry[20];
    }
    return values;
  }
  throw std::runtime_error("no " + std::string{kind});
}

struct Program {
  std::string_view name;
  Bytes vertex;
  Bytes fragment;
};

TEST(D3dShaders, FragmentShadersReadWhatTheirVertexShadersWrite) {
  const std::vector<Program> programs{{"box", vs_box_dxbc, fs_box_dxbc},
                                      {"box, linear", vs_box_dxbc, fs_box_linear_dxbc},
                                      {"text", vs_text_dxbc, fs_text_dxbc},
                                      {"image", vs_image_dxbc, fs_image_dxbc},
                                      {"present", vs_image_dxbc, fs_present_dxbc},
                                      {"curve", vs_curve_dxbc, fs_curve_dxbc},
                                      {"curve, linear", vs_curve_dxbc, fs_curve_linear_dxbc},
                                      {"material", vs_material_dxbc, missing_dxbc}};
  for (const Program& program : programs) {
    SCOPED_TRACE(program.name);
    const std::vector<Value> written = signature(program.vertex, "OSGN");
    const std::vector<Value> read = signature(program.fragment, "ISGN");
    EXPECT_GE(read.size(), 3U);
    for (const Value& value : read) {
      EXPECT_NE(std::ranges::find(written, value), written.end()) << value;
    }
  }
}

}  // namespace
