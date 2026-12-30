"""Check Blit's real offline miniaudio output against an independent WAV fixture."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile
import wave


PROGRAM = """
import audio
import runtime
import fs

fn near_value(actual : float, expected : float)
    assert(actual > expected - 0.002 and actual < expected + 0.002,
           "sample {actual} expected {expected}")
end

assert(audio.backend() == nil)
audio.start(offline = true)
assert(audio.backend() == "offline")
source : sound = audio.load("bands.wav")
near_value(audio.length(source), 0.1)
encoded := fs.read_bytes("bands.wav")
independent := audio.decode(encoded)
free(encoded)
assert(independent != source)
initial := runtime.stats()
live := initial.managed_allocations
size := initial.managed_bytes
free(initial)
inline_sound := audio.decode(fs.read_bytes("bands.wav"))
near_value(audio.length(inline_sound), 0.1)
free(inline_sound)
report := runtime.stats()
assert(report.managed_allocations == live and report.managed_bytes == size)
free(report)
first : voice = audio.play(source, pan = -1)
second := audio.play(independent, pan = 1, volume = 0.5)
free(independent)
assert(first != second and audio.is_playing(first) and audio.is_playing(second))
stereo := audio.render(96)
assert(count(stereo) == 192)
near_value(stereo[80], 0.5)
near_value(stereo[81], 0.25)
stereo[80] = -0.75
near_value(audio.cursor(first) * 48000, 96)
near_value(audio.cursor(second) * 48000, 96)
audio.pause(first)
assert(audio.is_alive(first) and not audio.is_playing(first))
right := audio.render(96)
near_value(right[80], 0)
near_value(right[81], 0.25)
near_value(stereo[80], -0.75)
near_value(stereo[81], 0.25)
free(stereo)
near_value(right[81], 0.25)
free(right)
near_value(audio.cursor(first) * 48000, 96)
near_value(audio.cursor(second) * 48000, 192)
audio.resume(first)
assert(audio.is_playing(first))
audio.stop(first)
assert(not audio.is_alive(first))
try
    audio.set_pitch(first, 2)
    assert(false)
catch message
    assert(message == "audio.set_pitch: audio voice has expired")
end

audio.seek(second, 0.03)
near_value(audio.cursor(second) * 48000, 1440)
negative := audio.render(512)
near_value(negative[9], -0.125)
near_value(negative[766], 0)
near_value(negative[767], -0.125)
free(negative)
assert(audio.cursor(second) > 0.04 and audio.cursor(second) < 0.041)
audio.fade(second, 0, 0.001)
faded := audio.render(96)
assert(faded[3] < -0.11 and faded[95] > -0.01)
near_value(faded[150], 0)
free(faded)
audio.stop(second)

looped := audio.play(source, loop = true, loop_start = 0.025, loop_end = 0.05)
free(source)
output := audio.render(5000)
assert(audio.is_alive(looped) and audio.is_playing(looped))
near_value(output[9996], -0.25)
free(output)
near_value(audio.cursor(looped) * 48000, 1400)
audio.set_loop(looped, false)
audio.set_pitch(looped, 2)
remaining := audio.render(4800)
free(remaining)
assert(not audio.is_alive(looped))

spatial_sound := audio.load("bands.wav")
spatial_voice := audio.play(spatial_sound, loop = true, loop_end = 0.025)
free(spatial_sound)
audio.spatial(spatial_voice, vec2(0, 8), near = 2, far = 10)
audio.listener(vec2(0, 6))
nearby := audio.render(1000)
assert(nearby[1900] > 0.15 and nearby[1901] > 0.15)
audio.listener(vec2(0, 0))
distant := audio.render(1000)
near_value(distant[1900], nearby[1900] * 0.25)
near_value(distant[1901], nearby[1901] * 0.25)
free(nearby)
free(distant)
audio.stop(spatial_voice)
fn spatial_trip(origin : vec2, clip : sound)
    audio.listener(origin)
    beacon := audio.play(clip, loop = true, loop_end = 0.025)
    audio.spatial(beacon, origin + vec2(8, 0), near = 2, far = 10)
    right := audio.render(1000)
    near_value(right[1900], 0.025)
    near_value(right[1901], 0.125)
    free(right)
    audio.pause(beacon)
    audio.listener(origin + vec2(16, 0))
    audio.resume(beacon)
    left := audio.render(1000)
    near_value(left[1900], 0.125)
    near_value(left[1901], 0.025)
    free(left)
    audio.spatial(beacon, origin + vec2(16, 10), near = 2, far = 10)
    quiet := audio.render(1000)
    near_value(quiet[1900], 0)
    near_value(quiet[1901], 0)
    free(quiet)
    // Both bounds round to 10. The next mixer position must be silent,
    // even when the world coordinates are large or the source is paused.
    audio.listener(origin)
    audio.spatial(beacon, origin + vec2(0, 10), near = 10, far = 10.0000001)
    full := audio.render(1000)
    near_value(full[1900], 0.25)
    near_value(full[1901], 0.25)
    free(full)
    audio.pause(beacon)
    audio.listener(origin - vec2(0, 0.00000095367431640625))
    audio.resume(beacon)
    edge := audio.render(1000)
    assert(edge[1900] == 0 and edge[1901] == 0)
    free(edge)
    audio.listener(origin)
    audio.spatial(beacon, origin + vec2(64, 0), near = 10, far = 10.0000001)
    beyond := audio.render(1000)
    assert(beyond[1900] == 0 and beyond[1901] == 0)
    free(beyond)
    audio.spatial(beacon, origin + vec2(0, 10), near = 9.9999999, far = 10)
    upper := audio.render(1000)
    assert(upper[1900] == 0 and upper[1901] == 0)
    free(upper)
    audio.spatial(beacon, origin + vec2(0, 6), near = 2, far = 10)
    ordinary := audio.render(1000)
    near_value(ordinary[1900], 0.125)
    near_value(ordinary[1901], 0.125)
    free(ordinary)
    // These bounds remain distinct at mixer precision. A second
    // orientation transform used to shrink the distance on both axes.
    for axis in [vec2(0, 1), vec2(1, 0), vec2(-1, 0)] then
        for far in [14.0, 10.000003814697266] then
            for part in 5 then
                distance := 10.0 + (far - 10.0) * part / 4
                audio.spatial(beacon, origin + axis * distance, near = 10, far = far)
                pcm := audio.render(1000)
                fraction := 1.0 - part / 4
                l := 0.25
                r := 0.25
                if axis.x > 0 then l = 0.1 r = 0.5 end
                if axis.x < 0 then l = 0.5 r = 0.1 end
                near_value(pcm[1900], l * fraction)
                near_value(pcm[1901], r * fraction)
                if part == 4 then assert(pcm[1900] == 0 and pcm[1901] == 0) end
                free(pcm)
            end
        end
    end
    audio.stop(beacon)
end

clip := audio.load("bands.wav")
spatial_trip(vec2.ZERO, clip)
spatial_trip(vec2(900000000, -900000000), clip)
free(clip)
stream := audio.stream("bands.wav")
spatial_trip(vec2(-900000000, 900000000), stream)
free(stream)
// A direct scalar read and a discarded call both advance playback.
read := audio.render
kept := read(4)
kept[3] = 12.5
fn borrow(frames : int) -> array[float]
    return kept
end
fn switch_reader(use_cache : bool) -> int
    if use_cache then read = borrow else read = audio.render end
    return 3
end
fn delayed()
    defer read(2)
end
fn bad_index() -> int
    throw "bad sample"
end
track := audio.load("bands.wav")
playing := audio.play(track)
free(track)
before := runtime.stats()
blocks := before.managed_allocations
bytes := before.managed_bytes
free(before)
audio.render(10)
read(frames = 10)
delayed()
for turn in 8 then
    assert(read(4)[switch_reader(true)] == 0.5)
    read(4)
    assert(read(4)[switch_reader(false)] == 12.5)
    try
        _outside := audio.render(1)[2]
        assert(false)
    catch reason
        assert(reason != "")
    end
    try
        _invalid := read(2)[bad_index()]
        assert(false)
    catch reason
        assert(reason == "bad sample")
    end
end
assert(audio.cursor(playing) == 78.0 / 48000)
after := runtime.stats()
assert(after.managed_allocations == blocks and after.managed_bytes == bytes)
free(after)
assert(kept[3] == 12.5)
free(kept)
audio.stop(playing)
print("offline audio verified")
"""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("blit")
    arguments = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="blit-audio-") as temporary:
        root = Path(temporary)
        with wave.open(str(root / "bands.wav"), "wb") as fixture:
            fixture.setparams((2, 2, 48000, 4800, "NONE", "not compressed"))
            for level in (16384, -8192, 8192, 0):
                fixture.writeframes(struct.pack("<hh", level, level) * 1200)
        program = root / "mix.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([arguments.blit, program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "offline audio verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
