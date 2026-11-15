"""交互验证：主菜单 → EVENTS → 关掉 SPIKE、把每局数量减到 0（UNLIMITED）→ 截图。

用法：python tools/probes/events_interact.py [out.png]
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import time

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")
SETTINGS_CANDIDATES = [
    os.path.join(os.environ.get("LOCALAPPDATA", "."), "OrbDuel", "events.json"),
    os.path.join(ROOT, "user", "events.json"),
]


def lparam(x, y):
    return (int(y) << 16) | (int(x) & 0xFFFF)


def click(hwnd, x, y):
    user32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam(x, y))
    time.sleep(0.05)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam(x, y))
    time.sleep(0.08)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lparam(x, y))
    time.sleep(0.3)


def client_size(hwnd):
    rect = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    return rect.right, rect.bottom


def to_client(cw, ch, lx, ly, logical_w=1280.0, logical_h=720.0):
    scale = min(cw / logical_w, ch / logical_h)
    off_x = (cw - logical_w * scale) * 0.5
    off_y = (ch - logical_h * scale) * 0.5
    return int(off_x + lx * scale), int(off_y + ly * scale)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "events-interact.png"
    for path in SETTINGS_CANDIDATES:
        if os.path.exists(path):
            os.remove(path)

    proc = subprocess.Popen([EXE], cwd=ROOT)
    hwnd = 0
    for _ in range(40):
        hwnd = user32.FindWindowW(None, "OrbDuel")
        if hwnd:
            break
        time.sleep(0.25)
    if not hwnd:
        print("window not found", flush=True)
        proc.kill()
        return 1

    user32.SetForegroundWindow(hwnd)
    time.sleep(1.5)
    cw, ch = client_size(hwnd)

    click(hwnd, *to_client(cw, ch, 640, 443))          # EVENTS
    time.sleep(0.5)
    click(hwnd, *to_client(cw, ch, 640, 433))          # SPIKE 行
    for _ in range(3):
        click(hwnd, *to_client(cw, ch, 712, 495))      # 每局数量 -
    time.sleep(0.4)

    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom)).save(out)
    print("shot ->", out, flush=True)

    proc.kill()
    proc.wait()

    found = None
    for path in SETTINGS_CANDIDATES:
        if os.path.exists(path):
            found = path
            break
    if found:
        with open(found, "r", encoding="utf-8") as handle:
            print("settings @", found, json.load(handle), flush=True)
    else:
        print("settings: MISSING", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
