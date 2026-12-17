"""Exercise Blit controls through a private X11 server and real SDL events."""

import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time


PROGRAM = """
import fs
import image
import input
import time
import window

pressed := 0
released := 0
fixed_presses := 0
fixed_releases := 0
mouse_moved := false
scrolled := false
phase := 0
committed := ""

fn enter()
    window.create(480, 360, "Blit Native Input", logical_width = 240, logical_height = 180)
    // Exercise the input handoff with infrequent updates.
    window.set_fps_cap(5)
    controls := ["key:A", "mouse:left"]
    input.bind("confirm", controls)
    free(controls)
    assert(not input.text_active())
    fs.write_text("phase", "keys")
end

fn advance(label : string)
    phase += 1
    fs.write_text("phase", label)
end

fn fixed_update(delta : float)
    if input.action_pressed("confirm") then
        fixed_presses += 1
    end
    if input.action_released("confirm") then
        fixed_releases += 1
    end
end

fn update(delta : float)
    assert(time.unscaled_elapsed() < 12, "native input fixture timed out at phase {phase} with text {committed}")
    if phase < 4 then
        if input.action_pressed("confirm") then
            pressed += 1
        end
        if input.action_released("confirm") then
            released += 1
        end
        mouse_moved = mouse_moved or input.mouse_delta() != vec2(0, 0)
        scrolled = scrolled or input.mouse_wheel().y > 0
        if phase == 0 and input.key_down("A") and pressed == 1 and fixed_presses == 1 then
            assert(input.action_down("confirm"))
            advance("hold-mouse")
        else if phase == 1 and input.mouse_pressed("left") and input.mouse_down("left") then
            assert(input.key_down("A") and input.action_down("confirm"))
            assert(pressed == 1 and released == 0 and fixed_presses == 1 and fixed_releases == 0)
            advance("release-key")
        else if phase == 2 and not input.key_down("A") then
            assert(input.mouse_down("left") and input.action_down("confirm"))
            assert(pressed == 1 and released == 0 and fixed_presses == 1 and fixed_releases == 0)
            advance("release-mouse")
        else if phase == 3 and released == 1 and fixed_releases == 1 and mouse_moved and scrolled then
            assert(pressed == 1 and fixed_presses == 1)
            assert(not input.action_down("confirm"))
            assert(input.mouse_position() == vec2(160, 90))
            window.set_fps_cap(60)
            input.cursor(input.cursor_shape.CROSSHAIR)
            input.cursor(input.cursor_shape.EW_RESIZE)
            pointer := image.create(8, 8, #ffffffff)
            input.cursor_image(pointer, hotspot = vec2(1, 1))
            free(pointer)
            input.cursor_visible(false)
            input.cursor_visible(true)
            input.cursor(input.cursor_shape.DEFAULT)
            input.mouse_capture(true)
            input.mouse_capture(false)
            input.mouse_confine(true, area = rect(20, 20, 180, 140))
            input.mouse_confine(false)
            input.mouse_relative(true)
            input.mouse_relative(false)
            input.mouse_warp(vec2(65, 55))
            advance("warp")
        end
    else if phase == 4 then
        if input.mouse_position() == vec2(65, 55) then
            input.text_start(area = rect(20, 22, 80, 16), caret = 12)
            assert(input.text_active())
            advance("text")
        end
    else
        typed := input.text()
        if typed != "" then
            committed = "{committed}{typed}"
        end
        if committed == "café" then
            editing := input.text_editing()
            assert(editing.text == "" and editing.start == -1)
            free(editing)
            input.text_stop()
            assert(not input.text_active())
            print("native window input verified")
            window.close()
        end
    end
end
"""


def drive_input(xdo, wait_for, env):
    wait_for("keys")
    window = xdo("search", "--onlyvisible", "--name", "^Blit Native Input$").splitlines()[-1]
    xdo("windowfocus", "--sync", window)
    xdo("mousemove", "--window", window, 320, 180)
    xdo("keydown", "a")
    wait_for("hold-mouse")
    xdo("mousedown", "1")
    wait_for("release-key")
    xdo("keyup", "a")
    wait_for("release-mouse")
    xdo("mouseup", "1")
    xdo("click", "4")
    wait_for("text")
    xdo("type", "caf")
    xdo("key", "dead_acute", "e")


def exercise(binary, xvfb, xdotool, setxkbmap, directory, source=PROGRAM,
             drive=drive_input, success="native window input verified", entry=None, packaged=False,
             screen="1024x768x24", window_manager=None):
    read, write = os.pipe()
    clean = {key: value for key, value in os.environ.items()
             if key not in ("LD_PRELOAD", "ASAN_OPTIONS", "UBSAN_OPTIONS", "LSAN_OPTIONS")}
    with (directory / "xvfb.log").open("wb") as log:
        server = subprocess.Popen([xvfb, "-displayfd", str(write), "-screen", "0", screen, "-noreset", "-nolisten", "tcp"],
                                  env=clean, pass_fds=(write,), stderr=log)
    os.close(write)
    manager = None
    try:
        if not select.select([read], [], [], 5)[0]:
            raise RuntimeError(f"Xvfb did not allocate a display\n{(directory / 'xvfb.log').read_text()}")
        display = os.read(read, 32).decode().strip()
        if not display.isdecimal():
            raise RuntimeError("Xvfb returned an invalid display")
        runtime = directory / "runtime"
        runtime.mkdir(mode=0o700)
        env = {**os.environ, "DISPLAY": f":{display}", "SDL_VIDEO_DRIVER": "x11", "SDL_VIDEODRIVER": "x11", "LC_ALL": "C.UTF-8",
               "XDG_RUNTIME_DIR": str(runtime)}
        env.pop("WAYLAND_DISPLAY", None)
        driver = {**clean, "DISPLAY": env["DISPLAY"], "LC_ALL": env["LC_ALL"]}
        subprocess.run([setxkbmap, "-layout", "us", "-variant", "intl"], env=driver, check=True, timeout=5)
        if window_manager:
            driver.update(XDG_RUNTIME_DIR=str(runtime), XDG_CONFIG_HOME=str(directory / "config"),
                          XDG_CACHE_HOME=str(directory / "cache"), XDG_DATA_HOME=str(directory / "data"), KWIN_COMPOSE="N")
            bus, wm, xprop = window_manager
            with (directory / "window-manager.log").open("wb") as log:
                manager = subprocess.Popen([bus, "--", wm], env=driver, stdout=log, stderr=log)
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline and manager.poll() is None:
                # Wait for the window manager to own the root window's EWMH property.
                root_info = subprocess.check_output([xprop, "-root", "_NET_SUPPORTING_WM_CHECK"], env=driver, text=True, timeout=2)
                if "window id # 0x" in root_info:
                    break
                time.sleep(0.05)
            else:
                raise RuntimeError(f"Window manager did not start\n{(directory / 'window-manager.log').read_text()}")
        command = [binary]
        if not packaged:
            program = entry if entry else directory / "controls.bl"
            command.append(program)
        if not packaged and entry is None:
            program.write_text(source)
        marker = directory / "phase"

        def xdo(*args):
            return subprocess.check_output([xdotool, *map(str, args)], env=driver, text=True, timeout=4).strip()

        with subprocess.Popen(command, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as game:
            def wait_for(expected):
                deadline = time.monotonic() + 6
                while time.monotonic() < deadline and game.poll() is None:
                    if marker.exists() and marker.read_text() == expected:
                        return
                    time.sleep(0.02)
                if game.poll() is not None:
                    out, err = game.communicate(timeout=2)
                    raise RuntimeError(f"Blit exited {game.returncode} before {expected}\n{out}\n{err}")
                raise RuntimeError(f"Blit did not reach {expected}. Last marker: {marker.read_text() if marker.exists() else None}")

            try:
                drive(xdo, wait_for, driver)
                out, err = game.communicate(timeout=12)
                diagnostics = "\n".join(line for line in err.splitlines()
                                        if line not in ("MESA: info: vulkan: No DRI3 support detected - required for presentation",
                                                        "Note: you can probably enable DRI3 in your Xorg config"))
                if game.returncode or out != (success + "\n" if success else "") or diagnostics:
                    raise RuntimeError(f"Blit exited {game.returncode}\n{out}\n{err}")
                if err:
                    print(err, file=sys.stderr, end="")
                print(out, end="")
            finally:
                if game.poll() is None:
                    game.terminate()
                    game.wait(timeout=5)
    finally:
        os.close(read)
        server.terminate()
        server.wait(timeout=5)
        if manager:
            try:
                manager.wait(timeout=5)
            except subprocess.TimeoutExpired:
                manager.terminate()
                manager.wait(timeout=5)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="blit-input-x11-") as temporary:
        exercise(*sys.argv[1:], Path(temporary))
