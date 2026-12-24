// SPDX-License-Identifier: MPL-2.0
// Writing the changes of a template into its file's text: see template_merge.hpp. All three
// texts are parsed into trees with the place of everything (template_source.hpp), which are
// walked together: what is the same before and after stays as the file has it.
#include "template_merge.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "plum/core/profiling.hpp"
#include "plum/ecs/templates.hpp"
#include "template_source.hpp"
#include "template_versions.hpp"

namespace plum::detail {
namespace {

using Node = SourceNode;
using Role = SourceNode::Role;

constexpr std::size_t kNone = static_cast<std::size_t>(-1);
constexpr std::size_t kWidth = 100;  // as the writer's lines

bool isOrdered(const Node& node) { return node.role == Role::Child || node.role == Role::Element; }
bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool hasNewline(std::string_view text) { return text.contains('\n'); }

// Where the comment that starts at `at` ends (a // comment: before its line break), or
// `at` when there is none.
std::size_t commentEnd(std::string_view text, std::size_t at) {
  if (text.substr(at, 2) == "//") {
    const std::size_t end = std::min(text.find('\n', at), text.size());
    return end > at && text[end - 1] == '\r' ? end - 1 : end;
  }
  if (text.substr(at, 2) == "/*") {
    const std::size_t end = text.find("*/", at + 2);
    return end == std::string_view::npos ? text.size() : end + 2;
  }
  return at;
}

// The comments of a piece of a file; `endsInOne`: it ends inside a // comment.
struct Comments {
  std::vector<std::string_view> all;
  std::size_t end{0};  // of the last one
  bool endsInOne{false};
};
Comments commentsIn(std::string_view text) {
  Comments found;
  for (std::size_t i = 0; i < text.size();) {
    if (text[i] == '"') {
      for (++i; i < text.size() && text[i] != '"'; ++i) {
        i += text[i] == '\\' ? 1 : 0;
      }
      ++i;
    } else if (const std::size_t end = commentEnd(text, i); end != i) {
      found.all.push_back(text.substr(i, end - i));
      found.endsInOne = end == text.size() && text[i + 1] == '/';
      found.end = end;
      i = end;
    } else {
      ++i;
    }
  }
  return found;
}

// A part of a file with what belongs to it: white space and comments before it (from the end
// of the part before), its comma, and comments after it on its line.
struct Piece {
  std::string_view gap{};
  std::string_view untilComma{};  // behind the part
  std::string_view afterComma{};
  bool comma{false};
  std::size_t end{0};
};

class Merger {
 public:
  // `before` is the writer's text of the state the file has, or `file` itself.
  Merger(std::string_view file, std::string_view before, std::string_view after)
      : file_{file}, before_{before}, after_{after}, twoWay_{before.data() == file.data()} {
    const std::size_t newline = file.find('\n');
    lineBreak_ = newline != std::string_view::npos && newline > 0 && file[newline - 1] == '\r' ? "\r\n" : "\n";
  }

  MergedText merge(const Node& file, const Node& before, const Node& after) {
    MergedText merged;
    merged.text = std::string{file_.substr(0, file.begin)} + changed(file, before, after) +
                  std::string{file_.substr(file.end)};
    merged.lost = std::move(lost_);
    merged.left = std::move(left_);
    return merged;
  }

 private:
  // The part `own` of the file so that it says what `after` does. `before`: what it says in
  // the writer's words, or `own` itself.
  std::string changed(const Node& own, const Node& before, const Node& after) {
    if (before.says == after.says) {
      return std::string{textOf(own)};
    }
    const std::string_view indent = indentAt(file_, own.begin);
    if (&own != &before && textOf(own) == fitted(before_, before, indent)) {
      return fitted(after_, after, indent);  // as the writer formatted it, so again
    }
    if (own.role == Role::Field && !own.parts.empty() && !after.parts.empty()) {
      const Node& value = own.parts.front();
      const Node& valueBefore = before.role == Role::Field && !before.parts.empty() ? before.parts.front() : value;
      return std::string{file_.substr(own.begin, value.begin - own.begin)} +
             changed(value, valueBefore, after.parts.front());
    }
    if (own.open == 0 || after.open == 0 || own.head != after.head ||
        (own.fixedCount && own.parts.size() != after.parts.size())) {
      lose(textOf(own));
      return fitted(after_, after, indent);
    }
    return parts(own, before.open != 0 && before.head == own.head ? before : own, after);
  }

  // --- Which part is which ---

  static const Node* withKey(const Node& in, const Node& like) {
    const auto found = std::ranges::find_if(in.parts, [&](const Node& part) {
      return !isOrdered(part) && part.role == like.role && part.key == like.key;
    });
    return found != in.parts.end() ? &*found : nullptr;
  }
  static std::vector<const Node*> orderedOf(const Node& in) {
    std::vector<const Node*> parts;
    for (const Node& part : in.parts) {
      if (isOrdered(part)) {
        parts.push_back(&part);
      }
    }
    return parts;
  }

  // For each of `now` the index of the one in `old` it was, or kNone.
  static std::vector<std::size_t> matched(const std::vector<const Node*>& old, const std::vector<const Node*>& now,
                                          bool byPlace) {
    std::vector<std::size_t> from(now.size(), kNone);
    std::vector<bool> taken(old.size(), false);
    const auto pass = [&](const auto& same) {
      for (std::size_t i = 0; i < now.size(); ++i) {
        for (std::size_t k = 0; k < old.size() && from[i] == kNone; ++k) {
          if (!taken[k] && old[k]->head == now[i]->head && same(*old[k], *now[i])) {
            from[i] = k;
            taken[k] = true;
          }
        }
      }
    };
    if (byPlace) {
      for (std::size_t i = 0; i < std::min(old.size(), now.size()); ++i) {
        from[i] = i;
      }
      return from;
    }
    pass([](const Node& a, const Node& b) { return a.says == b.says; });
    pass([](const Node& a, const Node& b) { return !a.name.empty() && a.name == b.name; });
    pass([](const Node& a, const Node& b) { return !a.body.empty() && a.body == b.body; });  // renamed
    // Renamed or without a name, and changed: the next one after the part before it.
    const auto there = [](const std::vector<const Node*>& in, const std::string& name) {
      return !name.empty() && std::ranges::any_of(in, [&](const Node* node) { return node->name == name; });
    };
    for (std::size_t i = 0; i < now.size(); ++i) {
      const std::size_t next = i == 0 ? 0 : from[i - 1] == kNone ? kNone
                                                                 : from[i - 1] + 1;
      if (from[i] == kNone && next < old.size() && !taken[next] && old[next]->head == now[i]->head &&
          !there(now, old[next]->name) && !there(old, now[i]->name)) {
        from[i] = next;
        taken[next] = true;
      }
    }
    return from;
  }

  // A part of the result: the file's, one of `after`, or the file's changed to that.
  struct Entry {
    std::size_t own{kNone};
    const Node* after{nullptr};
  };

  // The parts of the result in their order. `base[i]`: what the file's part i was before.
  std::vector<Entry> arrange(const Node& own, const Node& before, const Node& after, std::vector<const Node*>& base) {
    base.assign(own.parts.size(), nullptr);
    std::vector<Entry> result;
    // Parts with a key stay where they are in the file.
    std::vector<bool> kept(own.parts.size(), true);
    std::vector<std::size_t> places;  // of the ordered ones in the file
    for (std::size_t i = 0; i < own.parts.size(); ++i) {
      const Node& part = own.parts[i];
      base[i] = &part;
      if (isOrdered(part)) {
        places.push_back(i);
        continue;
      }
      const Node* const was = withKey(before, part);
      base[i] = was != nullptr ? was : &part;
      // Written although the writer would not: it stays, like a field with its default.
      kept[i] = withKey(after, part) != nullptr || was == nullptr || (twoWay_ && part.isDefault);
    }
    // Ordered ones: the file's are those before, one by one.
    std::vector<const Node*> old = orderedOf(before);
    const bool pairs = &before != &own && std::ranges::equal(old, places, [&](const Node* was, std::size_t i) {
      return was->head == own.parts[i].head;
    });
    if (pairs) {
      for (std::size_t k = 0; k < places.size(); ++k) {
        base[places[k]] = old[k];
      }
    } else {
      old = orderedOf(own);
    }
    const std::vector<const Node*> now = orderedOf(after);
    const std::vector<std::size_t> from = matched(old, now, own.fixedCount);
    std::vector<bool> stays(places.size(), false);
    std::vector<Entry> ordered;  // the file's, in their new order
    for (std::size_t i = 0; i < now.size(); ++i) {
      if (from[i] != kNone) {
        stays[from[i]] = true;
        ordered.push_back({.own = places[from[i]], .after = now[i]});
      }
    }
    // They share the places the file has for them.
    std::size_t next = 0;
    std::size_t place = 0;
    for (std::size_t i = 0; i < own.parts.size(); ++i) {
      if (!isOrdered(own.parts[i])) {
        if (kept[i]) {
          result.push_back({.own = i, .after = withKey(after, own.parts[i])});
        }
      } else if (stays[place++]) {
        result.push_back(ordered[next++]);
      }
    }
    insertNew(own, before, after, now, from, result);
    return result;
  }

  void insertNew(const Node& own, const Node& before, const Node& after, const std::vector<const Node*>& now,
                 const std::vector<std::size_t>& from, std::vector<Entry>& result) const {
    const auto roleOf = [&](const Entry& entry) {
      return entry.after != nullptr ? entry.after->role : own.parts[entry.own].role;
    };
    const auto keyOf = [&](const Entry& entry) -> const std::string& {
      return entry.after != nullptr ? entry.after->key : own.parts[entry.own].key;
    };
    // Behind the last entry that `fits`; `otherwise` when there is none.
    const auto behind = [&](const auto& fits, std::size_t otherwise = 0) {
      for (std::size_t i = result.size(); i > 0; --i) {
        if (fits(result[i - 1])) {
          return i;
        }
      }
      return otherwise;
    };
    const auto insert = [&](std::size_t at, const Node& part) {
      result.insert(result.begin() + static_cast<std::ptrdiff_t>(at), Entry{.own = kNone, .after = &part});
    };
    const Node* previous = nullptr;  // the attribute before it in `after`
    for (const Node& part : after.parts) {
      if (isOrdered(part)) {
        continue;
      }
      const Node* const was = withKey(before, part);
      if (withKey(own, part) == nullptr && (was == nullptr || was->says != part.says)) {
        const std::size_t fixed = behind([&](const Entry& e) { return roleOf(e) == Role::Fixed; }, 0);
        if (part.role == Role::Fixed) {
          insert(0, part);
        } else if (part.role == Role::Field) {
          insert(behind([&](const Entry& e) {
                   return (e.after != nullptr ? e.after->order : own.parts[e.own].order) < part.order;
                 }),
                 part);
        } else {
          std::size_t at = behind([&](const Entry& e) {
            return previous != nullptr && roleOf(e) == Role::Attribute && keyOf(e) == previous->key;
          },
                                  fixed);
          if (!part.key.starts_with("component ") && !part.key.starts_with("without ")) {
            // It may be about a component of the entity: behind all of them.
            at = std::max(at, behind([&](const Entry& e) {
                            return roleOf(e) == Role::Attribute && keyOf(e).starts_with("component ");
                          }));
          }
          insert(at, part);
        }
      }
      previous = part.role == Role::Attribute ? &part : previous;
    }
    for (std::size_t i = 0; i < now.size(); ++i) {
      if (from[i] != kNone) {
        continue;
      }
      const auto isPart = [&](std::size_t k) { return [&now, k](const Entry& e) { return e.after == now[k]; }; };
      if (i > 0) {
        insert(behind(isPart(i - 1), result.size()), *now[i]);
      } else if (const auto first = std::ranges::find_if(
                     result, [&](const Entry& e) { return isOrdered(e.after != nullptr ? *e.after : own.parts[e.own]); });
                 first != result.end()) {
        insert(static_cast<std::size_t>(first - result.begin()), *now[i]);
      } else {
        insert(result.size(), *now[i]);
      }
    }
  }

  // --- Text ---

  [[nodiscard]] std::string_view textOf(const Node& own) const { return file_.substr(own.begin, own.end - own.begin); }

  // The writer's text of `node`, its lines indented as if its first one had `indent`.
  [[nodiscard]] std::string fitted(std::string_view from, const Node& node, std::string_view indent) const {
    const std::size_t old = indentAt(from, node.begin).size();
    std::string text;
    for (std::size_t i = node.begin; i < node.end; ++i) {
      if (from[i] != '\n') {
        text += from[i];
        continue;
      }
      text += lineBreak_;
      text += indent;
      for (std::size_t k = 0; k < old && i + 1 < node.end && from[i + 1] == ' '; ++k) {
        ++i;
      }
    }
    return text;
  }

  void lose(std::string_view text) {
    for (const std::string_view comment : commentsIn(text).all) {
      lost_.emplace_back(comment);
    }
  }

  // The file's text between the brackets of `own`, cut into its parts.
  [[nodiscard]] std::vector<Piece> cut(const Node& own) const {
    std::vector<Piece> pieces;
    std::size_t start = own.open;
    for (const Node& part : own.parts) {
      Piece piece{.gap = file_.substr(start, part.begin - start)};
      std::size_t at = part.end;
      std::size_t lineEnd = kNone;  // behind the last comment on the part's line
      while (at < own.close() && file_[at] != ',') {
        if (const std::size_t end = commentEnd(file_, at); end != at) {
          lineEnd = hasNewline(file_.substr(part.end, at - part.end)) ? lineEnd : end;
          at = end;
        } else {
          ++at;
        }
      }
      piece.comma = at < own.close();
      if (!piece.comma) {
        piece.end = lineEnd == kNone ? part.end : lineEnd;
        piece.untilComma = file_.substr(part.end, piece.end - part.end);
      } else {
        piece.untilComma = file_.substr(part.end, at - part.end);
        piece.end = at + 1;
        // Comments up to the end of the line are about this part, others about the next.
        for (std::size_t i = at + 1; i <= own.close();) {
          if (const std::size_t end = commentEnd(file_, i); end != i) {
            i = end;
            lineEnd = end;
          } else if (file_[i] == '\n' || i == own.close()) {
            piece.end = lineEnd != kNone && lineEnd > at ? lineEnd : piece.end;
            break;
          } else if (!isBlank(file_[i])) {
            break;
          } else {
            ++i;
          }
        }
        piece.afterComma = file_.substr(at + 1, piece.end - at - 1);
      }
      start = piece.end;
      pieces.push_back(piece);
    }
    return pieces;
  }

  // Text built piece by piece: what follows a // comment starts on a new line.
  struct Out {
    std::string text;
    bool inComment{false};
    void add(std::string_view piece, bool trivia, std::string_view newLine) {
      if (piece.empty()) {
        return;
      }
      if (inComment && !hasNewline(piece.substr(0, std::min(piece.find_first_not_of(" \t\r\n"), piece.size())))) {
        text += newLine;
        piece.remove_prefix(std::min(piece.find_first_not_of(' '), piece.size()));
      }
      text += piece;
      inComment = trivia && (commentsIn(piece).endsInOne || (piece.empty() && inComment));
    }
  };

  // What stays of a part that goes: the comments beside it.
  std::string comments(const Piece& piece, std::string_view newLine) {
    std::string text;
    if (const Comments above = commentsIn(piece.gap); !above.all.empty()) {
      text = piece.gap.substr(0, above.end);
      for (const std::string_view comment : above.all) {
        left_.emplace_back(comment);
      }
    }
    for (const std::string_view behind : {piece.untilComma, piece.afterComma}) {
      for (const std::string_view comment : commentsIn(behind).all) {
        text += text.empty() ? piece.gap : commentsIn(text).endsInOne ? newLine
                                                                      : " ";
        text += comment;
        left_.emplace_back(comment);
      }
    }
    return text;
  }

  std::string parts(const Node& own, const Node& before, const Node& after) {
    std::vector<const Node*> base;
    const std::vector<Entry> entries = arrange(own, before, after, base);
    const std::vector<Piece> pieces = cut(own);
    std::vector<bool> stays(own.parts.size(), false);
    for (const Entry& entry : entries) {
      if (entry.own != kNone) {
        stays[entry.own] = true;
      }
    }
    const std::string deeper = lineBreak_ + std::string{indentAt(file_, own.begin)} + "  ";
    // Comments beside a part that went come before the next one that stays.
    std::vector<std::string> left(own.parts.size() + 1);
    std::vector<std::string_view> gaps(own.parts.size());
    std::string pending;
    std::string_view line;  // the white space of a part that went, which began a line
    for (std::size_t i = 0; i < own.parts.size(); ++i) {
      gaps[i] = pieces[i].gap;
      if (stays[i]) {
        left[i] = std::exchange(pending, {});
        if (left[i].empty() && !line.empty() && !hasNewline(gaps[i]) && commentsIn(gaps[i]).all.empty()) {
          gaps[i] = line;
        }
        line = {};
        continue;
      }
      lose(textOf(own.parts[i]));
      const std::string beside = comments(pieces[i], hasNewline(gaps[i]) ? gaps[i].substr(0, gaps[i].find_first_not_of(" \t\r\n")) : deeper);
      pending += beside;
      line = beside.empty() && hasNewline(gaps[i]) ? gaps[i] : line;
    }
    left.back() = std::move(pending);

    // The first part stands where the first one stood.
    const std::string_view first =
        !pieces.empty() && std::ranges::all_of(pieces.front().gap, isBlank) ? pieces.front().gap : "";
    Out out{.text = std::string{file_.substr(own.begin, own.open - own.begin)}};
    const bool commaAtEnd = own.braces && !pieces.empty() && pieces.back().comma;
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const Entry& entry = entries[i];
      const bool last = i + 1 == entries.size();
      const bool comma = !last || commaAtEnd;
      if (entry.own == kNone) {
        const auto [gap, text] = added(own, entries, pieces, i, columnOf(own, out.text));
        out.add(i == 0 && gap.empty() ? first : gap, true, deeper);
        out.add(text, false, deeper);
        out.add(comma ? "," : "", false, deeper);
        continue;
      }
      const Piece& piece = pieces[entry.own];
      out.add(left[entry.own], true, deeper);
      std::string_view gap = gaps[entry.own];
      if (left[entry.own].empty() && std::ranges::all_of(gap, isBlank)) {
        gap = i == 0 ? first : gap.empty() ? " "
                                           : gap;
      } else if (i == 0 && entry.own != 0 && left[entry.own].empty()) {
        if (const std::size_t text = gap.find_first_not_of(" \t"); gap[text] == '/') {
          gap.remove_prefix(text);  // a comment on the line of the part that went
          out.add(first, true, deeper);
        }
      }
      out.add(gap, true, deeper);
      const Node& part = own.parts[entry.own];
      out.add(entry.after != nullptr ? changed(part, *base[entry.own], *entry.after) : std::string{textOf(part)}, false,
              deeper);
      if (piece.comma) {
        out.add(piece.untilComma, true, deeper);
        out.add(comma ? "," : "", false, deeper);
        out.add(piece.afterComma, true, deeper);
      } else {
        out.add(comma ? "," : "", false, deeper);
        out.add(piece.untilComma, true, deeper);
      }
    }
    out.add(left.back(), true, deeper);
    const std::size_t end = pieces.empty() ? own.open : pieces.back().end;
    std::string_view rest = file_.substr(end, own.close() - end);
    if (entries.empty() && left.back().empty() && commentsIn(rest).all.empty()) {
      rest = {};  // {}: nothing between the brackets
    }
    const std::string closing = lineBreak_ + std::string{indentAt(file_, own.close())};
    out.add(rest, true, closing);
    out.add(file_.substr(own.close(), 1), false, closing);
    return std::move(out.text);
  }

  // How far to the right the text is behind `out`, which starts where `own` does.
  [[nodiscard]] std::size_t columnOf(const Node& own, std::string_view out) const {
    if (const std::size_t newline = out.rfind('\n'); newline != std::string_view::npos) {
      return out.size() - newline - 1;
    }
    const std::size_t newline = own.begin == 0 ? std::string_view::npos : file_.rfind('\n', own.begin - 1);
    return own.begin - (newline == std::string_view::npos ? 0 : newline + 1) + out.size();
  }

  // White space and text of the new part `at` of the result: on a line of its own when the
  // part beside it has one, or when it does not fit.
  std::pair<std::string, std::string> added(const Node& own, const std::vector<Entry>& entries,
                                            const std::vector<Piece>& pieces, std::size_t at,
                                            std::size_t column) const {
    const Node& part = *entries[at].after;
    const auto beside = [&]() -> std::size_t {
      const auto usable = [&](const Entry& e) { return e.own != kNone && own.parts[e.own].role != Role::Fixed; };
      for (std::size_t i = at; i > 0; --i) {
        if (usable(entries[i - 1])) {
          return entries[i - 1].own;
        }
      }
      for (std::size_t i = at + 1; i < entries.size(); ++i) {
        if (usable(entries[i])) {
          return entries[i].own;
        }
      }
      return kNone;
    }();
    if (beside != kNone && hasNewline(pieces[beside].gap)) {
      const std::string_view indent = indentAt(file_, own.parts[beside].begin);
      return {lineBreak_ + std::string{indent}, fitted(after_, part, indent)};
    }
    const std::string indent = std::string{indentAt(file_, own.begin)} + "  ";
    std::string text = fitted(after_, part, indent);
    if (at > 0 && (hasNewline(text) || column + 2 + text.size() > kWidth)) {
      return {lineBreak_ + indent, std::move(text)};
    }
    return {at == 0 ? "" : " ", std::move(text)};
  }

  std::string_view file_;
  std::string_view before_;
  std::string_view after_;
  bool twoWay_;
  std::string lineBreak_;
  std::vector<std::string> lost_;
  std::vector<std::string> left_;
};

// Not inside an event handler, where a new entity has no components yet.
bool canMake(const flecs::world& world) {
  const flecs::entity probe = world.entity().set<Part>({});
  const bool made = probe.has<Part>();
  probe.destruct();
  return made;
}

}  // namespace

std::optional<MergedText> mergeTemplateText(flecs::entity templ, std::string_view file, std::string_view before,
                                            std::string_view after) {
  PLUM_ZONE_SCOPED;
  const flecs::world world = templ.world();
  if (!canMake(world)) {
    return std::nullopt;  // no template to compare with
  }
  const std::optional<Node> own = parseSource(world, file);
  const std::optional<Node> then = parseSource(world, before);
  const std::optional<Node> now = parseSource(world, after);
  const std::optional<std::string> wanted = own && now ? textOfFile(templ, after) : std::nullopt;
  if (!wanted) {
    return std::nullopt;
  }
  std::optional<MergedText> best;
  const auto consider = [&](MergedText merged) {
    if ((!best || merged.lost.size() < best->lost.size()) && textOfFile(templ, merged.text) == wanted) {
      best = std::move(merged);
    }
  };
  // What changed since they agreed; the file may say the rest in words the writer does not use.
  if (then) {
    consider(Merger{file, before, after}.merge(*own, *then, *now));
  }
  if (!best || !best->lost.empty()) {
    consider(Merger{file, file, after}.merge(*own, *own, *now));
  }
  return best;
}

bool canBeRead(flecs::entity templ, std::string_view text) {
  const flecs::world world = templ.world();
  return !canMake(world) || textOfFile(templ, text).has_value();
}

}  // namespace plum::detail
