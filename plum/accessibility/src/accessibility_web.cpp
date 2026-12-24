// SPDX-License-Identifier: MPL-2.0
// The browser: a hidden copy of the tree in the page (accessibility_web.js).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plum/accessibility/accessibility_component.hpp"

// accessibility_web.js
extern "C" {
void plum_a11y_update(const char* json);
char* plum_a11y_take();
}

namespace plum {
namespace {

void appendJsonString(std::string& out, std::string_view text) {
  out += '"';
  for (const char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char escaped[8];
          std::snprintf(escaped, sizeof escaped, "\\u%04x", c);
          out += escaped;
        } else {
          out += c;  // UTF-8 passes through
        }
    }
  }
  out += '"';
}

void appendNumber(std::string& out, const char* key, double value) {
  char buffer[64];
  std::snprintf(buffer, sizeof buffer, ",\"%s\":%.17g", key, value);
  out += buffer;
}

// The update as JSON for accessibility_web.js (ids are flecs ids below 2^53, exact in JS).
std::string toJson(const AccessTreeUpdate& changes, const std::string& title) {
  std::string out = "{\"focus\":" + std::to_string(changes.focus) + ",\"nodes\":[";
  bool first = true;
  for (const AccessNode& n : changes.nodes) {
    out += first ? "{" : ",{";
    first = false;
    out += "\"id\":" + std::to_string(n.id) + ",\"role\":\"" + accessRoleName(n.role) + "\",\"name\":";
    appendJsonString(out, accessNodeName(n, title));
    out += ",\"value\":";
    appendJsonString(out, n.value);
    out += ",\"description\":";
    appendJsonString(out, n.description);
    out += ",\"placeholder\":";
    appendJsonString(out, n.placeholder);
    if (!n.keyShortcuts.empty()) {
      out += ",\"keyShortcuts\":";
      appendJsonString(out, n.keyShortcuts);
    }
    const auto flag = [&out](const char* key, std::optional<bool> value) {
      if (value) {
        out += std::string{",\""} + key + "\":" + (*value ? "true" : "false");
      }
    };
    flag("checked", n.checked);
    flag("expanded", n.expanded);
    flag("selected", n.selected);
    flag("vertical", n.vertical);
    flag("disabled", n.disabled);
    flag("readOnly", n.readOnly ? std::optional{true} : std::nullopt);
    flag("modal", n.modal);
    flag("multiselectable", n.multiselectable ? std::optional{true} : std::nullopt);
    flag("focusable", std::ranges::find(n.actions, AccessAction::Focus) != n.actions.end() ||
                          std::ranges::find(n.actions, AccessAction::Click) != n.actions.end());
    const auto number = [&out](const char* key, const auto& value) {
      if (value) {
        appendNumber(out, key, static_cast<double>(*value));
      }
    };
    number("level", n.level);
    number("setPosition", n.setPosition);
    number("setSize", n.setSize);
    number("rowCount", n.rowCount);
    number("columnCount", n.columnCount);
    number("rowIndex", n.rowIndex);
    number("columnIndex", n.columnIndex);
    number("number", n.number);
    number("minimum", n.minimum);
    number("maximum", n.maximum);
    if (n.sort) {
      out += *n.sort == AccessSort::Ascending    ? ",\"sort\":\"ascending\""
             : *n.sort == AccessSort::Descending ? ",\"sort\":\"descending\""
                                                 : ",\"sort\":\"other\"";
    }
    if (n.live != AccessLive::Off) {
      out += n.live == AccessLive::Polite ? ",\"live\":\"polite\"" : ",\"live\":\"assertive\"";
    }
    char bounds[160];
    std::snprintf(bounds, sizeof bounds, ",\"bounds\":[%.3f,%.3f,%.3f,%.3f]", static_cast<double>(n.min.x),
                  static_cast<double>(n.min.y), static_cast<double>(n.max.x), static_cast<double>(n.max.y));
    out += bounds;
    out += ",\"children\":[";
    for (std::size_t i = 0; i < n.children.size(); ++i) {
      out += (i == 0 ? "" : ",") + std::to_string(n.children[i]);
    }
    out += "]}";
  }
  out += "]}";
  return out;
}

// The browser: a hidden copy of the tree in the page (accessibility_web.js). Browsers do
// not tell a page whether a screen reader runs, so it is always active; apps that want no
// accessibility do not install the component.
class WebAccessibility final : public IAccessibility {
 public:
  INJECT(WebAccessibility(WindowConfig* config)) : title_(config->title) {}

  [[nodiscard]] bool active() const override { return true; }
  [[nodiscard]] std::uint64_t activations() const override { return 1; }
  [[nodiscard]] bool takesText() const override { return false; }  // no way to tell a browser
  void update(const AccessTreeUpdate& changes) override {
    if (changes.nodes.empty() && changes.focus == sentFocus_) {
      return;
    }
    sentFocus_ = changes.focus;
    plum_a11y_update(toJson(changes, title_).c_str());
  }
  [[nodiscard]] std::vector<AccessActionRequest> takeActions() override {
    std::vector<AccessActionRequest> requests;
    char* text = plum_a11y_take();
    if (text == nullptr) {
      return requests;
    }
    // Lines "c <id>" (a screen reader pressed it) and "f <id>" (it moved focus there).
    std::string_view rest{text};
    while (!rest.empty()) {
      const std::size_t end = rest.find('\n');
      const std::string_view line = rest.substr(0, end);
      rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
      if (line.size() > 2) {
        const std::uint64_t id = std::strtoull(std::string{line.substr(2)}.c_str(), nullptr, 10);
        requests.push_back({.action = line[0] == 'f' ? AccessAction::Focus : AccessAction::Click, .target = id});
      }
    }
    std::free(text);
    return requests;
  }

 private:
  std::string title_;
  std::uint64_t sentFocus_{~std::uint64_t{0}};
};

}  // namespace

fruit::Component<fruit::Required<IWindow, WindowConfig>, IAccessibility> getAccessibilityComponent() {
  return fruit::createComponent().bind<IAccessibility, WebAccessibility>();
}

}  // namespace plum
