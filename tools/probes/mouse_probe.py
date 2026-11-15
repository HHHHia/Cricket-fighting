"""一次性探针：真实鼠标点击（SendInput 级别）走「主菜单 → 选角页 → 对局」，观察是否无响应。
会短暂移动鼠标，结束后恢复到原位。"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def client_to_screen(hwnd, x, y):
    point = wt.POINT(int(x), int(y))
    user32.ClientToScreen(hwnd, ctypes.byref(point))
    return point.x, point.y


def click_screen(sx, sy):
    user32.SetCursorPos(sx, sy)
    time.sleep(0.12)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.06)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.3)


def shot(path):
    ImageGrab.grab().save(path)
    print("shot ->", os.path.basename(path), flush=True)


def main():
    saved = wt.POINT()
    user32.GetCursorPos(ctypes.byref(saved))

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
    shot(os.path.join(ROOT, "build", "mouse-1-menu.png"))

    sx, sy = client_to_screen(hwnd, 640, 248)
    click_screen(sx, sy)
    shot(os.path.join(ROOT, "build", "mouse-2-select.png"))

    sx, sy = client_to_screen(hwnd, 1130, 676)
    click_screen(sx, sy)
    time.sleep(1.0)
    shot(os.path.join(ROOT, "build", "mouse-3-match.png"))

    for i in range(12):
        time.sleep(1.0)
        print("t+%ds hung=%s exited=%s"
              % (i + 1, user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)
        if proc.poll() is not None:
            break

    shot(os.path.join(ROOT, "build", "mouse-4-after.png"))
    user32.SetCursorPos(saved.x, saved.y)

    if proc.poll() is None:
        proc.kill()
        print("killed", flush=True)

    print("--- log tail ---", flush=True)
    if os.path.exists(log_path):
        with open(log_path, "r", encoding="utf-8", errors="replace") as handle:
            for line in handle.readlines()[-15:]:
                print(line.rstrip(), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
