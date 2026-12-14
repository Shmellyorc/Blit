"""Check routed voices, gain, mute, solo, and graph edits through mixed PCM."""

from pathlib import Path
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


if __name__ == "__main__":
    main()
