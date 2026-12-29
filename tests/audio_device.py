"""Verify the real PulseAudio callback using a temporary isolated monitor sink."""

from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile
import time

from audio_stream import write_bands


PROGRAM = """
import archive
import audio
import fs
import time

key := array[byte](32)
pack := archive.create("sound.blitpack", key = key)
free(key)
file := fs.open("bands.wav")
archive.add_file(pack, "music.wav", file)
free(file)
archive.finish(pack)
mounted := archive.mount(pack, "pack")
music := audio.stream("pack/music.wav")
file = archive.stream(pack, "music.wav")
archive.unmount(mounted)
free(pack)

audio.start()
assert(audio.backend() == "PulseAudio")
audio.bus_create("Playback")
audio.bus_create("Music", parent = "Playback")
limiter := audio.bus_limiter("Playback", ceiling_db = 0)
echo := audio.bus_echo("Playback", wet = 0)
first := audio.play(music, pan = -1, bus = "Music")
second := audio.play(music, pan = 1, volume = 0.5, bus = "Playback")
free(music)
first_finished := audio.finished(first)
second_finished := audio.finished(second)
time.set_scale(0)
for iteration in 0..59 then
    if iteration == 8 then
        audio.bus_effect_move("Playback", limiter, 1)
        audio.bus_effect_remove("Playback", echo)
    else if iteration == 16 then
        audio.bus_remove("Playback")
        assert(audio.voice_bus(second) == "Master" and audio.bus_parent("Music") == "Master")
    end
    fs.seek(file, (iteration * 4096) % 150000)
    bytes := fs.read(file, 8192)
    assert(count(bytes) == 8192)
    free(bytes)
    await time.wait(0.04, unscaled = true)
end
free(file)
await first_finished
// The two play calls can fall on opposite sides of a mixer callback.
if audio.is_alive(second) then
    await second_finished
end
assert(not audio.is_alive(first) and not audio.is_alive(second))
await time.wait(0.12, unscaled = true)
print("PulseAudio stream playback completed")
"""


def test_capture(recording):
    levels = (0.5, -0.25, 0.25, -0.125, 0.375)
    frames = len(recording) // 8
    bands = [0] * len(levels)
    for left, right in struct.iter_unpack("<ff", recording[: frames * 8]):
        for index, level in enumerate(levels):
            if abs(left - level) < 0.015 and abs(right - level * 0.5) < 0.015:
                bands[index] += 1
                break
    if any(count < 20000 for count in bands):
        raise AssertionError(f"captured {frames} frames and {bands} matching frames per band")
    print(f"captured {frames} frames and {bands} expected stereo frames per band")


def main():
    sink = f"blit_audio_test_{os.getpid()}"
    pactl, parecord = sys.argv[2:] or ("pactl", "parecord")
    module = subprocess.check_output(
        [pactl, "load-module", "module-null-sink", f"sink_name={sink}", "rate=48000", "channels=2"], text=True
    ).strip()
    try:
        with tempfile.TemporaryDirectory(prefix="blit-device-") as temporary:
            root = Path(temporary)
            write_bands(root / "bands.wav")
            program = root / "play.bl"
            program.write_text(PROGRAM)
            samples = root / "samples.pcm"
            recorder = subprocess.Popen(
                [parecord, f"--device={sink}.monitor", "--raw", "--format=float32le", "--rate=48000",
                 "--channels=2", "--latency-msec=25", samples]
            )
            try:
                for _ in range(100):
                    if recorder.poll() is not None:
                        raise RuntimeError(f"parecord exited {recorder.returncode}")
                    if samples.exists() and samples.stat().st_size > 0:
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError("the audio monitor produced no data")
                subprocess.run([sys.argv[1], program], env={**os.environ, "PULSE_SINK": sink}, check=True, timeout=12)
            finally:
                recorder.terminate()
                recorder.wait(timeout=5)
            test_capture(samples.read_bytes())
    finally:
        subprocess.run([pactl, "unload-module", module], check=True)


if __name__ == "__main__":
    main()
