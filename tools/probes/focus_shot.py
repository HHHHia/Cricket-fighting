"""起一局，把窗口点到前台，然后在指定游戏时间用 --screenshot 存图。

用法：python tools/probes/focus_shot.py <map> <out.png> <shot-at>
点击落在标题栏中间，只为拿焦点，不会碰到游戏里的按钮。
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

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
    map_id, out, shot_at = sys.argv[1], sys.argv[2], sys.argv[3]
    proc = subprocess.Popen([EXE, "--no-menu", "--map", map_id,
                             "--screenshot", out, "--shot-at", shot_at])
    try:
        time.sleep(1.5)
        found = find_window(proc.pid)
        if found is None:
            print("no window")
            return 1
        hwnd, rect = found
        # 先把窗口顶到最前（不然点标题栏点到的是前面的浏览器），再点一下拿焦点
        HWND_TOPMOST = -1
        SWP_NOMOVE = 0x0002
        SWP_NOSIZE = 0x0001
        user32.SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE)
        time.sleep(0.2)
        # 点标题栏正中：只为把窗口拿到前台，避免点到游戏里的按钮
        pt = wt.POINT((rect.left + rect.right) // 2, rect.top + 10)
        user32.SetCursorPos(pt.x, pt.y)
        time.sleep(0.1)
        user32.mouse_event(0x0002, 0, 0, 0, 0)
        time.sleep(0.05)
        user32.mouse_event(0x0004, 0, 0, 0, 0)
        proc.wait(timeout=float(shot_at) + 12.0)
        print("done, exit", proc.returncode)
        return 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    sys.exit(main())
