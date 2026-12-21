// Dev mode: the Inspector lives in a flecs world of its own with its own UiSystem (design
// note, part B and decision D3), driven from the application's UiSystem through its dev hook:
// after each application update the Inspector's world is updated (while dev mode is on),
// after each draw it is drawn. Its native window shares the application's window system,
// renderer, settings store and screen-reader connection.
#include "plum/dev/dev_mode.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <variant>

#include "plum/ecs/components.hpp"
#include "plum/ecs/frames.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scene.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/ui_thread.hpp"
#include "plum/ecs/widgets.hpp"

namespace plum::dev {
namespace {

class Inspector final : public DevHooks {
 public:
  explicit Inspector(const DevToolsConfig& config) : config_(config) {}

  // The toggle key, pressed in the main window; and where the Inspector is a window inside
  // the page, which of the two worlds gets the frame's pointer and keys (part B, item 4 of
  // the design note): the Inspector takes the pointer while it is over it or while a press
  // that began on it is held, and the keys after a press on it, until a press elsewhere.
  // The application then sees the pointer away from everything, without buttons or wheel.
  UiInput beforeUpdate(UiSystem& /*ui*/, flecs::entity /*root*/, const UiInput& input) override {
    if (pressed(input.events)) {
      enabled_ = !enabled_;
    }
    devInput_ = {.seconds = input.seconds};
    if (!window_.is_valid() || !window_.has<InCanvasWindow>()) {
      holder_ = Holder::None;
      keysToInspector_ = false;
      return input;  // an OS window of its own (or none): the window system splits the input
    }
    const PointerState& pointer = input.pointer;
    const auto onInspector = [this](glm::vec2 at) { return pickTopmost(root_, at).is_valid(); };
    for (const PointerButtonEvent& change : buttonTransitions(pointer, wasDown_)) {
      if (change.down) {
        holder_ = onInspector(change.position) ? Holder::Inspector : Holder::Application;
        keysToInspector_ = holder_ == Holder::Inspector;
      }
    }
    bool secondary = false;  // a right click on the Inspector
    for (const glm::vec2 at : pointer.secondaryPresses) {
      secondary = onInspector(at);
      keysToInspector_ = secondary;
    }
    const bool over = pointer.inside && onInspector(pointer.position);
    const bool toInspector =
        holder_ == Holder::Inspector || (holder_ == Holder::None && over) || secondary;
    wasDown_ = pointer.primaryDown;
    if (!pointer.primaryDown) {
      holder_ = Holder::None;  // released (this frame's release went to the holder)
    }

    UiInput application = input;
    const PointerState away{.position = glm::vec2{-1.0e6F}};  // over nothing: no hover
    if (toInspector) {
      devInput_.pointer = pointer;
      application.pointer = away;
    } else {
      devInput_.pointer = away;
    }
    if (keysToInspector_) {
      devInput_.events = input.events;
      application.events = {};
    }
    return application;
  }

  void afterUpdate(UiSystem& ui, flecs::entity root, const UiInput& input, IRenderer& renderer) override {
    if (window_.is_valid() && pressed(windowEvents())) {  // in the Inspector's OS window
      enabled_ = !enabled_;
    }
    if (enabled_ && !window_.is_valid()) {
      open(ui, root.world());
    } else if (!enabled_ && window_.is_valid()) {
      close();
    }
    if (!window_.is_valid() && !closing_) {
      return;  // dev mode off: nothing runs
    }
    showCount(root.world());
    ui_->update(root_, devInput_, renderer);
    if (closeRequested_) {  // the Inspector window's close button, seen by that update
      closeRequested_ = false;
      enabled_ = false;
      close();
      ui_->update(root_, {.seconds = input.seconds}, renderer);  // closes the OS window now
    }
    closing_ = false;
    // The application's loop asks its own world when to draw next: pass the Inspector's
    // demands (its animations, caret, settings writes) on.
    const float in = UiSystem::nextFrameIn(*world_);
    if (std::isfinite(in)) {
      requestFrame(root.world(), in);
    }
  }

  void afterDraw(UiSystem& /*ui*/, flecs::entity /*root*/, IRenderer& renderer) override {
    if (window_.is_valid()) {
      ui_->draw(root_, renderer);
    }
  }

  void configure(const DevToolsConfig& config) { config_ = config; }
  void setEnabled(bool enabled) { enabled_ = enabled; }
  [[nodiscard]] bool enabled() const { return enabled_; }
  [[nodiscard]] flecs::entity window() const { return window_; }

 private:
  void close() {
    window_.destruct();  // its OS window closes in the Inspector's next update
    window_ = {};
    count_ = {};
    closing_ = true;
    holder_ = Holder::None;
    keysToInspector_ = false;
  }

  [[nodiscard]] bool pressed(std::span<const InputEvent> events) const {
    if (config_.toggleKey == Key::Unknown) {
      return false;
    }
    for (const InputEvent& event : events) {
      const auto* key = std::get_if<KeyEvent>(&event);
      if (key != nullptr && key->key == config_.toggleKey && key->action == KeyAction::Press) {
        return true;
      }
    }
    return false;
  }

  // The keys the Inspector's own OS window received (none where it is a window in the page:
  // the application's main window gets them).
  [[nodiscard]] std::span<const InputEvent> windowEvents() const {
    const IWindow* window = ui_->nativeWindow(window_);
    return window != nullptr ? window->inputEvents() : std::span<const InputEvent>{};
  }

  void open(UiSystem& ui, flecs::world app) {
    if (world_ == nullptr) {
      registerReflection(app);  // the Inspector reads and edits the application's fields by name
      world_ = std::make_unique<flecs::world>();
      ui_ = std::make_unique<UiSystem>(*world_, config_.clipboard);
      ui_->setWindowSystem(ui.windowSystem(), ui.mainWindow());
      ui_->setSettings(ui.settings());  // no main window key: the application saves that
      if (ui.accessibility() != nullptr) {
        ui_->setAccessibility(ui.accessibility(), AccessWindows::NativeOnly);
      }
      if (IWindow* main = ui.mainWindow(); main != nullptr) {
        setUiWakeup(*world_, [main] { main->wake(); });
      }
      shareAssets(app, *world_);
      // Where the Inspector is a window inside the page (no OS windows), it opens on the
      // highest layer in use in its world: the dev layer, above the application.
      root_ = world_->entity("plum-dev").set<Transform2D>({}).set<DrawOrder>({.layer = kDevLayer});
    }
    window_ = makeNativeWindow(*world_, {.title = "Inspector", .size = {360.0F, 240.0F}})
                  .set<Persist>({"plum-dev/inspector"});
    window_.observe<CloseRequested>([this](CloseRequested&) { closeRequested_ = true; });
    makeLabel(window_, "Inspector", 0.0F, ThemeColor::Text);
    count_ = makeLabel(window_, "", themeOf(*world_).smallTextSize, ThemeColor::TextDim);
    shownCount_ = std::numeric_limits<std::size_t>::max();
    makeLabel(window_, "F12 or closing this window turns dev mode off.", themeOf(*world_).smallTextSize,
              ThemeColor::TextDim)
        .ensure<TextVisual>()
        .wrap = true;
  }

  // How many scene entities the application has: the Inspector looks into its world.
  void showCount(flecs::world app) {
    if (!count_.is_alive()) {
      return;
    }
    const auto count = static_cast<std::size_t>(app.count<Transform2D>());
    if (count != shownCount_) {
      shownCount_ = count;
      count_.ensure<TextVisual>().text = "Application: " + std::to_string(count) + " scene entities";
      count_.modified<TextVisual>();
    }
  }

  // Who holds the primary button pressed (an in-page Inspector): the press's world keeps the
  // pointer until the release.
  enum class Holder : std::uint8_t { None, Application, Inspector };

  DevToolsConfig config_;
  UiInput devInput_{};  // the Inspector's share of this frame's input (beforeUpdate)
  Holder holder_{Holder::None};
  bool wasDown_{false};
  bool keysToInspector_{false};
  bool enabled_{false};
  bool closeRequested_{false};
  bool closing_{false};  // the window's entity is gone; one more update closes its OS window
  // The Inspector's world, made when dev mode is first turned on. The UiSystem goes before
  // the world it was made for.
  std::unique_ptr<flecs::world> world_;
  std::unique_ptr<UiSystem> ui_;
  flecs::entity root_;
  flecs::entity window_;
  flecs::entity count_;
  std::size_t shownCount_{0};
};

Inspector* inspectorOf(const UiSystem& ui) { return dynamic_cast<Inspector*>(ui.devHooks()); }

}  // namespace

void install(UiSystem& ui, const DevToolsConfig& config) {
  if (Inspector* inspector = inspectorOf(ui); inspector != nullptr) {
    inspector->configure(config);
    return;
  }
  ui.setDevHooks(std::make_unique<Inspector>(config));
}

void setEnabled(UiSystem& ui, bool enabled) {
  if (inspectorOf(ui) == nullptr) {
    install(ui);
  }
  inspectorOf(ui)->setEnabled(enabled);
}

bool isEnabled(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr && inspector->enabled();
}

flecs::entity inspectorWindow(const UiSystem& ui) {
  const Inspector* inspector = inspectorOf(ui);
  return inspector != nullptr ? inspector->window() : flecs::entity{};
}

}  // namespace plum::dev
