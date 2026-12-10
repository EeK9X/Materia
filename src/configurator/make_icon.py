# Draws the configurator icon (a green materia orb) as a multi-size .ico. Usage: python3 make_icon.py out.ico
import sys, math
from PIL import Image, ImageDraw, ImageFilter

def orb(size):
    S = size * 4                                   # supersample, then downscale
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    px = img.load()
    cx = cy = S / 2
    r = S * 0.46
    for y in range(S):
        for x in range(S):
            dx, dy = (x + 0.5 - cx) / r, (y + 0.5 - cy) / r
            d2 = dx * dx + dy * dy
            if d2 > 1.0:
                continue
            z = math.sqrt(1.0 - d2)
            # light from upper left
            lx, ly, lz = -0.45, -0.55, 0.70
            ln = math.sqrt(lx * lx + ly * ly + lz * lz)
            diff = max(0.0, (dx * lx + dy * ly + z * lz) / ln)
            depth = 0.35 + 0.65 * diff
            # inner glow: brighter core, darker rim
            core = math.exp(-((dx + 0.05) ** 2 + (dy - 0.05) ** 2) * 2.2)
            g = min(255, int(40 + 150 * depth + 70 * core))
            rr = min(255, int(10 + 40 * depth + 60 * core))
            b = min(255, int(20 + 60 * depth + 40 * core))
            edge = 1.0 if d2 < 0.92 else max(0.0, (1.0 - d2) / 0.08)
            px[x, y] = (rr, g, b, int(255 * min(1.0, edge + 0.0)))
    d = ImageDraw.Draw(img)
    # specular highlight
    hl = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    hd = ImageDraw.Draw(hl)
    hd.ellipse([cx - r * 0.62, cy - r * 0.78, cx - r * 0.05, cy - r * 0.30], fill=(255, 255, 255, 170))
    hl = hl.filter(ImageFilter.GaussianBlur(S * 0.02))
    img = Image.alpha_composite(img, hl)
    # rim line
    d = ImageDraw.Draw(img)
    w = max(2, S // 40)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=(8, 60, 20, 255), width=w)
    return img.resize((size, size), Image.LANCZOS)

sizes = [16, 24, 32, 48, 64, 128, 256]
imgs = [orb(s) for s in sizes]
imgs[-1].save(sys.argv[1], format="ICO", sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
