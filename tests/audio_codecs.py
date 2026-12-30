"""Check miniaudio against FLAC, MP3, and Vorbis encoded by FFmpeg."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


PROGRAM = """
import audio
import resource
import time

fn check_lengths()
    paths := ["bands.flac", "unknown.flac", "short.flac", "long.flac", "over.flac", "bands.ogg", "bands.mp3"]
    batch := resource.preload(sounds = paths)
    for i in 10000 then
        info := resource.info(batch)
        ready := info.completed == count(paths)
        free(info)
        if ready then break end
        await time.wait(0.001, unscaled = true)
    end
    for i in count(paths) then
        clip := resource.take_preloaded(batch, i)
        assert(audio.length(clip) > 3.4 and audio.length(clip) < 3.6, paths[i])
        voice := audio.play(clip)
        audio.seek(voice, 1.7)
        block := audio.render(10000)
        assert(block[16000] > 0.205 and block[16000] < 0.295, paths[i])
        free(block)
        audio.stop(voice)
        free(clip)
    end
    free(batch)
    free(paths)
end

fn check_format(path : string, expected : float)
    decoded := audio.load(path)
    streamed := audio.stream(path)
    assert(audio.length(decoded) > 3.4 and audio.length(decoded) < 3.6, path)
    assert(audio.length(streamed) > 3.4 and audio.length(streamed) < 3.6, path)
    cached := audio.play(decoded, pan = -1)
    live := audio.play(streamed, pan = 1)
    free(decoded)
    free(streamed)
    audio.seek(cached, 1.7)
    audio.seek(live, 1.7)
    pcm := audio.render(10000)
    assert(pcm[16000] > expected - 0.045 and pcm[16000] < expected + 0.045,
           "{path} decoded level {pcm[16000]}")
    assert(pcm[16001] > expected - 0.045 and pcm[16001] < expected + 0.045,
           "{path} stream level {pcm[16001]}")
    free(pcm)
    audio.stop(cached)
    audio.stop(live)
end

audio.start(offline = true)
check_format("bands.flac", 0.25)
check_format("bands.ogg", 0.25)
check_format("bands.mp3", 0.25)
await check_lengths()
print("FLAC, Ogg Vorbis, and MP3 verified")
"""


def main():
    fixtures = Path(__file__).resolve().parent / "fixtures" / "audio"
    with tempfile.TemporaryDirectory(prefix="blit-codecs-") as temporary:
        root = Path(temporary)
        for name in ("bands.flac", "bands.ogg", "bands.mp3"):
            shutil.copyfile(fixtures / name, root / name)
        # Vary only the low 32 bits of the FLAC STREAMINFO sample count.
        # The 24 kHz input is resampled to 48 kHz by the decoder.
        flac = bytearray((root / "bands.flac").read_bytes())
        assert flac[:8] == b"fLaC\x00\x00\x00\x22" and flac[21] & 15 == 0
        frames = int.from_bytes(flac[22:26], "big")
        for name, length in [("unknown", 0), ("short", frames // 2), ("long", frames * 16), ("over", 601 * 24000)]:
            flac[22:26] = length.to_bytes(4, "big")
            (root / f"{name}.flac").write_bytes(flac)
        program = root / "codecs.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "FLAC, Ogg Vorbis, and MP3 verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
