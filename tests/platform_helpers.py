import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


CLIPBOARD_SCRIPT = '''
import system
system.set_clipboard("森 café\\nsecond line")
assert(system.get_clipboard() == "森 café\\nsecond line")
'''

OPEN_SCRIPT = '''
import fs
import system
import time
system.open_url("https://example.invalid/a%20b?q=one&next=two")
until := time.unscaled_elapsed() + 3.0
for not fs.exists("opened") and time.unscaled_elapsed() < until then
    await time.wait(0.01, unscaled = true)
end
assert(fs.read_text("opened") == "https://example.invalid/a%20b?q=one&next=two")
'''


def fixture(root, name, code):
    command = root / name
    command.write_text(f"#!{sys.executable}\nfrom pathlib import Path\nimport sys\n{code}\n", encoding="utf-8")
    command.chmod(0o700)


def run(blit, root, name, script, environment):
    source = root / name
    source.write_text(script, encoding="utf-8")
    result = subprocess.run([blit, source], cwd=root, env=environment, capture_output=True, text=True, timeout=10)
    if result.returncode or result.stdout or result.stderr:
        raise RuntimeError(f"Blit exited with {result.returncode}\n{result.stdout}\n{result.stderr}")


def main():
    blit = Path(sys.argv[1]).resolve()
    with TemporaryDirectory(prefix="blit-desktop-helpers-") as directory:
        root = Path(directory)
        fixture(root, "wl-copy", "assert sys.argv[1:] == ['--type', 'text/plain;charset=utf-8']\n"
                "Path('clipboard').write_bytes(sys.stdin.buffer.read())")
        fixture(root, "wl-paste", "assert sys.argv[1:] == ['--no-newline', '--type', 'text']\n"
                "sys.stdout.buffer.write(Path('clipboard').read_bytes())")
        fixture(root, "xdg-open", "assert len(sys.argv) == 2\n"
                "Path('opened.tmp').write_text(sys.argv[1], encoding='utf-8')\n"
                "Path('opened.tmp').rename('opened')")
        environment = dict(os.environ, WAYLAND_DISPLAY="blit-fixture", PATH=f"{root}{os.pathsep}{os.environ['PATH']}")
        run(blit, root, "clipboard.bl", CLIPBOARD_SCRIPT, environment)
        run(blit, root, "open.bl", OPEN_SCRIPT, environment)


if __name__ == "__main__":
    main()
