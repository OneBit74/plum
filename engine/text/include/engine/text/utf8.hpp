#pragma once

#include <string>
#include <string_view>

namespace engine {

/// Decodes UTF-8. Malformed sequences (bad lead or continuation bytes, overlong forms,
/// surrogates, values past U+10FFFF, truncation) each become U+FFFD.
[[nodiscard]] std::u32string decodeUtf8(std::string_view text);

}  // namespace engine
