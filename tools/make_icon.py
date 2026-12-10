# Иконка программы — картинка Тима как есть (res/icon_source.jpg), без перерисовки.
#   python tools/make_icon.py  ->  res/app.ico
import os

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]

src = Image.open(os.path.join(ROOT, "res", "icon_source.jpg")).convert("RGBA")
side = min(src.size)  # на всякий случай ровный квадрат по центру
left, top = (src.width - side) // 2, (src.height - side) // 2
src = src.crop((left, top, left + side, top + side))
images = [src.resize((s, s), Image.LANCZOS) for s in SIZES]
out = os.path.join(ROOT, "res", "app.ico")
images[-1].save(out, sizes=[(s, s) for s in SIZES], append_images=images[:-1])
print("ok:", out, "из", src.size)
