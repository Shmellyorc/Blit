"""Build a tiny two-tone OpenType bitmap strike and render it through the SDK."""
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile
import zlib


def chunk(kind, payload):
    return pack(">I", len(payload)) + kind + payload + pack(">I", zlib.crc32(kind + payload))


def font(strike=16, top=12, width=16, height=16):
    # A two-tone icon mapped to U+1F40C. One CBDT format 17 glyph and
    # one CBLC index range. No outlines or external font files.
    row = b"\0" + bytes.fromhex("ff6600ff") * (width // 2) + bytes.fromhex("0099ffff") * (width // 2)
    rows = row * height
    if strike != 16:
        # Alternating rows make fractional top bearings visible.
        rows = (row + b"\0" + bytes.fromhex("ffffffff") * width) * (height // 2)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    glyph = pack(">BBBbBI", height, width, 0, top, width, len(png)) + png
    metrics = pack(">12b", top, top - strike, strike, 1, 0, 0, 0, 0, top, top - strike, 0, 0)
    tables = {
        b"head": pack(">IIIIHH16xhhhhHHhhh", 65536, 65536, 0, 0x5f0f3cf5, 0, 1024, 0, -256, 1024, 768, 0, 8, 2, 0, 0),
        b"hhea": pack(">IhhhHhhh8hH", 65536, 768, -256, 0, 1024, 0, 0, 1024, 1, 0, 0, 0, 0, 0, 0, 0, 2),
        b"hmtx": pack(">Hh", 1024, 0) * 2,
        b"maxp": pack(">IH", 0x5000, 2),
        b"post": pack(">I28x", 0x30000),
        b"cmap": pack(">HHHHIHHIIIIIIIII", 0, 1, 3, 10, 12, 12, 0, 40, 0, 2,
                      0x2764, 0x2764, 1, 0x1f40c, 0x1f40c, 1),
        b"CBDT": pack(">I", 0x30000) + glyph,
        b"CBLC": (pack(">6I", 0x30000, 1, 56, 24, 1, 0) + metrics * 2
                  + pack(">HHBBBBHHIHHIII", 1, 1, strike, strike, 32, 1, 1, 1, 8, 1, 17, 4, 0, len(glyph)))
    }
    header = pack(">IHHHH", 65536, 8, 128, 3, 0)
    body = b""
    for tag, value in sorted(tables.items()):
        padded = value + bytes(-len(value) % 4)
        checksum = sum(int.from_bytes(padded[i:i+4], "big") for i in range(0, len(padded), 4))
        header += pack(">4sIII", tag, checksum & 0xffffffff, 140 + len(body), len(value))
        body += padded
    return header + body, png


PROGRAM = """
import canvas
import draw
import font
import image
import window

icons := font.load("icon.ttf")
label := font.default()
font.add_fallback(label, icons)
assert(font.has_glyph(icons, "🐌"))
assert(font.measure("❤️", vec2.ZERO, label, 16).x == 16)
assert(font.measure("🐌‍❤️", vec2.ZERO, label, 16, spacing = 2).x == 32)
assert(font.measure("🐌", vec2.ZERO, icons, 16) == vec2(16, 16))
assert(font.measure("🐌‍🐌", vec2.ZERO, label, 16, spacing = 2).x == 32)
surface := canvas.create(64, 64, canvas.resolution.FIXED)
draw.target(surface)
draw.clear(#00000000)
draw.text("🐌", vec2(8, 8), font = icons, size = 16, shadow = vec2(22, 0), shadow_color = #ffffff)
free(icons)
draw.text("🐌", vec2(8, 25), font = label, size = 32, outline = 1)
draw.target(nil)
pixels := canvas.to_image(surface)
assert(image.get_pixel(pixels, 11, 12) == #ff6600ff)
assert(image.get_pixel(pixels, 21, 12) == #0099ffff)
assert(image.get_pixel(pixels, 33, 12) == #ffffffff)
assert(image.get_pixel(pixels, 43, 12) == #ffffffff)
assert(image.get_pixel(pixels, 16, 42) == #ff6600ff)
assert(image.get_pixel(pixels, 32, 42) == #0099ffff)
free(pixels)
free(surface)
free(label)

// Match a scaled 109 px strike to its source PNG at the same baseline.
large := font.load("large.ttf")
source := image.load("large.png")
target := canvas.create(64, 64, canvas.resolution.FIXED, window.filter.LINEAR)
draw.target(target)
for size in [22, 24, 31] then
    metrics := font.metrics(large, size)
    scale := size / 109
    draw.clear(#00000000)
    draw.text("🐌", vec2(5, 5), font = large, size = size)
    actual := canvas.to_image(target)
    draw.clear(#00000000)
    draw.blit(source, vec2(5, 5 + metrics.ascent - 101 * scale), scale = vec2(scale, scale))
    expected := canvas.to_image(target)
    for y in 56 then
        for x in 56 then
            assert(image.get_pixel(actual, x, y) == image.get_pixel(expected, x, y))
        end
    end
    free(expected)
    free(actual)
    free(metrics)
end
draw.target(nil)
free(target)
free(source)
free(large)
"""


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        (root / "icon.ttf").write_bytes(font()[0])
        large, png = font(109, 101, 136, 128)
        (root / "large.ttf").write_bytes(large)
        (root / "large.png").write_bytes(png)
        (root / "main.bl").write_text(PROGRAM, encoding="utf-8")
        result = subprocess.run([sys.argv[1], "--debug-memory", "main.bl"], cwd=root,
                                capture_output=True, text=True)
        assert result.returncode == 0 and not result.stderr, result.stderr
