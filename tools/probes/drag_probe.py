"""一次性探针：按住标题栏拖动窗口，拖动期间检查是否无响应（DWM 模态循环 + D3D9 Present 的经典卡顿）。"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def main():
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
    time.sleep(1.5)

    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    print("window rect", rect.left, rect.top, rect.right, rect.bottom, flush=True)

    # 标题栏上的一个点
    grab_x = rect.left + (rect.right - rect.left) // 2
    grab_y = rect.top + 12
    print("grab at", grab_x, grab_y, flush=True)

    user32.SetCursorPos(grab_x, grab_y)
    time.sleep(0.2)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.2)

    hung_seen = 0
    for step in range(40):
        x = grab_x + (60 if step < 20 else -60)
        y = grab_y + (40 if step < 20 else -40)
        user32.SetCursorPos(x, y)
        time.sleep(0.08)
        if user32.IsHungAppWindow(hwnd):
            hung_seen += 1
            print("HUNG during drag at step", step, flush=True)
    print("drag done, hung checks triggered:", hung_seen, flush=True)

    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(1.5)
    print("after drop hung=%s exited=%s"
          % (user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)

    time.sleep(2.0)
    print("idle hung=%s exited=%s"
          % (user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)

    if proc.poll() is None:
        proc.kill()
        print("killed", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
