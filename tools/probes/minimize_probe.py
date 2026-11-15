"""一次性探针：把游戏窗口最小化 / 还原，检查是否无响应（D3D9 Present 在最小化时的经典卡死）。"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

SW_MINIMIZE = 6
SW_RESTORE = 9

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

    time.sleep(1.5)
    print("before minimize hung=%s" % user32.IsHungAppWindow(hwnd), flush=True)

    user32.ShowWindow(hwnd, SW_MINIMIZE)
    for i in range(6):
        time.sleep(1.0)
        print("minimized t+%ds hung=%s exited=%s"
              % (i + 1, user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)

    user32.ShowWindow(hwnd, SW_RESTORE)
    time.sleep(2.0)
    print("restored hung=%s exited=%s"
          % (user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)

    user32.ShowWindow(hwnd, SW_MINIMIZE)
    time.sleep(2.0)
    user32.ShowWindow(hwnd, SW_RESTORE)
    time.sleep(2.0)
    print("second round hung=%s exited=%s"
          % (user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)

    if proc.poll() is None:
        proc.kill()
        print("killed", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
