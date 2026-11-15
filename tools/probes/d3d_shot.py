"""真实 D3D9 窗口截图：起一局、把窗口顶到最前、点一下客户端拿焦点，再抓窗口。

不用游戏自带的 --screenshot，避免「窗口没焦点 → 整帧不画 → 全黑」。
用法：python tools/probes/d3d_shot.py <map> <out.png> [等待秒数]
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
    map_id, out = sys.argv[1], sys.argv[2]
    wait = float(sys.argv[3]) if len(sys.argv) > 3 else 4.0

    proc = subprocess.Popen([EXE, "--no-menu", "--map", map_id])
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
        ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom)).save(out)
        print("shot ->", out)
        return 0
    finally:
        proc.kill()
        proc.wait()


if __name__ == "__main__":
    sys.exit(main())
