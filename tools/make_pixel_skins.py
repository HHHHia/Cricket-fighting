# tools/make_pixel_skins.py —— 把 make_skins.py 的 128x128 高清贴图「压」成像素画贴图。
#
# 为什么不重画：15 个角色的形状语言（六边形装甲 / 菱形晶体 / 尖刺 / 鸟嘴…）已经定了，
# 重画等于把美术重做一遍；这里做的是「像素化」——定尺寸缩、硬 alpha、限定调色板、加 1px 描边，
# 四步之后每一格都是硬边纯色，和引擎里的 640x360 画布同一套像素密度。
#
# 用法（在仓库根目录跑）：
#   python tools/make_pixel_skins.py                全部写到 content/characters/<id>/skin.png
#   python tools/make_pixel_skins.py --out DIR      写到别的目录（预览用）
#   python tools/make_pixel_skins.py --size 24      改输出尺寸（默认 32）
#   python tools/make_pixel_skins.py void lancer    只处理这几个 id
#
# 注意：make_skins.py 会把贴图写回 128x128，重画美术之后要再跑一次本脚本。

import argparse
import os
import subprocess
import sys

import numpy as np
from PIL import Image

# 描边色：和游戏背景（#101118 / 地图的深底色）同一档，让每颗球都有清楚的轮廓
OUTLINE = (12, 12, 18, 255)


def pixelate(img, size, colors=12, alpha_cut=96):
    """1080p 级美术 → size x size 像素画：缩、硬 alpha、限量调色板、1px 描边。"""
    small = img.resize((size, size), Image.LANCZOS)
    arr = np.array(small).astype(np.uint8)

    alpha = np.where(arr[..., 3] >= alpha_cut, 255, 0).astype(np.uint8)

    # 调色板量化，最多 colors 色；不抖动（像素画要的是纯色块，不是噪点）
    rgb = Image.fromarray(arr[..., :3], "RGB")
    pal = rgb.quantize(colors=colors, method=Image.MEDIANCUT, dither=Image.NONE).convert("RGB")
    out = np.dstack([np.array(pal), alpha]).astype(np.uint8)

    # 1px 描边：把轮廓向外扩一圈，扩出来的格子填描边色
    solid = alpha > 0
    grown = solid.copy()
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            grown |= np.roll(np.roll(solid, dy, axis=0), dx, axis=1)
    edge = grown & ~solid
    out[edge] = OUTLINE
    return Image.fromarray(out, "RGBA")


def render_raw(name, tmp_dir):
    """调 make_skins 里的画法，拿回 128x128 的原始图（不碰 content/）。"""
    here = os.path.dirname(os.path.abspath(__file__))
    script = (
        "import sys, os\n"
        "sys.path.insert(0, r'%s')\n"
        "import make_skins\n"
        "name = sys.argv[1]\n"
        "out = sys.argv[2]\n"
        "make_skins.finish = lambda img, n: img.save(out)\n"
        "getattr(make_skins, name.replace('-', '_'))()\n" % here
    )
    tmp = os.path.join(tmp_dir, name + ".png")
    subprocess.run([sys.executable, "-c", script, name, tmp], check=True)
    return Image.open(tmp).convert("RGBA")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default="content/characters")
    parser.add_argument("--size", type=int, default=32)
    parser.add_argument("ids", nargs="*")
    args = parser.parse_args()

    ids = ["singularity", "wooden-dummy", "lancer", "cryo", "magma", "lumen", "bastion",
           "urchin", "leeches", "colossus", "prism", "sapper", "hunter", "plague", "judge"]
    wanted = [i for i in ids if not args.ids or i in args.ids]
    os.makedirs(".shots", exist_ok=True)

    for name in wanted:
        raw = render_raw(name, ".shots")
        out = pixelate(raw, args.size)
        dest = os.path.join(args.out, name, "skin.png")
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        out.save(dest)
        print("wrote", dest, out.size)


if __name__ == "__main__":
    main()
