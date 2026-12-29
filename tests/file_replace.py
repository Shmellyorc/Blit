"""Check the shared save and archive commit rules using real filesystem entries."""
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

blit = Path(sys.argv[1]).resolve()


def run(root, source):
    (root / "main.bl").write_text("import fs\nimport binary\nimport archive\n" + source, encoding="utf-8")
    result = subprocess.run([blit, "--root", ".", "--debug-memory", "main.bl"], cwd=root,
                            capture_output=True, timeout=15)
    assert not result.returncode and b"BL5002" not in result.stderr, result
    assert not list(root.glob(".blit-write-*"))


for operation in ('fs.replace_text("slot", "new")', 'fs.replace_bytes("slot", binary.encode(3))',
                  'binary.save("slot", 3)'):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        target = root / "slot"
        other = root / "prior"
        target.write_bytes(b"original")
        if os.name == "posix":
            target.chmod(0o600)
        os.link(target, other)
        run(root, operation)
        assert target.read_bytes() != b"original" and other.read_bytes() == b"original"
        assert not target.samefile(other)
        if os.name == "posix":
            assert stat.S_IMODE(target.stat().st_mode) == 0o600
            target.unlink()
            target.symlink_to(other)
        # The Windows CRT does not share deletion with a concurrent rename.
        with target.open("rb") as reader:
            original = reader.read()
            run(root, f"""try
    {operation}
    assert(false)
catch message
    assert(count(message) > 0)
end
""")
            assert target.read_bytes() == original
        if os.name == "posix":
            assert target.is_symlink() and other.read_bytes() == b"original"

# Archive creation exposes a deterministic pause between stage and commit.
for existing in (False, True):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        if existing:
            (root / "slot").write_bytes(b"old")
        run(root, """pack := archive.create("slot")
fs.write_text("slot", "other writer")
try
    archive.finish(pack)
    assert(false)
catch message
    assert(count(message) > 0)
end
free(pack)
""")
        assert (root / "slot").read_bytes() == b"other writer"
