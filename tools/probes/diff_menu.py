"""比两张截图，报告差异像素数与差异区域；顺便存一张放大的差异图。"""
import sys

from PIL import Image, ImageChops

before = Image.open(sys.argv[1]).convert("RGB")
after = Image.open(sys.argv[2]).convert("RGB")
if before.size != after.size:
    print("size differs", before.size, after.size)
    sys.exit(1)

diff = ImageChops.difference(before, after)
gray = diff.convert("L")
pixels = list(gray.getdata())
total = len(pixels)
changed = sum(1 for p in pixels if p > 6)
print("pixels: %d  changed(>6): %d (%.2f%%)" % (total, changed, 100.0 * changed / total))
box = gray.point(lambda v: 255 if v > 6 else 0).getbbox()
print("bbox:", box)
if box is not None:
    # 按行统计，看看差异集中在哪几段
    w, h = gray.size
    rows = []
    for y in range(h):
        row = gray.crop((0, y, w, y + 1))
        if max(row.getdata()) > 6:
            rows.append(y)
    print("first/last row:", rows[0], rows[-1])
    print("row count:", len(rows))
Image.merge("RGB", (gray, gray, gray)).save(sys.argv[3])
