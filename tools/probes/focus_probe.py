"""一次性探针：模拟 Alt+Tab 疯狂切换焦点，检查主循环阻塞与「未响应」。"""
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
    log_path = os.path.join(ROOT, "orbduel.log")
    if os.path.exists(log_path):
        os.remove(log_path)

    proc = subprocess.Popen([EXE, "--no-menu", "--seconds", "60"], cwd=ROOT)
    hwnd = 0
    for _ in range(80):
        hwnd = user32.FindWindowW(None, "OrbDuel")
        if hwnd:
            break
        time.sleep(0.2)
    if not hwnd:
        print("window not found", flush=True)
        proc.kill()
        return 1

    user32.SetForegroundWindow(hwnd)
    time.sleep(2.0)
    print("before switching hung=%s" % user32.IsHungAppWindow(hwnd), flush=True)

    shell = user32.GetShellWindow()
    hung_seen = 0
    for i in range(30):
        user32.SetForegroundWindow(shell)
        time.sleep(0.07)
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.07)
        if user32.IsHungAppWindow(hwnd):
            hung_seen += 1
            print("HUNG at switch", i, flush=True)

    print("switching done, hung checks:", hung_seen, flush=True)
    time.sleep(2.0)
    print("after switching hung=%s exited=%s"
          % (user32.IsHungAppWindow(hwnd), proc.poll() is not None), flush=True)

    if proc.poll() is None:
        proc.kill()

    print("--- log ---", flush=True)
    if os.path.exists(log_path):
        with open(log_path, "r", encoding="utf-8", errors="replace") as handle:
            for line in handle.readlines():
                print(line.rstrip(), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
