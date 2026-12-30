"""Compare native CPU image I/O with Pillow codecs in both directions."""

import json
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

from PIL import Image


def bmp_pairs(root):
    # The first and last rows differ. Include a gap after the monochrome palette
    # and nonzero row padding so treating either as pixels is visible.
    for bits in (1, 4, 8, 16, 24, 32):
        palette = bytes.fromhex("00000000 ffffff00") if bits < 16 else b""
        if bits in (4, 8):
            palette += bytes.fromhex("0000ff00 00ff0000")
        gap = b"gap!" if bits == 1 else b""
        offset = 54 + len(palette) + len(gap)
        light = {1: b"\xa0", 4: b"\x10\x10", 8: b"\1\0\1",
                 16: b"\xff\x7f\0\0\xff\x7f", 24: b"\xff" * 3 + bytes(3) + b"\xff" * 3,
                 32: b"\xff" * 4 + bytes(4) + b"\xff" * 4}[bits]
        dark = bytes(len(light))
        pad = b"\xcc" * (-len(light) % 4)
        for height, rows in ((-2, (light, dark)), (2, (dark, light))):
            pixels = b"".join(row + pad for row in rows)
            header = pack("<2sIHHI", b"BM", offset + len(pixels), 0, 0, offset)
            dib = pack("<IiiHHIIiiII", 40, 3, height, 1, bits, 0, len(pixels), 0, 0,
                       4 if bits in (4, 8) else 0, 0)
            path = root / f"rows{bits}-{height}.bmp"
            path.write_bytes(header + dib + palette + gap + pixels)
            with Image.open(path) as bmp:
                assert bmp.convert("RGB").tobytes() == b"\xff" * 3 + bytes(3) + b"\xff" * 3 + bytes(9)
            yield path.name


def main(blit):
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        exact = [(27, 58, 81, 191), (43, 97, 119, 0), (122, 130, 203, 222), (41, 45, 63, 255)]
        rgba = Image.new("RGBA", (2, 2))
        rgba.putdata(exact)
        rgba.save(root / "in.png")
        rgba.save(root / "in.webp", lossless=True, exact=True)
        uniform = (41, 98, 141)
        rgb = Image.new("RGB", (16, 16), uniform)
        rgb.save(root / "in.bmp")
        rgb.save(root / "in.jpg", quality=99)
        pairs = list(bmp_pairs(root))
        entry = root / "interop.bl"
        entry.write_text(
            """import image
import fs
import resource
import time

fn check_rows(pic : image)
    assert(image.size(pic) == vec2(3, 2))
    for x in 3 then
        expected := #ffffff
        if x == 1 then expected = #000000 end
        assert(image.get_pixel(pic, x, 0) == expected)
        assert(image.get_pixel(pic, x, 1) == #000000)
    end
end

paths := """ + json.dumps(pairs) + """
batch := resource.preload(images = paths)
for retry in 2000 then
    info := resource.info(batch)
    done := info.completed == count(paths)
    free(info)
    if done then break end
    await time.wait(0.001)
end
for i in count(paths) then
    loaded := image.load(paths[i])
    check_rows(loaded)
    free(loaded)
    data := fs.read_bytes(paths[i])
    decoded := image.decode(data)
    free(data)
    check_rows(decoded)
    free(decoded)
    ready := resource.take_preloaded(batch, i)
    check_rows(ready)
    free(ready)
end
free(batch)
free(paths)

lossless_formats := ["png", "webp"]
for form in lossless_formats then
    pic := image.load("in.{form}")
    assert(image.get_pixel(pic, 0, 0) == #1b3a51bf)
    assert(image.get_pixel(pic, 1, 0) == #2b617700)
    image.save(pic, "out.{form}")
    free(pic)
end
free(lossless_formats)
opaque_formats := ["bmp", "jpg"]
for form in opaque_formats then
    pic := image.load("in.{form}")
    assert(image.size(pic) == vec2(16, 16))
    center := image.get_pixel(pic, 8, 8)
    assert(center.r >= 38 and center.r <= 44)
    assert(center.g >= 95 and center.g <= 101)
    assert(center.b >= 138 and center.b <= 144 and center.a == 255)
    image.save(pic, "out.{form}", quality = 99)
    free(pic)
end
free(opaque_formats)
""",
            encoding="utf-8",
        )
        run = subprocess.run([blit, str(entry)], cwd=root, check=True, capture_output=True, text=True)
        assert not run.stderr, run.stderr
        for extension in ("png", "webp"):
            with Image.open(root / f"out.{extension}") as saved:
                assert saved.convert("RGBA").tobytes() == bytes(value for pixel in exact for value in pixel), extension
        for extension in ("bmp", "jpg"):
            with Image.open(root / f"out.{extension}") as saved:
                measured = saved.convert("RGB").tobytes()
                limit = 6 if extension == "jpg" else 0
                assert all(abs(value - uniform[i % 3]) <= limit for i, value in enumerate(measured)), extension
        print("Pillow and Blit verified PNG, WebP, BMP and JPEG interoperability")


if __name__ == "__main__":
    main(sys.argv[1])
