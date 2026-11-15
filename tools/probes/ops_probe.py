"""一次性探针：进入对局后依次做 拖窗口 / F11 全屏 / R 重开 / ESC 回菜单，每步检查是否无响应。"""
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
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def client_to_screen(hwnd, x, y):
    point = wt.POINT(int(x), int(y))
    user32.ClientToScreen(hwnd, ctypes.byref(point))
    return point.x, point.y


def click_screen(sx, sy):
    user32.SetCursorPos(int(sx), int(sy))
    time.sleep(0.12)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.06)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.3)


def send_key(hwnd, vk):
    user32.PostMessageW(hwnd, WM_KEYDOWN, vk, 0x00010001)
    time.sleep(0.05)
    user32.PostMessageW(hwnd, WM_KEYUP, vk, 0xC0010001)
    time.sleep(0.3)


def report(label, hwnd, proc):
    print("%-22s hung=%s exited=%s" % (label, user32.IsHungAppWindow(hwnd),
                                       proc.poll() is not None), flush=True)


def shot(name):
    ImageGrab.grab().save(os.path.join(ROOT, "build", name))
    print("shot ->", name, flush=True)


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
    sx, sy = client_to_screen(hwnd, 640, 248)
    click_screen(sx, sy)
    sx, sy = client_to_screen(hwnd, 1130, 676)
    click_screen(sx, sy)
    time.sleep(2.0)
    report("in match", hwnd, proc)

    for w, h in [(1600, 900), (900, 600), (1400, 1000), (1280, 720)]:
        user32.MoveWindow(hwnd, 60, 60, w, h, True)
        time.sleep(1.2)
        report("resize %dx%d" % (w, h), hwnd, proc)

    send_key(hwnd, 0x7A)   # F11
    time.sleep(1.2)
    report("F11 on", hwnd, proc)
    shot("key-fullscreen.png")

    send_key(hwnd, 0x7A)   # F11
    time.sleep(1.2)
    report("F11 off", hwnd, proc)

    send_key(hwnd, 0x52)   # R
    time.sleep(1.5)
    report("R restart", hwnd, proc)

    # 点一次底部 SPEED 按钮（逻辑坐标 640,690 附近）
    sx, sy = client_to_screen(hwnd, 640, 690)
    click_screen(sx, sy)
    time.sleep(0.8)
    report("click speed", hwnd, proc)

    send_key(hwnd, 0x1B)   # ESC
    time.sleep(1.5)
    report("ESC to menu", hwnd, proc)
    shot("key-after-esc.png")

    time.sleep(2.0)
    report("idle in menu", hwnd, proc)

    if proc.poll() is None:
        proc.kill()
        print("killed", flush=True)

    print("--- log tail ---", flush=True)
    if os.path.exists(log_path):
        with open(log_path, "r", encoding="utf-8", errors="replace") as handle:
            for line in handle.readlines()[-16:]:
                print(line.rstrip(), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
