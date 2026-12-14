"""Check native audio effects against independent impulse and tone fixtures."""

from pathlib import Path
import math
import struct
import subprocess
import sys
import tempfile
import wave


PROGRAM = """
import audio

fn near(actual : float, expected : float)
    assert(actual > expected - 0.001 and actual < expected + 0.001, "sample {actual}, expected {expected}")
end

fn test_tone(path : string) -> float
    tone := audio.load(path)
    voice := audio.play(tone, bus = "FX")
    free(tone)
    pcm := audio.render(4096)
    squares := 0.0
    for i in 2000..4000 then
        sample := pcm[i * 2]
        squares += sample * sample
    end
    free(pcm)
    audio.stop(voice)
    return squares / 2000
end

audio.start(offline = true)
audio.bus_create("FX")
impulse := audio.load("impulse.wav")
audio.play(impulse, bus = "FX")
reference_impulse := audio.render(32)
near(reference_impulse[0], 0)
near(reference_impulse[2], 0.5)
near(reference_impulse[3], 0.25)
free(reference_impulse)

tap := audio.bus_delay("FX", 0.01, wet = 0.5, dry = 0)
assert(tap > 0)
audio.play(impulse, bus = "FX")
output := audio.render(1900)
near(output[0], 0)
near(output[960], 0)
near(output[962], 0.25)
near(output[963], 0.125)
near(output[964], 0)
near(output[1922], 0)
free(output)
audio.bus_effect_remove("FX", tap)

echo := audio.bus_echo("FX", 0.01, feedback = 0.5, wet = 0.5, dry = 1)
assert(echo > tap)
audio.play(impulse, bus = "FX")
echo_pcm := audio.render(1960)
near(echo_pcm[2], 0.5)
near(echo_pcm[962], 0.25)
near(echo_pcm[1922], 0.125)
near(echo_pcm[2882], 0.0625)
free(echo_pcm)
audio.bus_effect_clear("FX")

delay := audio.bus_delay("FX", 0.01, wet = 0.5, dry = 0)
limiter := audio.bus_limiter("FX", ceiling_db = -13.9794000867, release = 0)
audio.play(impulse, bus = "FX")
limited := audio.render(1000)
near(limited[962], 0.2)
near(limited[963], 0.1)
free(limited)
audio.bus_effect_move("FX", limiter, 0)
audio.play(impulse, bus = "FX")
delayed := audio.render(1000)
near(delayed[962], 0.1)
near(delayed[963], 0.05)
free(delayed)
audio.bus_effect_clear("FX")
try
    audio.bus_effect_move("FX", delay, 0)
    assert(false)
catch message
    assert(message == "audio.bus_effect_move: audio effect does not exist on this bus")
end

audio.bus_reverb("FX", room = 0.7, damping = 0.3, wet = 1, dry = 0)
audio.play(impulse, bus = "FX")
ring := audio.render(16000)
near(ring[0], 0)
energy := 0.0
late := 0.0
for frame in 1000..12000 then
    amplitude := ring[frame * 2]
    energy += amplitude * amplitude
    if frame >= 8000 then
        late += amplitude * amplitude
    end
end
assert(energy > 0.00001 and late > 0.00000001 and late < energy, "reverb energy {energy}, late {late}")
free(impulse)
free(ring)
audio.bus_effect_clear("FX")

audio.bus_filter("FX", audio.filter.LOWPASS, 500)
assert(test_tone("low.wav") > 0.02)
assert(test_tone("high.wav") < 0.00001)
audio.bus_effect_clear("FX")
audio.bus_filter("FX", audio.filter.HIGHPASS, 2500)
assert(test_tone("low.wav") < 0.00001)
assert(test_tone("high.wav") > 0.02)
audio.bus_effect_clear("FX")
audio.bus_filter("FX", audio.filter.BANDPASS, 3000, order = 4)
assert(test_tone("low.wav") < 0.00001)
center := test_tone("middle.wav")
assert(center > 0.0075 and center < 0.0081)
assert(test_tone("high.wav") < 0.0002)
audio.bus_effect_clear("FX")

reference := test_tone("middle.wav")
audio.bus_eq("FX", 3000, gain_db = 6.020599913, q = 1)
assert(test_tone("middle.wav") / reference > 3.95)
audio.bus_effect_clear("FX")

constant := audio.load("constant.wav")
audio.bus_compressor("FX", threshold_db = -12.0411998266, ratio = 2, attack = 0, release = 0)
voice := audio.play(constant, bus = "FX")
free(constant)
compressed := audio.render(500)
near(compressed[998], 0.35355339)
near(compressed[999], 0.17677670)
free(compressed)
audio.bus_remove("FX")
assert(audio.voice_bus(voice) == "Master")
clean := audio.render(500)
near(clean[998], 0.5)
near(clean[999], 0.25)
free(clean)
audio.stop(voice)
print("audio effects verified")
"""


def write_wave(path, frames):
    with wave.open(str(path), "wb") as fixture:
        fixture.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
        fixture.writeframes(b"".join(struct.pack("<hh", left, right) for left, right in frames))


def main():
    with tempfile.TemporaryDirectory(prefix="blit-audio-effects-") as temporary:
        root = Path(temporary)
        write_wave(root / "impulse.wav", [(16384, 8192), (0, 0)])
        write_wave(root / "constant.wav", [(16384, 8192)] * 4800)
        for band, hertz in (("low", 100), ("middle", 3000), ("high", 10000)):
            tone = [round(8192 * math.sin(2 * math.pi * hertz * frame / 48000)) for frame in range(7200)]
            write_wave(root / f"{band}.wav", ((sample, sample) for sample in tone))
        program = root / "effects.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "audio effects verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
