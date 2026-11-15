"""跑一局到结算页再抓窗口（游戏自带 --screenshot 会因为窗口失焦整帧全黑）。

用法（仓库根）：python tools/probes/result_shot.py [等待秒数] [额外的 orbduel 参数...]
例：python tools/probes/result_shot.py 3.0 --seed 4 --speed 8
   真实秒等待：对局时长 / 倍速 + 结算页停留（结算页只停 5 s，窗口很窄）。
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

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")
OUT = os.path.join(ROOT, "build", "result_d3d.png")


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
    wait = float(sys.argv[1]) if len(sys.argv) > 1 else 3.0
    extra = sys.argv[2:]
    proc = subprocess.Popen([EXE, "--no-menu"] + extra)
    try:
        time.sleep(1.5)
        found = find_window(proc.pid)
        if found is None:
            print("no window")
            return 1
        hwnd, rect = found
        # 先最小化再恢复：Windows 通常会把恢复的窗口带到最前并给它焦点
        user32.ShowWindow(hwnd, 6)   # SW_MINIMIZE
        time.sleep(0.3)
        user32.ShowWindow(hwnd, 9)   # SW_RESTORE
        time.sleep(0.3)
        user32.SwitchToThisWindow(hwnd, True)
        user32.SetForegroundWindow(hwnd)
        user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0001 | 0x0002)  # TOPMOST, NOSIZE|NOMOVE
        user32.BringWindowToTop(hwnd)
        time.sleep(0.3)
        # 点客户端左上角空白处，只为拿焦点（那里没有按钮）
        pt = wt.POINT(rect.left + 120, rect.top + 120)
        user32.SetCursorPos(pt.x, pt.y)
        time.sleep(0.15)
        user32.mouse_event(0x0002, 0, 0, 0, 0)
        time.sleep(0.06)
        user32.mouse_event(0x0004, 0, 0, 0, 0)
        time.sleep(wait)
        ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom)).save(OUT)
        print("shot ->", OUT)
        return 0
    finally:
        proc.kill()
        proc.wait()


if __name__ == "__main__":
    sys.exit(main())
