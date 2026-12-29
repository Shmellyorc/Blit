"""Build tiny OpenType bitmap fonts and render them through the SDK."""
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile
import zlib


def chunk(kind, payload):
    return pack(">I", len(payload)) + kind + payload + pack(">I", zlib.crc32(kind + payload))


def bitmap(strike, top, width, height):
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
    return strike, metrics, glyph, png


def font(*strikes):
    # Each strike gets a 48-byte size record and a 24-byte index block.
    data = pack(">I", 0x30000)
    sizes = pack(">II", 0x30000, len(strikes))
    indices = b""
    for strike, metrics, glyph, _ in strikes:
        offset = 8 + 48 * len(strikes) + len(indices)
        sizes += pack(">4I", offset, 24, 1, 0) + metrics * 2 + pack(">HHBBBB", 1, 1, strike, strike, 32, 1)
        indices += pack(">HHIHHIII", 1, 1, 8, 1, 17, len(data), 0, len(glyph))
        data += glyph
    tables = {
        b"head": pack(">IIIIHH16xhhhhHHhhh", 65536, 65536, 0, 0x5f0f3cf5, 0, 1024, 0, -256, 1024, 768, 0, 8, 2, 0, 0),
        b"hhea": pack(">IhhhHhhh8hH", 65536, 768, -256, 0, 1024, 0, 0, 1024, 1, 0, 0, 0, 0, 0, 0, 0, 2),
        b"hmtx": pack(">Hh", 1024, 0) * 2,
        b"maxp": pack(">IH", 0x5000, 2),
        b"post": pack(">I28x", 0x30000),
        b"cmap": pack(">HHHHIHHIIIIIIIII", 0, 1, 3, 10, 12, 12, 0, 40, 0, 2,
                      0x2764, 0x2764, 1, 0x1f40c, 0x1f40c, 1),
        b"CBDT": data,
        b"CBLC": sizes + indices,
    }
    header = pack(">IHHHH", 65536, 8, 128, 3, 0)
    body = b""
    for tag, value in sorted(tables.items()):
        padded = value + bytes(-len(value) % 4)
        checksum = sum(int.from_bytes(padded[i:i+4], "big") for i in range(0, len(padded), 4))
        header += pack(">4sIII", tag, checksum & 0xffffffff, 140 + len(body), len(value))
        body += padded
    return header + body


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

// Compare the selected bitmap with its PNG at the same baseline.
target := canvas.create(96, 96, canvas.resolution.FIXED, window.filter.LINEAR)
draw.target(target)
fn check_strike(face : font, source : image, size : int, strike : int, top : int)
    metrics := font.metrics(face, size)
    scale := size / strike
    draw.clear(#00000000)
    draw.text("🐌", vec2(5, 5), font = face, size = size)
    actual := canvas.to_image(target)
    draw.clear(#00000000)
    draw.blit(source, vec2(5, 5 + metrics.ascent - top * scale), scale = vec2(scale, scale))
    expected := canvas.to_image(target)
    for y in 96 then
        for x in 96 then
            assert(image.get_pixel(actual, x, y) == image.get_pixel(expected, x, y))
        end
    end
    free(expected)
    free(actual)
    free(metrics)
end
small := image.load("small.png")
large := image.load("large.png")
single := font.load("large.ttf")
for size in [22, 24, 31] then check_strike(single, large, size, 109, 101) end
// Cross the midpoint in both directions and revisit the cached smaller strike.
pair := font.load("pair.ttf")
check_strike(pair, small, 62, 16, 12)
check_strike(pair, large, 63, 109, 101)
check_strike(pair, small, 22, 16, 12)
check_strike(pair, small, 62, 16, 12)
draw.target(nil)
free(target)
free(small)
free(large)
free(single)
free(pair)
"""


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        small = bitmap(16, 12, 16, 16)
        large = bitmap(109, 101, 136, 128)
        (root / "icon.ttf").write_bytes(font(small))
        (root / "large.ttf").write_bytes(font(large))
        (root / "pair.ttf").write_bytes(font(small, large))
        (root / "small.png").write_bytes(small[3])
        (root / "large.png").write_bytes(large[3])
        (root / "main.bl").write_text(PROGRAM, encoding="utf-8")
        result = subprocess.run([sys.argv[1], "--debug-memory", "main.bl"], cwd=root,
                                capture_output=True, text=True)
        assert result.returncode == 0 and not result.stderr, result.stderr
