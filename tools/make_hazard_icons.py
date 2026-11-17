# tools/make_hazard_icons.py —— 随机事件的像素图标（16x16）。
#
# 为什么单独做图标：事件本体（菱形 / 圆 / 环）还是引擎画，但中间那个「这是什么」的标志
# 在 640x360 的画布里用几何线条拼会糊成一坨；改成 16x16 的像素图，放大后每格都是硬的。
#
# 用法（仓库根目录）：python tools/make_hazard_icons.py
# 产物：content/hazards/icons/*.png
# （heal / shield / cooldown / bounce / damage / portal / launcher / block / meteor / swap）

import os

from PIL import Image

S = 16
OUT = "content/hazards/icons"

# 统一 1px 深色描边：和角色贴图同一套规则，图标压在深色地面上才有轮廓
OUTLINE = (10, 10, 16, 255)


def blank():
    return Image.new("RGBA", (S, S), (0, 0, 0, 0))


def put(img, x, y, color):
    if 0 <= x < S and 0 <= y < S:
        img.putpixel((x, y), color)


def hline(img, x0, x1, y, color):
    for x in range(min(x0, x1), max(x0, x1) + 1):
        put(img, x, y, color)


def vline(img, x, y0, y1, color):
    for y in range(min(y0, y1), max(y0, y1) + 1):
        put(img, x, y, color)


def ring(img, cx, cy, r, color):
    # 中点画圆，1px 线宽
    x, y, d = r, 0, 1 - r
    while x >= y:
        for px, py in ((cx + x, cy + y), (cx + y, cy + x), (cx - y, cy + x), (cx - x, cy + y),
                       (cx - x, cy - y), (cx - y, cy - x), (cx + y, cy - x), (cx + x, cy - y)):
            put(img, px, py, color)
        y += 1
        if d < 0:
            d += 2 * y + 1
        else:
            x -= 1
            d += 2 * (y - x) + 1


def disc(img, cx, cy, r, color):
    for y in range(-r, r + 1):
        for x in range(-r, r + 1):
            if x * x + y * y <= r * r + r * 0.6:
                put(img, cx + x, cy + y, color)


def outline(img):
    """给不透明区域外扩 1px 描边。"""
    src = img.load()
    out = img.copy()
    for y in range(S):
        for x in range(S):
            if src[x, y][3] != 0:
                continue
            near = False
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < S and 0 <= ny < S and src[nx, ny][3] != 0:
                    near = True
                    break
            if near:
                out.putpixel((x, y), OUTLINE)
    return out


def heal():
    img = blank()
    green, light = (86, 214, 120, 255), (196, 255, 210, 255)
    hline(img, 4, 11, 7, green)
    hline(img, 4, 11, 8, green)
    vline(img, 7, 4, 11, green)
    vline(img, 8, 4, 11, green)
    put(img, 7, 7, light)
    put(img, 8, 8, light)
    return outline(img)


def shield():
    img = blank()
    blue, light = (96, 170, 240, 255), (206, 234, 255, 255)
    # 六边形
    pts = [(8, 2), (13, 5), (13, 10), (8, 14), (3, 10), (3, 5)]
    for i in range(len(pts)):
        x0, y0 = pts[i]
        x1, y1 = pts[(i + 1) % len(pts)]
        steps = max(abs(x1 - x0), abs(y1 - y0))
        for s in range(steps + 1):
            x = round(x0 + (x1 - x0) * s / steps)
            y = round(y0 + (y1 - y0) * s / steps)
            put(img, x, y, blue)
    vline(img, 8, 5, 9, light)
    return outline(img)


def cooldown():
    img = blank()
    gold, light = (238, 190, 78, 255), (255, 240, 190, 255)
    # 开口朝上的环 + 一个箭头，读起来是「转回去」
    for y in range(S):
        for x in range(S):
            dx, dy = x - 8, y - 8
            d2 = dx * dx + dy * dy
            if 18 <= d2 <= 30 and not (dy < -3 and abs(dx) < 3):
                put(img, x, y, gold)
    for i in range(3):
        put(img, 8 + i, 3, light)
        put(img, 8 + i, 4, light)
    put(img, 11, 3, light)
    put(img, 12, 4, light)
    return outline(img)


def bounce():
    img = blank()
    orange, light = (240, 150, 62, 255), (255, 214, 150, 255)
    # 两条对角箭头（右下 / 左上）
    for i in range(6):
        put(img, 3 + i, 11 - i, orange)
        put(img, 9 + i, 11 - i, light)
    for i in range(3):
        put(img, 8 + i, 11 - i, orange)
        put(img, 2 + i, 11 - i, light)
    # 箭头头部
    for i in range(3):
        put(img, 11 - i, 6 + i, orange)
    put(img, 12, 6, orange)
    for i in range(3):
        put(img, 4 + i, 6 + i, light)
    put(img, 3, 6, light)
    return outline(img)


def damage():
    img = blank()
    red, light = (232, 92, 72, 255), (255, 190, 170, 255)
    for i in range(4):
        put(img, 8, 8 - 2 - i, red)
        put(img, 8, 8 + 2 + i, red)
        put(img, 8 - 2 - i, 8, red)
        put(img, 8 + 2 + i, 8, red)
        put(img, 8 - 2 - i, 8 - 2 - i, light)
        put(img, 8 + 2 + i, 8 + 2 + i, light)
    disc(img, 8, 8, 2, red)
    put(img, 8, 8, (255, 240, 220, 255))
    return outline(img)


def portal():
    img = blank()
    purple, light = (170, 108, 236, 255), (226, 196, 255, 255)
    ring(img, 8, 8, 6, purple)
    ring(img, 8, 8, 3, light)
    disc(img, 8, 8, 1, purple)
    return outline(img)


def launcher():
    img = blank()
    yellow, light = (240, 206, 72, 255), (255, 246, 190, 255)
    # 朝上的粗箭头
    vline(img, 7, 4, 12, yellow)
    vline(img, 8, 4, 12, yellow)
    for i in range(3):
        put(img, 8 - i, 4 + i, yellow)
        put(img, 8 + i, 4 + i, yellow)
    hline(img, 4, 11, 13, light)
    return outline(img)


def block():
    img = blank()
    stone, dark, light = (176, 186, 196, 255), (96, 104, 116, 255), (226, 232, 240, 255)
    # 砖墙：两条横缝 + 错开的竖缝，11x9 的一块
    for y in (3, 7, 12):
        hline(img, 3, 12, y, dark)
    for x in (8,):
        vline(img, x, 3, 7, dark)
    vline(img, 5, 8, 12, dark)
    vline(img, 11, 8, 12, dark)
    # 砖块主体
    for y in (4, 5, 6):
        hline(img, 3, 12, y, stone)
    for y in (8, 9, 10, 11):
        hline(img, 3, 12, y, stone)
    for y in (13,):
        hline(img, 3, 12, y, stone)
    # 顶部高光 + 右下投影
    hline(img, 4, 11, 4, light)
    vline(img, 12, 8, 12, dark)
    return outline(img)


def meteor():
    img = blank()
    fire, light, core = (255, 140, 70, 255), (255, 214, 140, 255), (255, 240, 200, 255)
    # 一颗斜着砸下来的球，左上一道尾迹
    disc(img, 9, 10, 3, fire)
    disc(img, 9, 10, 2, light)
    put(img, 8, 9, core)
    put(img, 9, 9, core)
    for i in range(5):
        put(img, 8 - i, 8 - i, fire if i < 3 else light)
    put(img, 3, 3, light)
    put(img, 2, 2, fire)
    return outline(img)


def swap():
    img = blank()
    teal, light = (140, 240, 220, 255), (222, 255, 248, 255)
    # 两个半圆箭头：上弧向右、下弧向左
    for x in range(4, 12):
        put(img, x, 4, teal)
        put(img, x, 12, teal)
    for y in range(4, 12):
        put(img, 3, y, teal)
        put(img, 12, y, teal)
    # 箭头头部
    for i in range(3):
        put(img, 12, 4 + i, light)
        put(img, 12, 12 - i, light)
        put(img, 3, 4 + i, light)
        put(img, 3, 12 - i, light)
    return outline(img)


def main():
    os.makedirs(OUT, exist_ok=True)
    icons = {
        "heal": heal(),
        "shield": shield(),
        "cooldown": cooldown(),
        "bounce": bounce(),
        "damage": damage(),
        "portal": portal(),
        "launcher": launcher(),
        "block": block(),
        "meteor": meteor(),
        "swap": swap(),
    }
    for name, img in icons.items():
        path = os.path.join(OUT, name + ".png")
        img.save(path)
        print("wrote", path)


if __name__ == "__main__":
    main()
