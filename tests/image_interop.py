"""Compare native CPU image I/O with Pillow codecs in both directions."""

from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image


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
        entry = root / "interop.bl"
        entry.write_text(
            """import image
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
