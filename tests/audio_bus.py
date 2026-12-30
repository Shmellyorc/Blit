"""Check routed voices, gain, mute, solo, and graph edits through mixed PCM."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from audio_stream import write_bands


PROGRAM = """
import audio

fn levels(left : float, right : float)
    block := audio.render(256)
    assert(block[400] > left - 0.002 and block[400] < left + 0.002, "left {block[400]} expected {left}")
    assert(block[401] > right - 0.002 and block[401] < right + 0.002, "right {block[401]} expected {right}")
    free(block)
end

audio.start(offline = true)
assert(audio.bus_parent("Master") == nil)
audio.bus_create("Music")
audio.bus_create("Lead", parent = "Music")
audio.bus_create("FX")
audio.bus_volume("Master", 0.5)
audio.bus_volume("Music", 0.5)
audio.bus_volume("Lead", 0.5)
tone := audio.load("bands.wav")
lead := audio.play(tone, pan = -1, bus = "Lead", loop = true, loop_end = 0.5)
bed := audio.play(tone, pan = 1, volume = 0.5, bus = "Music", loop = true, loop_end = 0.5)
fx := audio.play(tone, pan = 1, bus = "FX", loop = true, loop_end = 0.5)
main := audio.play(tone, pan = -1, volume = 0.25, loop = true, loop_end = 0.5)
assert(audio.voice_bus(main) == "Master" and audio.voice_bus(bed) == "Music")
levels(0.125, 0.3125)

audio.bus_solo("Lead", true)
levels(0.0625, 0)
audio.bus_solo("FX", true)
levels(0.0625, 0.25)
audio.bus_mute("Music", true)
levels(0, 0.25)
audio.bus_mute("Music", false)
audio.bus_solo("Lead", false)
audio.bus_solo("FX", false)

try
    audio.bus_route("Music", "Lead")
    assert(false)
catch problem
    assert(problem == "audio.bus_route: audio bus routing cannot contain a cycle")
end
try
    audio.bus_remove("Master")
    assert(false)
catch problem
    assert(problem == "audio.bus_remove: Master cannot be removed")
end
try
    audio.bus_route("Master", "FX")
    assert(false)
catch problem
    assert(problem == "audio.bus_route: Master cannot be rerouted")
end
try
    audio.bus_rename("Master", "Output")
    assert(false)
catch problem
    assert(problem == "audio.bus_rename: Master cannot be renamed")
end
try
    audio.bus_create("FX")
    assert(false)
catch problem
    assert(problem == "audio.bus_create: an audio bus with that name already exists")
end
levels(0.125, 0.3125)

saved_name := audio.voice_bus(lead)
audio.bus_rename("Lead", "Melody")
assert(saved_name == "Lead" and audio.voice_bus(lead) == "Melody")
assert(audio.bus_parent("Melody") == "Music")
audio.bus_remove("Music")
assert(audio.bus_parent("Melody") == "Master" and audio.voice_bus(bed) == "Master")
levels(0.1875, 0.375)
audio.bus_route("Melody", "FX")
audio.route(main, "FX")
audio.bus_volume("FX", 0.25)
assert(audio.voice_bus(main) == "FX")
levels(0.046875, 0.1875)
audio.stop(lead)
audio.stop(bed)
audio.stop(fx)
audio.stop(main)

parent := "Master"
for i in 1..62 then
    name := "Group {i}"
    audio.bus_create(name, parent = parent)
    parent = name
end
try
    audio.bus_create("one too many")
    assert(false)
catch problem
    assert(problem == "audio.bus_create: audio supports at most 64 buses including Master")
end
deep := audio.play(tone, bus = parent)
free(tone)
levels(0.25, 0.25)
audio.bus_mute("Group 1", true)
levels(0, 0)
audio.bus_remove("Group 1")
levels(0.25, 0.25)
audio.stop(deep)
print("audio bus routing verified")
"""


# Extreme float fixtures are generated only for this offline mixer test.
OVERFLOW = """
import audio
audio.start(offline = true)
assert(audio.backend() == "offline")
pilot := audio.load("pilot.wav")
hot := audio.load("hot.wav")
audio.bus_create("Track")
fn trial(first : bool, muted : bool)
    audio.bus_mute("Track", muted)
    if first then audio.play(pilot) end
    audio.play(hot, volume = 16, bus = "Track")
    if not first then audio.play(pilot) end
    burst := audio.render(32)
    // The left channel overflows. The independent right channel survives.
    assert(burst[2] == 0.25)
    if muted then
        assert(burst[3] == 0.125)
    else
        assert(burst[3] == 0.625)
    end
    free(burst)
    audio.bus_mute("Track", false)
    audio.play(pilot, bus = "Track")
    next := audio.render(32)
    assert(next[2] == 0.25 and next[3] == 0.125)
    free(next)
end
trial(true, true)
trial(false, false)
trial(true, false)

// Both inputs are finite. Only the left channel sum overflows.
audio.play(hot, volume = 10, bus = "Track")
audio.play(hot, volume = 10, bus = "Track")
pair := audio.render(32)
assert(pair[2] > 2.5e38 and pair[2] < 2.7e38)
assert(pair[3] == 0.625)
free(pair)
free(hot)

// Nonfinite source samples must not bleed through interpolation into
// adjacent frames or into the other channel.
fn source(clip : sound)
    audio.play(clip)
    block := audio.render(32)
    for i in 1..16 then
        if i == 4 or i == 7 or i == 10 then
            assert(block[2*i] == 0)
        else
            assert(block[2*i] == 0.25)
        end
        assert(block[2*i+1] == 0.125)
    end
    free(block)
end
decoded := audio.load("invalid.wav")
source(decoded)
free(decoded)
streamed := audio.stream("invalid.wav")
source(streamed)
free(streamed)

// Clear invalid input before sample rate conversion changes the filter history.
fn converted(path : string)
    clip := audio.load(path)
    audio.play(clip)
    free(clip)
    return audio.render(64)
end
actual := converted("different.wav")
expected := converted("silent.wav")
for i in 128 then assert(actual[i] == expected[i]) end
free(actual)
free(expected)

// Only the overflowing feedback slot should clear. A quiet delayed
// channel must keep its tail, including across a split render.
audio.bus_echo("Track", seconds = 4 / 48000, feedback = 0.5, wet = 1, dry = 0)
audio.bus_mute("Track", true)
overlap := audio.load("overlap.wav")
audio.play(overlap, bus = "Track")
cue := audio.play(pilot)
during := audio.render(6)
assert(during[10] == 0.25 and during[11] == 0.125)
free(during)
audio.stop(cue)
audio.bus_mute("Track", false)
tail := audio.render(32)
assert(tail[6] == 0 and tail[7] == 0.1875)
assert(tail[14] == 0 and tail[15] == 0.09375)
free(tail)
free(overlap)
audio.bus_remove("Track")

// At maximum room feedback even a finite stereo sum can overflow when
// reflections combine. The individual delay lines must stay usable.
loud := audio.load("loud.wav")
for damping in [0.0, 0.5, 1.0] then
    audio.bus_create("Hall")
    audio.bus_reverb("Hall", room = 1, damping = damping, wet = 1, dry = 0)
    voice := audio.play(loud, bus = "Hall", loop = true)
    free(audio.render(12000))
    audio.stop(voice)
    audio.bus_mute("Hall", true)
    audio.play(pilot)
    clean := audio.render(32)
    assert(clean[2] == 0.25 and clean[3] == 0.125)
    free(clean)
    audio.bus_mute("Hall", false)
    ring := audio.render(2048)
    audible := false
    for x in ring then
        assert(x > -3.403e38 and x < 3.403e38)
        if x != 0 then audible = true end
    end
    assert(audible)
    free(ring)
    audio.bus_remove("Hall")
end
free(loud)
free(pilot)
print("finite audio verified")
"""


def write_float(path, frames, rate=48000):
    data = b"".join(struct.pack("<ff", *pair) for pair in frames)
    header = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(data), b"WAVE", b"fmt ",
                         16, 3, 2, rate, rate * 8, 8, 32, b"data", len(data))
    path.write_bytes(header + data)


def main():
    with tempfile.TemporaryDirectory(prefix="blit-audio-bus-") as temporary:
        root = Path(temporary)
        write_bands(root / "bands.wav")
        program = root / "buses.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "audio bus routing verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")

        pilot = [(0.25, 0.125)] * 16
        write_float(root / "pilot.wav", pilot)
        write_float(root / "hot.wav", [(2.6e37, 0.03125)] * 16)
        for i, value in zip((3, 6, 9), (float("nan"), float("inf"), -float("inf"))):
            pilot[i] = (value, 0.125)
        write_float(root / "invalid.wav", pilot)
        write_float(root / "different.wav", pilot, 44100)
        for i in (3, 6, 9):
            pilot[i] = (0, 0.125)
        write_float(root / "silent.wav", pilot, 44100)
        impulses = [(0, 0)] * 16
        impulses[0] = impulses[4] = (2.6e38, 0.125)
        write_float(root / "overlap.wav", impulses)
        write_float(root / "loud.wav", [(3.4028234e38, 0)] * 256)
        program.write_text(OVERFLOW)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "finite audio verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
