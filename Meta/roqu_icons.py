#!/usr/bin/env python3
# Builds every icon of Roqu Browser from one square pixel-art image (a PNG, or an .aseprite file through Aseprite's
# command line): the Linux, macOS and Windows app icons, the internal pages' favicon and the logo on the welcome and
# about pages. Pixels stay crisp: scaling is by whole factors with nearest neighbor wherever the size allows.
#
#   python3 Meta/roqu_icons.py ~/Pictures/ancient-greek-marble-statue-head.aseprite --background '#f6bfd4'
#
# With --background, the logo sits on a rounded tile of that color everywhere. Without it, the logo stands by itself,
# except on macOS, where app icons are tiles, and the tile is a soft lavender.
#
# Needs Pillow (python-pillow).

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageColor, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent

# The macOS tile, as Ladybird's own icon has it: Apple's grid puts an 824 px rounded square on a 1024 px canvas.
MACOS_TILE_FRACTION = 824 / 1024
TILE_RADIUS_FRACTION = 0.225
DEFAULT_MACOS_TILE = (0xF5, 0xF2, 0xFB)
# How much of a tile the logo takes, at most.
LOGO_IN_TILE = 0.8
# The menu button is small, so there the logo fills its tile.
LOGO_IN_BUTTON_TILE = 1.0
# Without a background, the logo is smaller on the macOS tile, which it would otherwise crowd.
LOGO_IN_DEFAULT_MACOS_TILE = 0.62


def load(source: Path, frame: int = 0) -> Image.Image | None:
    # An .aseprite file's first frame is the logo; its second, if there is one, is the logo with an open mouth.
    if source.suffix == ".aseprite":
        with tempfile.TemporaryDirectory() as directory:
            png = Path(directory) / "logo.png"
            subprocess.run(["aseprite", "-b", "--frame-range", f"{frame},{frame}", str(source), "--save-as", str(png)],
                           check=True, capture_output=True)
            return Image.open(png).convert("RGBA").copy() if png.exists() else None
    return Image.open(source).convert("RGBA") if frame == 0 else None


def scaled(logo: Image.Image, size: int) -> Image.Image:
    # Whole factors up stay crisp; anything else goes up crisp past the size first, then down smoothly.
    if size % logo.width == 0:
        return logo.resize((size, size), Image.NEAREST)
    if logo.width % size == 0:
        return logo.resize((size, size), Image.BOX)
    factor = -(-size // logo.width) * 4
    return logo.resize((logo.width * factor,) * 2, Image.NEAREST).resize((size, size), Image.LANCZOS)


def logo_size_in(logo: Image.Image, room: float) -> int:
    # The biggest whole multiple of the logo that fits, so its pixels stay square.
    return int(room // logo.width) * logo.width if room >= logo.width else round(room)


def shade(color, amount):
    return tuple(max(0, min(255, round(channel * amount))) for channel in color)


def logo_on_tile(logo: Image.Image, size: int, color, tile_fraction: float, logo_fraction: float, shadow: bool):
    canvas = Image.new("RGBA", (size, size))
    tile_size = round(size * tile_fraction)
    offset = (size - tile_size) // 2
    radius = round(tile_size * TILE_RADIUS_FRACTION)
    box = (offset, offset, offset + tile_size - 1, offset + tile_size - 1)

    if shadow:
        layer = Image.new("RGBA", (size, size))
        shadow_offset = max(1, size // 100)
        ImageDraw.Draw(layer).rounded_rectangle(
            (box[0], box[1] + shadow_offset, box[2], box[3] + shadow_offset), radius, fill=(40, 30, 70, 70)
        )
        canvas.alpha_composite(layer.filter(ImageFilter.GaussianBlur(max(1, size / 80))))

    # A soft top-to-bottom gradient of the color. Drawn at 4x and scaled down, so the corners are smooth.
    big = size * 4
    gradient = Image.new("RGBA", (big, big))
    draw = ImageDraw.Draw(gradient)
    top, bottom = shade(color, 1.03), shade(color, 0.96)
    for y in range(big):
        t = y / max(1, big - 1)
        draw.line([(0, y), (big, y)], fill=tuple(round(a + (b - a) * t) for a, b in zip(top, bottom)) + (255,))
    mask = Image.new("L", (big, big))
    ImageDraw.Draw(mask).rounded_rectangle(tuple(4 * v for v in box[:2]) + tuple(4 * v + 3 for v in box[2:]), 4 * radius, fill=255)
    tile = Image.new("RGBA", (big, big))
    tile.paste(gradient, mask=mask)
    canvas.alpha_composite(tile.resize((size, size), Image.LANCZOS))
    if shadow and size >= 64:
        ImageDraw.Draw(canvas).rounded_rectangle(box, radius, outline=shade(color, 0.88) + (255,), width=max(1, size // 512))

    logo_size = logo_size_in(logo, tile_size * logo_fraction)
    canvas.alpha_composite(scaled(logo, logo_size), ((size - logo_size) // 2, (size - logo_size) // 2))
    return canvas


def svg(logo: Image.Image, canvas: int = 0, attributes: str = "", grayscale: bool = False, background=None, logo_px: int = 0) -> str:
    # One rect per run of equal pixels in a row, so the logo is crisp at any size. With a background, the logo sits
    # on a rounded tile, in a view a little bigger than the logo.
    width = logo.width
    if background:
        view = round(width / LOGO_IN_TILE)
        scale, offset = 1, (view - width) / 2
    else:
        view = canvas or width
        scale = (logo_px or canvas) // width if canvas else 1
        offset = (canvas - width * scale) // 2 if canvas else 0
    pixels = logo.load()
    rects = []
    for y in range(logo.height):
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
                f'<rect x="{offset + start * scale:g}" y="{offset + y * scale:g}" width="{(x - start) * scale}" '
                f'height="{scale}" fill="#{r:02x}{g:02x}{b:02x}"{opacity}/>'
            )
    size = f' width="{canvas}" height="{canvas}"' if canvas else ""
    attributes = f" {attributes}" if attributes else ""
    tile = ""
    if background:
        r, g, b = background
        tile = f'<rect width="{view}" height="{view}" rx="{view * TILE_RADIUS_FRACTION:g}" fill="#{r:02x}{g:02x}{b:02x}"/>'
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg"{attributes}{size} viewBox="0 0 {view} {view}">'
        f'{tile}<g shape-rendering="crispEdges">{"".join(rects)}</g></svg>'
    )


def replace_page_logo(page: Path, logo: Image.Image, background):
    text = page.read_text()
    match = re.search(r'<svg xmlns="http://www.w3.org/2000/svg" (class="logomark"[^>]*?) viewBox=.*?</svg>', text, re.S)
    if not match:
        sys.exit(f"No logo found in {page}")
    page.write_text(text[: match.start()] + svg(logo, attributes=match.group(1), background=background) + text[match.end() :])


def set_macos_tile_color(icon_json: Path, color):
    # macOS 26 draws the tile itself, from the fill in AppIcon.icon/icon.json.
    def srgb(c):
        return "srgb:" + ",".join(f"{channel / 255:.5f}" for channel in c) + ",1.00000"

    def gradient(match):
        indent = match.group(1)
        return (f'{indent}"linear-gradient" : [\n{indent}  "{srgb(shade(color, 1.03))}",\n'
                f'{indent}  "{srgb(shade(color, 0.96))}"\n{indent}]')

    text = re.sub(r'( *)"linear-gradient" : \[\s*"[^"]*",\s*"[^"]*"\s*\]', gradient, icon_json.read_text())
    icon_json.write_text(text)


def main():
    parser = argparse.ArgumentParser(description="Build all icons of Roqu Browser from one pixel-art logo")
    parser.add_argument("logo", type=Path, help="a square PNG or .aseprite file, e.g. 32x32")
    parser.add_argument("--background", help="a color for a rounded tile behind the logo, e.g. '#f6bfd4'")
    args = parser.parse_args()
    logo = load(args.logo)
    if logo.width != logo.height:
        sys.exit(f"The logo is {logo.width}x{logo.height}, but it has to be square")
    background = ImageColor.getrgb(args.background)[:3] if args.background else None

    def icon(size: int, image: Image.Image = logo) -> Image.Image:
        if background:
            return logo_on_tile(image, size, background, 1.0, LOGO_IN_TILE, shadow=False)
        return scaled(image, size)

    icons = ROOT / "UI" / "Icons"
    # Linux and the window icon.
    for name in ("ladybird.png", "ladybird-private.png"):
        icon(256).save(icons / name)
    icon(48).save(ROOT / "Base" / "res" / "icons" / "48x48" / "app-browser.png")
    # The menu button shows the logo, and its second frame (surprised) while the menu is open.
    for name, image in (("roqu-head.png", logo), ("roqu-head-open.png", load(args.logo, 1) or logo)):
        if background:
            logo_on_tile(image, 256, background, 1.0, LOGO_IN_BUTTON_TILE, shadow=False).save(icons / name)
        else:
            scaled(image, 256).save(icons / name)
    (ROOT / "Meta" / "CMake" / "freedesktop" / "org.ladybird.Ladybird.svg").write_text(svg(logo, background=background) + "\n")

    # macOS: the logo on a tile, except in the smallest sizes, where Apple's margins would leave it too small to make out.
    iconset = icons / "macos" / "app_icon.iconset"
    tile_color = background or DEFAULT_MACOS_TILE
    logo_fraction = LOGO_IN_TILE if background else LOGO_IN_DEFAULT_MACOS_TILE
    for points in (16, 32, 128, 256, 512):
        for factor, suffix in ((1, ""), (2, "@2x")):
            size = points * factor
            image = icon(size) if size <= 32 else logo_on_tile(logo, size, tile_color, MACOS_TILE_FRACTION, logo_fraction, shadow=True)
            image.save(iconset / f"icon_{points}x{points}{suffix}.png")
    # macOS 26 draws its own tile behind these, from AppIcon.icon/icon.json.
    app_icon = icons / "macos" / "AppIcon.icon"
    mark_logo = logo_size_in(logo, 1024 * logo_fraction)
    for name, grayscale in (("mark.svg", False), ("mark-dark.svg", False), ("mark-mono.svg", True)):
        (app_icon / "Assets" / name).write_text(svg(logo, canvas=1024, grayscale=grayscale, logo_px=mark_logo) + "\n")
    if background:
        set_macos_tile_color(app_icon / "icon.json", background)

    # Windows: the logo by itself, as Windows icons have no tile, unless it has a background.
    windows = icons / "windows"
    windows.mkdir(exist_ok=True)
    for size in (16, 24, 32, 48, 64, 128, 256):
        icon(size).save(windows / f"icon_{size}x{size}.png")

    pages = ROOT / "Base" / "res" / "ladybird" / "about-pages"
    for page in ("welcome.html", "version.html"):
        replace_page_logo(pages / page, logo, background)

    print("Built the icons. On Linux, also copy Meta/CMake/freedesktop/org.ladybird.Ladybird.svg to")
    print("~/.local/share/icons/hicolor/scalable/apps/ for the launcher.")


if __name__ == "__main__":
    main()
