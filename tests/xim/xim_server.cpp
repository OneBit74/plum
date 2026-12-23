// SPDX-License-Identifier: MPL-2.0
// A small input method for tests/xim/xim_test.cpp, an XIM server like Fcitx's (it uses the same
// library, xcb-imdkit) that needs no desktop, no message bus and no dictionary:
//
//   xim_server <name> [--no-callbacks] [--commit-on-reset]
//
// Letters are composed, each as a Hiragana character (a: U+3042, b: U+3043...). Meanwhile space
// "converts" (two clauses, the first is being converted), Right goes to the second clause,
// Left moves the caret to the start, Backspace, Escape and Return do what they do, Tab accepts
// the text and is passed on, other keys are swallowed. Everything else is passed on.
// --no-callbacks: programs cannot show the text themselves. --commit-on-reset: being told to
// drop the text accepts it, as Korean input methods do. Says on stdout what programs tell it.
//
// Compiled by tools/xim-test.sh, not by CMake.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <xcb-imdkit/encoding.h>
#include <xcb-imdkit/imdkit.h>
#include <xcb/xcb.h>

namespace {

constexpr std::uint32_t kBackspace = 0xFF08;
constexpr std::uint32_t kTab = 0xFF09;
constexpr std::uint32_t kReturn = 0xFF0D;
constexpr std::uint32_t kEscape = 0xFF1B;
constexpr std::uint32_t kLeft = 0xFF51;
constexpr std::uint32_t kRight = 0xFF53;

struct Composition {
  std::u32string text;
  std::size_t shown{0};  // characters the program has
  bool started{false};
  int clause{-1};  // of two; -1: not converted
};

struct Server {
  xcb_connection_t* connection{nullptr};
  xcb_im_t* im{nullptr};
  bool callbacks{true};
  bool commitOnReset{false};
  std::map<xcb_im_input_context_t*, Composition> contexts;
};

std::string utf8(std::u32string_view text) {
  std::string out;
  for (const char32_t c : text) {  // all of them take three bytes
    out += static_cast<char>(0xE0U | (c >> 12U));
    out += static_cast<char>(0x80U | ((c >> 6U) & 0x3FU));
    out += static_cast<char>(0x80U | (c & 0x3FU));
  }
  return out;
}

std::string compound(std::u32string_view text) {
  const std::string bytes = utf8(text);
  std::size_t length = 0;
  char* converted = xcb_utf8_to_compound_text(bytes.c_str(), bytes.size(), &length);
  std::string out{converted != nullptr ? converted : "", converted != nullptr ? length : 0};
  std::free(converted);
  return out;
}

void draw(const Server& server, xcb_im_input_context_t* context, Composition& composition) {
  if (!server.callbacks || (composition.text.empty() && !composition.started)) {
    return;
  }
  if (!composition.started) {
    xcb_im_preedit_start_callback(server.im, context);
    composition.started = true;
  }
  std::string text = compound(composition.text);
  std::vector<std::uint32_t> feedback(composition.text.size(), XCB_XIM_UNDERLINE);
  if (composition.clause >= 0) {
    const std::size_t half = composition.text.size() / 2;
    const auto start = composition.clause == 0 ? 0 : half;
    const auto end = composition.clause == 0 ? half : composition.text.size();
    std::fill(feedback.begin() + static_cast<std::ptrdiff_t>(start), feedback.begin() + static_cast<std::ptrdiff_t>(end),
              XCB_XIM_REVERSE);
  }
  xcb_im_preedit_draw_fr_t frame{};
  frame.caret = static_cast<std::uint32_t>(composition.text.size());
  frame.chg_length = static_cast<std::uint32_t>(composition.shown);
  frame.status = composition.text.empty() ? 1 : 0;  // 1: no text
  frame.length_of_preedit_string = static_cast<std::uint16_t>(text.size());
  frame.preedit_string = reinterpret_cast<std::uint8_t*>(text.data());
  frame.feedback_array.size = static_cast<std::uint32_t>(feedback.size());
  frame.feedback_array.items = feedback.data();
  xcb_im_preedit_draw_callback(server.im, context, &frame);
  composition.shown = composition.text.size();
  if (composition.text.empty()) {
    xcb_im_preedit_done_callback(server.im, context);
    composition.started = false;
  }
}

void end(const Server& server, xcb_im_input_context_t* context, Composition& composition, bool accepted) {
  if (accepted && !composition.text.empty()) {
    const std::string text = compound(composition.text);
    xcb_im_commit_string(server.im, context, XCB_XIM_LOOKUP_CHARS, text.data(), static_cast<std::uint32_t>(text.size()), 0);
  }
  composition.text.clear();
  composition.clause = -1;
  draw(server, context, composition);
}

std::uint32_t keysym(const Server& server, xcb_keycode_t code) {
  xcb_get_keyboard_mapping_reply_t* reply =
      xcb_get_keyboard_mapping_reply(server.connection, xcb_get_keyboard_mapping(server.connection, code, 1), nullptr);
  if (reply == nullptr) {
    return 0;
  }
  const std::uint32_t symbol = reply->keysyms_per_keycode > 0 ? xcb_get_keyboard_mapping_keysyms(reply)[0] : 0;
  std::free(reply);
  return symbol;
}

// Whether the input method uses the key.
bool onKey(Server& server, xcb_im_input_context_t* context, const xcb_key_press_event_t& event) {
  Composition& composition = server.contexts[context];
  const bool composing = !composition.text.empty();
  if ((event.response_type & 0x7FU) == XCB_KEY_RELEASE) {
    return false;
  }
  const std::uint32_t key = keysym(server, event.detail);
  if (key >= 'a' && key <= 'z' && (event.state & (XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_1)) == 0) {
    composition.text += static_cast<char32_t>(0x3042 + (key - 'a'));
    composition.clause = -1;
    draw(server, context, composition);
    return true;
  }
  if (!composing) {
    return false;
  }
  switch (key) {
    case ' ':
    case kRight:
      composition.clause = key == ' ' ? 0 : 1;
      draw(server, context, composition);
      break;
    case kLeft: {
      xcb_im_preedit_caret_fr_t frame{};
      frame.position = 0;
      frame.direction = 10;  // XIMAbsolutePosition
      xcb_im_preedit_caret_callback(server.im, context, &frame);
      break;
    }
    case kBackspace:
      composition.text.pop_back();
      draw(server, context, composition);
      break;
    case kEscape:
      end(server, context, composition, false);
      break;
    case kReturn:
      end(server, context, composition, true);
      break;
    case kTab:
      end(server, context, composition, true);
      return false;
    default:
      break;
  }
  return true;
}

void onRequest(xcb_im_t* /*im*/, xcb_im_client_t* /*client*/, xcb_im_input_context_t* context,
               const xcb_im_packet_header_fr_t* header, void* /*frame*/, void* argument, void* data) {
  auto& server = *static_cast<Server*>(data);
  if (context == nullptr) {
    return;
  }
  const unsigned window = xcb_im_input_context_get_focus_window(context);
  switch (header->major_opcode) {
    case XCB_XIM_CREATE_IC:
      server.contexts[context] = {};
      break;
    case XCB_XIM_DESTROY_IC:
      server.contexts.erase(context);
      break;
    case XCB_XIM_SET_IC_VALUES:
      if ((xcb_im_input_context_get_preedit_attr_mask(context) & XCB_XIM_XNSpotLocation_MASK) != 0) {
        const xcb_point_t spot = xcb_im_input_context_get_preedit_attr(context)->spot_location;
        std::printf("spot %u %d %d\n", window, spot.x, spot.y);
      }
      break;
    case XCB_XIM_SET_IC_FOCUS:
      std::printf("focus %u\n", window);
      break;
    case XCB_XIM_UNSET_IC_FOCUS:
      std::printf("unfocus %u\n", window);
      break;
    case XCB_XIM_RESET_IC:
      std::printf("reset %u\n", window);
      end(server, context, server.contexts[context], server.commitOnReset);
      break;
    case XCB_XIM_FORWARD_EVENT: {
      auto* event = static_cast<xcb_key_press_event_t*>(argument);
      if (!onKey(server, context, *event)) {
        xcb_im_forward_event(server.im, context, event);
      }
      break;
    }
    default:
      break;
  }
  std::fflush(stdout);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "xim_server: a name is needed\n");
    return 2;
  }
  Server server;
  for (int i = 2; i < argc; ++i) {
    server.callbacks = server.callbacks && std::string_view{argv[i]} != "--no-callbacks";
    server.commitOnReset = server.commitOnReset || std::string_view{argv[i]} == "--commit-on-reset";
  }
  int screenNumber = 0;
  server.connection = xcb_connect(nullptr, &screenNumber);
  if (xcb_connection_has_error(server.connection) != 0) {
    std::fprintf(stderr, "xim_server: no display\n");
    return 1;
  }
  xcb_compound_text_init();
  const xcb_screen_t* screen = xcb_setup_roots_iterator(xcb_get_setup(server.connection)).data;
  const xcb_window_t window = xcb_generate_id(server.connection);
  xcb_create_window(server.connection, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0, 1, 1, 0,
                    XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, 0, nullptr);
  std::vector<std::uint32_t> styleList{XCB_IM_PreeditPosition | XCB_IM_StatusNothing,
                                       XCB_IM_PreeditNothing | XCB_IM_StatusNothing};
  if (server.callbacks) {
    styleList.push_back(XCB_IM_PreeditCallbacks | XCB_IM_StatusNothing);
  }
  const xcb_im_styles_t styles{static_cast<std::uint32_t>(styleList.size()), styleList.data()};
  std::string encoding = "COMPOUND_TEXT";
  xcb_im_encoding_t encodingList[] = {encoding.data()};
  const xcb_im_encodings_t encodings{1, encodingList};
  server.im = xcb_im_create(server.connection, screenNumber, window, argv[1], XCB_IM_ALL_LOCALES, &styles, nullptr, nullptr,
                            &encodings, XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE, onRequest, &server);
  xcb_im_set_use_sync_mode(server.im, true);  // as Fcitx has it
  if (!xcb_im_open_im(server.im)) {
    std::fprintf(stderr, "xim_server: cannot serve (is another one running?)\n");
    return 1;
  }
  xcb_flush(server.connection);
  std::printf("ready\n");
  std::fflush(stdout);
  while (xcb_generic_event_t* event = xcb_wait_for_event(server.connection)) {
    xcb_im_filter_event(server.im, event);
    std::free(event);
    xcb_flush(server.connection);
  }
  return 0;
}
