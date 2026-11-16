# tools/make_skins.py —— 生成角色贴图（128x128，4x 超采样后缩小）。
# 辅助脚本（不参与构建）；产物直接覆盖 content/characters/<id>/skin.png。
#
# 设计原则（为什么不是"更精细的渐变"）：
#   游戏里 60 px 显示，128 的图缩 2.1 倍。大面积柔和渐变在缩小时会糊成一块色斑，
#   所以这里只留「硬色块 + 粗线条 + 2~3 个可辨认特征」，细节交给引擎的通用光晕层。

import math
import sys

import numpy as np
from PIL import Image, ImageDraw

SS = 4          # 超采样倍数
SIZE = 128      # 输出尺寸
S = SIZE * SS   # 绘制尺寸


def blank():
    return Image.new("RGBA", (S, S), (0, 0, 0, 0))


def radial_layer(stops):
    """stops: [(半径, (r,g,b,a)), ...] 由内到外；只在相邻两个半径之间插值。"""
    yy, xx = np.mgrid[0:S, 0:S].astype(np.float32)
    r = np.hypot(xx - S / 2.0, yy - S / 2.0)
    out = np.zeros((S, S, 4), dtype=np.float32)
    for i in range(1, len(stops)):
        r0, c0 = stops[i - 1]
        r1, c1 = stops[i]
        if r1 <= r0:
            continue
        mask = (r >= r0) & (r < r1)
        t = np.clip((r - r0) / (r1 - r0), 0.0, 1.0)
        for ch in range(4):
            out[..., ch] = np.where(mask, c0[ch] + (c1[ch] - c0[ch]) * t, out[..., ch])
    return out


def composite(base_img, src):
    """straight-alpha over 合成（base 可以有内容，也可以全透明）。"""
    arr = np.array(base_img).astype(np.float32)
    sa = src[..., 3:4] / 255.0
    da = arr[..., 3:4] / 255.0
    out_a = sa + da * (1.0 - sa)
    rgb = (src[..., :3] * sa + arr[..., :3] * da * (1.0 - sa)) / np.maximum(out_a, 1e-6)
    arr[..., :3] = rgb
    arr[..., 3:4] = out_a * 255.0
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))


def finish(img, name):
    img = img.resize((SIZE, SIZE), Image.LANCZOS)
    path = "content/characters/%s/skin.png" % name
    img.save(path)
    print("wrote", path)


# ---------------------------------------------------------------- singularity
def singularity():
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS  # 1 个输出像素

    # 吸积盘：贴黑心一圈最亮，往外逐段变深（ImageDraw 不做 alpha 混合，这里全用实色）
    disk = radial_layer([
        (0 * rr, (0, 0, 0, 0)),
        (33 * rr, (0, 0, 0, 0)),
        (34 * rr, (255, 208, 246, 255)),
        (37 * rr, (255, 112, 216, 255)),
        (44 * rr, (196, 74, 224, 255)),
        (50 * rr, (138, 58, 210, 255)),
        (54 * rr, (96, 42, 168, 255)),
        (55 * rr, (206, 146, 244, 255)),
        (56 * rr, (206, 146, 244, 0)),
    ])
    img = composite(img, disk)

    # 黑洞核心：纯黑，压住盘的内缘
    d = ImageDraw.Draw(img)
    d.ellipse([c - 34 * rr, c - 34 * rr, c + 34 * rr, c + 34 * rr], fill=(6, 4, 10, 255))

    # 两条弧形高光：斜着切过吸积盘，让盘"转"起来
    d.arc([c - 45 * rr, c - 45 * rr, c + 45 * rr, c + 45 * rr],
          start=-72, end=26, fill=(255, 246, 253, 255), width=int(3.2 * rr))
    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=118, end=196, fill=(226, 190, 255, 255), width=int(2.2 * rr))

    # 内缘：一圈暗紫细线，把黑心和盘分开
    d.ellipse([c - 34 * rr, c - 34 * rr, c + 34 * rr, c + 34 * rr],
              outline=(84, 26, 120, 255), width=int(1.4 * rr))
    finish(img, "singularity")


# ---------------------------------------------------------------- wooden-dummy
def wooden_dummy():
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    d.ellipse([c - 58 * rr, c - 58 * rr, c + 58 * rr, c + 58 * rr], fill=(62, 38, 18, 255))
    d.ellipse([c - 55 * rr, c - 55 * rr, c + 55 * rr, c + 55 * rr], fill=(199, 154, 96, 255))
    # 木色不是平的：上亮下暗一层，缩小时看得出体积
    shade = radial_layer([
        (0 * rr, (199, 154, 96, 0)),
        (30 * rr, (206, 163, 105, 55)),
        (55 * rr, (150, 106, 58, 110)),
    ])
    img = composite(img, shade)

    d = ImageDraw.Draw(img)
    # 年轮
    for radius in (42, 33, 24):
        d.ellipse([c - radius * rr, c - radius * rr, c + radius * rr, c + radius * rr],
                  outline=(122, 82, 40, 255), width=int(1.6 * rr))
    # 中心靶心
    d.ellipse([c - 12 * rr, c - 12 * rr, c + 12 * rr, c + 12 * rr], fill=(143, 42, 32, 255))
    d.ellipse([c - 6 * rr, c - 6 * rr, c + 6 * rr, c + 6 * rr], fill=(90, 23, 15, 255))
    # 左上高光弧
    d.arc([c - 46 * rr, c - 46 * rr, c + 46 * rr, c + 46 * rr],
          start=-150, end=-40, fill=(236, 206, 168, 255), width=int(3.0 * rr))
    finish(img, "wooden-dummy")


# ---------------------------------------------------------------- lancer
def lancer():
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    tip = (c + 60 * rr, c)
    top = (c - 44 * rr, c - 43 * rr)
    bottom = (c - 44 * rr, c + 43 * rr)
    d.polygon([tip, top, bottom], fill=(255, 154, 60, 255))
    d.line([tip, top, bottom, tip], fill=(255, 201, 110, 255), width=int(2.6 * rr), joint="curve")
    # 中线：让三角读起来像"矛"而不是一块色斑
    d.line([(c - 34 * rr, c), (c + 44 * rr, c)], fill=(255, 224, 160, 210), width=int(3.0 * rr))
    # 尖端高光
    d.polygon([tip, (c + 40 * rr, c - 9 * rr), (c + 40 * rr, c + 9 * rr)],
              fill=(255, 242, 192, 255))
    finish(img, "lancer")


# ---------------------------------------------------------------- cryo
def cryo():
    """冰球：六边形冰晶 + 三个内部棱面。六边形是为了和另外两个「圆」区分开。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    def hexagon(radius):
        pts = []
        for i in range(6):
            angle = math.radians(-90 + 60 * i)
            pts.append((c + radius * rr * math.cos(angle), c + radius * rr * math.sin(angle)))
        return pts

    outer = hexagon(56)
    d.polygon(outer, fill=(150, 216, 244, 255))

    # 六个棱面交替明暗：比「从中心拉三条线」更像晶体（后者读起来像和平标志）
    for i in range(6):
        shade = (176, 230, 250, 255) if i % 2 == 0 else (128, 198, 232, 255)
        d.polygon([(c, c), outer[i], outer[(i + 1) % 6]], fill=shade)

    d.line(outer + [outer[0]], fill=(30, 92, 138, 255), width=int(4.0 * rr), joint="curve")

    # 内层暗一档：缩小时能看出「有厚度」
    inner = hexagon(38)
    d.polygon(inner, fill=(96, 172, 214, 255))
    d.line(inner + [inner[0]], fill=(24, 74, 116, 255), width=int(2.4 * rr), joint="curve")

    # 中心冰核
    core_r = 13 * rr
    d.ellipse([c - core_r, c - core_r, c + core_r, c + core_r], fill=(238, 252, 255, 255))
    d.ellipse([c - core_r, c - core_r, c + core_r, c + core_r],
              outline=(64, 146, 190, 255), width=int(2.0 * rr))

    # 左上高光：和另外两张一致，都有一处明确光源
    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-160, end=-70, fill=(255, 255, 255, 255), width=int(3.4 * rr))
    finish(img, "cryo")


# ---------------------------------------------------------------- magma
def magma():
    """熔岩球：黑玄武岩壳 + 橙色裂缝 + 中心熔核。

    缩到 60 px 时只剩一件可读特征 —— 黑底上的几道橙光，所以裂缝画得比细节重要得多：
    每条裂缝三层（暗橙 → 亮橙 → 近白），缩小后最里层直接消失，留下的正好是"发光"的错觉。
    """
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    # 外壳：外侧一圈更黑压出轮廓，里面那层要够亮 —— 游戏背景是 #101118，
    # 壳太暗整颗球就糊进背景（第一版实测就是这样，只剩中间一点橙）。
    d.ellipse([c - 58 * rr, c - 58 * rr, c + 58 * rr, c + 58 * rr], fill=(38, 26, 28, 255))
    d.ellipse([c - 55 * rr, c - 55 * rr, c + 55 * rr, c + 55 * rr], fill=(92, 61, 55, 255))

    # 裂缝（先全部画暗橙底，再统一压亮橙和近白，层次才不会互相盖住）
    cracks = [
        [(c - 44 * rr, c - 30 * rr), (c - 18 * rr, c - 8 * rr),
         (c - 30 * rr, c + 18 * rr), (c - 6 * rr, c + 44 * rr)],
        [(c + 6 * rr, c - 46 * rr), (c + 20 * rr, c - 12 * rr),
         (c + 8 * rr, c + 12 * rr), (c + 30 * rr, c + 34 * rr)],
        [(c - 50 * rr, c + 10 * rr), (c - 32 * rr, c + 2 * rr), (c - 22 * rr, c + 6 * rr)],
    ]
    for crack in cracks:
        d.line(crack, fill=(198, 62, 14, 255), width=int(8.0 * rr), joint="curve")
    for crack in cracks:
        d.line(crack, fill=(255, 150, 52, 255), width=int(4.2 * rr), joint="curve")
    for crack in cracks:
        d.line(crack, fill=(255, 228, 160, 255), width=int(1.5 * rr), joint="curve")

    # 中心熔核：唯一一处"实心亮"，让球有个视觉重心
    core = 16 * rr
    d.ellipse([c - core - 5 * rr, c - core - 5 * rr, c + core + 5 * rr, c + core + 5 * rr],
              fill=(206, 74, 20, 255))
    d.ellipse([c - core, c - core, c + core, c + core], fill=(255, 158, 54, 255))
    d.ellipse([c - 8 * rr, c - 8 * rr, c + 8 * rr, c + 8 * rr], fill=(255, 232, 172, 255))

    # 左上高光弧：和另外几张一致，都有一处明确光源
    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-168, end=-78, fill=(168, 116, 104, 255), width=int(3.0 * rr))
    finish(img, "magma")


# ---------------------------------------------------------------- lumen
def lumen():
    """闪光：光属性的球 —— 白金光核 + 一圈短光芒。

    第一版画成矛头（跟着疾锋的形状语言走），但这是个斗球游戏，尖头读起来不像球，
    所以改回圆的：光靠「亮」而不是靠轮廓表达，形状和别的球一致。
    光芒压在球体外面一圈，缩到 60 px 时会先糊掉，只剩一个发亮的球 —— 这正是想要的。
    """
    c = S / 2.0
    rr = SS

    # 光芒层：四长四短，半透明，单独一层再合成（ImageDraw 不做 alpha 混合）
    rays = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rays)
    for i in range(8):
        angle = math.radians(45.0 * i)
        long_ray = i % 2 == 0
        outer = (63 if long_ray else 57) * rr
        half_w = (4.6 if long_ray else 3.2) * rr
        base_r = 46 * rr
        dir_x, dir_y = math.cos(angle), math.sin(angle)
        perp_x, perp_y = -dir_y, dir_x
        tip = (c + outer * dir_x, c + outer * dir_y)
        base = (c + base_r * dir_x, c + base_r * dir_y)
        p1 = (base[0] + half_w * perp_x, base[1] + half_w * perp_y)
        p2 = (base[0] - half_w * perp_x, base[1] - half_w * perp_y)
        rd.polygon([p1, tip, p2], fill=(255, 246, 206, 170 if long_ray else 110))

    img = composite(blank(), np.array(rays).astype(np.float32))
    d = ImageDraw.Draw(img)

    # 球体：白心 → 暖金 → 金边。三层足够，纯渐变缩小时会糊成一块色斑
    ball = radial_layer([
        (0 * rr, (255, 255, 252, 255)),
        (20 * rr, (255, 248, 222, 255)),
        (36 * rr, (255, 232, 164, 255)),
        (44 * rr, (255, 206, 116, 255)),
        (48 * rr, (255, 188, 82, 255)),
        (49 * rr, (255, 176, 64, 255)),
        (50 * rr, (255, 176, 64, 0)),
    ])
    img = composite(img, ball)
    d = ImageDraw.Draw(img)

    # 金边：把球和背景切开，否则亮度和背景太近
    d.ellipse([c - 49 * rr, c - 49 * rr, c + 49 * rr, c + 49 * rr],
              outline=(255, 158, 44, 255), width=int(2.0 * rr))

    # 光核：唯一一处「实心白」，给球一个视觉重心
    core = 13 * rr
    d.ellipse([c - core - 4 * rr, c - core - 4 * rr, c + core + 4 * rr, c + core + 4 * rr],
              fill=(255, 240, 186, 255))
    d.ellipse([c - core, c - core, c + core, c + core], fill=(255, 255, 252, 255))

    # 左上高光：另外几张皮肤都有一处明确光源，这里保持一致
    d.arc([c - 44 * rr, c - 44 * rr, c + 44 * rr, c + 44 * rr],
          start=-165, end=-75, fill=(255, 255, 255, 235), width=int(3.0 * rr))
    finish(img, "lumen")


# ---------------------------------------------------------------- bastion
def bastion():
    """堡垒：六边形装甲壳 + 六颗铆钉 + 琥珀色核心。

    和冰冰冰都是六边形，但那边是浅蓝晶体、这边是深钢甲 —— 缩到 60 px 时靠
    「暗壳 + 一圈亮点（铆钉）+ 中间一团琥珀」区分，比再多几条线可靠。
    """
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    def hexagon(radius):
        pts = []
        for i in range(6):
            angle = math.radians(-90 + 60 * i)
            pts.append((c + radius * rr * math.cos(angle), c + radius * rr * math.sin(angle)))
        return pts

    # 外壳：外圈更暗压出轮廓（游戏背景 #101118，壳不能太黑）
    d.polygon(hexagon(59), fill=(34, 38, 48, 255))
    d.polygon(hexagon(55), fill=(74, 80, 96, 255))
    d.line(hexagon(55) + [hexagon(55)[0]], fill=(158, 168, 188, 255),
           width=int(3.0 * rr), joint="curve")

    # 内层装甲板：比外壳亮一档，缩小时能看出「有厚度」
    d.polygon(hexagon(44), fill=(96, 104, 122, 255))
    d.line(hexagon(44) + [hexagon(44)[0]], fill=(52, 58, 72, 255),
           width=int(2.2 * rr), joint="curve")

    # 六颗铆钉：整张图里最亮的一圈点，远看就是「装甲」
    for i in range(6):
        angle = math.radians(-90 + 60 * i + 30)
        px = c + 37 * rr * math.cos(angle)
        py = c + 37 * rr * math.sin(angle)
        d.ellipse([px - 5.4 * rr, py - 5.4 * rr, px + 5.4 * rr, py + 5.4 * rr],
                  fill=(46, 50, 62, 255))
        d.ellipse([px - 4.0 * rr, py - 4.0 * rr, px + 4.0 * rr, py + 4.0 * rr],
                  fill=(196, 204, 220, 255))
        d.ellipse([px - 1.6 * rr, py - 1.6 * rr, px + 1.6 * rr, py + 1.6 * rr],
                  fill=(238, 244, 252, 255))

    # 核心：暗环 + 琥珀 + 白心，给球一个视觉重心
    d.ellipse([c - 24 * rr, c - 24 * rr, c + 24 * rr, c + 24 * rr], fill=(38, 32, 26, 255))
    d.ellipse([c - 20 * rr, c - 20 * rr, c + 20 * rr, c + 20 * rr], fill=(255, 156, 62, 255))
    d.ellipse([c - 11 * rr, c - 11 * rr, c + 11 * rr, c + 11 * rr], fill=(255, 214, 140, 255))
    d.ellipse([c - 5 * rr, c - 5 * rr, c + 5 * rr, c + 5 * rr], fill=(255, 250, 232, 255))

    # 左上高光：另外几张皮肤都有一处明确光源，这里保持一致
    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-165, end=-78, fill=(214, 224, 240, 255), width=int(3.2 * rr))
    finish(img, "bastion")


# ---------------------------------------------------------------- urchin
def urchin():
    """刺球：深紫球体 + 八根尖刺 + 洋红核心。缩小后先读到的是「一圈尖」，所以刺画得粗。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    for i in range(8):
        angle = math.radians(45.0 * i + 22.5)
        perp = angle + math.pi / 2.0
        tip = (c + 62 * rr * math.cos(angle), c + 62 * rr * math.sin(angle))
        base = 34 * rr
        w = 10 * rr
        p1 = (c + base * math.cos(angle) + w * math.cos(perp),
              c + base * math.sin(angle) + w * math.sin(perp))
        p2 = (c + base * math.cos(angle) - w * math.cos(perp),
              c + base * math.sin(angle) - w * math.sin(perp))
        d.polygon([tip, p1, p2], fill=(122, 46, 98, 255))
        d.line([tip, p1], fill=(190, 96, 164, 255), width=int(2.2 * rr))
        d.line([tip, p2], fill=(190, 96, 164, 255), width=int(2.2 * rr))

    d.ellipse([c - 41 * rr, c - 41 * rr, c + 41 * rr, c + 41 * rr], fill=(72, 28, 62, 255))
    d.ellipse([c - 37 * rr, c - 37 * rr, c + 37 * rr, c + 37 * rr], fill=(118, 48, 96, 255))
    d.ellipse([c - 20 * rr, c - 20 * rr, c + 20 * rr, c + 20 * rr], fill=(214, 76, 150, 255))
    d.ellipse([c - 11 * rr, c - 11 * rr, c + 11 * rr, c + 11 * rr], fill=(255, 196, 232, 255))
    d.arc([c - 34 * rr, c - 34 * rr, c + 34 * rr, c + 34 * rr],
          start=-160, end=-75, fill=(214, 150, 198, 255), width=int(3.0 * rr))
    finish(img, "urchin")


# ---------------------------------------------------------------- leeches
def leeches():
    """血蛭：暗红球体 + 三圈环节 + 吸盘亮点。读起来是「软体、会吸」，不是硬壳。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    d.ellipse([c - 57 * rr, c - 57 * rr, c + 57 * rr, c + 57 * rr], fill=(58, 8, 18, 255))
    d.ellipse([c - 53 * rr, c - 53 * rr, c + 53 * rr, c + 53 * rr], fill=(126, 22, 40, 255))
    # 三圈环节：横向暗带
    for offset, width in ((-26, 8), (0, 9), (26, 8)):
        d.arc([c - 48 * rr, c - 48 * rr + offset * rr, c + 48 * rr, c + 48 * rr + offset * rr],
              start=200, end=340, fill=(84, 12, 28, 255), width=int(width * rr))
    # 吸盘：中心一团亮红 + 白点
    d.ellipse([c - 18 * rr, c - 18 * rr, c + 18 * rr, c + 18 * rr], fill=(196, 40, 62, 255))
    d.ellipse([c - 10 * rr, c - 10 * rr, c + 10 * rr, c + 10 * rr], fill=(255, 128, 140, 255))
    d.ellipse([c - 4 * rr, c - 4 * rr, c + 4 * rr, c + 4 * rr], fill=(255, 232, 236, 255))
    d.arc([c - 46 * rr, c - 46 * rr, c + 46 * rr, c + 46 * rr],
          start=-158, end=-82, fill=(226, 138, 152, 255), width=int(3.0 * rr))
    finish(img, "leeches")


# ---------------------------------------------------------------- colossus
def colossus():
    """巨像：八边形石壳 + 三道熔缝 + 琥珀核。和熔岩的区别是「大块石头 + 缝」，不是满身裂缝。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    def octagon(radius):
        pts = []
        for i in range(8):
            angle = math.radians(-90 + 45 * i)
            pts.append((c + radius * rr * math.cos(angle), c + radius * rr * math.sin(angle)))
        return pts

    outer = octagon(59)
    d.polygon(outer, fill=(34, 36, 42, 255))
    body = octagon(55)
    d.polygon(body, fill=(92, 96, 106, 255))
    d.line(body + [body[0]], fill=(150, 156, 168, 255), width=int(3.0 * rr), joint="curve")
    inner = octagon(41)
    d.polygon(inner, fill=(70, 74, 84, 255))
    d.line(inner + [inner[0]], fill=(44, 46, 54, 255), width=int(2.4 * rr), joint="curve")

    cracks = [
        [(c - 40 * rr, c - 16 * rr), (c - 14 * rr, c - 4 * rr), (c - 26 * rr, c + 22 * rr)],
        [(c + 8 * rr, c - 40 * rr), (c + 18 * rr, c - 8 * rr), (c + 40 * rr, c + 2 * rr)],
        [(c - 6 * rr, c + 14 * rr), (c + 10 * rr, c + 28 * rr)],
    ]
    for crack in cracks:
        d.line(crack, fill=(212, 76, 18, 255), width=int(6.0 * rr), joint="curve")
    for crack in cracks:
        d.line(crack, fill=(255, 176, 74, 255), width=int(2.6 * rr), joint="curve")

    d.ellipse([c - 17 * rr, c - 17 * rr, c + 17 * rr, c + 17 * rr], fill=(255, 152, 52, 255))
    d.ellipse([c - 9 * rr, c - 9 * rr, c + 9 * rr, c + 9 * rr], fill=(255, 238, 198, 255))

    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-165, end=-80, fill=(206, 212, 224, 255), width=int(3.2 * rr))
    finish(img, "colossus")


# ---------------------------------------------------------------- prism
def prism():
    """棱镜：菱形晶体 + 三条棱线 + 白光心。菱形一眼能和所有圆球区分开。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    top = (c, c - 60 * rr)
    right = (c + 46 * rr, c)
    bottom = (c, c + 60 * rr)
    left = (c - 46 * rr, c)
    d.polygon([top, right, bottom, left], fill=(96, 210, 236, 255))
    d.polygon([top, right, (c, c)], fill=(178, 240, 252, 255))
    d.polygon([left, (c, c), (c, c + 8 * rr)], fill=(64, 168, 208, 255))
    d.line([top, right, bottom, left, top], fill=(240, 254, 255, 255),
           width=int(3.4 * rr), joint="curve")
    d.line([top, bottom], fill=(228, 250, 255, 200), width=int(2.0 * rr))
    d.line([left, right], fill=(228, 250, 255, 200), width=int(2.0 * rr))

    d.ellipse([c - 12 * rr, c - 12 * rr, c + 12 * rr, c + 12 * rr], fill=(255, 255, 255, 255))
    d.ellipse([c - 22 * rr, c - 22 * rr, c + 22 * rr, c + 22 * rr],
              outline=(255, 255, 255, 170), width=int(2.0 * rr))
    finish(img, "prism")


# ---------------------------------------------------------------- sapper
def sapper():
    """工兵：橄榄绿球 + 黄黑警示条 + 引信帽。缩小后靠「一条黄黑斜纹」辨认。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    d.ellipse([c - 57 * rr, c - 57 * rr, c + 57 * rr, c + 57 * rr], fill=(30, 34, 22, 255))
    d.ellipse([c - 53 * rr, c - 53 * rr, c + 53 * rr, c + 53 * rr], fill=(92, 104, 52, 255))

    # 警示条：一条斜着压过球面的黄带 + 黑斜纹
    band = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    bd = ImageDraw.Draw(band)
    bd.polygon([(c - 70 * rr, c + 6 * rr), (c + 70 * rr, c - 34 * rr),
                (c + 70 * rr, c - 12 * rr), (c - 70 * rr, c + 28 * rr)],
               fill=(240, 196, 44, 255))
    for k in range(-6, 7):
        x = c + k * 16 * rr
        bd.line([(x, c + 30 * rr), (x + 26 * rr, c - 36 * rr)],
                fill=(28, 28, 20, 255), width=int(4.0 * rr))
    mask = Image.new("L", (S, S), 0)
    md = ImageDraw.Draw(mask)
    md.ellipse([c - 53 * rr, c - 53 * rr, c + 53 * rr, c + 53 * rr], fill=255)
    img.paste(band, (0, 0), mask)

    d = ImageDraw.Draw(img)
    # 引信帽
    d.ellipse([c - 16 * rr, c - 50 * rr, c + 16 * rr, c - 18 * rr], fill=(58, 62, 42, 255))
    d.ellipse([c - 11 * rr, c - 45 * rr, c + 11 * rr, c - 23 * rr], fill=(220, 226, 196, 255))
    d.ellipse([c - 5 * rr, c - 40 * rr, c + 5 * rr, c - 28 * rr], fill=(252, 116, 48, 255))
    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-160, end=-85, fill=(190, 200, 140, 255), width=int(3.0 * rr))
    finish(img, "sapper")


# ---------------------------------------------------------------- hunter
def hunter():
    """猎手：深青球 + 回旋镖弧线 + 一只亮眼。弧线是唯一要读出的特征。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    d.ellipse([c - 57 * rr, c - 57 * rr, c + 57 * rr, c + 57 * rr], fill=(10, 40, 44, 255))
    d.ellipse([c - 53 * rr, c - 53 * rr, c + 53 * rr, c + 53 * rr], fill=(28, 92, 96, 255))

    d.arc([c - 46 * rr, c - 46 * rr, c + 46 * rr, c + 46 * rr],
          start=-40, end=150, fill=(248, 214, 140, 255), width=int(7.0 * rr))
    # 箭头两端
    d.polygon([(c + 34 * rr, c - 34 * rr), (c + 50 * rr, c - 20 * rr), (c + 44 * rr, c - 44 * rr)],
              fill=(255, 240, 190, 255))
    d.polygon([(c - 36 * rr, c + 30 * rr), (c - 50 * rr, c + 18 * rr), (c - 44 * rr, c + 42 * rr)],
              fill=(255, 240, 190, 255))
    # 眼
    d.ellipse([c - 16 * rr, c - 26 * rr, c + 16 * rr, c + 6 * rr], fill=(246, 250, 240, 255))
    d.ellipse([c - 7 * rr, c - 16 * rr, c + 7 * rr, c - 2 * rr], fill=(16, 48, 52, 255))
    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-160, end=-90, fill=(140, 208, 208, 255), width=int(3.0 * rr))
    finish(img, "hunter")


# ---------------------------------------------------------------- plague
def plague():
    """疫医：苍绿面具 + 黑喙 + 两点暗眼。鸟嘴面具是唯一需要画对的东西。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    d.ellipse([c - 57 * rr, c - 57 * rr, c + 57 * rr, c + 57 * rr], fill=(22, 38, 22, 255))
    d.ellipse([c - 53 * rr, c - 53 * rr, c + 53 * rr, c + 53 * rr], fill=(78, 106, 66, 255))
    d.ellipse([c - 44 * rr, c - 46 * rr, c + 44 * rr, c + 40 * rr], fill=(196, 206, 174, 255))
    # 鸟嘴：从脸中间伸出去
    d.polygon([(c - 12 * rr, c + 2 * rr), (c + 52 * rr, c + 20 * rr), (c - 8 * rr, c + 26 * rr)],
              fill=(42, 46, 38, 255))
    d.line([(c - 10 * rr, c + 4 * rr), (c + 50 * rr, c + 20 * rr)],
           fill=(96, 104, 88, 255), width=int(2.4 * rr))
    # 眼
    d.ellipse([c - 30 * rr, c - 22 * rr, c - 12 * rr, c - 6 * rr], fill=(24, 28, 22, 255))
    d.ellipse([c + 2 * rr, c - 20 * rr, c + 20 * rr, c - 4 * rr], fill=(24, 28, 22, 255))
    d.ellipse([c - 26 * rr, c - 17 * rr, c - 18 * rr, c - 9 * rr], fill=(170, 214, 120, 255))
    d.ellipse([c + 6 * rr, c - 15 * rr, c + 14 * rr, c - 7 * rr], fill=(170, 214, 120, 255))
    # 面罩边缘
    d.arc([c - 44 * rr, c - 46 * rr, c + 44 * rr, c + 40 * rr],
          start=160, end=380, fill=(44, 52, 40, 255), width=int(3.0 * rr))
    finish(img, "plague")


# ---------------------------------------------------------------- judge
def judge():
    """审判：深蓝球 + 金色审判环 + 白色闪电。闪电和环各占一半识别度。"""
    img = blank()
    d = ImageDraw.Draw(img)
    c = S / 2.0
    rr = SS

    d.ellipse([c - 57 * rr, c - 57 * rr, c + 57 * rr, c + 57 * rr], fill=(14, 18, 46, 255))
    d.ellipse([c - 53 * rr, c - 53 * rr, c + 53 * rr, c + 53 * rr], fill=(34, 44, 96, 255))
    d.ellipse([c - 42 * rr, c - 42 * rr, c + 42 * rr, c + 42 * rr],
              outline=(232, 192, 96, 255), width=int(4.0 * rr))
    d.ellipse([c - 30 * rr, c - 30 * rr, c + 30 * rr, c + 30 * rr],
              outline=(232, 192, 96, 150), width=int(1.6 * rr))

    bolt = [(c + 6 * rr, c - 40 * rr), (c - 16 * rr, c + 2 * rr), (c - 2 * rr, c + 2 * rr),
            (c - 10 * rr, c + 42 * rr), (c + 18 * rr, c - 8 * rr), (c + 3 * rr, c - 8 * rr)]
    d.polygon(bolt, fill=(255, 244, 196, 255))
    d.line(bolt + [bolt[0]], fill=(255, 255, 255, 255), width=int(2.0 * rr), joint="curve")

    d.arc([c - 50 * rr, c - 50 * rr, c + 50 * rr, c + 50 * rr],
          start=-160, end=-80, fill=(150, 176, 240, 255), width=int(3.0 * rr))
    finish(img, "judge")


if __name__ == "__main__":
    skins = {
        "singularity": singularity,
        "wooden-dummy": wooden_dummy,
        "lancer": lancer,
        "cryo": cryo,
        "magma": magma,
        "lumen": lumen,
        "bastion": bastion,
        "urchin": urchin,
        "leeches": leeches,
        "colossus": colossus,
        "prism": prism,
        "sapper": sapper,
        "hunter": hunter,
        "plague": plague,
        "judge": judge,
    }
    # 不带参数 = 全部重画；带 id = 只画这几个（避免顺手改到别的贴图）
    wanted = set(sys.argv[1:])
    for name, fn in skins.items():
        if wanted and name not in wanted:
            continue
        fn()
