// SPDX-License-Identifier: MPL-2.0
// The Inspector's Templates panel: see template_panel.hpp.
#include "template_panel.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plum/dev/template_files.hpp"
#include "plum/ecs/components.hpp"
#include "plum/ecs/focus.hpp"
#include "plum/ecs/interaction.hpp"
#include "plum/ecs/layout.hpp"
#include "plum/ecs/scroll.hpp"
#include "plum/ecs/spawn.hpp"
#include "plum/ecs/template_groups.hpp"
#include "plum/ecs/templates.hpp"
#include "plum/ecs/text_field.hpp"
#include "plum/ecs/theme.hpp"
#include "plum/ecs/widgets.hpp"
#include "entity_tree.hpp"
#include "panel_parts.hpp"
#include "template_saving.hpp"
#include "template_versions.hpp"

namespace plum::dev {

namespace {
constexpr float kLookEvery = 0.5F;  // seconds between looks at what is unsaved

// "Button", for template groups "Fantasy, Rounded / Button".
// Without a regular template of its name no version is shown.
bool isShownVersion(flecs::entity templ) {
  return !groupsOfTemplate(templ).empty() && shownTemplate(templ) == templ &&
         findTemplate(templ.world(), templ.name().c_str()).is_valid();
}
}  // namespace

TemplatePanel::TemplatePanel(flecs::entity page, StructureEditor& editor, float textSize,
                             std::vector<std::uint64_t> expanded, std::function<void(flecs::entity)> select)
    : page_(page), editor_(editor), select_(std::move(select)) {
  const flecs::entity buttons = spawn(
      page, LayoutContainer{.direction = LayoutDirection::Row, .gap = 4, .align = LayoutAlign::Center, .wrap = true});
  const ButtonStyle small{.textSize = textSize, .padding = {8.0F, 3.0F, 8.0F, 3.0F}};
  const auto button = [&](const char* label, const char* tip, auto run) {
    const flecs::entity made = compose(makeButton(buttons, label, small), Tooltip{.text = tip});
    made.observe<Click>([this, run](Click&) {
      saveAnyway_.add<Hidden>();
      nameParts_.add<Hidden>();
      say("");
      run();
    });
    return made;
  };
  button("New", "An empty template", [this] {
    if (root_.is_alive()) {
      select_(editor_.addTemplate(root_.world()));
    }
  });
  button("New variant", "A template that follows the selected one except for what you change, add or delete in it", [this] {
    if (!current_.is_valid()) {
      say("Select the template the variant is to follow");
    } else if (const flecs::entity made = editor_.variant(current_); made.is_valid()) {
      select_(made);
      nameNext_ = true;
    }
  });
  save_ = button("Save", "Writes the selected template to its file, a new one to a file named after it", [this] { save(false); });
  button("Save all", "Writes every template with unsaved changes to its file; one whose file would lose something is "
                     "left as it is and named below", [this] { saveAll(); });
  saveAnyway_ = compose(makeButton(buttons, "Save anyway", small), Hidden{},
                        Tooltip{.text = "Writes the file although the things named below are lost"});
  saveAnyway_.observe<Click>([this](Click&) { save(true); });
  nameParts_ = compose(makeButton(buttons, "Name parts", small), Hidden{}, Tooltip{.text = kNamePartsTip});
  nameParts_.observe<Click>([this](Click&) {
    if (current_.is_valid()) {
      showSaved(nameAndSave(editor_, current_, unnamed_));
    }
  });

  addGroupRow(small);

  name_ = spawn(page, TextField{.textSize = textSize, .placeholder = "Name"},
                Tooltip{.text = "The selected template's name; Enter renames it. Code that looks for the old name "
                                "(findTemplate) has to be changed too."});
  const auto apply = [this] { renameTo(name_.get<TextField>().text); };
  name_.observe<TextSubmitted>(apply);
  name_.observe<FocusLost>(apply);
  status_ = makeLabel(page, "", textSize, ThemeColor::TextDim);
  status_.ensure<TextVisual>().wrap = true;
  status_.add<Hidden>();
  scroll_ = spawn(page, LayoutContainer{.direction = LayoutDirection::Column, .align = LayoutAlign::Stretch},
                  LayoutItem{SizeRule::grow(), SizeRule::grow()}, ScrollContainer{.horizontal = true}, BoxVisual{},
                  Themed{.box = ThemeColor::Surface, .radius = ThemeRadius::Control});
  tree_ = spawn(scroll_, TreeView{.expanded = std::move(expanded), .selection = {.mode = SelectionMode::Multiple}, .textSize = textSize, .draggable = true, .icons = entityIcons()},
                Tooltip{.text = "The application's templates; a dot: not saved to its file; \"Danger : Button\": "
                                "Danger is a variant of Button. In variants and nested instances what is as in "
                                "their template is dimmed, what differs stands out, and + marks what was added. "
                                "Edits reach every instance. Drag, right click and the keys work as in the entity "
                                "tree."});
}

namespace {

// The templates, each followed by its variants.
std::vector<flecs::entity> inOrder(const flecs::world& app) {
  const std::vector<flecs::entity> all = detail::allTemplatesOf(app);
  std::vector<flecs::entity> ordered;
  const auto add = [&](this const auto& self, flecs::entity templ) -> void {
    ordered.push_back(templ);
    for (const flecs::entity other : all) {
      if (baseOf(other) == templ) {
        self(other);
      }
    }
  };
  for (const flecs::entity templ : all) {
    if (!baseOf(templ).is_valid()) {
      add(templ);
    }
  }
  return ordered;
}

}  // namespace

void TemplatePanel::findChanges(const flecs::world& app) {
  changed_.clear();
  const auto look = [this](this const auto& self, flecs::entity entity) -> void {
    if (const InstanceOf* of = entity.try_get<InstanceOf>();
        of != nullptr && entity.world().entity(of->node).is_alive() && entity.world().entity(of->node).has<Template>()) {
      for (const TemplateChange& change : changesOf(entity)) {
        changed_.insert(change.entity.id());
      }
    }
    entity.children([&](flecs::entity child) { self(child); });
  };
  for (const flecs::entity templ : detail::allTemplatesOf(app)) {
    if (std::ranges::contains(seenExpanded_, templ.id())) {
      look(templ);
    }
  }
}

void TemplatePanel::addGroupRow(const ButtonStyle& style) {
  const LayoutContainer row{.direction = LayoutDirection::Row, .gap = 4, .align = LayoutAlign::Center, .wrap = true};
  const auto button = [&](flecs::entity parent, const char* label, const char* tip, auto run) {
    compose(makeButton(parent, label, style), Tooltip{.text = tip}).template observe<Click>([this, run](Click&) {
      saveAnyway_.add<Hidden>();
      nameParts_.add<Hidden>();
      say("");
      run();
    });
  };
  Foldable section = makeFoldable(page_, "Template groups", style.textSize, ThemeColor::Raised, folded_, kGroupsKey);
  groupsHeader_ = section.header;
  groupsTitle_ = section.title;
  const flecs::entity first = spawn(section.body, row);
  groups_ = spawn(first, Dropdown{.placeholder = "No template groups", .textSize = style.textSize},
                  Tooltip{.text = "The template group the buttons beside and below are for: other versions of "
                                  "templates, shown while the group is enabled, by the program or by a theme"});
  groups_.observe<SelectionChanged>([this](SelectionChanged& changed) {
    if (changed.index >= 0 && static_cast<std::size_t>(changed.index) < shownGroups_.size()) {
      group_ = shownGroups_[static_cast<std::size_t>(changed.index)];
    }
  });
  button(first, "New group", "A template group without templates, not enabled. It is kept in the files of its versions", [this] {
    if (root_.is_alive()) {
      group_ = editor_.addGroup(root_.world());
    }
  });
  groupRow_ = spawn(section.body, row, Hidden{});
  groupName_ = spawn(groupRow_, TextField{.textSize = style.textSize, .placeholder = "Group name"},
                     LayoutItem{SizeRule::fixed(110.0F), SizeRule::fit()},
                     Tooltip{.text = "The group's name; Enter renames it, also in the themes, and in the files of its versions once they are saved. Code that looks for the "
                                     "old name (findTemplateGroup) has to be changed too."});
  const auto rename = [this] { renameGroupTo(groupName_.get<TextField>().text); };
  groupName_.observe<TextSubmitted>(rename);
  groupName_.observe<FocusLost>(rename);
  groupEnabled_ = spawn(groupRow_, Checkbox{.label = "Enabled", .textSize = style.textSize},
                        Tooltip{.text = "Shows the group's versions whatever the theme (\"by theme\": it does already), until the application ends (the "
                                        "program: enableTemplateGroup()). For one theme only: the Theme tab"});
  groupEnabled_.observe<Toggled>([this](Toggled& toggled) {
    if (hasGroup()) {
      (void)editor_.enableGroup(group_, toggled.on);
    }
  });
  (void)makeLabel(groupRow_, "Priority", style.textSize, ThemeColor::TextDim);
  groupPriority_ = spawn(groupRow_, NumberField{.min = -1000, .max = 1000, .decimals = 0, .buttons = false, .scrub = true, .width = 50, .textSize = style.textSize},
                         Tooltip{.text = "Priority: of several enabled groups with a version of a template the one "
                                         "with the highest is shown"});
  groupPriority_.observe<ValueChanged>([this](ValueChanged& changed) {
    if (hasGroup()) {
      (void)editor_.setGroupPriority(group_, static_cast<int>(changed.value));
    }
  });
  button(groupRow_, "Add version",
         "The group's version of the selected template, as a variant of the regular one: what "
         "you do not change follows it",
         [this] { addVersion(false); });
  button(groupRow_, "Add copy",
         "The group's version of the selected template, as a copy: to be built another way, it "
         "follows nothing",
         [this] { addVersion(true); });
  inGroup_ = spawn(section.body, Checkbox{.textSize = style.textSize}, Hidden{},
                   Tooltip{.text = "Whether the selected version is one for the group chosen above; it can be for several"});
  inGroup_.observe<Toggled>([this](Toggled& toggled) { setInGroup(toggled.on); });
  groupProblems_ = makeLabel(page_, "", style.textSize, ThemeColor::TextDim);
  groupProblems_.ensure<TextVisual>().wrap = true;
  groupProblems_.add<Hidden>();
}

void TemplatePanel::openGroups() {
  if (folded_.contains(kGroupsKey)) {
    groupsHeader_.emit<Click>({});
  }
}

bool TemplatePanel::hasGroup() const { return std::ranges::contains(shownGroups_, group_); }

void TemplatePanel::addVersion(bool copy) {
  if (!hasGroup()) {
    return;
  }
  if (!current_.is_valid()) {
    say("Select the template the group is to have a version of");
    return;
  }
  const std::string name = current_.name().c_str();
  if (const flecs::entity there = findGroupTemplate(group_, name); there.is_valid()) {
    say(templateLabel(there) + " is there already");
    if (there != current_) {
      select_(there);
    }
  } else if (const flecs::entity made = editor_.addVersion(group_, current_, copy); made.is_valid()) {
    select_(made);
  } else {
    say("There is no regular template called " + name);
  }
}

void TemplatePanel::setInGroup(bool in) {
  if (!hasGroup() || !current_.is_valid() || editor_.setInGroup(current_, group_, in)) {
    return;
  }
  const flecs::entity other = findGroupTemplate(group_, current_.name().c_str());
  say(in && other.is_valid() ? templateLabel(other) + " is there already"
                             : "It is for no other group: delete the version instead");
  inGroup_.ensure<Checkbox>().checked = !in;
  inGroup_.modified<Checkbox>();
}

void TemplatePanel::renameGroupTo(const std::string& name) {
  // Only what was typed for the group that is still shown.
  if (!hasGroup() || namedGroup_ != group_ || name == shownGroupName_) {
    return;
  }
  const std::string before = shownGroupName_;
  if (editor_.renameGroup(group_, name)) {
    shownGroupName_ = name;
    say("Code that looks for the group " + before + " has to look for " + name + " now");
  } else {
    say("Not a free name for a template group (letters, digits and _)");
    shownGroupName_.clear();  // shows the name it has
  }
}

void TemplatePanel::refreshGroups(const flecs::world& app) {
  shownGroups_ = templateGroupsOf(app);
  if (!hasGroup()) {
    group_ = shownGroups_.empty() ? flecs::entity{} : shownGroups_.front();
  }
  std::vector<std::string> names;
  for (const flecs::entity group : shownGroups_) {
    names.emplace_back(group.name().c_str());
  }
  const auto at = std::ranges::find(shownGroups_, group_);
  const int selected = at != shownGroups_.end() ? static_cast<int>(at - shownGroups_.begin()) : -1;
  if (const Dropdown& shown = groups_.get<Dropdown>(); names != shown.options || shown.selected != selected) {
    Dropdown& dropdown = groups_.ensure<Dropdown>();
    dropdown.options = std::move(names);
    dropdown.selected = selected;
    groups_.modified<Dropdown>();
  }
  setShown(groupRow_, group_.is_valid());
  setText(groupsTitle_, "Template groups" + (shownGroups_.empty() ? "" : " (" + std::to_string(shownGroups_.size()) + ")"));
  if (!std::exchange(groupsSeen_, true) && !shownGroups_.empty()) {
    openGroups();  // an application that has some
  }
  std::string problems;
  for (const std::string& problem : templateGroupProblems(app)) {
    problems += (problems.empty() ? "" : "\n") + problem;
  }
  setText(groupProblems_, problems);
  setShown(groupProblems_, !problems.empty());
  if (!group_.is_valid()) {
    setShown(inGroup_, false);
    namedGroup_ = {};
    return;
  }
  const std::string name = group_.name().c_str();
  if (group_ != namedGroup_ || (name != shownGroupName_ && !groupName_.has<Focused>())) {
    namedGroup_ = group_;
    shownGroupName_ = name;
    groupName_.ensure<TextField>().text = name;
    groupName_.modified<TextField>();
  }
  const TemplateGroup& settings = group_.get<TemplateGroup>();
  const char* label = !settings.enabled && isTemplateGroupEnabled(group_) ? "Enabled (by theme)" : "Enabled";
  if (const Checkbox& box = groupEnabled_.get<Checkbox>(); box.checked != settings.enabled || box.label != label) {
    Checkbox& changed = groupEnabled_.ensure<Checkbox>();
    changed.checked = settings.enabled;
    changed.label = label;
    groupEnabled_.modified<Checkbox>();
  }
  const std::vector<flecs::entity> groupsOfCurrent = groupsOfTemplate(current_);
  setShown(inGroup_, !groupsOfCurrent.empty());
  const bool in = std::ranges::contains(groupsOfCurrent, group_);
  const std::string question = "Selected version is for " + name;
  if (const Checkbox& box = inGroup_.get<Checkbox>(); box.checked != in || box.label != question) {
    Checkbox& changed = inGroup_.ensure<Checkbox>();
    changed.checked = in;
    changed.label = question;
    inGroup_.modified<Checkbox>();
  }
  if (static_cast<int>(groupPriority_.get<NumberField>().value) != settings.priority) {
    groupPriority_.ensure<NumberField>().value = settings.priority;
    groupPriority_.modified<NumberField>();
  }
}

void TemplatePanel::say(const std::string& text) {
  if (status_.get<TextVisual>().text != text) {
    status_.ensure<TextVisual>().text = text;
    status_.modified<TextVisual>();
  }
  if (text.empty() != status_.has<Hidden>()) {
    text.empty() ? status_.add<Hidden>() : status_.remove<Hidden>();
  }
}

void TemplatePanel::refresh(const flecs::world& app, const Selection& selected, int writes, double seconds) {
  root_ = templateScope(app);
  selected_ = selected;
  if (const flecs::entity before = std::exchange(current_, templateHolding(selected.current)); before != current_) {
    if (const std::vector<flecs::entity> groups = groupsOfTemplate(current_); !groups.empty()) {  // a group's version
      if (!std::ranges::contains(groups, group_)) {
        group_ = groups.front();
      }
      openGroups();
    }
  }
  const std::vector<std::uint64_t>& expanded = tree_.get<TreeView>().expanded;
  if (writes != seenWrites_ || seconds < lookedAt_ || seconds - lookedAt_ >= kLookEvery || expanded != seenExpanded_) {
    seenExpanded_ = expanded;
    seenWrites_ = writes;
    lookedAt_ = seconds;
    unsaved_.clear();
    {
      const detail::RegularTemplates regular{app};  // once, not for each
      for (const flecs::entity templ : detail::allTemplatesOf(app)) {
        if (hasUnsavedChanges(templ)) {
          unsaved_.insert(templ.id());
        }
      }
    }
    findChanges(app);
  }
  setRole(save_, current_.is_valid() && unsaved_.contains(current_.id()) ? ThemeColor::Accent : ThemeColor::Raised);
  const std::string name = current_.is_valid() ? current_.name().c_str() : "";
  if (current_ != named_ || (name != shownName_ && !name_.has<Focused>())) {
    named_ = current_;
    shownName_ = name;
    name_.ensure<TextField>().text = name;
    name_.modified<TextField>();
  }
  if (std::exchange(nameNext_, false)) {
    name_.ensure<TextFieldState>().editor.selectAll();
    requestFocus(name_.world(), name_);
  }
  refreshGroups(app);
  refreshTree();
}

void TemplatePanel::refreshTree() {
  flecs::world app = root_.world();
  const std::vector<flecs::entity> roots = inOrder(app);
  const TreeView& view = tree_.get<TreeView>();
  std::vector<std::uint64_t> expanded = view.expanded;
  if (std::exchange(reveal_, false) && current_.is_valid()) {
    for (const flecs::entity selected : selected_.all()) {
      const flecs::entity top = templateHolding(selected);
      for (flecs::entity e = selected; top.is_valid() && e != top;) {
        e = e.parent();
        if (!std::ranges::contains(expanded, e.id())) {
          expanded.push_back(e.id());
        }
      }
    }
  }
  const EntityTreeFilter filter{};
  std::vector<TreeItem> items = entityTreeItems(roots, expanded, filter);
  for (TreeItem& item : items) {
    const flecs::entity e = app.entity(item.key);
    if (e.has<Template>()) {
      const flecs::entity base = baseOf(e);
      item.label = templateLabel(e) + (base.is_valid() ? " : " + templateLabel(base) : "") +
                   (isShownVersion(e) ? " (shown)" : "") +
                   (unsaved_.contains(e.id()) ? " \xE2\x80\xA2" : "");  // U+2022
      continue;
    }
    if (isAddition(e)) {
      item.label = "+ " + item.label;
    } else if (isInherited(e)) {
      item.color = changed_.contains(e.id()) ? ThemeColor::Focus : ThemeColor::TextDim;
    }
  }
  std::optional<ItemSelection> selection = selectionToShow(view, current_.is_valid() ? selected_ : Selection{}, roots, filter);
  if (items != view.items || expanded != view.expanded || selection) {
    TreeView& changed = tree_.ensure<TreeView>();
    changed.items = std::move(items);
    changed.expanded = std::move(expanded);
    if (selection) {
      changed.selected = selection->current;
      changed.selection = std::move(*selection);
    }
    tree_.modified<TreeView>();
  }
}

void TemplatePanel::remove(flecs::entity templ) {
  if (!templ.is_valid() || !templ.is_alive()) {
    return;
  }
  if (const flecs::entity user = StructureEditor::userOf(templ); user.is_valid()) {
    say(templateLabel(user) +
        (baseOf(user) == templ ? " is a variant of " + std::string{templ.name().c_str()} + ": delete it first"
                               : " uses " + std::string{templ.name().c_str()} + ": take it out there first"));
    return;
  }
  const TemplateSource* source = templ.try_get<TemplateSource>();
  const std::string file = source != nullptr ? source->file : "";
  if (editor_.remove(templ)) {
    select_({});
    if (!file.empty()) {
      say("Its file stays: " + file);
    }
  }
}

void TemplatePanel::renameTo(const std::string& name) {
  // Only what was typed here: losing the focus to another template must not name that one.
  if (!named_.is_valid() || !named_.is_alive() || name == shownName_) {
    return;
  }
  const std::string before = shownName_;
  if (editor_.rename(named_, name)) {
    shownName_ = name;
    say("Code that looks for " + before + " has to look for " + name + " now");
  } else {
    say("Not a free name for a template (letters, digits and _)");
    shownName_.clear();  // shows the name it has
  }
}

void TemplatePanel::saveAll() {
  std::vector<std::string> saved;
  std::string problems;
  if (root_.is_valid() && root_.is_alive()) {
    flecs::world app = root_.world();
    for (const flecs::entity templ : detail::allTemplatesOf(app)) {
      if (!hasUnsavedChanges(templ)) {
        continue;
      }
      const TemplateSave result = saveTemplate(templ);
      if (result.status == SaveStatus::Saved) {
        saved.push_back(result.file);
      } else if (result.status != SaveStatus::Unchanged) {
        problems += std::string{"\nNot saved, "} + templ.name().c_str() +
                    (result.status == SaveStatus::Refused ? " (its file would lose):" : ":");
        for (const std::string& reason : result.reasons) {
          problems += "\n  " + reason;
        }
      }
    }
  }
  seenWrites_ = -1;  // look again
  if (saved.empty() && problems.empty()) {
    say("No unsaved changes in a watched folder");
    return;
  }
  std::string text = "Saved " + (saved.empty() ? "none" : std::to_string(saved.size()) + ":");
  for (const std::string& file : saved) {
    text += " " + file;
  }
  say(text + problems);
}

void TemplatePanel::save(bool force) {
  saveAnyway_.add<Hidden>();
  nameParts_.add<Hidden>();
  if (!current_.is_valid()) {
    say("Select a template to save");
    return;
  }
  showSaved(saveAndReport(current_, force));
}

void TemplatePanel::showSaved(const SaveReport& report) {
  seenWrites_ = -1;  // look again
  setShown(saveAnyway_, report.status == SaveStatus::Refused);
  unnamed_ = report.unnamed;
  setShown(nameParts_, !unnamed_.empty());
  say(report.text);
}

}  // namespace plum::dev
