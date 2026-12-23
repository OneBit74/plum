// SPDX-License-Identifier: MPL-2.0
#include "x11_drop.hpp"

#include <chrono>
#include <cstdint>
#include <thread>

#include <X11/Xlib.h>

namespace plum::testing_support {
namespace {

struct Message {
  long second{0};
  long third{0};
  long fourth{0};
  long fifth{0};
};

void tell(Display* display, ::Window target, ::Window source, const char* type, const Message& message) {
  XEvent event{};
  event.xclient.type = ClientMessage;
  event.xclient.window = target;
  event.xclient.message_type = XInternAtom(display, type, False);
  event.xclient.format = 32;
  event.xclient.data.l[0] = static_cast<long>(source);
  event.xclient.data.l[1] = message.second;
  event.xclient.data.l[2] = message.third;
  event.xclient.data.l[3] = message.fourth;
  event.xclient.data.l[4] = message.fifth;
  XSendEvent(display, target, False, NoEventMask, &event);
}

// Hands the dragged text to who asks for it.
void answer(Display* display, const XSelectionRequestEvent& request, const std::string& uriList) {
  XChangeProperty(display, request.requestor, request.property, request.target, 8, PropModeReplace,
                  reinterpret_cast<const unsigned char*>(uriList.data()), static_cast<int>(uriList.size()));
  XEvent event{};
  event.xselection.type = SelectionNotify;
  event.xselection.requestor = request.requestor;
  event.xselection.selection = request.selection;
  event.xselection.target = request.target;
  event.xselection.property = request.property;
  event.xselection.time = request.time;
  XSendEvent(display, request.requestor, False, NoEventMask, &event);
}

}  // namespace

bool dropThroughX11(void* window, int x, int y, const std::string& uriList, const std::function<void()>& poll) {
  Display* display = XOpenDisplay(nullptr);
  if (display == nullptr) {
    return false;
  }
  const auto target = static_cast<::Window>(reinterpret_cast<std::uintptr_t>(window));
  const ::Window source = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
  XSetSelectionOwner(display, XInternAtom(display, "XdndSelection", False), source, CurrentTime);
  constexpr long kVersion = 5;
  const auto uris = static_cast<long>(XInternAtom(display, "text/uri-list", False));
  const auto copy = static_cast<long>(XInternAtom(display, "XdndActionCopy", False));
  tell(display, target, source, "XdndEnter", {.second = kVersion << 24, .third = uris});
  tell(display, target, source, "XdndPosition",
       {.third = (static_cast<long>(x) << 16) | static_cast<long>(y), .fourth = CurrentTime, .fifth = copy});
  tell(display, target, source, "XdndDrop", {.third = CurrentTime});
  XFlush(display);

  const Atom finished = XInternAtom(display, "XdndFinished", False);
  bool done = false;
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds{2};
       !done && std::chrono::steady_clock::now() < end;) {
    poll();
    while (XPending(display) > 0) {
      XEvent event{};
      XNextEvent(display, &event);
      if (event.type == SelectionRequest) {
        answer(display, event.xselectionrequest, uriList);
      }
      done = done || (event.type == ClientMessage && event.xclient.message_type == finished);
    }
    XFlush(display);
    std::this_thread::sleep_for(std::chrono::milliseconds{5});
  }
  XCloseDisplay(display);
  return done;
}

}  // namespace plum::testing_support
