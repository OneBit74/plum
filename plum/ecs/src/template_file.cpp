// SPDX-License-Identifier: MPL-2.0
// Reading template files and building templates from them: see template_file.hpp.
#include "plum/ecs/template_file.hpp"
#include "plum/ecs/template_groups.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <system_error>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/reflection.hpp"
#include "entity_tree_walk.hpp"
#include "template_nodes.hpp"
#include "template_source.hpp"
#include "template_types.hpp"
#include "template_versions.hpp"
#include "templates_detail.hpp"
#include "value_json.hpp"

namespace plum {

namespace detail {

void TemplateBuilder::fail(std::string message) {
  if (!failed_) {
    failed_ = true;
    error_ = {.line = line_, .message = std::move(message)};
  }
}

std::string TemplateBuilder::nameToMake(const std::string& name) {
  if (name.empty()) {
    fail("a template needs a name");
    return {};
  }
  if (!replaces_.is_valid()) {
    return name;
  }
  if (name != replaces_.name().c_str()) {
    fail("the template is named '" + std::string{replaces_.name().c_str()} + "', not '" + name +
         "' (a running application keeps its name)");
    return {};
  }
  if (templateGroupOf(replaces_).is_valid() == groups_.empty()) {
    fail(groups_.empty() ? "a template group's version cannot become a regular template while the application runs"
                         : "a regular template cannot become a template group's version while the application runs");
    return {};
  }
  return name + "__update";
}

bool TemplateBuilder::findGroups(const std::string& name) {
  for (const std::string& group : groups_) {
    if (group.empty()) {
      fail("a template group needs a name");
      return false;
    }
    flecs::entity found = findTemplateGroup(world_, group);
    if (const flecs::entity there = findGroupTemplate(found, name); there.is_valid() && there != replaces_) {
      fail(std::string{"the template group '"}.append(group).append("' has a version of '").append(name).append("'"));
      return false;
    }
    if (!found.is_valid()) {
      found = makeTemplateGroup(world_, group);
      madeGroups_.push_back(found);
    }
    if (!std::ranges::contains(found_, found)) {
      found_.push_back(found);
    }
  }
  return true;
}

flecs::entity TemplateBuilder::groupToMakeIn() const {
  return replaces_.is_valid() || found_.empty() ? flecs::entity{} : found_.front();
}

void TemplateBuilder::setGroups() {
  if (root_.is_valid() && (found_.size() > 1 || (replaces_.is_valid() && !found_.empty()))) {
    InTemplateGroups in;
    std::ranges::transform(found_, std::back_inserter(in.groups), [](flecs::entity group) { return group.id(); });
    root_.set<InTemplateGroups>(std::move(in));
  }
}

void TemplateBuilder::groupsAt(flecs::entity entity) {
  if (entity != root_) {
    fail("groups() belongs to the template, not to an entity in it");
  }
}

flecs::entity TemplateBuilder::root(const std::string& name) {
  if (const std::string made = nameToMake(name); !made.empty() && findGroups(name)) {
    const IntoTemplateGroup into{groupToMakeIn()};
    root_ = makeTemplate(world_, made);
    if (!root_.is_valid()) {
      fail("a template named '" + name + "' exists");
    }
    setGroups();
  }
  return root_;
}

flecs::entity TemplateBuilder::variant(const std::string& name, const std::string& base) {
  const std::string made = nameToMake(name);
  if (made.empty()) {
    return {};
  }
  const flecs::entity source = findTemplate(world_, base);
  if (!source.is_valid()) {
    fail("no template '" + base + "'");
    return {};
  }
  if (replaces_.is_valid() && templateUses(source, replaces_)) {
    fail("the template would be based on itself");
    return {};
  }
  if (!findGroups(name)) {
    return {};
  }
  const IntoTemplateGroup into{groupToMakeIn()};
  root_ = makeVariant(world_, made, source);
  if (!root_.is_valid()) {
    fail("a template named '" + name + "' exists");
  }
  setGroups();
  return root_;
}

void TemplateBuilder::without(flecs::entity instance, const std::string& path) {
  if (failed_) {
    return;
  }
  if (path.empty()) {
    fail("without(\"\") names no part");
    return;
  }
  const flecs::entity found = at(instance, path);
  if (failed_) {
    return;
  }
  if (const flecs::entity node = nodeOf(found); !node.is_valid() || node.has<Template>()) {
    fail("the part '" + path + "' is not from the template: leave it out of the file");
    return;
  }
  found.destruct();
}

void TemplateBuilder::without(flecs::entity instance, const std::string& path, flecs::entity component) {
  if (failed_) {
    return;
  }
  const flecs::entity found = at(instance, path);
  if (!failed_ && hasComponent(found, component)) {
    found.remove(component);
  }
}

TemplateBuilder::Place TemplateBuilder::before(flecs::entity instance, const std::string& path) {
  if (failed_) {
    return {};
  }
  if (path.empty()) {
    fail("before(\"\") names no part");
    return {};
  }
  const flecs::entity sibling = at(instance, path);
  if (failed_) {
    return {};
  }
  const flecs::entity parent = sibling.parent();
  parent.add(flecs::OrderedChildren);  // what is made next comes last
  return {.parent = parent, .sibling = sibling, .count = childrenOf(parent).size()};
}

void TemplateBuilder::place(const Place& place) {
  if (failed_) {
    return;
  }
  std::vector<flecs::entity> children = childrenOf(place.parent);
  const auto added = children.begin() + static_cast<std::ptrdiff_t>(place.count);
  std::rotate(std::ranges::find(children, place.sibling), added, children.end());
  std::vector<flecs::entity_t> order;
  std::ranges::transform(children, std::back_inserter(order), [](flecs::entity e) { return e.id(); });
  ecs_set_child_order(world_, place.parent, order.data(), static_cast<std::int32_t>(order.size()));
}

void TemplateBuilder::move(flecs::entity instance, const std::string& path, const std::string& parent) {
  const flecs::entity moved = failed_ ? flecs::entity{} : at(instance, path);
  const flecs::entity into = failed_ ? flecs::entity{} : at(instance, parent);
  if (!failed_) {
    moveInto(path, moved, into, {});
  }
}

void TemplateBuilder::moveBefore(flecs::entity instance, const std::string& path, const std::string& sibling) {
  if (!failed_ && sibling.empty()) {
    fail("moveBefore(\"" + path + "\", \"\") names no part to stand before");
  }
  const flecs::entity moved = failed_ ? flecs::entity{} : at(instance, path);
  const flecs::entity next = failed_ ? flecs::entity{} : at(instance, sibling);
  if (!failed_) {
    moveInto(path, moved, next.parent(), next);
  }
}

void TemplateBuilder::moveInto(const std::string& path, flecs::entity entity, flecs::entity parent, flecs::entity next) {
  if (path.empty()) {
    fail("move(\"\") names no part");
    return;
  }
  if (const flecs::entity node = nodeOf(entity); !node.is_valid() || node.has<Template>()) {
    fail("the part '" + path + "' is not from the template: write it where it belongs");
    return;
  }
  if (entity == next) {
    fail("the part '" + path + "' cannot stand before itself");
    return;
  }
  if (isWithin(parent, entity)) {
    const Part* into = parent.try_get<Part>();
    fail("the part '" + path + "' cannot go into itself" +
         (parent != entity && into != nullptr ? " ('" + into->name + "' is inside of it)" : ""));
    return;
  }
  if (const flecs::entity holding = instanceHolding(entity); holding.is_valid() && !canHoldPartsOf(parent, holding)) {
    fail("the part '" + path + "' belongs to an instance of '" + templateOf(entity).name().c_str() + "' and cannot leave it");
    return;
  }
  putInto(entity, parent, next);
  recordPlace(entity);
}

flecs::entity TemplateBuilder::node(flecs::entity parent, const std::string& part) {
  const flecs::entity made = spawn(parent).add(flecs::OrderedChildren);
  if (!part.empty()) {
    made.set<Part>({part});
  }
  return made;
}

flecs::entity TemplateBuilder::use(flecs::entity parent, const std::string& templ, const std::string& part) {
  const flecs::entity source = findTemplate(world_, templ);
  if (!source.is_valid()) {
    fail("no template '" + templ + "'");
    return {};
  }
  if (replaces_.is_valid() && templateUses(source, replaces_)) {
    fail("the template would contain itself");
    return {};
  }
  const flecs::entity made = instantiate(parent, source);
  if (!made.is_valid()) {
    fail("the template would contain itself");
  } else if (!part.empty()) {
    made.set<Part>({part});
  }
  return made;
}

flecs::entity TemplateBuilder::at(flecs::entity instance, const std::string& path) {
  const flecs::entity found = path.empty() ? instance : part(instance, path);
  if (!found.is_valid()) {
    fail("no part '" + path + "'");
  }
  return found;
}

bool TemplateBuilder::hasComponent(flecs::entity entity, flecs::entity component) {
  if (failed_) {
    return false;
  }
  if (!entity.has(component)) {
    fail("the entity has no " + cppName(component));
    return false;
  }
  return true;
}

void TemplateBuilder::ownField(flecs::entity entity, flecs::entity component, std::size_t offset) {
  const InstanceOf* of = entity.try_get<InstanceOf>();
  const EcsStruct* description = component.try_get<EcsStruct>();
  if (of == nullptr || description == nullptr || !world_.entity(of->node).has(component)) {
    return;
  }
  const auto* members = static_cast<const ecs_member_t*>(description->members.array);
  for (std::int32_t i = 0; i < description->members.count; ++i) {
    if (static_cast<std::size_t>(members[i].offset) != offset) {
      continue;
    }
    OverriddenField field{.component = component.id(), .field = members[i].name};
    std::vector<OverriddenField>& fields = entity.ensure<TemplateOverrides>().fields;
    if (!std::ranges::contains(fields, field)) {
      fields.push_back(std::move(field));
    }
    entity.modified<TemplateOverrides>();
    return;
  }
}

void TemplateBuilder::link(flecs::entity entity, flecs::entity component, std::size_t offset, bool list,
                           std::vector<std::string> paths) {
  links_.push_back({entity, component, offset, list, std::move(paths), line_});
}

std::expected<flecs::entity, TemplateFileError> TemplateBuilder::finish() {
  for (const Link& link : links_) {
    if (failed_) {
      break;
    }
    if (!link.entity.is_alive()) {
      continue;  // left out again, by without()
    }
    line_ = link.line;
    std::vector<flecs::entity> targets;
    for (const std::string& path : link.paths) {
      targets.push_back(at(root_, path));
    }
    if (failed_) {
      break;
    }
    char* component = static_cast<char*>(ecs_get_mut_id(world_, link.entity, link.component));
    if (link.list) {
      *reinterpret_cast<std::vector<flecs::entity>*>(component + link.offset) = targets;
    } else {
      *reinterpret_cast<flecs::entity*>(component + link.offset) = targets.front();
    }
    link.entity.modified(link.component);
    ownField(link.entity, link.component, link.offset);
  }
  if (failed_) {
    if (root_.is_valid()) {
      dropTemplate(root_);
    }
    for (const flecs::entity group : madeGroups_) {
      group.destruct();
    }
    return std::unexpected{error_};
  }
  return root_;
}

}  // namespace detail

namespace {

using detail::cppName;
using detail::ScratchValue;
using detail::SourceNode;
using Role = detail::SourceNode::Role;

// What a file says, checked against the reflection but not yet against the templates and
// parts it names. Building from it cannot fail halfway through a value.
struct Item {
  enum class Kind : std::uint8_t { Node,
                                   Use,
                                   Variant,
                                   At,
                                   Component,
                                   With,
                                   Without,
                                   Before,
                                   Move,
                                   MoveBefore,
                                   Link,
                                   Groups };
  Kind kind{Kind::Node};
  int line{0};
  std::string name;  // node: part, use: template, variant: its own; else a path
  std::string part;  // use; variant: its base; move: the new parent, or the next sibling
  flecs::entity component{};  // component, with, link; without: none for a whole part
  std::size_t offset{0};  // with, link
  bool list{false};       // link
  std::shared_ptr<ScratchValue> value{};  // component, with; none for tags
  std::vector<std::string> paths;  // link; groups: their names
  std::vector<Item> items;
};

struct Field {
  std::string name;
  flecs::entity type;
  std::size_t offset{0};
  std::size_t index{0};
};

// ASCII only, whatever the locale: bytes of UTF-8 text are none of these.
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }

struct ParseError {
  TemplateFileError error;
};

// Recursive descent over the text. Errors are thrown inside and end in readTemplate().
class Parser {
 public:
  /// `source`: gets a part, the template with the places of what it says.
  Parser(const flecs::world& world, std::string_view text, SourceNode* source = nullptr)
      : world_{world}, text_{text}, into_{source} {}

  Item file() {
    version();
    Item root;
    recorded(Role::Child, [&](SourceNode& node) { root = template_(node); });
    skip();
    if (at_ != text_.size()) {
      fail("text after the template");
    }
    return root;
  }

 private:
  Item template_(SourceNode& node) {
    skip();
    const int line = lineHere();
    const std::string start = word();
    if (start != "node" && start != "variant") {
      fail("a template file starts with node( or variant(");
    }
    Item root;
    root.line = line;
    node.head = start;
    expect("(");
    opened(false);
    root.name = argument("name");
    if (start == "variant") {
      root.kind = Item::Kind::Variant;
      expect(",");
      root.part = argument("part");
    }
    items(root);
    return root;
  }

  // --- Places in the text, only when somebody asked for them ---

  // Runs parse(node); what it takes from the text is the node, a part of the one around it.
  template <class F>
  void recorded(Role role, const F& parse) {
    SourceNode node;
    if (into_ == nullptr) {
      parse(node);
      return;
    }
    skip();
    node.role = role;
    node.begin = at_;
    SourceNode* const outer = std::exchange(into_, &node);
    parse(node);
    into_ = outer;
    node.end = at_ == skippedTo_ ? tokenEnd_ : at_;
    if (node.says.empty()) {
      sum(node);
    }
    outer->parts.push_back(std::move(node));
  }
  // After the bracket around the parts of the node being recorded.
  void opened(bool braces) {
    if (into_ != nullptr) {
      into_->open = at_;
      into_->braces = braces;
    }
  }
  void placesCount() {
    if (into_ != nullptr) {
      into_->fixedCount = true;
    }
  }
  // What an item says, from its parts: attributes in any order, children in theirs.
  static void sum(SourceNode& node) {
    std::vector<std::string> attributes;
    std::string children;
    std::string name;
    for (const SourceNode& part : node.parts) {
      if (part.role == Role::Child || part.role == Role::Element) {
        children += part.says + "\x1F";
      } else if (node.role == Role::Child && part.key == "name") {
        name = part.says;
      } else {
        attributes.push_back(part.key + "=" + part.says);
      }
    }
    std::ranges::sort(attributes);
    node.body = node.head + node.key + "\x1E";
    for (const std::string& attribute : attributes) {
      node.body += attribute + "\x1F";
    }
    node.body += "\x1E" + children + "\x1D";
    node.says = name + "\x1E" + node.body;
  }
  // A string every call of its kind has at this place.
  std::string argument(const char* key, Role role = Role::Fixed) {
    std::string value;
    recorded(role, [&](SourceNode& node) {
      value = string();
      node.key = key;
      node.says = value + "\x1C";
    });
    if (into_ != nullptr && std::string_view{key} == "name") {
      into_->name = value;
    }
    return value;
  }

  [[nodiscard]] int lineHere() const {
    return 1 + static_cast<int>(std::ranges::count(text_.substr(0, at_), '\n'));
  }
  [[noreturn]] void fail(std::string message) const {
    throw ParseError{{.line = lineHere(), .message = std::move(message)}};
  }

  // The optional first line: "// PLUM template 1".
  void version() {
    const std::string_view header{detail::kTemplateFileHeader};
    if (!text_.starts_with(header)) {
      return;
    }
    int number = 0;
    std::from_chars(text_.data() + header.size(), text_.data() + text_.size(), number);
    if (number < 1 || number > detail::kTemplateFileVersion) {
      fail("template file version " + std::to_string(number) + " is not known to this engine");
    }
  }

  // --- Tokens ---

  void skip() {
    if (at_ != skippedTo_) {
      tokenEnd_ = at_;
    }
    while (at_ < text_.size()) {
      if (isSpace(text_[at_])) {
        ++at_;
      } else if (text_.substr(at_, 2) == "//") {
        at_ = std::min(text_.find('\n', at_), text_.size());
      } else if (text_.substr(at_, 2) == "/*") {
        const std::size_t end = text_.find("*/", at_ + 2);
        if (end == std::string_view::npos) {
          fail("a comment without end");
        }
        at_ = end + 2;
      } else {
        break;
      }
    }
    skippedTo_ = at_;
  }
  bool peek(std::string_view token) {
    skip();
    return text_.substr(at_, token.size()) == token;
  }
  bool accept(std::string_view token) {
    const bool there = peek(token);
    at_ += there ? token.size() : 0;
    return there;
  }
  void expect(std::string_view token) {
    if (!accept(token)) {
      fail("expected '" + std::string{token} + "'");
    }
  }
  // A name, qualified or not (LayoutAlign::Center); empty when there is none.
  std::string word() {
    skip();
    const std::size_t start = at_;
    while (at_ < text_.size()) {
      if (isLetter(text_[at_]) || (at_ > start && isDigit(text_[at_]))) {
        ++at_;
      } else if (at_ > start && text_.substr(at_, 2) == "::") {
        at_ += 2;
      } else {
        break;
      }
    }
    std::string name{text_.substr(start, at_ - start)};
    return name.starts_with("plum::") ? name.substr(6) : name;
  }
  // Between the elements of a braced list: a comma, or the end next.
  void separator() {
    if (!accept(",") && !peek("}")) {
      fail("expected ',' or '}'");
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
          fail("a string must end on its line");
        }
        value += text_[at_] == '\\' ? escape() : text_[at_++];
      }
      if (at_ == text_.size()) {
        fail("a string without end");
      }
      ++at_;
    }
    if (value.find('\0') != std::string::npos) {
      fail("a string cannot hold a zero byte");
    }
    return value;
  }
  char escape() {
    ++at_;
    const char c = at_ < text_.size() ? text_[at_] : '\0';
    const bool hex = c == 'x';
    if (hex || (c >= '0' && c <= '7')) {
      at_ += hex ? 1 : 0;
      unsigned code = 0;
      const char* start = text_.data() + at_;
      const char* limit = hex ? text_.data() + text_.size() : start + std::min<std::size_t>(3, text_.size() - at_);
      const auto [end, error] = std::from_chars(start, limit, code, hex ? 16 : 8);
      if (error != std::errc{} || code > 0xFF) {
        fail("bad escape in a string");
      }
      at_ += static_cast<std::size_t>(end - start);
      return static_cast<char>(code);
    }
    ++at_;
    switch (c) {
      case 'n': return '\n';
      case 't': return '\t';
      case 'r': return '\r';
      case '"':
      case '\'':
      case '\\': return c;
      default: fail("unknown escape in a string");
    }
  }

  // --- Structure ---

  flecs::entity componentNamed(const std::string& name) {
    if (!name.empty()) {
      for (const std::string& path : {"plum::" + name, name}) {
        if (const flecs::entity found = world_.lookup(path.c_str());
            found.is_valid() && detail::isFileComponent(found)) {
          return found;
        }
      }
    }
    fail(name.empty() ? "expected a component, node, use, at, with, move or link" : "no component '" + name + "'");
  }
  Field fieldNamed(flecs::entity type, const std::string& name) {
    if (const EcsStruct* description = type.try_get<EcsStruct>()) {
      const auto* members = static_cast<const ecs_member_t*>(description->members.array);
      for (std::int32_t i = 0; i < description->members.count; ++i) {
        if (name == members[i].name) {
          return {.name = name,
                  .type = world_.entity(members[i].type),
                  .offset = static_cast<std::size_t>(members[i].offset),
                  .index = static_cast<std::size_t>(i)};
        }
      }
    }
    fail(cppName(type) + " has no field '" + name + "'");
  }
  // <&Component::field>
  Field memberArgument(flecs::entity& component) {
    expect("<");
    expect("&");
    const std::string member = word();
    const std::size_t split = member.rfind("::");
    if (split == std::string::npos) {
      fail("expected &Component::field");
    }
    component = componentNamed(member.substr(0, split));
    Field field = fieldNamed(component, member.substr(split + 2));
    expect(">");
    return field;
  }

  static bool isMove(const Item& item) { return item.kind == Item::Kind::Move || item.kind == Item::Kind::MoveBefore; }
  [[nodiscard]] bool isPartName(flecs::entity component) const { return component == world_.component<Part>(); }
  // An attribute that means something else in another place.
  static void inOrder(SourceNode& node) {
    node.role = Role::Child;
    node.head = node.key;
    node.name = node.key;
  }

  // The rest of a call's arguments and its ')', after a first argument.
  void items(Item& into) {
    while (!accept(")")) {
      expect(",");
      into.items.push_back(item(into));
    }
  }
  Item item(const Item& in) {
    Item made;
    recorded(Role::Attribute, [&](SourceNode& node) { made = item(in, node); });
    return made;
  }
  Item item(const Item& in, SourceNode& node) {
    skip();
    Item made;
    made.line = lineHere();
    const std::string name = word();
    if (name == "node") {
      node.role = Role::Child;
      node.head = name;
      expect("(");
      opened(false);
      if (peek("\"")) {
        made.name = argument("name");
      } else if (peek(")")) {
        // node(): nothing on it
      } else {
        made.items.push_back(item(made));
      }
      items(made);
    } else if (name == "use") {
      made.kind = Item::Kind::Use;
      node.role = Role::Child;
      expect("(");
      opened(false);
      made.name = argument("template");
      node.head = "use " + made.name;
      expect(",");
      made.part = argument("name");
      items(made);
    } else if (name == "at") {
      made.kind = Item::Kind::At;
      expect("(");
      opened(false);
      made.name = argument("path");
      node.key = "at " + made.name;
      items(made);
    } else if (name == "before") {
      made.kind = Item::Kind::Before;
      node.role = Role::Child;
      expect("(");
      opened(false);
      made.name = argument("path");
      node.head = "before " + made.name;
      items(made);
      if (made.items.empty() || !std::ranges::all_of(made.items, [](const Item& child) {
            return child.kind == Item::Kind::Node || child.kind == Item::Kind::Use;
          })) {
        fail("before() takes node() and use()");
      }
    } else if (name == "move" || name == "moveBefore") {
      made.kind = name == "move" ? Item::Kind::Move : Item::Kind::MoveBefore;
      node.role = Role::Child;  // what is done before and after it matters
      expect("(");
      made.name = argument("path");
      node.head = "move " + made.name;  // with either word: one is replaced by the other
      node.name = node.head;
      expect(",");
      made.part = argument("to");
      expect(")");
    } else if (name == "without") {
      made.kind = Item::Kind::Without;
      if (accept("<")) {
        made.component = componentNamed(word());
        expect(">");
      }
      expect("(");
      made.name = string();
      expect(")");
      node.key = "without " + (made.component.is_valid() ? cppName(made.component) : "") + " " + made.name;
      // Behind a move it may be what the part was in, and a name is of use until it goes.
      if (made.component.is_valid() ? isPartName(made.component) : std::ranges::any_of(in.items, isMove)) {
        inOrder(node);
      }
    } else if (name == "with") {
      made.kind = Item::Kind::With;
      const Field field = memberArgument(made.component);
      made.offset = field.offset;
      expect("(");
      opened(false);
      made.name = argument("path");
      node.key = "with " + cppName(made.component) + " " + field.name + " " + made.name;
      expect(",");
      made.value = std::make_shared<ScratchValue>(world_, field.type);
      value(field.type, made.value->get(), false, Role::Fixed);
      expect(")");
      if (isPartName(made.component)) {
        inOrder(node);  // the paths before it have the old name
      }
    } else if (name == "groups") {
      made.kind = Item::Kind::Groups;
      node.key = name;
      if (std::ranges::any_of(in.items, [](const Item& other) { return other.kind == Item::Kind::Groups; })) {
        fail("groups() twice on one template");
      }
      expect("(");
      opened(false);
      made.paths.push_back(argument("", Role::Element));
      while (!accept(")")) {
        expect(",");
        made.paths.push_back(argument("", Role::Element));
      }
    } else if (name == "link") {
      made.kind = Item::Kind::Link;
      const Field field = memberArgument(made.component);
      made.offset = field.offset;
      if (!detail::isEntityField(field.type, made.list)) {
        fail(field.name + " refers to no entity");
      }
      expect("(");
      opened(false);
      node.key = "link " + cppName(made.component) + " " + field.name;
      node.fixedCount = !made.list;
      while (!accept(")")) {
        if (!made.paths.empty()) {
          expect(",");
        }
        made.paths.push_back(argument("", Role::Element));
      }
      if (!made.list && made.paths.size() != 1) {
        fail(field.name + " refers to one entity");
      }
    } else {
      made.kind = Item::Kind::Component;
      made.component = componentNamed(name);
      for (const Item& other : in.items) {
        if (other.kind == Item::Kind::Component && other.component == made.component) {
          fail(name + " twice on one entity");
        }
      }
      expect("{");
      node.key = "component " + cppName(made.component);
      if (made.component.has<EcsStruct>()) {
        opened(true);
        made.value = std::make_shared<ScratchValue>(world_, made.component);
        fields(made.component, made.value->get());
        if (into_ != nullptr) {
          node.says = detail::spelledValue(world_, made.component, made.value->get());
        }
      } else {
        expect("}");  // a tag
      }
    }
    return made;
  }

  // --- Values, written to `into`, a value of the type ---
  // Not through flecs' JSON, which does not carry every number and string.

  // The designated initializers of a struct and its '}'. `into` holds the defaults.
  void fields(flecs::entity type, void* into) {
    std::optional<std::size_t> last;
    while (!accept("}")) {
      recorded(Role::Field, [&](SourceNode& node) {
        if (!accept(".")) {
          fail("fields are written by name: .field = value");
        }
        const Field field = fieldNamed(type, word());
        if (last && field.index <= *last) {
          fail(cppName(type) + "::" + field.name + " is out of order (fields follow the declaration)");
        }
        last = field.index;
        expect("=");
        char* const place = static_cast<char*>(into) + field.offset;
        const std::string standard = into_ != nullptr ? detail::spelledValue(world_, field.type, place) : "";
        value(field.type, place);
        if (into_ != nullptr) {
          node.key = field.name;
          node.order = field.index;
          node.says = node.parts.front().says;
          node.isDefault = node.says == standard;
        }
      });
      separator();
    }
  }

  // `named`: a struct needs its type's name before the brace (as C++ does in an optional
  // and in a std::array).
  void value(flecs::entity type, void* into, bool named = false, Role role = Role::Element) {
    recorded(role, [&](SourceNode& node) {
      valueInto(type, into, named);
      if (into_ != nullptr) {
        node.key = role == Role::Fixed ? "value" : "";
        node.says = detail::spelledValue(world_, type, into);
      }
    });
  }
  void valueInto(flecs::entity type, void* into, bool named) {
    if (bool list = false; detail::isEntityField(type, list)) {
      fail("references to entities are written link<&Component::field>(\"part\")");
    }
    if (const OptionalType* optional = type.try_get<OptionalType>()) {
      const EcsOpaque& opaque = type.get<EcsOpaque>();
      opaque.resize(into, 0);
      if (accept("std::nullopt")) {
        return;
      }
      if (const std::size_t start = at_; accept("{")) {
        if (accept("}")) {
          return;
        }
        at_ = start;
      }
      valueInto(world_.entity(optional->value), opaque.ensure_element(into, 0), true);
      return;
    }
    if (const EcsArray* array = type.try_get<EcsArray>()) {
      const flecs::entity of = world_.entity(array->type);
      const auto size = static_cast<std::size_t>(ecs_get_type_info(world_, of)->size);
      const auto count = static_cast<std::size_t>(array->count);
      placesCount();
      const std::size_t found = list([&](std::size_t i) {
        if (i == count) {
          fail("expected " + std::to_string(count) + " values");
        }
        value(of, static_cast<char*>(into) + (i * size), true);
      });
      if (found != count) {
        fail("expected " + std::to_string(count) + " values");
      }
      return;
    }
    if (const EcsOpaque* opaque = type.try_get<EcsOpaque>()) {
      if (type == world_.component<std::string>()) {
        *static_cast<std::string*>(into) = string();
        return;
      }
      if (const EcsVector* vector = world_.entity(opaque->as_type).try_get<EcsVector>()) {
        opaque->resize(into, 0);
        list([&](std::size_t i) { value(world_.entity(vector->type), opaque->ensure_element(into, i)); });
        return;
      }
    }
    if (type.has<EcsEnum>()) {
      enumerator(type, into);
    } else if (type.has<EcsStruct>()) {
      structure(type, into, named);
    } else if (const EcsPrimitive* primitive = type.try_get<EcsPrimitive>()) {
      scalar(type, primitive->kind, into);
    } else {
      unsupported(type);
    }
  }
  [[noreturn]] void unsupported(flecs::entity type) const {
    fail("values of type " + cppName(type) + " cannot be written in a template file");
  }

  // {a, b, c}: calls `element(index)` at each; returns their number.
  template <class F>
  std::size_t list(const F& element) {
    std::size_t found = 0;
    expect("{");
    opened(true);
    while (!accept("}")) {
      element(found++);
      separator();
    }
    return found;
  }

  void enumerator(flecs::entity type, void* into) {
    const std::string name = word();
    const std::string prefix = cppName(type) + "::";
    const std::string constant = name.starts_with(prefix) ? name.substr(prefix.size()) : "";
    if (constant.empty() || !type.lookup(constant.c_str()).is_valid() ||
        !detail::valueFromJson(world_, type, into, "\"" + constant + "\"")) {
      fail("'" + name + "' is no " + cppName(type));
    }
  }

  void structure(flecs::entity type, void* into, bool named) {
    const std::string name = word();
    if (type == world_.component<SizeRule>() && name.starts_with("SizeRule::")) {
      *static_cast<SizeRule*>(into) = sizeRule(name.substr(10));
      return;
    }
    const std::string own = cppName(type);
    if (name.empty() ? named : name != own && !(name == "CornerRadii" && own == "glm::vec4")) {
      fail("expected " + own + "{...}");
    }
    if (!detail::isVector(type)) {
      expect("{");
      opened(true);
      // The members left out have the type's defaults, as in C++, not those of the
      // component the value is in.
      ScratchValue{world_, type}.copyTo(into);
      fields(type, into);
      return;
    }
    const EcsStruct& description = type.get<EcsStruct>();
    const auto* members = static_cast<const ecs_member_t*>(description.members.array);
    const auto count = static_cast<std::size_t>(description.members.count);
    const flecs::entity of = world_.entity(members[0].type);
    const auto member = [&](std::size_t i) { return static_cast<char*>(into) + members[i].offset; };
    const std::string wrong = own + " takes " + std::to_string(count) + " values, or one for all";
    placesCount();
    const std::size_t found = list([&](std::size_t i) {
      if (i == count) {
        fail(wrong);
      }
      value(of, member(i));
    });
    if (found == 1) {  // glm::vec4{8}: all four
      const auto size = static_cast<std::size_t>(ecs_get_type_info(world_, of)->size);
      for (std::size_t i = 1; i < count; ++i) {
        std::memcpy(member(i), member(0), size);  // numbers
      }
    } else if (found != count) {
      fail(wrong);
    }
  }

  // SizeRule::fit(), fixed(8), grow(), grow(2), percent(50)
  SizeRule sizeRule(const std::string& name) {
    using Kind = SizeRule::Kind;
    static constexpr std::array<std::pair<std::string_view, Kind>, 4> kKinds{
        {{"fit", Kind::Fit}, {"fixed", Kind::Fixed}, {"grow", Kind::Grow}, {"percent", Kind::Percent}}};
    const auto kind = std::ranges::find(kKinds, name, [](const auto& k) { return std::string{k.first}; });
    if (kind == kKinds.end()) {
      fail("no SizeRule::" + name);
    }
    expect("(");
    float amount = name == "grow" ? 1.0F : 0.0F;
    if (!peek(")")) {
      if (name == "fit") {
        fail("SizeRule::fit() takes no value");
      }
      amount = real<float>();
    } else if (name == "fixed" || name == "percent") {
      fail("SizeRule::" + name + " needs a value");
    }
    expect(")");
    return {.kind = kind->second, .value = amount};
  }

  void scalar(flecs::entity type, ecs_primitive_kind_t kind, void* into) {
    const auto put = [&]<class T>(T number) { *static_cast<T*>(into) = number; };
    switch (kind) {
      case EcsBool: {
        const std::string name = word();
        if (name != "true" && name != "false") {
          fail("expected true or false");
        }
        return put(name == "true");
      }
      case EcsF32: return put(real<float>());
      case EcsF64: return put(real<double>());
      case EcsByte:
      case EcsU8: return put(whole<std::uint8_t>());
      case EcsU16: return put(whole<std::uint16_t>());
      case EcsU32: return put(whole<std::uint32_t>());
      case EcsU64: return put(whole<std::uint64_t>());
      case EcsI8: return put(whole<std::int8_t>());
      case EcsI16: return put(whole<std::int16_t>());
      case EcsI32: return put(whole<std::int32_t>());
      case EcsI64: return put(whole<std::int64_t>());
      default: unsupported(type);
    }
  }
  std::size_t digits() {
    const std::size_t start = at_;
    while (at_ < text_.size() && isDigit(text_[at_])) {
      ++at_;
    }
    return at_ - start;
  }
  template <class T>
  T real() {
    skip();
    const std::size_t start = at_;
    const bool negative = text_.substr(at_, 1) == "-";
    at_ += negative ? 1 : 0;
    if (at_ < text_.size() && isLetter(text_[at_])) {
      if (word() != "infinity") {
        fail("expected a number");
      }
      return negative ? -std::numeric_limits<T>::infinity() : std::numeric_limits<T>::infinity();
    }
    const std::size_t first = at_;
    std::size_t count = digits();
    bool fraction = false;
    if (at_ < text_.size() && text_[at_] == '.') {
      ++at_;
      fraction = true;
      count += digits();
    }
    if (count == 0) {
      fail("expected a number");
    }
    if (at_ < text_.size() && (text_[at_] == 'e' || text_[at_] == 'E')) {
      ++at_;
      fraction = true;
      at_ += at_ < text_.size() && (text_[at_] == '-' || text_[at_] == '+') ? 1 : 0;
      if (digits() == 0) {
        fail("bad number");
      }
    }
    if (!fraction && count > 1 && text_[first] == '0') {
      fail("a number cannot start with 0 (C++ reads it as octal)");
    }
    // A stream with the classic locale: strtod follows the program's, and std::from_chars
    // for floating point needs macOS 26.
    std::istringstream stream{std::string{text_.substr(start, at_ - start)}};
    stream.imbue(std::locale::classic());
    T number{};
    stream >> number;
    if (std::isinf(number) || std::abs(number) == std::numeric_limits<T>::max()) {
      // Out of range reads as the largest number: only that number itself may.
      if (stream.fail()) {
        fail("the number is out of range");
      }
    }
    if (fraction && at_ < text_.size() && (text_[at_] == 'F' || text_[at_] == 'f')) {
      ++at_;
    }
    endOfNumber();
    return number;
  }
  template <class T>
  T whole() {
    skip();
    const char* start = text_.data() + at_;
    T number{};
    const auto [end, error] = std::from_chars(start, text_.data() + text_.size(), number);
    if (error == std::errc::result_out_of_range) {
      fail("the number is out of range");
    }
    if (error != std::errc{}) {
      fail("expected a whole number");
    }
    const std::string_view text{start, end};
    if (text.size() > 1 && (text.front() == '0' || text.starts_with("-0"))) {
      fail("a number cannot start with 0 (C++ reads it as octal)");
    }
    at_ += text.size();
    while (at_ < text_.size() && (text_[at_] == 'U' || text_[at_] == 'L')) {
      ++at_;
    }
    endOfNumber();
    return number;
  }
  void endOfNumber() const {
    if (at_ < text_.size() && (isLetter(text_[at_]) || isDigit(text_[at_]) || text_[at_] == '.')) {
      fail("bad number");
    }
  }

  const flecs::world& world_;
  std::string_view text_;
  std::size_t at_{0};
  SourceNode* into_;          // the node being recorded; none: nobody asked
  std::size_t tokenEnd_{0};   // of the token before the last skip()
  std::size_t skippedTo_{0};  // where that ended
};

void setComponent(const flecs::world& world, flecs::entity entity, const Item& item) {
  if (item.value == nullptr) {
    entity.add(item.component);
    return;
  }
  // As set<C>() with the whole value: also over the one a nested instance brought.
  const auto size = static_cast<std::size_t>(ecs_get_type_info(world, item.component)->size);
  ecs_set_id(world, entity, item.component, size, item.value->get());
}

void build(detail::TemplateBuilder& builder, const flecs::world& world, flecs::entity entity, const Item& item) {
  for (const Item& child : item.items) {
    if (builder.failed()) {
      return;
    }
    builder.setLine(child.line);
    switch (child.kind) {
      case Item::Kind::Node: build(builder, world, builder.node(entity, child.name), child); break;
      case Item::Kind::Use: build(builder, world, builder.use(entity, child.name, child.part), child); break;
      case Item::Kind::At: build(builder, world, builder.at(entity, child.name), child); break;
      case Item::Kind::Before: {
        const detail::TemplateBuilder::Place place = builder.before(entity, child.name);
        build(builder, world, place.parent, child);
        builder.place(place);
        break;
      }
      case Item::Kind::Move:
        builder.move(entity, child.name, child.part);
        break;
      case Item::Kind::MoveBefore:
        builder.moveBefore(entity, child.name, child.part);
        break;
      case Item::Kind::Without:
        child.component.is_valid() ? builder.without(entity, child.name, child.component)
                                   : builder.without(entity, child.name);
        break;
      case Item::Kind::Variant: break;  // only a file's root
      case Item::Kind::Groups:
        builder.groupsAt(entity);
        break;
      case Item::Kind::Component: setComponent(world, entity, child); break;
      case Item::Kind::With:
        if (const flecs::entity target = builder.at(entity, child.name);
            builder.hasComponent(target, child.component)) {
          child.value->copyTo(static_cast<char*>(ecs_get_mut_id(world, target, child.component)) + child.offset);
          target.modified(child.component);
          builder.ownField(target, child.component, child.offset);
        }
        break;
      case Item::Kind::Link:
        if (builder.hasComponent(entity, child.component)) {
          builder.link(entity, child.component, child.offset, child.list, child.paths);
        }
        break;
    }
  }
}

std::expected<flecs::entity, TemplateFileError> read(const flecs::world& world, std::string_view text,
                                                     flecs::entity replaces) {
  registerReflection(world);
  Item file;
  try {
    file = Parser{world, text}.file();
  } catch (const ParseError& stopped) {
    return std::unexpected{stopped.error};
  }
  detail::TemplateBuilder builder{world, replaces};
  builder.setLine(file.line);
  for (const Item& item : file.items) {
    if (item.kind == Item::Kind::Groups) {
      builder.inGroups(item.paths);
    }
  }
  const flecs::entity root =
      file.kind == Item::Kind::Variant ? builder.variant(file.name, file.part) : builder.root(file.name);
  build(builder, world, root, file);
  return builder.finish();
}

}  // namespace

std::optional<detail::SourceNode> detail::parseSource(const flecs::world& world, std::string_view text) {
  registerReflection(world);
  SourceNode around;
  try {
    Parser{world, text, &around}.file();
  } catch (const ParseError&) {
    return std::nullopt;
  }
  return std::move(around.parts.front());
}

std::optional<std::string> detail::textOfFile(flecs::entity templ, std::string_view text) {
  const flecs::world world = templ.world();
  const auto made = read(world, text, templ);
  if (!made) {
    return std::nullopt;
  }
  std::string written = writeTemplate(*made).text;
  dropTemplate(*made);
  return written;
}

std::expected<flecs::entity, TemplateFileError> readTemplate(const flecs::world& world, std::string_view text) {
  PLUM_ZONE_SCOPED;
  return read(world, text, {});
}

std::expected<void, TemplateFileError> updateTemplate(flecs::entity templ, std::string_view text) {
  PLUM_ZONE_SCOPED;
  if (!templ.is_valid() || !templ.is_alive() || !templ.has<Template>()) {
    return std::unexpected{TemplateFileError{.line = 0, .message = "not a template"}};
  }
  const flecs::world world = templ.world();
  const auto made = read(world, text, templ);
  if (!made) {
    return std::unexpected{made.error()};
  }
  if (const flecs::entity base = baseOf(*made); base.is_valid() && detail::templateGroupOf(templ).is_valid() && base.name() == templ.name()) {
    made->add<detail::ExactTemplate>();  // a group's version stays a variant of the regular one
  }
  detail::showVersionsIn(*made);
  const std::vector<flecs::entity> groups = groupsOfTemplate(*made);
  detail::replaceTemplate(templ, *made);
  if (!groups.empty() && groups != groupsOfTemplate(templ)) {
    (void)setGroupsOfTemplate(templ, groups);
  }
  return {};
}

}  // namespace plum
