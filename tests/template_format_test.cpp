// Prototype for the template file format (decision D9, docs/design/dev-mode-and-templates.md):
// a template file is a small subset of C++. The same files (template_format/*.plum) are
// compiled here with #include and read at run time by a parser that knows only the
// reflection; both must make the same templates. Not an engine API: chunk 13 builds the
// real codec.
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "plum/ecs/accessibility.hpp"
#include "plum/ecs/animation.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/modal.hpp"
#include "plum/ecs/native_window.hpp"
#include "plum/ecs/persistence.hpp"
#include "plum/ecs/reflection.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"

namespace {

using namespace plum;
using ::testing::HasSubstr;

void recordOverride(flecs::entity entity, flecs::entity component, std::string field) {
  entity.ensure<TemplateOverrides>().fields.push_back({.component = component.id(), .field = std::move(field)});
  entity.modified<TemplateOverrides>();
}

// An entity of the nested instance: a part's path, or the instance itself for "".
flecs::entity partOrSelf(flecs::entity instance, std::string_view path) {
  const flecs::entity found = path.empty() ? instance : part(instance, path);
  if (!found.is_valid()) {
    throw std::runtime_error("no part '" + std::string{path} + "'");
  }
  return found;
}

// ---- The compiled way: what the names in a template file mean to the compiler --------------

namespace compiled {

template <class... Parts>
struct Node {
  std::string name;
  std::tuple<Parts...> parts;
};
template <class... Parts>
struct Use {
  std::string templ;
  std::string name;
  std::tuple<Parts...> parts;
};
template <auto Member>
struct MemberOf;
template <class C, class T, T C::* Member>
struct MemberOf<Member> {
  using Component = C;
  using Value = T;
};
template <auto Member>
struct With {
  std::string path;
  typename MemberOf<Member>::Value value;
};

template <class... Parts>
Node<std::remove_cvref_t<Parts>...> node(const char* name, Parts&&... parts) {
  return {name, {std::forward<Parts>(parts)...}};
}
template <class First, class... Parts>
  requires(!std::is_convertible_v<First, const char*>)
Node<std::remove_cvref_t<First>, std::remove_cvref_t<Parts>...> node(First&& first, Parts&&... parts) {
  return {"", {std::forward<First>(first), std::forward<Parts>(parts)...}};
}
template <class... Parts>
Use<std::remove_cvref_t<Parts>...> use(const char* templ, const char* name, Parts&&... parts) {
  return {templ, name, {std::forward<Parts>(parts)...}};
}
// The member's type is the parameter's, so literals and braces convert as in an initializer.
template <auto Member>
With<Member> with(const char* path, typename MemberOf<Member>::Value value) {
  return {path, std::move(value)};
}

template <class C>
void apply(flecs::entity entity, const C& component) {
  compose(entity, component);
}
template <auto Member>
void apply(flecs::entity instance, const With<Member>& with) {
  using C = MemberOf<Member>::Component;
  const flecs::entity target = partOrSelf(instance, with.path);
  C& component = target.get_mut<C>();
  component.*Member = with.value;
  target.modified<C>();
  const auto* base = reinterpret_cast<const char*>(&component);
  const auto offset = reinterpret_cast<const char*>(&(component.*Member)) - base;
  const flecs::entity type = target.world().component<C>();
  const EcsStruct& description = type.get<EcsStruct>();
  const auto* members = static_cast<const ecs_member_t*>(description.members.array);
  for (std::int32_t i = 0; i < description.members.count; ++i) {
    if (members[i].offset == offset) {
      recordOverride(target, type, members[i].name);
    }
  }
}
template <class... Parts>
void apply(flecs::entity parent, const Node<Parts...>& node);
template <class... Parts>
void apply(flecs::entity parent, const Use<Parts...>& use);

template <class... Parts>
void applyAll(flecs::entity entity, const std::tuple<Parts...>& parts) {
  std::apply([&](const Parts&... part) { (apply(entity, part), ...); }, parts);
}
template <class... Parts>
void apply(flecs::entity parent, const Node<Parts...>& node) {
  const flecs::entity child = spawn(parent);
  if (!node.name.empty()) {
    child.set_name(node.name.c_str());
  }
  applyAll(child, node.parts);
}
template <class... Parts>
void apply(flecs::entity parent, const Use<Parts...>& use) {
  flecs::world world = parent.world();
  const flecs::entity instance = instantiate(parent, findTemplate(world, use.templ));
  instance.set_name(use.name.c_str());
  applyAll(instance, use.parts);
}

template <class... Parts>
flecs::entity define(flecs::world& world, const Node<Parts...>& node) {
  const flecs::entity root = makeTemplate(world, node.name);
  applyAll(root, node.parts);
  return root;
}

void defineAll(flecs::world& world) {
  define(world,
#include "template_format/button.plum"
  );
  define(world,
#include "template_format/card.plum"
  );
}

}  // namespace compiled

// ---- The run-time way: a parser over the reflection ----------------------------------------

class Parser {
 public:
  Parser(flecs::world& world, std::string text) : world_{world}, text_{std::move(text)} {}

  flecs::entity define() {
    expectWord("node");
    expect("(");
    const flecs::entity root = makeTemplate(world_, string());
    rest(root);
    skip();
    if (at_ != text_.size()) {
      fail("text after the template");
    }
    return root;
  }

 private:
  [[noreturn]] void fail(const std::string& what) const {
    const auto line = 1 + std::count(text_.begin(), text_.begin() + static_cast<std::ptrdiff_t>(at_), '\n');
    throw std::runtime_error("line " + std::to_string(line) + ": " + what);
  }

  void skip() {
    while (at_ < text_.size()) {
      if (std::isspace(static_cast<unsigned char>(text_[at_])) != 0) {
        ++at_;
      } else if (text_.compare(at_, 2, "//") == 0) {
        at_ = std::min(text_.find('\n', at_), text_.size());
      } else if (text_.compare(at_, 2, "/*") == 0) {
        const std::size_t end = text_.find("*/", at_ + 2);
        at_ = end == std::string::npos ? text_.size() : end + 2;
      } else {
        return;
      }
    }
  }
  bool peek(std::string_view token) {
    skip();
    return text_.compare(at_, token.size(), token) == 0;
  }
  bool accept(std::string_view token) {
    if (!peek(token)) {
      return false;
    }
    at_ += token.size();
    return true;
  }
  void expect(std::string_view token) {
    if (!accept(token)) {
      fail("expected '" + std::string{token} + "'");
    }
  }
  // A name, qualified or not: LayoutAlign::Center. Empty when there is none.
  std::string word() {
    skip();
    const std::size_t start = at_;
    while (at_ < text_.size()) {
      const auto c = static_cast<unsigned char>(text_[at_]);
      if (std::isalpha(c) != 0 || c == '_' || (at_ > start && std::isdigit(c) != 0)) {
        ++at_;
      } else if (at_ > start && text_.compare(at_, 2, "::") == 0) {
        at_ += 2;
      } else {
        break;
      }
    }
    return text_.substr(start, at_ - start);
  }
  void expectWord(std::string_view wanted) {
    if (word() != wanted) {
      fail("expected '" + std::string{wanted} + "'");
    }
  }

  // Adjacent string literals, joined.
  std::string string() {
    if (!peek("\"")) {
      fail("expected a string");
    }
    std::string value;
    while (accept("\"")) {
      while (at_ < text_.size() && text_[at_] != '"') {
        if (text_[at_] == '\n') {
          fail("a string ends on its line");
        }
        value += text_[at_] == '\\' ? escape() : text_[at_++];
      }
      expect("\"");
    }
    return value;
  }
  char escape() {
    ++at_;
    const char c = at_ < text_.size() ? text_[at_++] : '\0';
    switch (c) {
      case 'n': return '\n';
      case 't': return '\t';
      case '"':
      case '\\': return c;
      case 'x': {
        const std::size_t start = at_;
        while (at_ < text_.size() && std::isxdigit(static_cast<unsigned char>(text_[at_])) != 0) {
          ++at_;
        }
        const long code = std::strtol(text_.substr(start, at_ - start).c_str(), nullptr, 16);
        if (at_ == start || code > 0xFF) {
          fail("bad \\x escape");
        }
        return static_cast<char>(code);
      }
      default: fail("unknown escape");
    }
  }

  flecs::entity componentNamed(const std::string& name) {
    for (const std::string& path : {name, "plum::" + name}) {
      if (const flecs::entity found = world_.lookup(path.c_str());
          found.is_valid() && componentRole(found) == ComponentRole::Editable) {
        return found;
      }
    }
    fail("no component '" + name + "'");
  }
  FieldInfo fieldNamed(flecs::entity type, const std::string& name) {
    for (const FieldInfo& field : fieldsOf(type)) {
      if (field.name == name) {
        return field;
      }
    }
    fail(std::string{type.name().c_str()} + " has no field '" + name + "'");
  }

  // The remaining arguments of node(...) or use(...), after the first one or two.
  void rest(flecs::entity entity) {
    while (!accept(")")) {
      expect(",");
      argument(entity);
    }
  }
  void argument(flecs::entity entity) {
    const std::string name = word();
    if (name == "node") {
      node(entity);
    } else if (name == "use") {
      use(entity);
    } else if (name == "with") {
      with(entity);
    } else {
      component(entity, componentNamed(name));
    }
  }
  void node(flecs::entity parent) {
    expect("(");
    const flecs::entity child = spawn(parent);
    if (peek("\"")) {
      child.set_name(string().c_str());
    } else {
      argument(child);
    }
    rest(child);
  }
  void use(flecs::entity parent) {
    expect("(");
    const std::string name = string();
    const flecs::entity templ = findTemplate(world_, name);
    if (!templ.is_valid()) {
      fail("no template '" + name + "'");
    }
    expect(",");
    const flecs::entity instance = instantiate(parent, templ);
    instance.set_name(string().c_str());
    rest(instance);
  }
  void with(flecs::entity instance) {
    expect("<");
    expect("&");
    const std::string member = word();
    const std::size_t split = member.rfind("::");
    if (split == std::string::npos) {
      fail("expected &Component::field");
    }
    const flecs::entity type = componentNamed(member.substr(0, split));
    const FieldInfo field = fieldNamed(type, member.substr(split + 2));
    expect(">");
    expect("(");
    const flecs::entity target = partOrSelf(instance, string());
    expect(",");
    write(target, type, field.name, value(field.type));
    expect(")");
    recordOverride(target, type, field.name);
  }
  void component(flecs::entity entity, flecs::entity type) {
    entity.add(type);
    expect("{");
    while (!accept("}")) {
      expect(".");
      const FieldInfo field = fieldNamed(type, word());
      expect("=");
      write(entity, type, field.name, value(field.type));
      if (!accept(",") && !peek("}")) {
        fail("expected ',' or '}'");
      }
    }
  }
  void write(flecs::entity entity, flecs::entity type, const std::string& field, const std::string& json) {
    if (!writeField(entity, type, field, json)) {
      fail("cannot write " + field + " = " + json);
    }
  }

  // A value of `type` as JSON, for writeField().
  std::string value(flecs::entity type) {
    if (const OptionalType* optional = type.try_get<OptionalType>()) {
      if (accept("std::nullopt")) {
        return "[]";
      }
      return "[" + value(world_.entity(optional->value)) + "]";
    }
    if (const EcsOpaque* opaque = type.try_get<EcsOpaque>()) {
      if (const EcsVector* list = world_.entity(opaque->as_type).try_get<EcsVector>()) {
        return listOf(world_.entity(list->type));
      }
      if (opaque->as_type == static_cast<flecs::entity_t>(flecs::String)) {
        return quoted(string());
      }
    }
    if (type.has<EcsEnum>()) {
      return enumerator(type);
    }
    if (type.has<EcsStruct>()) {
      return structure(type);
    }
    if (const EcsPrimitive* primitive = type.try_get<EcsPrimitive>();
        primitive != nullptr && primitive->kind != EcsEntity && primitive->kind != EcsId) {
      return primitive->kind == EcsBool ? boolean() : number();
    }
    fail(std::string{"values of type "} + type.path().c_str() + " cannot be written in a template");
  }

  static std::string quoted(const std::string& text) {
    std::string json = "\"";
    for (const char c : text) {
      switch (c) {
        case '"': json += "\\\""; break;
        case '\\': json += "\\\\"; break;
        case '\n': json += "\\n"; break;
        case '\t': json += "\\t"; break;
        default: json += c;
      }
    }
    return json + "\"";
  }
  std::string boolean() {
    const std::string name = word();
    if (name != "true" && name != "false") {
      fail("expected true or false");
    }
    return name;
  }
  std::string number() {
    skip();
    const char* start = text_.c_str() + at_;
    char* end = nullptr;
    std::strtod(start, &end);
    // strtod also takes "inf" and "nan", which are no C++ literals.
    if (end == start || std::isalpha(static_cast<unsigned char>(*start)) != 0) {
      fail("expected a number");
    }
    std::string digits{start, static_cast<const char*>(end)};
    at_ += digits.size();
    if (at_ < text_.size() && (text_[at_] == 'F' || text_[at_] == 'f' || text_[at_] == 'U')) {
      ++at_;
    }
    return digits;
  }
  std::string enumerator(flecs::entity type) {
    const std::string name = word();
    const std::size_t split = name.rfind("::");
    const std::string typeName = type.name().c_str();
    if (split == std::string::npos || !name.substr(0, split).ends_with(typeName) ||
        !type.lookup(name.substr(split + 2).c_str()).is_valid()) {
      fail("'" + name + "' is no " + typeName);
    }
    return "\"" + name.substr(split + 2) + "\"";
  }
  std::string listOf(flecs::entity element) {
    std::string json;
    expect("{");
    while (!accept("}")) {
      json += (json.empty() ? "" : ", ") + value(element);
      if (!accept(",") && !peek("}")) {
        fail("expected ',' or '}'");
      }
    }
    return "[" + json + "]";
  }
  std::string structure(flecs::entity type) {
    const std::string name = word();  // optional: glm::vec4{...} or {...}
    if (name.starts_with("SizeRule::")) {
      return sizeRule(name.substr(std::string_view{"SizeRule::"}.size()));
    }
    expect("{");
    const std::vector<FieldInfo> fields = fieldsOf(type);
    std::vector<std::string> values;
    std::string json;
    while (!accept("}")) {
      if (accept(".")) {
        const FieldInfo field = fieldNamed(type, word());
        expect("=");
        json += (json.empty() ? "" : ", ") + quoted(field.name) + ": " + value(field.type);
      } else {
        if (values.size() == fields.size()) {
          fail("too many values");
        }
        values.push_back(value(fields[values.size()].type));
      }
      if (!accept(",") && !peek("}")) {
        fail("expected ',' or '}'");
      }
    }
    if (std::string_view{type.path().c_str()}.starts_with("::glm::")) {
      if (values.empty()) {
        values.emplace_back("0");
      }
      if (values.size() == 1) {
        values.resize(fields.size(), values.front());  // glm::vec4{8}: every component
      } else if (values.size() != fields.size()) {
        fail("wrong number of values");
      }
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
      json += (json.empty() ? "" : ", ") + quoted(fields[i].name) + ": " + values[i];
    }
    return withDefaults(type, "{" + json + "}");
  }
  std::string sizeRule(const std::string& kind) {
    expect("(");
    std::string amount = "0";
    if (!peek(")")) {
      amount = number();
    } else if (kind == "grow") {
      amount = "1";
    }
    expect(")");
    const std::string name = kind == "fit"       ? "Fit"
                             : kind == "fixed"   ? "Fixed"
                             : kind == "grow"    ? "Grow"
                             : kind == "percent" ? "Percent"
                                                 : "";
    if (name.empty()) {
      fail("no SizeRule::" + kind);
    }
    return R"({"kind": ")" + name + R"(", "value": )" + amount + "}";
  }
  // The members a braced value leaves out have the type's defaults, as in C++ (not what
  // the field held before).
  std::string withDefaults(flecs::entity type, const std::string& json) {
    ecs_value_t made = ecs_value_new(world_, type.id());
    const bool parsed = ecs_ptr_from_json(world_, type.id(), made.ptr, json.c_str(), nullptr) != nullptr;
    char* text = parsed ? ecs_ptr_to_json(world_, type.id(), made.ptr) : nullptr;
    std::string whole = text != nullptr ? text : "";
    ecs_os_free(text);
    ecs_value_fini(world_, &made);
    if (!parsed) {
      fail("bad value " + json);
    }
    return whole;
  }

  flecs::world& world_;
  std::string text_;
  std::size_t at_{0};
};

// ---- Comparing -----------------------------------------------------------------------------

std::string fileText(const std::string& name) {
  std::ifstream file{PLUM_TEMPLATE_FORMAT_DIR "/" + name};
  return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

// Everything described on the entity and below it, as text.
void dump(flecs::entity entity, const std::string& indent, std::string& out) {
  std::vector<std::string> lines;
  entity.each([&](flecs::id id) {
    if (id.is_pair() || std::string_view{id.entity().path(".", "").c_str()}.starts_with("flecs.")) {
      return;
    }
    lines.push_back(indent + "  " + id.entity().path().c_str() + " " +
                    readField(entity, id.entity(), "").value_or("(tag)") + "\n");
  });
  std::ranges::sort(lines);
  out += indent + "[" + (entity.name().length() > 0 ? entity.name().c_str() : "") + "]\n";
  for (const std::string& line : lines) {
    out += line;
  }
  entity.children([&](flecs::entity child) { dump(child, indent + "  ", out); });
}
std::string dumpTemplates(flecs::world& world) {
  std::string out;
  for (const flecs::entity templ : templatesOf(world)) {
    dump(templ, "", out);
  }
  return out;
}

struct TemplateWorld {
  TemplateWorld() {
    registerReflection(world);
    registerTemplateComponents(world);
  }
  void parse(const std::string& text) { Parser{world, text}.define(); }
  std::string errorOf(const std::string& text) {
    try {
      parse(text);
    } catch (const std::runtime_error& error) {
      return error.what();
    }
    return "";
  }
  flecs::world world;
};

TEST(TemplateFormatTest, CompiledAndParsedFilesMakeTheSameTemplates) {
  TemplateWorld fromCompiler;
  compiled::defineAll(fromCompiler.world);
  TemplateWorld fromParser;
  fromParser.parse(fileText("button.plum"));
  fromParser.parse(fileText("card.plum"));

  const std::string expected = dumpTemplates(fromCompiler.world);
  EXPECT_EQ(dumpTemplates(fromParser.world), expected);

  // Not merely the same, but right.
  for (TemplateWorld* made : {&fromCompiler, &fromParser}) {
    const flecs::entity card = findTemplate(made->world, "Card");
    ASSERT_TRUE(card.is_valid());
    EXPECT_EQ(card.get<LayoutItem>().width, SizeRule::grow(2));
    EXPECT_EQ(card.get<LayoutItem>().maxSize, LayoutItem{}.maxSize);
    EXPECT_EQ(card.get<LayoutContainer>().columns.size(), 3U);
    EXPECT_EQ(part(card, "title").get<TextVisual>().text, "Quotes \" and\ttabs, \\ and \xC3\xBC, in two pieces");
    const flecs::entity save = card.lookup("save");
    ASSERT_TRUE(save.is_valid());
    EXPECT_EQ(templateOf(save), findTemplate(made->world, "Button"));
    EXPECT_EQ(part(save, "label").get<TextVisual>().text, "Save");
    EXPECT_EQ(save.get<LayoutContainer>().padding, glm::vec4(16, 8, 16, 8));
  }
}

TEST(TemplateFormatTest, OverridesInAFileKeepTheirValueWhenTheNestedTemplateChanges) {
  TemplateWorld made;
  made.parse(fileText("button.plum"));
  made.parse(fileText("card.plum"));
  const flecs::entity card = spawn(made.world.entity());
  const flecs::entity instance = instantiate(card, findTemplate(made.world, "Card"));
  syncTemplates(made.world);

  const flecs::entity label = part(findTemplate(made.world, "Button"), "label");
  ASSERT_TRUE(writeField<TextVisual>(label, "size", "20"));
  ASSERT_TRUE(writeField<TextVisual>(label, "wrap", "true"));
  syncTemplates(made.world);
  const flecs::entity inCard = part(findTemplate(made.world, "Card").lookup("save"), "label");
  EXPECT_EQ(inCard.get<TextVisual>().size, 14.0F) << "an override, though equal to the old value";
  EXPECT_TRUE(inCard.get<TextVisual>().wrap);
  EXPECT_TRUE(instance.is_alive());
}

TEST(TemplateFormatTest, TheParserRefusesWhatTheCompilerWouldAndOtherCode) {
  TemplateWorld made;
  EXPECT_THAT(made.errorOf("node(\"A\",\n  BoxVisual{.colour = {1}})"), HasSubstr("line 2: BoxVisual has no field"));
  EXPECT_THAT(made.errorOf("node(\"B\", LayoutContainer{.align = LayoutJustify::Center})"), HasSubstr("is no LayoutAlign"));
  EXPECT_THAT(made.errorOf("node(\"C\", LayoutContainer{.align = LayoutAlign::Middle})"), HasSubstr("is no LayoutAlign"));
  EXPECT_THAT(made.errorOf("node(\"D\", TextVisual{.size = \"big\"})"), HasSubstr("expected a number"));
  EXPECT_THAT(made.errorOf("node(\"E\", TextVisual{.size = 2 * 8})"), HasSubstr("expected ',' or '}'"));
  EXPECT_THAT(made.errorOf("node(\"F\", surface(ThemeColor::Raised))"), HasSubstr("no component 'surface'"));
  EXPECT_THAT(made.errorOf("node(\"G\", BoxVisual{.size = {1, 2, 3}})"), HasSubstr("too many values"));
  EXPECT_THAT(made.errorOf("node(\"H\", use(\"Missing\", \"x\"))"), HasSubstr("no template 'Missing'"));
}

// ---- Do the engine's components fit the format? --------------------------------------------

template <class... C>
void expectFits(flecs::world& world, std::vector<flecs::entity_t>& seen) {
  static_assert((std::is_aggregate_v<C> && ...), "designated initializers need aggregates");
  (seen.push_back(world.component<C>().id()), ...);
}

TEST(TemplateFormatTest, EveryEditableEngineComponentCanBeWrittenWithDesignatedInitializers) {
  TemplateWorld made;
  flecs::world& world = made.world;
  std::vector<flecs::entity_t> seen;
  expectFits<Transform2D, DrawOrder, StackingContext, ClipsChildren, Hidden, LayoutItem, LayoutContainer, Floating,
             ScrollContainer, BoxVisual, BorderVisual, GradientVisual, ShadowVisual, ImageVisual, TextVisual,
             PathVisual, PathThrough, PathImageVisual, ChainVisual, AtlasPageVisual, Theme, Themed,
             InteractiveColors, Interactive, TracksPointer, TakesWheel, StateFrom, Draggable, DropTarget, SnapPoint,
             SnapAnchor, Focusable, OutOfTabOrder, AcceptsText, KeepsFocus, NoFocusRing, FocusRingStyle,
             KeyboardShortcuts, TextField, NumberField, Checkbox, ToggleSwitch, RadioGroup, Slider, Dropdown,
             ColorPicker, ProgressBar, TreeView, Tabs, SplitPane, DockSpace, ResizeHandle, ReorderableChildren,
             ContextMenu, Tooltip, Modal, NativeWindow, Accessible, Persist, Animated, Part>(world, seen);

  world.query_builder<const Reflection>().build().each([&](flecs::entity type, const Reflection& reflection) {
    if (reflection.role != ComponentRole::Editable && reflection.role != ComponentRole::Value) {
      return;
    }
    if (reflection.role == ComponentRole::Editable) {
      EXPECT_TRUE(std::ranges::contains(seen, type.id())) << type.path() << " is not in this test's list";
    }
    // Designators must follow the declaration order: the described order is that order.
    if (const EcsStruct* description = type.try_get<EcsStruct>()) {
      const auto* members = static_cast<const ecs_member_t*>(description->members.array);
      for (std::int32_t i = 1; i < description->members.count; ++i) {
        EXPECT_LT(members[i - 1].offset, members[i].offset) << type.path() << "." << members[i].name;
      }
    }
  });
}

}  // namespace
