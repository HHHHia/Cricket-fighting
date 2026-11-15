"""对局连拍：起一局，按固定间隔抓窗口，用来找「特效被截断」这类瞬时问题。

用法：python tools/probes/burst_shot.py <map> <outdir> [帧数]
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
    map_id = sys.argv[1]
    outdir = sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 10
    os.makedirs(outdir, exist_ok=True)

    proc = subprocess.Popen([EXE, "--no-menu", "--map", map_id, "--speed", "4"])
    try:
        time.sleep(2.0)
        found = find_window(proc.pid)
        if found is None:
            print("no window")
            return 1
        _, rect = found
        hwnd, rect = found
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.5)
        for i in range(count):
            path = os.path.join(outdir, "f%02d.png" % i)
            ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom)).save(path)
            time.sleep(0.35)
        print("saved %d frames" % count)
        return 0
    finally:
        proc.kill()
        proc.wait()


if __name__ == "__main__":
    sys.exit(main())
