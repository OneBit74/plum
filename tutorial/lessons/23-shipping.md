# Shipping it

**After this lesson** you have a file that you can give to somebody else.

## A build for others

So far you used the preset `debug`. It checks a lot while it runs and is slow. For others, build the
other one:

```sh
cmake --preset release
cmake --build --preset release
```

The compiler now works harder to make the program fast and small. The Inspector is gone from it, because
of the `#ifndef NDEBUG` in lesson 19.

## Name, icon, version

The program still has the names from the template. Open `CMakeLists.txt` and look at these lines:

```cmake
project(my_app VERSION 0.1.0 LANGUAGES CXX)
```

```cmake
plum_program(my_app ICON icon)
```

```cmake
plum_package(my_app
  TITLE "My app"
  DESCRIPTION "My PLUM application"
  MAINTAINER "Your Name <you@example.com>")
```

- **The version** tells people whether they have the newest one. Raise it each time you give the program
  away.
- **The icon** is in the folder `icon`: one picture in several sizes. Replace all of them.
- **`TITLE`** is the name in the menu of the desktop and of the app on a Mac, **`MAINTAINER`** whom to write to. Everybody who
  gets the package can read that address.

Change the title of the window in `main.cpp` as well, and the name of the folder for the settings if you
like. Do that now and not later. A program with a new name for its folder does not find the old tasks.

If you also want to replace `my_app` itself, "Renaming the project" in the
[template's README](../../template/README.md) lists all places.

## Making a package

A **package** is one file with everything the program needs. How you make it depends on the system.

**Windows, Linux and macOS.** `cpack` comes with CMake and makes the package. For this, build with PLUM's
SDK instead of Nix: "Without nix" in the [template's README](../../template/README.md) says how. The
reason is that a program built with Nix uses libraries that only exist on computers with Nix. Then:

```sh
cd build/release
cpack
```

The result is in the folder `packages` in there. On Windows it is a `.zip` to unpack and start, and on
Linux a `.deb` to install and a `.tar.gz` that runs from anywhere. On macOS it is a `.dmg`: open it, and
drag your app into the folder Applications.

A Linux program needs a system at least as new as the one you built it on. "Packages of your own
program" in the [guide](../../docs/GUIDE.md) shows how to build for older ones.

A Mac app needs one more line before you give it away. macOS wants every app to be **signed**: a seal over
all its files that shows whether somebody changed them. PLUM does not sign your app by itself, as it is
yours. Put this above `plum_package`:

```cmake
plum_sign_mac_app(my_app)
```

This seal names nobody. So on another Mac your app does not start at once: macOS says that it cannot check
it. Whoever trusts you opens System Settings, goes to Privacy & Security and chooses "Open Anyway". A seal
with your name, which spares them that, needs a paid Apple account. "A program for macOS" in the guide
says how.

**Other people with Nix,** on Linux and macOS, need no package. Put your project on GitHub and they can
start it with one command, with your names in it:

```sh
nix run github:your-name/my-app
```

Try `nix run` in your own project first. As in lesson 2, Nix only sees files that Git knows. If it does
not find `todo.cpp` or a template, run `git add .`.

## What belongs to it

Your code belongs to you, and you choose its licence, open or not. The libraries in your program ask for a
little in return: their licences must come with it. `plum_package` puts them into the package, in
a folder `doc`. Two things are left for you:

- Tell people where to get the source of PLUM. A link to its page on GitHub is enough.
- If you add a font or a picture, check its licence and put it next to the file.

This is a summary and no legal advice. "Licences: giving a program away" in the guide has the details.

## Try it before they do

A program that works for you has your files, your settings and your fonts around it. So test the package
itself, best on another computer:

1. Unpack or install it, and start it from there.
2. Do you see the text and the plum? If not, their files are not in the package. Look at
   `plum_add_assets`.
3. Add a task, close the program, start it again. Is it there?

The first start is worth a look of its own. New users have no saved tasks, and you have not seen that for a
long time. Start the program without your settings:

```sh
PLUM_SETTINGS_PATH=none ./my_app
```

In PowerShell on Windows, write `$env:PLUM_SETTINGS_PATH="none"` first, and then start the program.

## The end, and what now

In lesson 2 you opened an empty window. Now you have an app that keeps its data, forgives mistakes, moves,
speaks, tests itself and can be given away. The whole program is in
[examples/tasks](../../examples/tasks).

What comes next depends on what you want to build:

- A program with documents: look for "File dialogs", "Native windows" and "MenuBar" in the
  [guide](../../docs/GUIDE.md).
- A tool with a lot of data: "ListView", "TableView" and "TreeView" show thousands of rows.
- A game: "Gamepads" and "Embedding in a game".

And if something in these lessons was hard to understand, tell us: open an issue on
[GitHub](https://github.com/OneBit74/plum/issues). You know best where you got stuck. We no
longer do.
