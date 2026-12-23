# SPDX-License-Identifier: MPL-2.0
"""Reads and uses tests/gpu/accessibility_unix_program.cpp as a screen reader does: through
libatspi, the library Orca is built on, over a session bus and the accessibility bus.

Run by tools/atspi-test.sh, which provides the buses. What failed is said with the tree as it
was seen last.
"""

import os
import sys
import time

import gi

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, Gio, GLib  # noqa: E402

PROGRAM = "accessibility_unix_program"
PATIENCE = 15  # seconds; everything here takes far less than one


def pump():
    """What the program announced meanwhile (libatspi keeps copies of nodes)."""
    context = GLib.MainContext.default()
    while context.iteration(False):
        pass


def enable(on):
    """What a desktop does when a screen reader is started or stopped."""
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    bus.call_sync(
        "org.a11y.Bus",
        "/org/a11y/bus",
        "org.freedesktop.DBus.Properties",
        "Set",
        GLib.Variant("(ssv)", ("org.a11y.Status", "IsEnabled", GLib.Variant("b", on))),
        None,
        Gio.DBusCallFlags.NONE,
        10000,
    )


def applications():
    desktop = Atspi.get_desktop(0)
    desktop.clear_cache()
    return [desktop.get_child_at_index(i) for i in range(desktop.get_child_count())]


def nodes(node, depth=0):
    if node is None:
        return
    yield node, depth
    for i in range(node.get_child_count()):
        yield from nodes(node.get_child_at_index(i), depth + 1)


def tree():
    pump()
    for application in applications():
        if application is not None and application.get_name() == PROGRAM:
            application.clear_cache()
            return list(nodes(application))
    return []


def describe():
    lines = []
    try:
        names = [a.get_name() if a is not None else "(gone)" for a in applications()]
        lines.append(f"applications on the accessibility bus: {names}")
        for node, depth in tree():
            lines.append(f"{'  ' * depth}{node.get_role_name()} {node.get_name()!r} {node.get_attributes()}")
    except GLib.Error as error:
        lines.append(f"(reading on failed: {error.message})")
    return "\n".join(lines)


def fail(what):
    print(f"client: FAILED: {what}\n{describe()}", flush=True)
    sys.exit(1)


def until(what, look):
    """The first true result of `look`, asked again while nodes come and go."""
    end = time.monotonic() + PATIENCE
    last = None
    while time.monotonic() < end:
        try:
            found = look()
            if found:
                print(f"client: {what}: ok", flush=True)
                return found
        except GLib.Error as error:
            last = error.message
        time.sleep(0.05)
    return fail(f"{what} (after {PATIENCE} s; last error: {last})")


def named(name, *roles):
    for node, _ in tree():
        if node.get_name() == name and (not roles or node.get_role_name() in roles):
            return node
    return None


def expect(what, got, wanted):
    if got != wanted:
        fail(f"{what}: got {got!r}, wanted {wanted!r}")
    print(f"client: {what}: ok", flush=True)


def press(name):
    button = until(f"button {name!r}", lambda: named(name, "button", "push button"))
    if button.get_action_iface() is None:
        fail(f"{name!r} offers no actions")
    if not button.get_action_iface().do_action(0):
        fail(f"{name!r} refused to be pressed")


def field():
    for node, _ in tree():
        if node.get_text_iface() is not None and node.get_state_set().contains(Atspi.StateType.EDITABLE):
            return node
    return None


def main():
    x, y = float(sys.argv[1]), float(sys.argv[2])
    enable(True)
    until("the window", lambda: named("PLUM reader test"))
    until("a label", lambda: named("not pressed"))
    press("Press me")
    until("the label after the press", lambda: named("pressed 1"))

    place = named("Press me").get_component_iface().get_extents(Atspi.CoordType.SCREEN)
    if not (x < place.x < x + 400 and y < place.y < y + 300 and place.width > 10 and place.height > 10):
        fail(f"the button is at {place.x} {place.y}, {place.width} x {place.height}, not in the window at {x} {y}")
    print("client: the button's place on the screen: ok", flush=True)

    notes = until("the text field", field)
    text = notes.get_text_iface()
    content = "one two\nthree\nfour\nfive\nsix"
    expect("its length", Atspi.Text.get_character_count(text), len(content))
    expect("its text", Atspi.Text.get_text(text, 0, len(content)), content)
    expect("its caret", Atspi.Text.get_caret_offset(text), 0)
    Atspi.Text.set_caret_offset(text, 4)
    until("the caret moved by the reader", lambda: Atspi.Text.get_caret_offset(field().get_text_iface()) == 4)

    if not Atspi.Text.scroll_substring_to(
        field().get_text_iface(), len(content) - 3, len(content), Atspi.ScrollType.ANYWHERE
    ):
        fail("the text field refused to scroll to its last line")

    pear = until("a tree item", lambda: named("Pear"))
    attributes = pear.get_attributes()
    expect("an item's place and set", (attributes.get("posinset"), attributes.get("setsize")), ("2", "2"))

    enable(False)
    until("the program leaves the bus", lambda: not tree())
    # It looks once per frame: a reader that is back sooner has never been gone for it.
    until("the program knows it", lambda: "the reader is gone" in open(os.environ["LOG"], encoding="utf-8").read())
    enable(True)
    until("the program for a second reader", lambda: named("pressed 1"))
    press("Quit")


main()
