# tools/make_skins.py —— 生成角色贴图（128x128，4x 超采样后缩小）。
# 辅助脚本（不参与构建）；产物直接覆盖 content/characters/<id>/skin.png。
#
# 设计原则（为什么不是"更精细的渐变"）：
#   游戏里 60 px 显示，128 的图缩 2.1 倍。大面积柔和渐变在缩小时会糊成一块色斑，
#   所以这里只留「硬色块 + 粗线条 + 2~3 个可辨认特征」，细节交给引擎的通用光晕层。

import math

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


if __name__ == "__main__":
    singularity()
    wooden_dummy()
    lancer()
    cryo()
    magma()
