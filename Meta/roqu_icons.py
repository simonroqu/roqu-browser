#!/usr/bin/env python3
# Builds every icon of Roqu Browser from one square pixel-art image (a PNG, or an .aseprite file through Aseprite's
# command line): the Linux, macOS and Windows app icons, the internal pages' favicon and the logo on the welcome and
# about pages. Pixels stay crisp: scaling is by whole factors with nearest neighbor wherever the size allows.
#
#   python3 Meta/roqu_icons.py ~/Pictures/cute-frog-head.aseprite
#
# Needs Pillow (python-pillow).

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent

# The macOS tile, as Ladybird's own icon has it: Apple's grid puts an 824 px rounded square on a 1024 px canvas.
TILE_FRACTION = 824 / 1024
TILE_RADIUS_FRACTION = 0.225
TILE_TOP = (0xF5, 0xF2, 0xFB)
TILE_BOTTOM = (0xE9, 0xE5, 0xF2)
TILE_EDGE = (0xD6, 0xCF, 0xE6)
# How much of the tile the logo takes.
LOGO_IN_TILE = 0.62


def load(source: Path) -> Image.Image:
    if source.suffix == ".aseprite":
        with tempfile.TemporaryDirectory() as directory:
            png = Path(directory) / "logo.png"
            subprocess.run(["aseprite", "-b", str(source), "--save-as", str(png)], check=True, capture_output=True)
            return Image.open(png).convert("RGBA").copy()
    return Image.open(source).convert("RGBA")


def scaled(logo: Image.Image, size: int) -> Image.Image:
    # Whole factors up stay crisp; anything else goes up crisp past the size first, then down smoothly.
    if size % logo.width == 0:
        return logo.resize((size, size), Image.NEAREST)
    if logo.width % size == 0:
        return logo.resize((size, size), Image.BOX)
    factor = -(-size // logo.width) * 4
    return logo.resize((logo.width * factor,) * 2, Image.NEAREST).resize((size, size), Image.LANCZOS)


def logo_on_tile(logo: Image.Image, size: int) -> Image.Image:
    canvas = Image.new("RGBA", (size, size))
    tile_size = round(size * TILE_FRACTION)
    offset = (size - tile_size) // 2
    radius = round(tile_size * TILE_RADIUS_FRACTION)
    box = (offset, offset, offset + tile_size - 1, offset + tile_size - 1)

    mask = Image.new("L", (size, size))
    ImageDraw.Draw(mask).rounded_rectangle(box, radius, fill=255)

    shadow = Image.new("RGBA", (size, size))
    shadow_offset = max(1, size // 100)
    ImageDraw.Draw(shadow).rounded_rectangle(
        (box[0], box[1] + shadow_offset, box[2], box[3] + shadow_offset), radius, fill=(40, 30, 70, 70)
    )
    canvas.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(max(1, size / 80))))

    gradient = Image.new("RGBA", (size, size))
    draw = ImageDraw.Draw(gradient)
    for y in range(size):
        t = y / max(1, size - 1)
        draw.line([(0, y), (size, y)], fill=tuple(round(a + (b - a) * t) for a, b in zip(TILE_TOP, TILE_BOTTOM)) + (255,))
    tile = Image.new("RGBA", (size, size))
    tile.paste(gradient, mask=mask)
    canvas.alpha_composite(tile)
    if size >= 64:
        ImageDraw.Draw(canvas).rounded_rectangle(box, radius, outline=TILE_EDGE + (255,), width=max(1, size // 512))

    # The biggest whole multiple of the logo that fits, so its pixels stay square.
    room = tile_size * LOGO_IN_TILE
    logo_size = int(room // logo.width) * logo.width if room >= logo.width else round(room)
    canvas.alpha_composite(scaled(logo, logo_size), ((size - logo_size) // 2, (size - logo_size) // 2))
    return canvas


def svg(logo: Image.Image, canvas: int = 0, attributes: str = "", grayscale: bool = False) -> str:
    # One rect per run of equal pixels in a row, so the logo is crisp at any size.
    width, height = logo.size
    scale = canvas // width if canvas else 1
    offset = (canvas - width * scale) // 2 if canvas else 0
    pixels = logo.load()
    rects = []
    for y in range(height):
        x = 0
        while x < width:
            color = pixels[x, y]
            if color[3] == 0:
                x += 1
                continue
            start = x
            while x < width and pixels[x, y] == color:
                x += 1
            r, g, b, a = color
            if grayscale:
                r = g = b = round(0.299 * r + 0.587 * g + 0.114 * b)
            opacity = "" if a == 255 else f' fill-opacity="{a / 255:.3f}"'
            rects.append(
                f'<rect x="{offset + start * scale}" y="{offset + y * scale}" width="{(x - start) * scale}" '
                f'height="{scale}" fill="#{r:02x}{g:02x}{b:02x}"{opacity}/>'
            )
    view = canvas or width
    size = f' width="{canvas}" height="{canvas}"' if canvas else ""
    attributes = f" {attributes}" if attributes else ""
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg"{attributes}{size} viewBox="0 0 {view} {view}" '
        f'shape-rendering="crispEdges">{"".join(rects)}</svg>'
    )


def replace_page_logo(page: Path, logo: Image.Image):
    text = page.read_text()
    match = re.search(r'<svg xmlns="http://www.w3.org/2000/svg" (class="logomark"[^>]*?) viewBox=.*?</svg>', text, re.S)
    if not match:
        sys.exit(f"No logo found in {page}")
    page.write_text(text[: match.start()] + svg(logo, attributes=match.group(1)) + text[match.end() :])


def main():
    parser = argparse.ArgumentParser(description="Build all icons of Roqu Browser from one pixel-art logo")
    parser.add_argument("logo", type=Path, help="a square PNG or .aseprite file, e.g. 32x32")
    logo = load(parser.parse_args().logo)
    if logo.width != logo.height:
        sys.exit(f"The logo is {logo.width}x{logo.height}, but it has to be square")

    icons = ROOT / "UI" / "Icons"
    # Linux and the window icon.
    for name in ("ladybird.png", "ladybird-private.png"):
        scaled(logo, 256).save(icons / name)
    scaled(logo, 48).save(ROOT / "Base" / "res" / "icons" / "48x48" / "app-browser.png")
    (ROOT / "Meta" / "CMake" / "freedesktop" / "org.ladybird.Ladybird.svg").write_text(svg(logo) + "\n")

    # macOS: the logo on a tile, except in the smallest sizes, where a tile would leave it too small to make out.
    iconset = icons / "macos" / "app_icon.iconset"
    for points in (16, 32, 128, 256, 512):
        for factor, suffix in ((1, ""), (2, "@2x")):
            size = points * factor
            image = scaled(logo, size) if size <= 32 else logo_on_tile(logo, size)
            image.save(iconset / f"icon_{points}x{points}{suffix}.png")
    # macOS 26 draws its own tile behind these, from AppIcon.icon/icon.json.
    assets = icons / "macos" / "AppIcon.icon" / "Assets"
    (assets / "mark.svg").write_text(svg(logo, canvas=1024) + "\n")
    (assets / "mark-dark.svg").write_text(svg(logo, canvas=1024) + "\n")
    (assets / "mark-mono.svg").write_text(svg(logo, canvas=1024, grayscale=True) + "\n")

    # Windows: the logo by itself, as Windows icons have no tile.
    windows = icons / "windows"
    windows.mkdir(exist_ok=True)
    for size in (16, 24, 32, 48, 64, 128, 256):
        scaled(logo, size).save(windows / f"icon_{size}x{size}.png")

    pages = ROOT / "Base" / "res" / "ladybird" / "about-pages"
    for page in ("welcome.html", "version.html"):
        replace_page_logo(pages / page, logo)

    print("Built the icons. On Linux, also copy Meta/CMake/freedesktop/org.ladybird.Ladybird.svg to")
    print("~/.local/share/icons/hicolor/scalable/apps/ for the launcher.")


if __name__ == "__main__":
    main()
