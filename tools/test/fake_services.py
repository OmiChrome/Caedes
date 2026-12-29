#!/usr/bin/env python3
"""Stands in for the tray, systemd and everything that has power over the machine, on the bus of the test.

usage: fake_services.py LOG [MEMBER TEXT]    logs one line for each call, and refuses MEMBER with TEXT
Nothing here can touch the machine. It ends if anyone else has one of the names.
"""
import sys
from gi.repository import Gio, GLib

LOGIN, SYSTEMD, TRAY = "org.freedesktop.login1", "org.freedesktop.systemd1", "org.kde.StatusNotifierWatcher"
SERVICES = [  # name, path, interface, and each method with what it takes
    ("org.kde.Shutdown", "/Shutdown", "org.kde.Shutdown", {"logout": "", "logoutAndShutdown": "", "logoutAndReboot": ""}),
    ("org.freedesktop.ScreenSaver", "/ScreenSaver", "org.freedesktop.ScreenSaver", {"Lock": ""}),
    (LOGIN, "/org/freedesktop/login1", LOGIN + ".Manager", {"PowerOff": "b", "Reboot": "b", "Suspend": "b"}),
    (TRAY, "/StatusNotifierWatcher", TRAY, {"RegisterStatusNotifierItem": "s"}),
    (SYSTEMD, "/org/freedesktop/systemd1", SYSTEMD + ".Manager", {"EnableUnitFiles": "as b b", "DisableUnitFiles": "as b", "Reload": ""}),
]
log = open(sys.argv[1], "a", buffering=1)
refuse, why = sys.argv[2:] or ("", "")


def on_call(bus, sender, path, interface, method, given, answer):
    log.write(f"{method} {given.unpack()}\n")
    if method == refuse:
        answer.return_dbus_error("org.freedesktop.DBus.Error.AccessDenied", why)
    else:
        answer.return_value(None)


bus = Gio.bus_get_sync(Gio.BusType.SESSION)
for name, path, interface, methods in SERVICES:
    xml = "".join(f'<method name="{m}">' + "".join(f'<arg type="{t}" direction="in"/>' for t in takes.split()) + "</method>" for m, takes in methods.items())
    node = Gio.DBusNodeInfo.new_for_xml(f'<node><interface name="{interface}">{xml}</interface></node>')
    bus.register_object(path, node.interfaces[0], on_call, None, None)
    ask = GLib.Variant("(su)", (name, 4))
    if bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName", ask, None, 0, 3000, None).unpack()[0] != 1:
        sys.exit("someone else has " + name)
log.write("ready\n")
GLib.MainLoop().run()
