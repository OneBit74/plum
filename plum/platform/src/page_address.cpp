// SPDX-License-Identifier: MPL-2.0
#include "page_address.hpp"

#include <cstdlib>
#include <string>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off: it takes the scripts for C++
extern "C" EMSCRIPTEN_KEEPALIVE void plum_page_address_changed(void* address);

// The caller frees it. What is no valid percent encoding is taken as it is.
EM_JS(char*, plum_page_fragment, (), {
  const raw = location.hash.slice(1);
  try {
    return stringToNewUTF8(decodeURIComponent(raw));
  } catch (error) {
    return stringToNewUTF8(raw);
  }
});

EM_JS(void, plum_set_page_fragment, (const char* fragment, bool replace), {
  // "/" is allowed there and reads better.
  const encoded = encodeURIComponent(UTF8ToString(fragment)).split('%2F').join('/');
  const url = location.pathname + location.search + (encoded ? '#' + encoded : String());
  // Neither of the two reports a change to the listener below.
  if (replace) {
    history.replaceState(null, String(), url);
  } else {
    history.pushState(null, String(), url);
  }
});

EM_JS(void, plum_watch_page_address, (void* address), {
  if (Module['plumPageAddress']) {
    window.removeEventListener('popstate', Module['plumPageAddress']);
  }
  Module['plumPageAddress'] = address ? () => _plum_page_address_changed(address) : null;
  if (address) {
    window.addEventListener('popstate', Module['plumPageAddress']);  // also after an edited "#"
  }
});
// clang-format on
#endif

namespace plum::detail {
namespace {

#if defined(__EMSCRIPTEN__)

class BrowserAddress final : public IPageAddress {
 public:
  explicit BrowserAddress(std::function<void()> wake) : wake_(std::move(wake)), last_(fragment()) { plum_watch_page_address(this); }
  BrowserAddress(const BrowserAddress&) = delete;
  BrowserAddress& operator=(const BrowserAddress&) = delete;
  ~BrowserAddress() override { plum_watch_page_address(nullptr); }

  [[nodiscard]] std::string fragment() const override {
    char* text = plum_page_fragment();
    std::string fragment{text};
    std::free(text);  // NOLINT(cppcoreguidelines-no-malloc): the script allocated it
    return fragment;
  }
  void go(std::string_view fragment) override { set(fragment, false); }
  void replace(std::string_view fragment) override { set(fragment, true); }
  void onChange(std::function<void(const std::string&)> changed) override { changed_ = std::move(changed); }

  void changed() {
    std::string now = fragment();
    if (now == last_) {
      return;
    }
    last_ = std::move(now);
    if (const auto handler = changed_) {  // a copy: it may set another one
      handler(std::string{last_});
    }
    wake_();
  }

 private:
  void set(std::string_view fragment, bool replace) {
    if (fragment == last_) {
      return;
    }
    last_ = fragment;
    plum_set_page_fragment(last_.c_str(), replace);
  }

  std::function<void()> wake_;
  std::function<void(const std::string&)> changed_;
  std::string last_;
};

#else

class NoPageAddress final : public IPageAddress {
 public:
  [[nodiscard]] std::string fragment() const override { return fragment_; }
  void go(std::string_view fragment) override { fragment_ = fragment; }
  void replace(std::string_view fragment) override { fragment_ = fragment; }
  void onChange(std::function<void(const std::string&)> /*changed*/) override {}  // nobody else changes it

 private:
  std::string fragment_;
};

#endif

}  // namespace

// NOLINTNEXTLINE(performance-unnecessary-value-param): kept in a browser
std::unique_ptr<IPageAddress> makePageAddress([[maybe_unused]] std::function<void()> wake) {
#if defined(__EMSCRIPTEN__)
  return std::make_unique<BrowserAddress>(std::move(wake));
#else
  return std::make_unique<NoPageAddress>();
#endif
}

}  // namespace plum::detail

#if defined(__EMSCRIPTEN__)
extern "C" EMSCRIPTEN_KEEPALIVE void plum_page_address_changed(void* address) {
  static_cast<plum::detail::BrowserAddress*>(address)->changed();
}
#endif
