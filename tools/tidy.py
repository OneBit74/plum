#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Runs clang-tidy on files, but not again on those that passed with the same content.

  tools/tidy.py <build directory> <file>...     (in the dev shell, after a build)

What a file's result depends on: itself and every header it includes, directly or not (found
by name in the sources and the build directory, whether an #if leaves them out or not), the
checks, the compiler flags of all targets and the Nix packages, which are all other headers.
Only passes are kept, in <build directory>/tidy-passed.

It also looks for what GCC's -Wshadow reports and clang's does not: a name in a lambda that is
also one around it which the lambda does not capture, or a member of the class. Clang's own
warning for it includes captures like [text = std::move(text)], which GCC and we allow.
"""

import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time

JOBS = 4  # each takes up to 1 GB
KEEP_SECONDS = 30 * 24 * 3600
SHADOW = "clang-diagnostic-shadow-uncaptured-local"
FINDING = re.compile(r"^(.+?):(\d+):(\d+): (?:warning|error|note): .*?(?:\[([^\]]*)\])?$")
INCLUDE = re.compile(rb'^[ \t]*#[ \t]*(?:include|embed)[ \t]*[<"]([^>"\n]+)[>"]', re.MULTILINE)


def digest(*parts):
    result = hashlib.sha256()
    for part in parts:
        result.update(part if isinstance(part, bytes) else part.encode())
        result.update(b"\0")
    return result.hexdigest()


class Sources:
    """Files by their name, with what they include."""

    def __init__(self, build):
        listed = subprocess.run(["git", "ls-files", "-z"], check=True, capture_output=True, text=True).stdout
        paths = [path for path in listed.split("\0") if path]
        for directory, directories, names in os.walk(build):
            directories[:] = [d for d in directories if d not in ("tidy-passed", "Testing")]
            paths += [os.path.join(directory, name) for name in names if name.endswith((".h", ".hpp", ".inc"))]
        self.by_name = {}
        for path in paths:
            self.by_name.setdefault(os.path.basename(path), []).append(path)
        self.read = {}

    def content(self, path):
        """Its hash and the files that its includes may mean."""
        if path not in self.read:
            with open(path, "rb") as file:
                data = file.read()
            included = set()
            for name in INCLUDE.findall(data):
                name = os.path.normpath(name.decode(errors="replace"))
                name = re.sub(r"^(\.\./)+", "", name)
                for found in self.by_name.get(os.path.basename(name), []):
                    if found == name or found.endswith("/" + name):
                        included.add(found)
            self.read[path] = (hashlib.sha256(data).hexdigest(), included)
        return self.read[path]

    def closure(self, path):
        seen = {path}
        left = [path]
        while left:
            for found in self.content(left.pop())[1]:
                if found not in seen:
                    seen.add(found)
                    left.append(found)
        return sorted(seen)


def flags(build):
    """Every set of compiler flags in the build, without the files."""
    with open(os.path.join(build, "compile_commands.json"), encoding="utf-8") as file:
        commands = json.load(file)
    sets = {re.sub(r" -o \S+ -c .*", "", entry["command"]) for entry in commands}
    return "\n".join(sorted(sets))


def is_init_capture(path, line, column):
    """Whether the name there is one a lambda's capture makes: [name = value]."""
    with open(path, "rb") as file:
        lines = file.read().split(b"\n")
    here = lines[line - 1]
    if not re.match(rb"\w+\s*[={(]", here[column - 1:] + b"\n" + b"\n".join(lines[line:line + 2])):
        return False  # auto [a, b] has none of these after a name
    closed = 0
    for char in reversed(b"\n".join([*lines[:line - 1], here[:column - 1]])):
        if char in b")]}":
            closed += 1
        elif char in b"([{":
            if closed == 0:
                return char == ord("[")
            closed -= 1
    return False


def without_init_captures(output):
    """clang-tidy's output without those findings, and whether other names clash."""
    kept = []
    clash = False
    keep = True
    for text in output.splitlines(keepends=True):
        finding = FINDING.match(text.rstrip("\n"))
        if finding and finding[4]:  # notes, and the lines of code, belong to the finding before
            shadow = SHADOW in finding[4].split(",")
            keep = not (shadow and is_init_capture(finding[1], int(finding[2]), int(finding[3])))
            clash = clash or (shadow and keep)
        if keep:
            kept.append(text)
    return "".join(kept), clash


def main():
    build, files = sys.argv[1], sys.argv[2:]
    root = os.getcwd()
    command = ["clang-tidy", "-p", build, "--quiet", "--extra-arg=-Wno-pragma-once-outside-header"]
    # Not an error for clang-tidy itself: which of them count is decided here.
    command += [f"--checks={SHADOW}", f"--warnings-as-errors=-{SHADOW}",
                "--extra-arg=-Wshadow-uncaptured-local", "--extra-arg=-Wno-error=shadow-uncaptured-local"]
    # Files without a compile command (headers) get one from a similar file, which may be of a
    # target that does not see all modules: they get every module's headers.
    for module in sorted(os.listdir("plum")):
        include = os.path.join(root, "plum", module, "include")
        if os.path.isdir(include):
            command.append(f"--extra-arg=-I{include}")

    with open(".clang-tidy", "rb") as file:
        checks = file.read()
    with open(__file__, "rb") as file:
        itself = file.read()
    # A program of nixpkgs is a script that names the compiler's headers.
    with open(os.path.realpath(shutil.which("clang-tidy")), "rb") as file:
        program = file.read()
    packages = {name: value for name, value in os.environ.items() if name.startswith("NIX_CFLAGS")}
    common = digest(checks, itself, program, " ".join(command), flags(build), json.dumps(packages, sort_keys=True))

    passed = os.path.join(build, "tidy-passed")
    os.makedirs(passed, exist_ok=True)
    for name in os.listdir(passed):
        if os.stat(os.path.join(passed, name)).st_mtime < time.time() - KEEP_SECONDS:
            os.remove(os.path.join(passed, name))

    sources = Sources(build)
    due = []
    for path in files:
        key = digest(common, path, *(f"{p} {sources.content(p)[0]}" for p in sources.closure(path)))
        mark = os.path.join(passed, key)
        if os.path.exists(mark):
            os.utime(mark)
        else:
            due.append((path, mark))
    print(f"check: note: {len(files)} files changed, {len(due)} looked at", flush=True)

    failed = []
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        jobs = {pool.submit(subprocess.run, [*command, path], capture_output=True, text=True): (path, mark) for path, mark in due}
        for job in concurrent.futures.as_completed(jobs):
            path, mark = jobs[job]
            result = job.result()
            output, clash = without_init_captures(result.stdout)
            if result.returncode == 0 and not clash:
                with open(mark, "w", encoding="utf-8") as file:
                    file.write(path + "\n")
                print(f"ok      {path}", flush=True)
            else:
                failed.append(path)
                print(f"FAILED  {path}\n{output}{result.stderr}", flush=True)
    if failed:
        print(f"tidy: {len(failed)} of {len(due)} files failed: {' '.join(sorted(failed))}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
