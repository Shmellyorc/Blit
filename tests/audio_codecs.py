"""Check miniaudio against FLAC, MP3, and Vorbis encoded by FFmpeg."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


PROGRAM = """
import audio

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
print("FLAC, Ogg Vorbis, and MP3 verified")
"""


def main():
    fixtures = Path(__file__).resolve().parent / "fixtures" / "audio"
    with tempfile.TemporaryDirectory(prefix="blit-codecs-") as temporary:
        root = Path(temporary)
        for name in ("bands.flac", "bands.ogg", "bands.mp3"):
            shutil.copyfile(fixtures / name, root / name)
        program = root / "codecs.bl"
        program.write_text(PROGRAM)
        result = subprocess.run([sys.argv[1], program], text=True, capture_output=True, timeout=20)
        if result.returncode or result.stdout != "FLAC, Ogg Vorbis, and MP3 verified\n" or result.stderr:
            raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
        print(result.stdout, end="")


if __name__ == "__main__":
    main()
