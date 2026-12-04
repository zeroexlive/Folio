#!/usr/bin/env python3
"""Capture Folio surface screenshots under Xvfb.

Usage: capture-screenshots.py <folio-binary> <workspace> <file> <out-dir>

Requires Xvfb, ffmpeg (x11grab), and python-xlib. A throwaway HOME with a
local assistant profile is used so the Assistant rail item appears; no
provider request is made. Collaboration appears when folio-collab-host is
next to the binary. Coordinates match ui_tokens.h (56px icon rail, 48px
items) at 1440x900.
"""
import json
import os
import subprocess
import sys
import time

try:
    from Xlib import X, display
    from Xlib.ext import xtest
except ImportError:
    sys.exit("python-xlib required: pip install python-xlib")

DISPLAY = ":98"
WIDTH, HEIGHT = 1440, 900
RAIL_X = 28
# Rail item centers: title bar ~56px, pad 8, item 48, gap 6.
RAIL_Y = [88 + 54 * i for i in range(8)]
SETTINGS_Y = HEIGHT - 52


def click(disp, x, y):
    xtest.fake_input(disp, X.MotionNotify, x=x, y=y)
    disp.sync()
    time.sleep(0.15)
    xtest.fake_input(disp, X.ButtonPress, 1)
    disp.sync()
    time.sleep(0.1)
    xtest.fake_input(disp, X.ButtonRelease, 1)
    disp.sync()


def grab(out_dir, name):
    path = os.path.join(out_dir, name + ".png")
    subprocess.run(
        ["ffmpeg", "-y", "-loglevel", "error", "-f", "x11grab",
         "-video_size", f"{WIDTH}x{HEIGHT}", "-i", DISPLAY,
         "-frames:v", "1", path],
        env={**os.environ, "DISPLAY": DISPLAY}, check=True)
    print(path)


def main():
    binary, workspace, source_file, out_dir = sys.argv[1:5]
    os.makedirs(out_dir, exist_ok=True)
    home = os.path.join(out_dir, "home")
    profile_dir = os.path.join(home, ".config", "folio")
    os.makedirs(profile_dir, exist_ok=True)
    with open(os.path.join(profile_dir, "assistant.json"), "w") as fh:
        json.dump({"version": 1, "profile": {
            "id": "local", "name": "Local model",
            "baseUrl": "http://127.0.0.1:11434/v1", "model": "local-model",
            "credential": {"type": "none", "name": ""},
            "limits": {"contextBytes": 32768, "outputBytes": 8192,
                       "timeoutMs": 30000},
        }}, fh)

    xvfb = subprocess.Popen(
        ["Xvfb", DISPLAY, "-screen", "0", f"{WIDTH}x{HEIGHT}x24"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1)
    env = {**os.environ, "DISPLAY": DISPLAY, "HOME": home,
           "XDG_DATA_HOME": os.path.join(out_dir, "data"),
           "XDG_CONFIG_HOME": os.path.join(home, ".config"),
           "FOLIO_ASSISTANT_HOST_PATH": os.path.join(
               os.path.dirname(os.path.abspath(binary)),
               "folio-assistant-host")}
    folio = subprocess.Popen([binary, workspace, source_file], env=env,
                             stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL)
    try:
        time.sleep(4)
        if folio.poll() is not None:
            sys.exit("folio exited during screenshot capture")
        disp = display.Display(DISPLAY)
        surfaces = [
            ("01-explorer", None),
            ("02-search", RAIL_Y[1]),
            ("03-source-control", RAIL_Y[2]),
            ("04-extensions", RAIL_Y[3]),
            ("05-assistant", RAIL_Y[5]),
            ("06-collaboration", RAIL_Y[6]),
            ("07-settings", SETTINGS_Y),
        ]
        for name, y in surfaces:
            if y is not None:
                click(disp, RAIL_X, y)
                time.sleep(1.5)
            grab(out_dir, name)
        # Run last: it executes the current file and opens the output panel.
        click(disp, RAIL_X, RAIL_Y[6])  # close collaboration panel
        time.sleep(0.5)
        click(disp, RAIL_X, RAIL_Y[0])
        time.sleep(1)
        click(disp, RAIL_X, RAIL_Y[4])
        time.sleep(2.5)
        grab(out_dir, "08-run-output")
    finally:
        folio.terminate()
        xvfb.terminate()


if __name__ == "__main__":
    main()
