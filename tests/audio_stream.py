"""Exercise miniaudio paging and seeks with WAV data generated outside Blit."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave


PROGRAM = """
import archive
import audio
import fs

fn near(actual : float, expected : float, where : string)
    assert(actual > expected - 0.002 and actual < expected + 0.002, "{where}: {actual}, expected {expected}")
end

fn sample(pcm : array[float], frame : int, left : float, right : float)
    near(pcm[frame * 2], left, "left at {frame}")
    near(pcm[frame * 2 + 1], right, "right at {frame}")
end

key := array[byte](32)
pack := archive.create("music.blitpack", key = key)
free(key)
file := fs.open("bands.wav")
archive.add_file(pack, "music.wav", file)
free(file)
archive.finish(pack)
mounted := archive.mount(pack, "tracks")
stream : sound = audio.stream("tracks/music.wav")
another := audio.stream("tracks/music.wav")
assert(stream != another)
near(audio.length(stream), 3.5, "length")
archive.unmount(mounted)
free(pack)
assert(not fs.exists("tracks/music.wav"))

audio.start(offline = true)
fn check_cursor(clip : sound)
    probe := audio.play(clip)
    tiny := audio.render(54)
    free(tiny)
    position := audio.cursor(probe)
    audio.seek(probe, position)
    assert(audio.cursor(probe) == position)
    audio.stop(probe)

    v := audio.play(clip, loop = true, loop_start = 0.01, loop_end = 0.03)
    // A read-ahead page can cross the loop before the mixer reaches it.
    part := audio.render(1100)
    free(part)
    near(audio.cursor(v) * 48000, 1100, "before loop")
    part = audio.render(400)
    free(part)
    near(audio.cursor(v) * 48000, 540, "after loop")
    audio.pause(v)
    audio.seek(v, 0.125)
    audio.seek(v, 0.75)
    part = audio.render(13)
    sample(part, 8, 0, 0)
    free(part)
    near(audio.cursor(v) * 48000, 36000, "pending seek")
    audio.set_loop(v, false)
    audio.resume(v)
    part = audio.render(48)
    sample(part, 32, -0.25, -0.25)
    free(part)
    near(audio.cursor(v) * 48000, 36048, "resumed seek")
    audio.set_pitch(v, 0.5)
    part = audio.render(96)
    free(part)
    near(audio.cursor(v) * 48000, 36096, "half speed")
    audio.stop(v)
end

decoded := audio.load("bands.wav")
check_cursor(decoded)
free(decoded)
check_cursor(stream)

// A crossfade can also restart a paused stream with a pending seek.
outgoing := audio.play(stream)
incoming := audio.play(stream)
audio.pause(incoming)
audio.seek(incoming, 0.75)
hold := audio.render(16)
free(hold)
audio.crossfade(outgoing, incoming, 0)
resumed := audio.render(48)
sample(resumed, 32, -0.25, -0.25)
free(resumed)
near(audio.cursor(incoming) * 48000, 36048, "crossfade seek")
audio.stop(incoming)
first := audio.play(stream, pan = -1)
second := audio.play(another, pan = 1, volume = 0.5)
free(another)
mixed := audio.render(65800)
sample(mixed, 12000, 0.5, 0.25)
sample(mixed, 36000, -0.25, -0.125)
sample(mixed, 48800, -0.25, -0.125)
sample(mixed, 64800, -0.25, -0.125)
free(mixed)
audio.seek(second, 2.9)
after_seek := audio.render(8192)
sample(after_seek, 4096, 0.25, 0.1875)
free(after_seek)
assert(audio.cursor(second) > 3.04 and audio.cursor(second) < 3.09)
audio.stop(first)
audio.stop(second)

looped := audio.play(stream, loop = true, loop_start = 2.11, loop_end = 2.24)
free(stream)
audio.seek(looped, 2.115)
loop_pcm := audio.render(64000)
sample(loop_pcm, 48000, -0.125, -0.125)
sample(loop_pcm, 63998, -0.125, -0.125)
for frame in 2048..63998 then
    sample(loop_pcm, frame, -0.125, -0.125)
end
free(loop_pcm)
assert(audio.is_playing(looped))
assert(audio.cursor(looped) >= 2.11 and audio.cursor(looped) < 2.24)
audio.set_loop(looped, false)
ending := audio.render(85000)
sample(ending, 45000, 0.375, 0.375)
sample(ending, 84999, 0, 0)
free(ending)
assert(not audio.is_alive(looped))

loose := audio.stream("bands.wav")
restart := audio.play(loose, loop = true, loop_end = 0.1)
free(loose)
began := audio.render(256)
sample(began, 200, 0.5, 0.5)
free(began)
audio.set_loop(restart, false)
continued := audio.render(49700)
sample(continued, 45000, -0.25, -0.25)
free(continued)
audio.stop(restart)
try
    audio.stream("missing.wav")
    assert(false)
catch problem
    assert(count(problem) > 0)
end
try
    audio.stream("invalid.wav")
    assert(false)
catch problem
    assert(count(problem) > 0)
end
print("streamed audio verified")
"""


def write_bands(path):
    rate = 24000
    band = int(rate * 0.7)
    levels = (16384, -8192, 8192, -4096, 12288)
    with wave.open(str(path), "wb") as fixture:
        fixture.setparams((1, 2, rate, band * len(levels), "NONE", "not compressed"))
        fixture.writeframes(b"".join(struct.pack("<h", level) * band for level in levels))


def main():
    with tempfile.TemporaryDirectory(prefix="blit-stream-") as temporary:
        root = Path(temporary)
        write_bands(root / "bands.wav")
        (root / "invalid.wav").write_bytes(b"this file has no audio")
        program = root / "stream.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=22)
        if result.returncode or result.stdout != "streamed audio verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
