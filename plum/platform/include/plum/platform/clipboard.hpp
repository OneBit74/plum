// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <string>
#include <string_view>

namespace plum {

/// The system clipboard (UTF-8 text only). For the UI thread only.
class IClipboard {
 public:
  virtual ~IClipboard() = default;

  /// Current clipboard text; empty if there is none or it is not text.
  [[nodiscard]] virtual std::string clipboardText() const = 0;
  virtual void setClipboardText(std::string_view text) = 0;
};

}  // namespace plum
