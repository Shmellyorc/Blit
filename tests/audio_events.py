"""Check crossfade samples, event reasons, and coroutine wakeup from the mixer."""

from pathlib import Path
import subprocess
import sys
import tempfile

from audio_stream import write_bands


PROGRAM = """
import archive
import audio
import compress
import fs
import time

audio.start(offline = true)
time.set_scale(0)
soundtrack := audio.load("bands.wav")
outgoing := audio.play(soundtrack, pan = -1, loop = true)
incoming := audio.play(soundtrack, pan = 1)
free(soundtrack)
audio.pause(incoming)
outgoing_done := audio.finished(outgoing)
assert(outgoing_done == audio.finished(outgoing))
stops := 0
completed := 0
woke := false
signal waiter_finished

fn on_stop(reason : audio.finish_reason)
    assert(reason == audio.finish_reason.STOPPED and not audio.is_alive(outgoing))
    stops += 1
end

fn on_finish(reason : audio.finish_reason)
    assert(reason == audio.finish_reason.FINISHED and not audio.is_alive(incoming))
    completed += 1
end

fn waiter()
    await outgoing_done
    woke = true
    waiter_finished.emit()
end

fn near(value : float, expected : float)
    assert(value > expected - 0.015 and value < expected + 0.015, "sample {value} expected {expected}")
end

outgoing_done.connect(on_stop)
audio.finished(incoming).connect(on_finish)
waiter()
audio.crossfade(outgoing, incoming, 0.02)
samples := audio.render(1400)
near(samples[192], 0.45)
near(samples[193], 0.05)
near(samples[960], 0.25)
near(samples[961], 0.25)
near(samples[2560], 0)
near(samples[2561], 0.5)
free(samples)
assert(stops == 1 and completed == 0)
if not woke then
    await waiter_finished
end
assert(woke)
try
    audio.finished(outgoing)
    assert(false)
catch message
    assert(message == "audio.finished: audio voice has expired")
end

rest := audio.render(170000)
free(rest)
assert(stops == 1 and completed == 1)

key := array[byte](32)
archive_file := archive.create("corruption.blitpack", format = compress.format.STORE, key = key)
free(key)
file := fs.open("bands.wav")
archive.add_file(archive_file, "sound.wav", file)
free(file)
archive.finish(archive_file)
location := archive.mount(archive_file, "packed")
music := audio.stream("packed/sound.wav")
damaged := audio.play(music)
free(music)
archive.unmount(location)
free(archive_file)

errors := 0
fn on_error(reason : audio.finish_reason)
    assert(reason == audio.finish_reason.ERROR and not audio.is_alive(damaged))
    errors += 1
end
audio.finished(damaged).connect(on_error)

// Corrupt a stored byte in the third BLITPACK chunk after the first two decoder pages are ready.
file = fs.open("corruption.blitpack", fs.mode.READ_WRITE)
fs.seek(file, 140072)
byte_value := fs.read(file, 1)
if byte_value[0] == 0 then
    byte_value[0] = 1
else
    byte_value[0] = 0
end
fs.seek(file, 140072)
fs.write(file, byte_value)
free(byte_value)
free(file)
broken := audio.render(120000)
near(broken[200], 0.5)
near(broken[239998], 0)
free(broken)
assert(errors == 1)
print("audio events verified")
"""


def main():
    with tempfile.TemporaryDirectory(prefix="blit-audio-events-") as temporary:
        root = Path(temporary)
        write_bands(root / "bands.wav")
        program = root / "events.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "audio events verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
