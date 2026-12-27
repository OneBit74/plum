# SPDX-License-Identifier: MPL-2.0
# Writes the licence texts of licenses/, licenses/lock.json and the tables of THIRD_PARTY.md
# from licenses/index.json. Run by tools/notices.sh, which provides the pinned sources.
#
#   notices.py <repository> tables              only the tables and lock.json (no sources, no network)
#   notices.py <repository> all <sources> <cache directory>
import glob
import hashlib
import json
import os
import re
import subprocess
import sys

RULE = "=" * 80
THIN = "-" * 80
LEGAL = re.compile(r"copyright\s*(\(c\)|©|\d|by\b|the\b)|\(c\)\s*\d{4}|©|public domain|SPDX-License|Licensed under", re.I)
COPYRIGHT_LINE = re.compile(r"^\W*(copyright\s*(\(c\)|©|\d|by\b)|\(c\)\s*\d|©)", re.I)

# "Copyright 2001-2014", "Copyright 2003 by": the name is in the next line.
OPEN_LINE = re.compile(r"( by|,| and)\s*$|copyright[\s\d,()c©-]*$", re.I)


def fail(message):
    sys.exit("notices: " + message)


def read(path):
    with open(path, "rb") as file:
        data = file.read()
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        text = data.decode("latin-1")
    return text.replace("\r\n", "\n").replace("\f", "")


def tidy(text):
    return "\n".join(line.rstrip() for line in text.expandtabs(4).split("\n")).strip("\n") + "\n"


def dedent(lines):
    width = min((len(line) - len(line.lstrip()) for line in lines if line.strip()), default=0)
    return [line[width:] for line in lines]


def comments(text):
    """The comments of a C, C++ or Rust file, without their decoration."""
    pattern = r"/\*.*?\*/|(?:^[ \t]*//[^\n]*(?:\n|\Z))+"
    for match in re.finditer(pattern, text, re.S | re.M):
        block = match.group(0)
        if block.startswith("/*"):
            lines = block[2:-2].split("\n")
            if all(line.lstrip().startswith("*") for line in lines[1:-1] if line.strip()):  # else a "*" is text
                lines = [re.sub(r"^\s*\*+(?=\s|$|/)", "", line) for line in lines]
        else:
            lines = [re.sub(r"^\s*//+[!/]?", "", line) for line in block.split("\n")]
        lines = [line.rstrip(" \t*/") if set(line.strip()) <= set("*/=-") else line.rstrip() for line in lines]
        yield tidy("\n".join(dedent([line.expandtabs(4) for line in lines])))


def legal_comments(texts, match=None, exclude=None):
    """The copyright comments of files. Files under the same words share one comment, which
    then has all their copyright lines in the place of its own."""
    groups = {}
    for text in texts:
        for block in comments(text):
            if not LEGAL.search(block):
                continue
            if (match and not re.search(match, block)) or (exclude and re.search(exclude, block)):
                continue
            rest, owners, joined = [], [], False  # rest: the lines, None where the owners were
            for line in block.rstrip("\n").split("\n"):
                if joined and line.strip():
                    owners[-1] += "\n" + line.strip()
                elif COPYRIGHT_LINE.match(line):
                    if not owners:
                        rest.append(None)
                    owners.append(line.strip(" *"))
                else:
                    rest.append(line)
                    joined = False
                    continue
                joined = bool(OPEN_LINE.search(line))
            words = " ".join(line for line in rest if line)
            begin = re.search(r"permission |redistribution |licensed under |SPDX-License", words, re.I)
            key = re.sub(r"\W+", " ", words[begin.start() if begin else 0 :]).strip().lower()
            groups.setdefault(key, (rest, []))[1].extend(owners)
    result = []
    for rest, owners in groups.values():
        unique = list(dict.fromkeys(owners))
        lines = ["\n".join(unique) if line is None else line for line in rest]
        result.append(tidy("\n".join(lines)))
    return result


class Notices:
    def __init__(self, repository, sources, cache):
        self.repository = repository
        self.sources = sources
        self.cache = cache
        self.index = json.loads(read(os.path.join(repository, "licenses/index.json")))

    # --- where texts come from ---

    def source(self, name):
        path = os.path.realpath(os.path.join(self.sources, name))
        if not os.path.exists(path):
            fail(f"tools/notices/sources.nix has no source '{name}'")
        return path

    def download(self, url):
        os.makedirs(self.cache, exist_ok=True)
        name = os.path.join(self.cache, hashlib.sha256(url.encode()).hexdigest()[:16] + "-" + os.path.basename(url))
        if not os.path.exists(name):
            subprocess.run(["curl", "-sSfL", "--proto", "=https", "-o", name + ".part", url], check=True)
            os.rename(name + ".part", name)
        return name

    def files(self, root, patterns):
        found = []
        for pattern in patterns:
            matches = sorted(p for p in glob.glob(os.path.join(root, pattern), recursive=True) if os.path.isfile(p))
            if not matches:
                fail(f"nothing matches {pattern} in {root}")
            found += matches
        return [read(path) for path in found]

    def part(self, recipe):
        if "rust" in recipe:
            return self.rust(recipe["rust"])
        if "url" in recipe:
            texts = [read(self.download(recipe["url"]))]
            if not recipe.get("headers"):
                return [tidy(texts[0])]
        elif "headers" in recipe:
            texts = self.files(self.source(recipe["source"]), recipe["headers"])
        else:
            text = read(os.path.join(self.source(recipe["source"]), recipe["file"]))
            if "between" in recipe:
                begin = text.find(recipe["between"][0])
                end = text.rfind(recipe["between"][1])
                if begin < 0 or end < begin:
                    fail(f"{recipe['file']} has changed: no text between {recipe['between']}")
                line_end = text.find("\n", end)
                text = text[begin : line_end if line_end >= 0 else len(text)]
            return [tidy(text)]
        blocks = legal_comments(texts, recipe.get("match"), recipe.get("exclude"))
        if not blocks:
            fail(f"no copyright comment for {recipe}")
        return blocks

    def text(self, recipes):
        parts = []
        for recipe in recipes:
            for part in self.part(recipe):
                if part not in parts:
                    parts.append(part)
        return f"\n{RULE}\n\n".join(parts)

    # --- Rust: the crates a target links, and the standard library ---

    def rust_library(self):
        """Rust's own sources of the standard library, with the crates it uses (library/vendor)."""
        version = read(os.path.join(self.sources, "rust-version")).strip()
        base = f"https://static.rust-lang.org/dist/rust-src-{version}.tar.xz"
        archive = self.download(base)
        with open(archive, "rb") as file:
            digest = hashlib.sha256(file.read()).hexdigest()
        if read(self.download(base + ".sha256")).split()[0] != digest:
            fail(f"{base}: wrong checksum")
        directory = os.path.join(self.cache, f"rust-src-{version}")
        if not os.path.isdir(directory):
            subprocess.run(["tar", "-xJf", archive, "-C", self.cache], check=True)
        return version, directory

    def linked_crates(self, manifest, target, arguments):
        """name, version and licence of each crate in the program: no build scripts' and
        procedural macros' crates, which run in the compiler."""
        environment = dict(os.environ, CARGO_HOME=os.path.join(self.cache, "cargo"), RUSTC_BOOTSTRAP="1",
                           RUSTC=os.path.join(self.source("rustc"), "bin/rustc"))
        command = [os.path.join(self.source("cargo"), "bin/cargo"), "tree", "--manifest-path", manifest, "--locked",
                   "--offline", "--target", target, "--edges", "normal,no-proc-macro", "--prefix", "none", "--no-dedupe",
                   "--format", "{p}|{l}"] + arguments
        output = subprocess.run(command, env=environment, check=True, capture_output=True, text=True,
                                cwd=os.path.dirname(manifest)).stdout
        crates = set()
        for line in output.splitlines():
            package, licence = line.replace(" (*)", "").split("|")
            fields = package.split()
            crates.add((fields[0], fields[1].lstrip("v"), licence, len(fields) > 2))  # path: in-tree
        return sorted(crates)

    def crate_texts(self, name, version, licence, directory):
        """The licence texts of a crate. With a choice of licences: MIT."""
        if licence not in self.index["crates"]["licenses"]:
            fail(f"{name} {version} has the licence '{licence}': read it, then add it to crates.licenses in licenses/index.json")
        wanted = re.compile(r"(^|/)(licen[sc]e|copying|copyright|notice|authors|unlicense)[^/]*$", re.I)
        paths = [os.path.relpath(p, directory) for p in glob.glob(directory + "/**/*", recursive=True) if os.path.isfile(p)]
        paths = sorted(p for p in paths if wanted.search(p) and not re.search(r"\.(rs|py)$|^(tests|examples|benches)/", p))
        if not paths:
            repository = self.index["crates"]["from_repository"]
            prefixes = [prefix for prefix in repository if name.startswith(prefix)]
            if prefixes:
                return self.repository_texts(name, directory, repository[max(prefixes, key=len)])
            fail(f"{name} {version} comes without a licence text: find it in its repository, then add the "
                 "crate to crates.from_repository in licenses/index.json")
        if any(re.search(r"MIT", p, re.I) for p in paths) or any("Permission is hereby granted" in read(os.path.join(directory, p)) for p in paths):
            paths = [p for p in paths if not re.search(r"apache|unlicense|llvm", p, re.I)]
        texts = [tidy(read(os.path.join(directory, p))) for p in paths]
        if name in self.index["crates"]["only_names_the_mit_licence"]:
            texts.append(tidy(read(self.rust_library()[1] + "/LICENSE-MIT")))
        if not any(re.search(r"Permission is hereby\s+granted|provided 'as-is'", t) for t in texts):
            fail(f"{name} {version}: no MIT or Zlib text in {paths}")
        return texts

    def repository_texts(self, name, directory, files):
        """Files of the commit the crate was published from, or of another one: FILE@COMMIT."""
        commit = json.loads(read(os.path.join(directory, ".cargo_vcs_info.json")))["git"]["sha1"]
        repository = re.search(r'^repository = "https://github.com/([^"]+?)/?"', read(os.path.join(directory, "Cargo.toml")), re.M)
        texts = []
        for file in files:
            file, _, other = file.partition("@")
            url = f"https://raw.githubusercontent.com/{repository.group(1)}/{other or commit}/{file}"
            texts.append(tidy(read(self.download(url))))
        if not any("Permission is hereby granted" in text for text in texts):
            fail(f"{name}: no MIT text in {files}")
        return texts

    def rust(self, platform):
        targets = self.index["crates"]["targets"][platform]
        accesskit = self.source("accesskit-c-src")
        vendor = self.source("accesskit-c-crates")
        version, library = self.rust_library()
        library_root = glob.glob(library + "/rust-src/lib/rustlib/src/rust/library")[0]
        crates, library_crates = set(), set()
        for target in targets:
            crates |= set(self.linked_crates(
                accesskit + "/Cargo.toml", target,
                ["--config", "source.crates-io.replace-with='plum'", "--config", f"source.plum.directory='{vendor}'"]))
            library_crates |= set(self.linked_crates(
                library_root + "/sysroot/Cargo.toml", target, ["--features", "backtrace,panic-unwind"]))
        crates = sorted(c for c in crates if not c[3])
        library_crates = sorted(c for c in library_crates if not c[3])

        groups = {}  # text -> what it is for
        def add(what, texts):
            for text in texts:
                key = re.sub(r"\W+", " ", text).strip().lower()
                users = groups.setdefault(key, ([], text))[0]
                if what not in users:
                    users.append(what)

        for name, number, licence, _ in crates:
            add(f"{name} {number}", self.crate_texts(name, number, licence, f"{vendor}/{name}-{number}"))
        std = f"Rust {version}'s standard library"
        add(std, [tidy(read(library + "/LICENSE-MIT"))])
        unicode_license = f"https://raw.githubusercontent.com/rust-lang/rust/{version}/LICENSES/Unicode-3.0.txt"
        add(f"{std} (Unicode tables)", [tidy(read(self.download(unicode_license)))])
        for part in ("backtrace", "stdarch", "portable-simd"):
            add(f"{std} ({part})", [tidy(read(f"{library_root}/{part}/LICENSE-MIT"))])
        add(f"{std} (compiler-builtins)", [tidy(read(library_root + "/compiler-builtins/LICENSE.txt"))])
        add(f"{std} (libm)", [tidy(read(library_root + "/compiler-builtins/libm/LICENSE.txt"))])
        add(f"{std} (libm)", legal_comments(self.files(library_root, ["compiler-builtins/libm/src/**/*.rs"]), "(?i)copyright"))
        add(f"{std} (memchr)", legal_comments(self.files(library_root, ["core/src/slice/memchr.rs"])))
        # Rust's REUSE.toml names this copyright; the files have none. The licence is Rust's.
        add(f"{std} (std::sync::mpmc)", ["Copyright 2019 The Crossbeam Project Developers\n\nMIT, as above.\n"])
        for name, number, licence, _ in library_crates:
            add(f"{name} {number}", self.crate_texts(name, number, licence, f"{library_root}/vendor/{name}-{number}"))

        lines = ["Rust code in AccessKit's C binding (accesskit-c) for " + ", ".join(targets), "",
                 "The crates accesskit-c links (cargo tree, without those only build scripts and procedural",
                 "macros use). Where there is a choice of licences, PLUM takes the MIT licence.", ""]
        lines += [f"  {name} {number}: {licence}" for name, number, licence, _ in crates]
        lines += ["", f"Rust {version}'s standard library (MIT or Apache-2.0, its Unicode tables Unicode-3.0) and the",
                  "crates in it:", ""]
        lines += [f"  {name} {number}: {licence}" for name, number, licence, _ in library_crates]
        parts = ["\n".join(lines) + "\n"]
        for users, text in groups.values():
            parts.append(wrap(", ".join(users) + ":") + f"\n{THIN}\n\n{text}")
        return parts

    # --- what is written ---

    def write_texts(self):
        directory = os.path.join(self.repository, "licenses")
        texts = {name: self.text(recipes) for name, recipes in self.index["texts"].items()}
        for name, text in texts.items():
            with open(os.path.join(directory, name), "w", encoding="utf-8") as file:
                file.write(text)

    def write_tables(self):
        path = os.path.join(self.repository, "THIRD_PARTY.md")
        groups = {}
        for component in self.index["components"]:
            groups.setdefault(component["group"], []).append(component)
        lines = []
        for group, components in groups.items():
            lines += [f"## {group}", "", "| What | Licence used | Text | Where |", "|---|---|---|---|"]
            for c in components:
                texts = ", ".join(f"`{text}`" for text in c["texts"])
                lines.append(f"| {c['name']} | {c['license']} | {texts} | {where(c)} |")
            lines.append("")
        begin, end = "<!-- tables: tools/notices.sh writes them from licenses/index.json -->\n", "<!-- end of the tables -->\n"
        text = read(path)
        if begin not in text or end not in text:
            fail("THIRD_PARTY.md has lost the marks around its tables")
        text = text[: text.index(begin)] + begin + "\n" + "\n".join(lines) + "\n" + text[text.index(end) :]
        with open(path, "w", encoding="utf-8") as file:
            file.write(text)

    def write_lock(self, with_sources):
        """What the committed texts were made from; tests/check_notices.cmake compares it."""
        path = os.path.join(self.repository, "licenses/lock.json")
        lock = json.loads(read(path)) if os.path.exists(path) else {}
        if with_sources:
            nodes = json.loads(read(os.path.join(self.repository, "flake.lock")))
            root = nodes["nodes"][nodes["root"]]["inputs"]
            ignored = self.index["inputs_without_notices"]
            lock["inputs"] = {name: nodes["nodes"][node]["locked"]["rev"]
                              for name, node in sorted(root.items()) if name not in ignored}
            lock["rust"] = read(os.path.join(self.sources, "rust-version")).strip()
            mingw = read(os.path.join(self.repository, "nix/llvm-mingw.nix"))
            lock["llvm-mingw"] = re.search(r'version = "([^"]+)"', mingw).group(1)
        lock["files"] = {}
        for name in ["index.json"] + sorted(set(self.index["texts"]) | set(self.index["handwritten"])):
            with open(os.path.join(self.repository, "licenses", name), "rb") as file:
                lock["files"][name] = hashlib.sha256(file.read()).hexdigest()
        with open(path, "w", encoding="utf-8") as file:
            json.dump(lock, file, indent=1)
            file.write("\n")


def where(component):
    names = {"macos": "macOS", "linux": "Linux", "linux-portable": "portable Linux", "macos-sdk": "macOS SDK", "windows": "Windows", "web": "web"}
    platforms = component.get("platforms")
    if not platforms:
        text = "everywhere"
    elif platforms == ["macos", "linux", "windows"]:
        text = "desktop"
    else:
        text = ", ".join(names[p] for p in platforms)
    option = component.get("option")
    options = {"accesskit": "builds with `PLUM_ACCESSKIT`", "profiling": "only builds with `PLUM_ENABLE_PROFILING`"}
    return text + (f"; {options[option]}" if option else "")


def wrap(text, width=90):
    lines, line = [], ""
    for word in text.split(" "):
        if line and len(line) + len(word) + 1 > width:
            lines.append(line)
            line = word
        else:
            line = f"{line} {word}" if line else word
    return "\n".join(lines + [line])


def main():
    repository, what = sys.argv[1:3]
    if what not in ("all", "tables"):
        fail(f"unknown command '{what}'")
    notices = Notices(repository, *(sys.argv[3:5] if what == "all" else ("", "")))
    if what == "all":
        notices.write_texts()
    notices.write_tables()
    notices.write_lock(what == "all")


main()
