"""Exercise the designer shipped in an extracted SDK."""

import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile


PREPARE = """import ui

caption := {control := ui.control.LABEL, properties := {text := "Original docking status"}}
ui.save_blueprint("assets/ui/caption.ui", caption)
panel := {control := ui.control.PANEL, children := [{component := "assets/ui/caption.ui", refs := ["caption"]}]}
ui.save_blueprint("assets/ui/panel.ui", panel)
caption.properties.text = "Updated docking status"
ui.save_blueprint("assets/ui/caption.ui", caption)
free(panel)
free(caption)
original := ui.load("assets/ui/panel.ui")
assert(ui.text(original.refs.caption) == "Original docking status")
free(original)
"""
VERIFY = """import ui

rebuilt := ui.load("assets/ui/panel.ui")
assert(ui.text(rebuilt.refs.caption) == "Updated docking status")
free(rebuilt)
"""
FRAME = struct.Struct("<QHBBdddddd")
INPUT_MAGIC = b"BLITINPT\x01\0\0\0"
ESCAPE, ENTER, END, HOME, RIGHT, DOWN, S, LEFT_CTRL = 41, 40, 77, 74, 79, 81, 22, 224
CTRL = 0x0040


def frame(event=b"", position=None):
    x, y = position or (0, 0)
    return FRAME.pack(16666667, bool(event), position is not None, 0, x, y, 0, 0, 0, 0) + event


def key_event(edge, code, modifiers=0):
    return frame(struct.pack("<BHHB", edge, code, modifiers, 0))


def key(code, modifiers=0):
    return key_event(1, code, modifiers) + key_event(2, code, modifiers)


def run(argv, cwd, env, windows_launcher=False):
    with subprocess.Popen(argv, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
        try:
            stdout, stderr = process.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            if windows_launcher:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True, timeout=5)
            process.kill()
            process.communicate(timeout=5)
            raise
        if process.returncode or stderr:
            output = (stdout + stderr).decode("utf-8", errors="replace")
            raise RuntimeError(f"{argv} exited {process.returncode}\n{output}")
        return stdout


def verify_sdk(sdk, headless):
    windows = sys.platform == "win32"
    bin_dir = sdk / "bin"
    designer = sdk / "share" / "blit" / "designer"
    compiler = bin_dir / ("blit.exe" if windows else "blit")
    launcher = bin_dir / ("blitui.cmd" if windows else "blitui")
    if not launcher.is_file():
        raise FileNotFoundError(launcher)
    if not windows and not launcher.resolve().is_relative_to(designer):
        raise ValueError("The designer launcher must resolve inside the installed SDK")
    if any(path.name == "blit.project" or path.suffix.lower() in {".bl", ".uiproject"}
           for path in designer.rglob("*")):
        raise ValueError("Unexpected project or source in the installed designer")
    notices, = designer.rglob("LICENSES.txt")

    env = {key: value for key, value in os.environ.items() if key not in {"BLIT_RUNTIME_DIR", "BLIT_PACKAGE_KEY"}}
    env["PATH"] = str(bin_dir) + os.pathsep + os.environ.get("PATH", "")
    found = shutil.which("blitui", path=env["PATH"])
    if not found or Path(found).resolve() != launcher.resolve():
        raise ValueError("PATH does not resolve to the installed designer launcher")
    if sys.platform.startswith("linux"):
        env.setdefault("SDL_VIDEODRIVER", "offscreen")
    command = [env.get("COMSPEC", "cmd.exe"), "/d", "/c", "blitui"] if windows else ["blitui"]

    def launch(cwd, *args):
        return run([*command, *map(str, args)], cwd, env, windows_launcher=windows)

    with tempfile.TemporaryDirectory(prefix="blitui sdk ") as directory:
        work = Path(directory)
        expected = notices.read_bytes()
        # The Windows player writes notices to a CRT text stream.
        if windows:
            expected = expected.replace(b"\n", b"\r\n")
        if launch(work, "--blit-notices") != expected:
            raise ValueError("The PATH launcher did not read the installed designer's game archive")
        print("BlitUI PATH launcher opened the installed game archive")
        if headless:
            return

        project = work / "Station workspace"
        (project / "assets" / "ui").mkdir(parents=True)
        manifest = project / "blit.project"
        settings = json.dumps({"name": "SDK Designer Fixture", "package": {"embedded": False}})
        manifest.write_text(settings, encoding="utf-8")
        prepare = project / "prepare.test.bl"
        prepare.write_text(PREPARE, encoding="utf-8")
        run([compiler, prepare.name], project, env)
        prepare.unlink()

        # Open File at the top left, then use the shared menu keyboard navigation.
        file_menu = frame(b"\x03\x01", (26, 22)) + frame(b"\x04\x01", (26, 22))
        quit_app = file_menu + key(END) + key(ENTER) + frame()

        def replay(cwd, trace, *args):
            path = cwd / "sdk-input.inp"
            path.write_bytes(INPUT_MAGIC + frame() + trace + quit_app)
            launch(cwd, "--blit-virtual-time", "--blit-replay-input", path.name, "--", *args)
            path.unlink()

        replay(work, key(ESCAPE))
        # View's second item saves workspace defaults directly to the manifest.
        save_defaults = file_menu + key(RIGHT) + key(RIGHT) + key(HOME) + key(DOWN) + key(ENTER)
        for cwd, arguments in ((project, ()), (project / "assets/ui", ()), (work, (project,)),
                               (project, (manifest.name,))):
            manifest.write_text(settings, encoding="utf-8")
            replay(cwd, save_defaults, *arguments)
            saved = json.loads(manifest.read_text(encoding="utf-8"))
            assert saved["name"] == "SDK Designer Fixture" and saved["ui"]["editor"]["layout_guides"] is False
            assert saved["package"] == {"embedded": False}

        save = key_event(1, LEFT_CTRL, CTRL) + key(S, CTRL) + key_event(2, LEFT_CTRL)
        replay(work, save, Path(project.name, "assets", "ui", "caption.ui"))
        verify = project / "verify.test.bl"
        verify.write_text(VERIFY, encoding="utf-8")
        run([compiler, verify.name], project, env)
        print("BlitUI launched from PATH, opened all workspace forms and rebuilt a dependent blueprint")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path, help="extracted SDK directory")
    parser.add_argument("--headless", action="store_true", help="check the launcher and game archive")
    args = parser.parse_args()
    verify_sdk(args.sdk.resolve(), args.headless)
