// SPDX-License-Identifier: MPL-2.0
#include "accesskit_window.hpp"

#include <map>
#include <optional>
#include <utility>

namespace plum::detail {
namespace {

// The connections by number. Never destroyed: on Linux AccessKit's thread runs until the
// process ends.
template <class Shared>
struct Connections {
  std::mutex mutex;
  std::uintptr_t last{0};
  std::map<std::uintptr_t, std::shared_ptr<Shared>> all;

  static Connections& get() {
    static auto* connections = new Connections;  // NOLINT(cppcoreguidelines-owning-memory)
    return *connections;
  }
};

}  // namespace

AccessKitWindow::AccessKitWindow(IWindow* window, std::string title)
    : window_(window), title_(std::move(title)), shared_(std::make_shared<Shared>(window, title_)) {
  shared_->scale = window->contentScale();
  auto& connections = Connections<Shared>::get();
  const std::scoped_lock lock(connections.mutex);
  number_ = ++connections.last;
  connections.all.emplace(number_, shared_);
}

AccessKitWindow::~AccessKitWindow() {
  {
    auto& connections = Connections<Shared>::get();
    const std::scoped_lock lock(connections.mutex);
    connections.all.erase(number_);
  }
  // Waits for a handler that found it before.
  const std::scoped_lock lock(shared_->mutex);
  shared_->window = nullptr;
}

void* AccessKitWindow::handlerData() const {
  return reinterpret_cast<void*>(number_);  // NOLINT(performance-no-int-to-ptr): a number is what it is
}

std::shared_ptr<AccessKitWindow::Shared> AccessKitWindow::find(void* data) {
  auto& connections = Connections<Shared>::get();
  const std::scoped_lock lock(connections.mutex);
  const auto found = connections.all.find(reinterpret_cast<std::uintptr_t>(data));
  return found != connections.all.end() ? found->second : nullptr;
}

void AccessKitWindow::update(const AccessTreeUpdate& changes) {
  if (!active()) {
    return;
  }
  tellWindowState();
  if (const std::uint64_t now = activations(); now != seen_) {
    seen_ = now;
    sentFocus_ = kAccessWindowNode;
    sentTexts_.clear();
  }
  if (changes.nodes.empty() && changes.focus == sentFocus_) {
    return;
  }
  sentFocus_ = changes.focus;
  for (const std::uint64_t id : changes.removed) {
    sentTexts_.erase(id);
  }
  pending_ = &changes;
  push(&factory, this);
  pending_ = nullptr;
}

std::vector<AccessActionRequest> AccessKitWindow::takeActions() {
  const float scale = window_->contentScale();
  const std::scoped_lock lock(shared_->mutex);
  shared_->scale = scale;
  return std::exchange(shared_->actions, {});
}

// An assistive technology connected.
accesskit_tree_update* AccessKitWindow::activate(void* data) {
  const std::shared_ptr<Shared> shared = find(data);
  if (shared == nullptr) {
    return nullptr;
  }
  const std::scoped_lock lock(shared->mutex);
  if (shared->window == nullptr) {
    return nullptr;
  }
  ++shared->activations;  // first: whoever sees `active` sees the new number
  shared->active = true;
  shared->window->wake();
  return windowAlone(shared->title, shared->scale);
}

void AccessKitWindow::deactivate(void* data) {
  if (const std::shared_ptr<Shared> shared = find(data)) {
    shared->active = false;
  }
}

void AccessKitWindow::act(accesskit_action_request* request, void* data) {
  if (const std::shared_ptr<Shared> shared = find(data)) {
    if (std::optional<AccessActionRequest> read = readRequest(*request)) {
      const std::scoped_lock lock(shared->mutex);
      if (shared->window != nullptr) {
        shared->actions.push_back(*std::move(read));
        shared->window->wake();
      }
    }
  }
  accesskit_action_request_free(request);
}

// On the UI thread, inside push(). The adapter holds its lock meanwhile, which it also holds
// when it calls activate(): the number of activations cannot change here.
accesskit_tree_update* AccessKitWindow::factory(void* data) {
  auto* self = static_cast<AccessKitWindow*>(data);
  const AccessTreeUpdate& changes = *self->pending_;
  if (changes.activation != self->activations()) {
    // Connected anew since these changes were found: AccessKit knows only the window by now
    // and would abort the process over nodes it was never sent. The next frame sends all.
    return accesskit_tree_update_with_focus(kAccessWindowNode);
  }
  accesskit_tree_update* update = accesskit_tree_update_with_capacity_and_focus(changes.nodes.size(), changes.focus);
  for (const AccessNode& node : changes.nodes) {
    pushNode(update, node, self->title_, self->sentTexts_);
  }
  return update;
}

}  // namespace plum::detail
