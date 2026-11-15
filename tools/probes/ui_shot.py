"""抓一张主菜单截图：启动 orbduel，等窗口出来，按窗口矩形截图，然后杀掉。

用法：python tools/probes/ui_shot.py before.png
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def find_window(pid):
    hits = []

    def cb(hwnd, _):
        owner = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            rect = wt.RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(rect))
            if rect.right - rect.left > 200 and rect.bottom - rect.top > 200:
                hits.append((hwnd, rect))
        return True

    proc = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)(cb)
    user32.EnumWindows(proc, 0)
    return hits[0] if hits else None


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "menu.png"
    proc = subprocess.Popen([EXE])
    try:
        time.sleep(2.5)
        found = find_window(proc.pid)
        if found is None:
            print("no window")
            return 1
        hwnd, rect = found
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.8)
        ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom)).save(out)
        print("shot ->", out)
        return 0
    finally:
        proc.kill()
        proc.wait()


if __name__ == "__main__":
    sys.exit(main())
