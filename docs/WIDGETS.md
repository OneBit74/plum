# Widget libraries

Libraries of widgets for programs made with [PLUM](../README.md). A program takes them as source and compiles
them itself; the guide's section [Widgets in a library](GUIDE.md#widgets-in-a-library) says how.

| Library | What it has | PLUM | Licence |
|---|---|---|---|

None is listed yet.

## Adding yours

Start from [`widget-template/`](../widget-template/README.md) and open a pull request that adds a row to the
table: the library's name with a link, its widgets in a few words, the PLUM version it is written for, its licence.
It should

- build with a `plum_widget_library` call, and have a tagged version;
- have a prefix no other library in the table has (its `NAME`);
- have a licence, and a picture of the widgets in its README.

A library in the table is its author's: being listed does not mean that PLUM's maintainers have checked it.
