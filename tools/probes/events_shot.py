"""抓一张「随机事件设置页」截图：启动 orbduel → 点主菜单 EVENTS → 截窗口 → 杀掉。

用法：
    python tools/probes/events_shot.py out.png          # 英文界面
    python tools/probes/events_shot.py out.png zh       # 中文界面（等价于 --lang zh）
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

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXE = os.path.join(ROOT, "build", "bin", "orbduel.exe")


def click(hwnd, x, y):
    """窗口客户区坐标 → 屏幕坐标，用真实鼠标事件点一下（PostMessage 有时被 SDL 丢掉）。"""
    point = wt.POINT(int(x), int(y))
    user32.ClientToScreen(hwnd, ctypes.byref(point))
    user32.SetCursorPos(point.x, point.y)
    time.sleep(0.1)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.06)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.4)


def client_size(hwnd):
    rect = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    return rect.right, rect.bottom


def to_client(cw, ch, lx, ly, logical_w=1280.0, logical_h=720.0):
    scale = min(cw / logical_w, ch / logical_h)
    off_x = (cw - logical_w * scale) * 0.5
    off_y = (ch - logical_h * scale) * 0.5
    return int(off_x + lx * scale), int(off_y + ly * scale)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "events.png"
    exe_args = ["--lang", "zh"] if len(sys.argv) > 2 and sys.argv[2] == "zh" else []

    proc = subprocess.Popen([EXE] + exe_args, cwd=ROOT)
    hwnd = 0
    for _ in range(40):
        hwnd = user32.FindWindowW(None, "OrbDuel")
        if hwnd:
            break
        time.sleep(0.25)
    if not hwnd:
        print("window not found", flush=True)
        proc.kill()
        return 1

    user32.SetForegroundWindow(hwnd)
    time.sleep(1.8)
    cw, ch = client_size(hwnd)

    # 主菜单第 4 个按钮 EVENTS：5 个按钮居中，按钮中心 y = 443
    click(hwnd, *to_client(cw, ch, 640, 443))
    time.sleep(0.8)

    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    ImageGrab.grab(bbox=(rect.left, rect.top, rect.right, rect.bottom)).save(out)
    print("shot ->", out, "client", cw, ch, flush=True)

    proc.kill()
    proc.wait()
    return 0


if __name__ == "__main__":
    sys.exit(main())
