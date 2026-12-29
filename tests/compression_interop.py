import gzip
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile


SCRIPT = '''
import fs
import compress

fn exchange(input : string, output : string, format : compress.format)
    bytes := fs.read_bytes(input)
    defer free(bytes)
    expanded := compress.decode(bytes)
    defer free(expanded)
    compressed := compress.encode(expanded, format)
    defer free(compressed)
    fs.write_bytes(output, compressed)
end

exchange("external.gz", "blit.gz", compress.format.GZIP)
exchange("external.zip", "blit.zip", compress.format.ZIP)
multiple := fs.read_bytes("multiple.zip")
try
    free(compress.decode(multiple))
    assert(false)
catch message
    assert(message == "ZIP buffer must contain exactly one file")
end
free(multiple)
'''


def main():
    blit = Path(sys.argv[1]).resolve()
    payload = bytes(range(256)) * 17 + b"Blit\0\n"
    with TemporaryDirectory(prefix="blit-compression-") as workdir:
        root = Path(workdir)
        script = root / "exchange.bl"
        script.write_text(SCRIPT, encoding="utf-8")
        (root / "external.gz").write_bytes(
            gzip.compress(payload[:500], mtime=0) + gzip.compress(payload[500:], mtime=0)
        )
        with ZipFile(root / "external.zip", "w", compression=ZIP_DEFLATED) as archive:
            archive.writestr("folder/external.dat", payload)
        with ZipFile(root / "multiple.zip", "w") as archive:
            archive.writestr("first.dat", payload)
            archive.writestr("second.dat", b"")

        result = subprocess.run([blit, script], capture_output=True, text=True, timeout=20)
        if result.returncode or result.stdout or result.stderr:
            raise RuntimeError(f"Blit exited with {result.returncode}\n{result.stdout}\n{result.stderr}")

        if gzip.decompress((root / "blit.gz").read_bytes()) != payload:
            raise RuntimeError("gzip payload changed during interoperability test")
        with ZipFile(root / "blit.zip", "r") as archive:
            if archive.namelist() != ["payload"] or archive.read("payload") != payload:
                raise RuntimeError("ZIP payload changed during interoperability test")


if __name__ == "__main__":
    main()
