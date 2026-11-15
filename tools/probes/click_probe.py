"""一次性探针：用 PostMessage 模拟点击，走「主菜单 → 选角页 → 对局」这条路径，
每次点击后截屏，最后检查进程是否无响应并打印日志尾部。"""
import ctypes
import ctypes.wintypes as wt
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

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def lparam(x, y):
    return (int(y) << 16) | (int(x) & 0xFFFF)


def click(hwnd, x, y):
    user32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam(x, y))
    time.sleep(0.05)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam(x, y))
    time.sleep(0.08)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lparam(x, y))
    time.sleep(0.25)


def shot(path):
    ImageGrab.grab().save(path)
    print("shot ->", path, flush=True)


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
    log_path = os.path.join(ROOT, "orbduel.log")
    if os.path.exists(log_path):
        os.remove(log_path)

    proc = subprocess.Popen([EXE], cwd=ROOT)
    hwnd = 0
    for _ in range(60):
        hwnd = user32.FindWindowW(None, "OrbDuel")
        if hwnd:
            break
        time.sleep(0.25)
    if not hwnd:
        print("window not found", flush=True)
        proc.kill()
        return 1

    user32.SetForegroundWindow(hwnd)
    time.sleep(1.2)
    cw, ch = client_size(hwnd)
    print("client", cw, ch, flush=True)
    shot(os.path.join(ROOT, "build", "click-1-menu.png"))

    # 主菜单 START GAME
    x, y = to_client(cw, ch, 640, 248)
    print("click START GAME at", x, y, flush=True)
    click(hwnd, x, y)
    time.sleep(1.0)
    shot(os.path.join(ROOT, "build", "click-2-select.png"))

    # 选角页 FIGHT
    x, y = to_client(cw, ch, 1130, 676)
    print("click FIGHT at", x, y, flush=True)
    click(hwnd, x, y)
    time.sleep(1.5)
    shot(os.path.join(ROOT, "build", "click-3-match.png"))

    # 等几秒看是否卡死
    for i in range(6):
        time.sleep(1.0)
        hung = user32.IsHungAppWindow(hwnd)
        exited = proc.poll() is not None
        print("t+%ds hung=%s exited=%s" % (i + 1, hung, exited), flush=True)
        if exited:
            break

    shot(os.path.join(ROOT, "build", "click-4-after.png"))

    if proc.poll() is None:
        proc.kill()
        print("killed process", flush=True)

    print("--- log tail ---", flush=True)
    if os.path.exists(log_path):
        with open(log_path, "r", encoding="utf-8", errors="replace") as handle:
            lines = handle.readlines()
        for line in lines[-20:]:
            print(line.rstrip(), flush=True)
    else:
        print("(no log)", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
