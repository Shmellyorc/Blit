"""Drive real SDL and GTK dialog windows on a fresh, private X11 display."""

import argparse
import os
from pathlib import Path
import select
import subprocess
import tempfile
import time


PROGRAM = """
import system
import time

advanced := false
fn advance()
    await time.wait(0.03, unscaled = true)
    advanced = true
end
advance()
message := await system.message("Dialog opened while the timer runs.", title = "Blit Message Test")
assert(message == true)
assert(advanced)
yes := await system.confirm("Yes response", title = "Blit Yes Test")
no := await system.confirm("No response", title = "Blit No Test")
canceled := await system.confirm("Cancel response", title = "Blit Cancel Test")
assert(yes == true and no == false and canceled == nil, "confirmation returned {yes}, {no}, {canceled}")
paths := system.arguments()
defer free(paths)
opened := await system.open_file("Blit Open Test", paths[0], filter = "Text", pattern = "txt")
assert(opened == paths[0], "got open result {opened}")
folder := await system.choose_folder("Blit Folder Test", "{paths[1]}/")
assert(folder == paths[1], "got folder result {folder}")
saved := await system.save_file("Blit Save Test", paths[2])
assert(saved == paths[2], "got save result {saved}")
no_file := await system.open_file("Blit File Cancel Test")
assert(no_file == nil)
print("native dialogs verified")
"""

EXIT_PROGRAM = """
import fs
import system
import time

paths := system.arguments()
defer free(paths)
fn leave()
    for not fs.exists(paths[0]) then
        await time.wait(0.02, unscaled = true)
    end
    system.exit(27)
end
leave()
await system.open_file("Blit Exit Test")
assert(false, "pending dialog returned before exit")
"""


def run_suite(binary, xvfb, xdotool, xclip, directory):
    timeout = int(os.environ.get("BLIT_X11_TEST_TIMEOUT", "5"))
    if timeout < 1:
        raise ValueError("BLIT_X11_TEST_TIMEOUT must be positive")
    read, write = os.pipe()
    with (directory / "xvfb.log").open("wb") as xlog:
        server = subprocess.Popen(
            [xvfb, "-displayfd", str(write), "-screen", "0", "1024x768x24", "-noreset", "-nolisten", "tcp"],
            pass_fds=(write,), stderr=xlog,
        )
    os.close(write)
    try:
        if not select.select([read], [], [], 5)[0]:
            raise RuntimeError("Xvfb did not allocate its private display")
        display = os.read(read, 32).decode().strip()
        if not display.isdecimal():
            raise RuntimeError((directory / "xvfb.log").read_text())
        runtime = directory / "runtime"
        runtime.mkdir(mode=0o700)
        env = dict(os.environ, DISPLAY=":" + display, SDL_VIDEODRIVER="x11", SDL_FILE_DIALOG_DRIVER="zenity",
                   GDK_BACKEND="x11", GSK_RENDERER="cairo", GTK_USE_PORTAL="0", GTK_A11Y="none",
                   LIBGL_ALWAYS_SOFTWARE="1", GSETTINGS_BACKEND="memory", GIO_USE_VFS="local",
                   XDG_RUNTIME_DIR=str(runtime), DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(runtime / "no-bus"),
                   XDG_DATA_HOME=str(directory / "data"), XDG_CONFIG_HOME=str(directory / "config"),
                   XDG_CACHE_HOME=str(directory / "cache"),
                   LC_ALL="C.UTF-8")
        env.pop("WAYLAND_DISPLAY", None)
        # Instrument Blit and its host. Keep the unrelated X11 tools on their normal runtime.
        driver_env = {key: value for key, value in env.items() if key not in ("LD_PRELOAD", "ASAN_OPTIONS",
                                                                               "UBSAN_OPTIONS", "LSAN_OPTIONS")}

        def xdo(*arguments, check=True):
            return subprocess.run([xdotool, *map(str, arguments)], env=driver_env, check=check,
                                  text=True, capture_output=True, timeout=4)

        own_file = directory / "input.txt"
        own_file.write_text("dialog open selection\n")
        folder = directory / "folder"
        folder.mkdir()
        target = directory / "output.txt"
        script = directory / "dialogs.bl"
        script.write_text(PROGRAM)
        with subprocess.Popen([binary, script, "--", own_file, folder, target],
                              env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as game:
            def visible(title):
                found = xdo("search", "--onlyvisible", "--name", "^" + title + "$", check=False)
                return found.stdout.strip().splitlines()[-1] if found.returncode == 0 else ""

            def focus(title):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    if game.poll() is not None:
                        out, err = game.communicate(timeout=5)
                        raise RuntimeError(f"Blit stopped before {title}\n{out}\n{err}")
                    window = visible(title)
                    if window:
                        xdo("windowfocus", "--sync", window)
                        return window
                    time.sleep(0.025)
                windows = xdo("search", "--onlyvisible", "--name", ".*", check=False).stdout.splitlines()
                names = [xdo("getwindowname", window, check=False).stdout.strip() for window in windows]
                raise RuntimeError(f"No native window appeared with title {title}. Visible titles {names!r}")

            def accept_location(title, path):
                focus(title)
                time.sleep(0.25)
                xdo("key", "ctrl+l")
                time.sleep(0.1)
                xdo("key", "ctrl+a")
                with subprocess.Popen([xclip, "-selection", "clipboard", "-quiet"], env=driver_env,
                                      stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL) as clipboard:
                    selection = os.fsencode(path)
                    clipboard.stdin.write(selection)
                    clipboard.stdin.close()
                    try:
                        deadline = time.monotonic() + timeout
                        while time.monotonic() < deadline:
                            current = subprocess.run([xclip, "-selection", "clipboard", "-out"], env=driver_env,
                                                     capture_output=True, timeout=1)
                            if not current.returncode and current.stdout == selection:
                                break
                            time.sleep(0.03)
                        else:
                            raise RuntimeError(f"Clipboard did not publish the path for {title}")
                        xdo("key", "ctrl+v")
                        deadline = time.monotonic() + timeout
                        while time.monotonic() < deadline:
                            time.sleep(0.25)
                            if not visible(title):
                                break
                            xdo("key", "Return")
                        else:
                            time.sleep(0.25)
                            if visible(title):
                                raise RuntimeError(f"The file chooser did not accept the path for {title}")
                    finally:
                        clipboard.terminate()

            def window_size(window):
                lines = xdo("getwindowgeometry", "--shell", window).stdout.splitlines()
                geometry = dict(line.split("=", 1) for line in lines if "=" in line)
                return int(geometry["WIDTH"]), int(geometry["HEIGHT"])

            def accept_initial_folder(title, following_title):
                focus(title)
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline and game.poll() is None:
                    if visible(following_title):
                        return
                    window = visible(title)
                    if window:
                        # Zenity can leave Return bound to the file list.
                        width, height = window_size(window)
                        xdo("mousemove", "--window", window, width - 40, height - 29, "click", 1)
                    time.sleep(0.75)
                raise RuntimeError(f"The folder chooser did not advance from {title} to {following_title}")

            def decline_confirmation(title):
                window = focus(title)
                width, height = window_size(window)
                # Zenity can stack these actions or put them in a row at the bottom.
                # No is the middle button in either layout.
                for vertical_percent in (69, 87):
                    xdo("mousemove", "--window", window, width // 2, height * vertical_percent // 100, "click", 1)
                    deadline = time.monotonic() + max(1, timeout / 5)
                    while time.monotonic() < deadline:
                        if not visible(title):
                            return
                        time.sleep(0.025)
                raise RuntimeError(f"The No button did not close {title}")

            try:
                focus("Blit Message Test")
                time.sleep(0.2)
                xdo("key", "Return")
                focus("Blit Yes Test")
                xdo("key", "Return")
                decline_confirmation("Blit No Test")
                focus("Blit Cancel Test")
                xdo("key", "Escape")
                accept_location("Blit Open Test", own_file)
                accept_initial_folder("Blit Folder Test", "Blit Save Test")
                accept_location("Blit Save Test", target)
                focus("Blit File Cancel Test")
                xdo("key", "Escape")
                output, errors = game.communicate(timeout=timeout)
                if game.returncode or output != "native dialogs verified\n" or errors:
                    raise RuntimeError(f"status {game.returncode}, stdout {output!r}, stderr {errors!r}")
            except Exception as error:
                if game.poll() is None:
                    game.terminate()
                server.terminate()
                output, errors = game.communicate(timeout=5)
                raise RuntimeError(f"{error}\nBlit output: {output}\nBlit errors: {errors}") from error

        if target.exists() or own_file.read_text() != "dialog open selection\n":
            raise RuntimeError("Selecting a path changed the file")
        script.write_text(EXIT_PROGRAM)
        exit_request = directory / "exit-request"
        with subprocess.Popen([binary, script, "--", exit_request], env=env, text=True,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as game:
            try:
                focus("Blit Exit Test")
                exit_request.touch()
                cancellation_output, errors = game.communicate(timeout=timeout)
            finally:
                if game.poll() is None:
                    game.kill()
                    game.communicate(timeout=5)
            deadline = time.monotonic() + timeout
            while visible("Blit Exit Test") and time.monotonic() < deadline:
                time.sleep(0.025)
            if game.returncode != 27 or visible("Blit Exit Test") or cancellation_output or errors:
                raise RuntimeError(f"dialog exit qualification failed, status {game.returncode}, "
                                   f"stdout {cancellation_output!r}, stderr {errors!r}")
        print(output, end="")
    finally:
        os.close(read)
        server.terminate()
        server.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("blit")
    parser.add_argument("xvfb")
    parser.add_argument("xdotool")
    parser.add_argument("xclip")
    arguments = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="blit-dialogs-") as temporary:
        run_suite(arguments.blit, arguments.xvfb, arguments.xdotool, arguments.xclip, Path(temporary))


if __name__ == "__main__":
    main()
