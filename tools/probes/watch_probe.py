"""一次性探针：1x 正常速度跑一整局，每 0.5 秒检查是否无响应。"""
import ctypes
import os
import subprocess
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def main():
    args = sys.argv[1:] or ["--no-menu", "--seconds", "70"]
    proc = subprocess.Popen([EXE] + args, cwd=ROOT)
    hwnd = 0
    for _ in range(60):
        hwnd = user32.FindWindowW(None, "OrbDuel")
        if hwnd:
            break
        time.sleep(0.2)

    hung_checks = 0
    ticks = 0
    while proc.poll() is None:
        time.sleep(0.5)
        ticks += 1
        if hwnd and user32.IsHungAppWindow(hwnd):
            hung_checks += 1
            print("HUNG at %.1fs" % (ticks * 0.5), flush=True)
        if ticks % 20 == 0:
            print("t=%.0fs alive hung_total=%d" % (ticks * 0.5, hung_checks), flush=True)
        if ticks > 400:
            print("timeout", flush=True)
            proc.kill()
            break

    print("exited code=%s hung_total=%d" % (proc.poll(), hung_checks), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
