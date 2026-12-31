# Third-party notices

Blit's pseudo-random number generator uses xoroshiro128++ by David Blackman
and Sebastiano Vigna (2019). It expands seeds with SplitMix64 as published by
Sebastiano Vigna (2015). The authors dedicate their implementations to the
public domain and grant unrestricted use where that dedication is ineffective.
The original notices accompany the published reference implementations.
[xoroshiro128++](https://prng.di.unimi.it/xoroshiro128plusplus.c),
[SplitMix64](https://prng.di.unimi.it/splitmix.c)

The 2D noise algorithms use the mathematical descriptions in Ken Perlin's
[Improving Noise](https://www.cs.rpi.edu/~cutler/classes/advancedgraphics/S23/papers/perlin_improving_noise_2002.pdf),
Stefan Gustavson's [Simplex Noise Demystified](https://muugumuugu.github.io/bOOkshelF/generative%20art/simplexnoise.pdf),
and Steven Worley's [A Cellular Texture Basis Function](https://raytracing-bg.net/sites/default/files/cell_tex/worley-illustrated.pdf).

- Blit uses Meta's Zstandard library under the [BSD 3-Clause License](licenses/zstd.txt). [Zstandard project](https://meta.github.io/zstd/)
- Blit uses zlib by Jean-loup Gailly and Mark Adler for gzip. [zlib license](licenses/zlib.txt), [zlib project](https://www.zlib.net/)
- Blit uses libzip by Dieter Baron, Thomas Klausner, and contributors for ZIP. [libzip BSD license](licenses/libzip.txt), [libzip project](https://libzip.org/)
- Blit uses Monocypher by Loup Vaillant and contributors for authenticated archive encryption. [Monocypher BSD 2-Clause and CC0 terms](licenses/monocypher.txt), [Monocypher project](https://monocypher.org/)
- Blit uses SDL3 by Sam Lantinga and contributors for graphics and window management. The default dependency is the qualified Blit profile of the [blit-sdl3 distribution](https://github.com/Shmellyorc/blit-sdl3). [SDL zlib license](licenses/sdl3.txt), [SDL project](https://libsdl.org/)
- Blit uses stb_image and stb_image_write by Sean Barrett and contributors for PNG, JPEG and BMP. [stb license](licenses/stb.txt), [stb project](https://github.com/nothings/stb)
- Blit uses libwebp by Google and contributors for WebP. [libwebp license](licenses/webp.txt), [patent grant](licenses/webp-patents.txt), [WebP project](https://developers.google.com/speed/webp)
- Blit uses PlutoSVG and PlutoVG by Samuel Ugochukwu and contributors to rasterize SVG images. [PlutoSVG license](licenses/plutosvg.txt), [PlutoVG license](licenses/plutovg.txt), [FreeType rasterizer license](licenses/plutovg-freetype.txt).
- Blit uses FreeType 2.15.0 for glyph rasterization on native and browser targets. [FreeType license](licenses/freetype.txt), [FreeType project](https://freetype.org/)
- Blit uses HarfBuzz for OpenType shaping and SheenBidi for Unicode bidirectional text. [HarfBuzz license](licenses/harfbuzz.txt), [SheenBidi license](licenses/sheenbidi.txt)
- Blit uses ICU4C for Unicode casing and case folding. The locale library also uses ICU and its Unicode CLDR data for language identifiers, plural rules and number formatting. [ICU license and notices](licenses/icu.txt), [ICU documentation](https://unicode-org.github.io/icu/)
- Blit uses ENet by Lee Salzman and contributors for reliable and unreliable UDP channels. [ENet MIT license](licenses/enet.txt), [ENet project](https://github.com/lsalzman/enet)
- Blit uses libcurl by Daniel Stenberg and contributors for HTTP, HTTPS and WebSocket clients. [curl license](licenses/curl.txt), [libcurl documentation](https://curl.se/libcurl/)
- Blit embeds DejaVu Sans 2.37 as its default font. [Font license and authors](licenses/dejavu.txt), [DejaVu project](https://dejavu-fonts.github.io/)
- Blit uses Box2D by Erin Catto and contributors for 2D physics. [MIT license](licenses/box2d.txt), [Box2D project](https://box2d.org/)
- Blit uses PCRE2 for Tiled world filename patterns. [PCRE2 license](licenses/pcre2.txt), [PCRE2 project](https://www.pcre2.org/)
- Blit uses miniaudio by David Reid and contributors for audio decoding, mixing and playback. [miniaudio license](licenses/miniaudio.txt), [miniaudio project](https://miniaud.io/)
- The miniaudio reverb node uses verblib by Philip Bennefall. [verblib license](licenses/verblib.txt)
- The optional native compiler uses MIR by Vladimir Makarov. [MIR MIT license](licenses/mir.txt), [MIR project](https://github.com/vnmakarov/mir)
