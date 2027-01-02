"""Run a source-free WebAssembly lifecycle and persistence check in Chromium."""

import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from threading import Thread

from playwright.sync_api import expect, sync_playwright


PROGRAM = """
import animation
import blit
import camera
import canvas
import draw
import fs
import image
import input
import math
import scene
import system
import tilemap
import window

first_scene := scene.add("room.bl")
second_scene := scene.add("room.bl")
instances := scene.list()
rejected_id := false
try
    scene.add(instances[0])
catch message
    rejected_id = true
end
assert(rejected_id and scene.count() == 2 and scene.get(instances[0]) == first_scene)
assert(scene.remove(first_scene) and scene.get(instances[0]) == nil)
assert(scene.get(instances[1]) == second_scene and scene.remove(second_scene))
free(instances)
scene.flush()

target := canvas.create(57, 37, canvas.resolution.FIXED)
texture := image.create(3, 4, #b496d2)
frames := 0
drawn_size := vec2.ZERO
scaling_checked := false
density : any = nil
first_badge : any = nil
second_badge : any = nil
badge_svg : any = nil

fn enter()
    message := "browser"
    message += " ready"
    assert(message == "browser ready")
    assert(system.platform() == system.platform.WEB)
    assert(system.architecture() == system.architecture.WASM32)
    assert(system.has_feature("web"))
    first := fs.userdata("hero.1")
    second := fs.userdata("hero.10")
    unusual := fs.userdata("__proto__")
    assert(first != second and first == fs.userdata("hero.1"))
    if fs.exists("state.txt") then
        assert(fs.read_text("state.txt") == "saved")
        assert(fs.read_text("last-frame.txt") == "finished")
        assert(fs.read_text("{first}/state.txt") == "first")
        assert(fs.read_text("{second}/state.txt") == "second")
        assert(fs.read_text("{unusual}/state.txt") == "third")
        print("save restored")
    else
        fs.write_text("state.txt", "saved")
        fs.replace_text("{first}/state.txt", "first")
        fs.replace_text("{second}/state.txt", "second")
        fs.replace_text("{unusual}/state.txt", "third")
        print("save written")
    end
    image.set_pixel(texture, 0, 1, #45e2b3)
    image.set_pixel(texture, 2, 3, #e72a65)
    window.create(114, 74, "Browser runtime", resizable = false)
    density = canvas.create(114, 74)
    // Alternate grades so each pixel needs distinct draw settings. A single
    // WebGPU uniform buffer cannot hold this entire sequence.
    strip := canvas.create(64, 64, canvas.resolution.FIXED, window.filter.NEAREST)
    gray := image.create(1, 1, #808080)
    draw.target(strip)
    draw.clear(#00000000)
    for i in 4096 then
        blit.grade(gray, rect(i % 64, i >> 6, 1, 1), temperature = 1 - 2 * (i % 2))
    end
    draw.target(nil)
    result := canvas.to_image(strip)
    for y in 64 then
        for x in 32 then
            assert(image.get_pixel(result, 2 * x, y) == #a08060)
            assert(image.get_pixel(result, 2 * x + 1, y) == #6080a0)
        end
    end
    free(result)
    free(gray)
    free(strip)

    red := image.create(4, 4, #d56877)
    green := image.create(6, 6, #58c699)
    sequence := animation.sequence()
    animation.set_clip(sequence, "default", [red, green], fps = 8, loop = false)
    first_badge = animation.instance(sequence, automatic = false)
    second_badge = animation.instance(sequence, automatic = false)
    animation.play(first_badge, "default")
    animation.play(second_badge, "default")
    assert(animation.duration(sequence, "default") == 0.25)
    free(sequence)
    animation.set_frame(first_badge, 1)
    assert(animation.frame(second_badge) == 0 and animation.size(first_badge) == vec2(6, 6))
    badge_svg = image.load("badge.svg")
    assert(image.alpha_bounds(badge_svg) == rect(1, 1, 6, 4))
    cut := image.crop(badge_svg, rect(1, 1, 2, 2))
    assert(image.get_pixel(cut, 0, 0) == #ff0000)
    free(cut)

    map := tilemap.create(5, 5, 2, 2)
    tilemap.add_tileset(map, badge_svg)
    tilemap.set(map, vec2(2, 3), 1)
    tilemap.set_layer(map, "Ground", tint = #aaffee)
    assert(tilemap.in_bounds(map, vec2(2, 3)) and tilemap.get(map, vec2(2, 3)) == 1)
    layer := tilemap.layer_info(map, "Ground")
    assert(layer.tint == #aaffee)
    free(layer)
    free(map)

    draw.target(target)
    view := camera.create(vec2(50, 44), smoothing = 0.6931471805599453)
    camera.set_bounds(view, rect(0, 0, 200, 100))
    camera.follow(view, vec2(1000, 44))
    camera.update(view, 1)
    assert(camera.visible_bounds(view) == rect(82.25, 25.5, 57, 37))
    free(view)
    draw.target(nil)
end

fn check_scaling()
    modes := [window.scale.FIT, window.scale.STRETCH, window.scale.FILL,
              window.scale.NONE, window.scale.PIXEL_PERFECT]
    defer free(modes)
    expected := [vec2(720.0 / 114, 720.0 / 114), vec2(720.0 / 114, 600.0 / 74),
                 vec2(600.0 / 74, 600.0 / 74), vec2(1, 1), vec2(6, 6)]
    defer free(expected)
    assert(window.pixel_size() == vec2(720, 600))
    for i in count(modes) then
        window.set_viewport(114, 74, modes[i], window.filter.NEAREST)
        assert(window.get_scale() == modes[i])
        scale := window.viewport_scale()
        assert(math.abs(scale.x - expected[i].x) < 0.0001)
        assert(math.abs(scale.y - expected[i].y) < 0.0001)
        assert(canvas.size(density) == vec2(114, 74))
        assert(canvas.pixel_size(density) == vec2(math.round(114 * scale.x), math.round(74 * scale.y)))
    end
    assert(window.viewport() == rect(18, 78, 684, 444))
    assert(window.get_filter() == window.filter.NEAREST)
    scaling_checked = true
end

fn update(delta : float)
    assert(delta >= 0)
    frames += 1
    if frames == 2 then print("browser drawing") end
    if input.mouse_pressed("left") then
        position := window.mouse()
        assert(math.abs(position.x - 232.0 / 6) < 0.001)
        assert(math.abs(position.y - 172.0 / 6) < 0.001)
        print("mouse pressed")
        assert(window.set_fullscreen(true))
    end
    if input.key_pressed("v") then check_scaling() end
    if input.key_pressed("f") then assert(window.set_fullscreen(false)) end
    if input.key_pressed("Escape") then window.close() end
end

fn draw()
    draw.target(target)
    draw.clear(#3a2554)
    draw.rect(rect(12, 19, 10, 9), #50c8aa)
    draw.blit(texture, vec2(33, 18))
    draw.blit(first_badge, vec2(40, 5))
    draw.blit(second_badge, vec2(46, 5))
    draw.blit(badge_svg, rect(vec2(1, 26), vec2(16, 12)))
    blit.repeat(first_badge, rect(43, 14, 6, 6))
    draw.target(nil)
    pixels := canvas.to_image(target)
    assert(image.get_pixel(pixels, 1, 1) == #3a2554)
    assert(image.get_pixel(pixels, 15, 23) == #50c8aa)
    assert(image.get_pixel(pixels, 33, 19) == #45e2b3)
    assert(image.get_pixel(pixels, 35, 21) == #e72a65)
    assert(image.get_pixel(pixels, 56, 36) == #3a2554)
    assert(image.get_pixel(pixels, 41, 6) == #58c699)
    assert(image.get_pixel(pixels, 47, 6) == #d56877)
    assert(image.get_pixel(pixels, 3, 28) == #ff0000)
    assert(image.get_pixel(pixels, 44, 15) == #58c699)
    free(pixels)
    draw.target(density)
    draw.clear(#261e3c)
    draw.blit(target, vec2(0, 0))
    draw.target(nil)
    draw.blit(density, vec2(0, 0))
    size := window.pixel_size()
    if size != drawn_size then
        drawn_size = size
        print("drawing at", size)
    end
    if scaling_checked then
        scaling_checked = false
        print("viewport scales verified")
    end
end

fn exit()
    assert(frames > 1)
    free(first_badge)
    free(second_badge)
    free(badge_svg)
    free(texture)
    free(density)
    free(target)
    fs.write_text("last-frame.txt", "finished")
    print("browser runtime verified")
end
"""


class QuietServer(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


MEMORY_LIMITS_MIB = {
    "web-wasm32": {"low": 512, "normal": 2048, "high": 4096, "maximum": 4096},
    "web-wasm64": {"low": 512, "normal": 4096, "high": 8192, "maximum": 16384},
}
PAGE_BYTES = 65536


def memory_limits(wasm):
    data = wasm.read_bytes()
    assert data[:8] == b"\0asm\x01\0\0\0", wasm

    def unsigned(position):
        value = 0
        for shift in range(0, 35, 7):
            byte = data[position]
            position += 1
            value |= (byte & 127) << shift
            if not byte & 128:
                return value, position
        raise AssertionError("Invalid WebAssembly integer")

    position = 8
    while position < len(data):
        section = data[position]
        length, position = unsigned(position + 1)
        end = position + length
        if section == 5:
            count, position = unsigned(position)
            flags, position = unsigned(position)
            initial, position = unsigned(position)
            maximum, position = unsigned(position)
            assert count == 1 and flags in (1, 5) and position == end and initial < maximum, wasm
            return flags == 5, initial, maximum
        position = end
    raise AssertionError(f"Missing WebAssembly memory section in {wasm}")


def check_memory_profiles(project, command, runtime_env, args, default_initial):
    arch64 = args.target == "web-wasm64"
    architecture = "WASM64" if arch64 else "WASM32"
    (project / "main.bl").write_text(
        f"""import canvas
import draw
import image
import system
assert(system.architecture() == system.architecture.{architecture})
surface := canvas.create(4, 4)
draw.target(surface)
draw.clear(#35547a)
draw.target(nil)
pixels := canvas.to_image(surface)
assert(image.get_pixel(pixels, 0, 0) == #35547a)
free(pixels)
free(surface)
print("browser memory" + " profile verified")
""", encoding="utf-8",
    )
    manifest = project / "blit.project"
    profiles = {}
    for mode, limit_mib in MEMORY_LIMITS_MIB[args.target].items():
        manifest.write_text(json.dumps({
            "id": "org.blit.memory-" + mode,
            "output": "memory-profiles/" + mode,
            "targets": {mode: {"target": args.target, "memory": mode}},
        }), encoding="utf-8")
        index = Path(subprocess.check_output(
            [*command, "--profile", mode], env=runtime_env, text=True,
        ).strip())
        assert index.is_file() and not list(index.parent.rglob("*.bl")), index
        assert memory_limits(index.with_name("blit-player.wasm")) == (arch64, default_initial, limit_mib * 16)
        profiles[mode] = index.relative_to(project).as_posix()

    with ThreadingHTTPServer(("127.0.0.1", 0), partial(QuietServer, directory=project)) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        with sync_playwright() as playwright, playwright.chromium.launch(
            executable_path=args.chromium, args=args.browser_flag, chromium_sandbox=True, headless=True,
        ) as browser:
            for mode, path in profiles.items():
                page = browser.new_page()
                if args.simulate_no_adapter:
                    page.add_init_script("if (navigator.gpu) navigator.gpu.requestAdapter = async () => null;")
                page.add_init_script("""for (const method of ["instantiate", "instantiateStreaming"]) {
                    const original = WebAssembly[method];
                    WebAssembly[method] = async (...args) => {
                        const result = await original.apply(WebAssembly, args);
                        window.testMemory = Object.values((result.instance || result).exports)
                            .find(value => value instanceof WebAssembly.Memory) || window.testMemory;
                        return result;
                    };
                }""")
                page.goto(f"http://127.0.0.1:{server.server_port}/{path}")
                play = page.get_by_role("button", name="Play")
                expect(play).to_be_enabled(timeout=20000)
                with page.expect_console_message(lambda message: message.text == "browser memory profile verified"):
                    play.click()
                expect(page.get_by_role("status")).to_have_text("Game ended.", timeout=20000)
                grown = page.evaluate("""arch64 => {
                    const before = window.testMemory.buffer.byteLength;
                    window.testMemory.grow(arch64 ? 1n : 1);
                    return window.testMemory.buffer.byteLength - before;
                }""", arch64)
                assert grown == PAGE_BYTES, (args.target, mode, grown)
                page.close()
                print(f"{args.target} {mode}: exact memory ceiling and one-page growth verified")
        server.shutdown()
        worker.join()


def check_save_replacement(browser, url):
    page = browser.new_page()
    warnings = []
    page.on("console", lambda message: warnings.append(message.text)
            if "Browser storage failed" in message.text else None)

    def expose_player(route):
        response = route.fetch()
        route.fulfill(response=response, body=response.text() + "\nwindow.testPlayer = player;")

    page.route("**/blit-web.js", expose_player)
    try:
        page.goto(url)
        expect(page.locator("#play")).to_be_enabled(timeout=20000)
        # Replace a temporary save while the IndexedDB directory read is pending.
        page.evaluate("""() => {
            const {FS, IDBFS} = window.testPlayer;
            const read = IDBFS.getRemoteSet;
            IDBFS.getRemoteSet = (mount, done) => {
                IDBFS.getRemoteSet = read;
                read(mount, (error, remote) => {
                    FS.unlink("temporary.chk");
                    FS.writeFile("final.chk", "ready");
                    done(error, remote);
                });
            };
            IDBFS.onAutoPersistStateChanged = active => {
                if (!active) window.saved = true;
            };
            FS.writeFile("temporary.chk", "pending");
        }""")
        page.wait_for_function("window.saved", timeout=20000)
        assert not warnings, warnings
        page.reload()
        expect(page.locator("#play")).to_be_enabled(timeout=20000)
        assert page.evaluate("""() => {
            const {FS} = window.testPlayer;
            return !FS.analyzePath("temporary.chk").exists &&
                FS.readFile("final.chk", {encoding: "utf8"}) === "ready";
        }""")
    finally:
        page.close()


def check_startup_errors(browser, url, target):
    blocked_webgl = """
        const getContext = HTMLCanvasElement.prototype.getContext;
        HTMLCanvasElement.prototype.getContext = function (type, ...args) {
            return type === 'webgl2' ? null : getContext.call(this, type, ...args);
        };
    """
    interrupt_pack = """
        const request = window.fetch.bind(window);
        window.fetch = async (file, ...args) => {
            if (file !== "./game.blpk") return request(file, ...args);
            %s
        };
    """
    cases = [
        (interrupt_pack % 'throw new TypeError("offline");',
         "Could not load ./game.blpk (offline).", False),
        (interrupt_pack % """
            return {
                ok: true,
                async arrayBuffer() { throw new TypeError("interrupted transfer"); }
            };
        """, "Could not load ./game.blpk (interrupted transfer).", False),
        ("Object.defineProperty(window, 'isSecureContext', {value: false});",
         "This page is not secure.", False),
        (blocked_webgl + "Object.defineProperty(navigator, 'gpu', {value: undefined});",
         "WebGPU is unavailable in this browser. WebGL 2 could not start.", True),
        (blocked_webgl + "Object.defineProperty(navigator, 'gpu', {value: {requestAdapter: async () => null}});",
         "The browser could not find a compatible WebGPU adapter. WebGL 2 could not start.", True),
    ]
    if target == "web-wasm64":
        cases.append(("""
            WebAssembly.validate = () => false;
            WebAssembly.instantiate = WebAssembly.instantiateStreaming = async () => {
                throw new WebAssembly.CompileError("Memory64 unavailable");
            };
        """, "This browser does not support WebAssembly Memory64.", False))
    for setup, message, needs_play in cases:
        page = browser.new_page()
        try:
            page.add_init_script(setup)
            page.goto(url)
            if needs_play:
                page.get_by_role("button", name="Play").click(timeout=20000)
            expect(page.get_by_role("status")).to_contain_text(message, timeout=20000)
            expect(page.locator("#play")).to_be_hidden()
        finally:
            page.close()


def replay(site, chromium, flags, renderer, simulate_no_adapter, headed, target):
    with ThreadingHTTPServer(("127.0.0.1", 0), partial(QuietServer, directory=site)) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            with sync_playwright() as playwright:
                with playwright.chromium.launch(
                    executable_path=chromium, args=flags, chromium_sandbox=True, headless=not headed,
                ) as browser:
                    url = f"http://127.0.0.1:{server.server_port}/"
                    page = browser.new_page(viewport={"width": 1280, "height": 720})
                    if simulate_no_adapter:
                        page.add_init_script("""
                            if (navigator.gpu) {
                                navigator.gpu.requestAdapter = async () => null;
                            }
                        """)
                    errors = []
                    messages = []

                    def page_error(error):
                        errors.append(str(error))
                        print("Browser error:", error, flush=True)

                    page.on("pageerror", page_error)

                    def console(message):
                        messages.append(message.text)
                        if "WebGPU uncaptured error" in message.text or "error[BL" in message.text:
                            errors.append(message.text)

                    page.on("console", console)
                    # Loading an incomplete local tree must never delete stored saves.
                    page.add_init_script("""
                        window.deletedSaves = [];
                        const remove = IDBObjectStore.prototype.delete;
                        IDBObjectStore.prototype.delete = function(key) {
                            window.deletedSaves.push(key);
                            return remove.call(this, key);
                        };
                    """)
                    page.goto(url)
                    for save in ("save written", "save restored"):
                        messages.clear()
                        expect(page.get_by_role("button", name="Play")).to_be_enabled(timeout=20000)
                        with page.expect_console_message(
                            lambda message: "browser drawing" in message.text or "error[BL" in message.text
                        ) as startup:
                            page.get_by_role("button", name="Play").click()
                        assert "browser drawing" in startup.value.text, messages
                        expect(page.locator("#startup")).to_be_hidden()
                        assert page.locator("#blit-canvas").evaluate(
                            "(canvas, renderer) => canvas.getContext(renderer) !== null", renderer
                        ), f"Expected {renderer} renderer"
                        expect(page.get_by_role("button", name="Fullscreen")).to_have_count(0)
                        expect(page.get_by_role("heading")).to_have_count(0)
                        for width, height in ((1280, 720), (120, 400), (720, 600)):
                            # The canvas attribute changes before the game processes the resize.
                            size = {"width": width, "height": height}
                            marker = f"drawing at vec2({width}, {height})"
                            if page.viewport_size != size:
                                with page.expect_console_message(
                                    lambda message: message.text == marker or "error[BL" in message.text
                                ) as resized:
                                    page.set_viewport_size(size)
                                assert resized.value.text == marker, messages
                            else:
                                assert marker in messages, messages
                            expect(page.locator("#blit-canvas")).to_have_attribute("width", str(width))
                            expect(page.locator("#blit-canvas")).to_have_attribute("height", str(height))
                            assert page.locator("#blit-canvas").bounding_box() == {
                                "x": 0, "y": 0, "width": width, "height": height,
                            }
                        with page.expect_console_message(lambda message: message.text == "viewport scales verified"):
                            page.keyboard.press("v")
                        if save == "save written":
                            assert page.evaluate("document.fullscreenEnabled")
                            with page.expect_console_message(lambda message: message.text == "mouse pressed"):
                                page.mouse.click(250, 250)
                            page.wait_for_function("document.fullscreenElement?.id === 'blit-canvas'")
                            page.keyboard.press("f")
                            page.wait_for_function("document.fullscreenElement === null")
                            expect(page.locator("#blit-canvas")).to_have_attribute("width", "720")
                            expect(page.locator("#blit-canvas")).to_have_attribute("height", "600")
                        page.locator("#blit-canvas").focus()
                        if save == "save written":
                            # Reload at the first visible completion signal, without a polling grace period.
                            page.locator("#status").evaluate("""status => {
                                new MutationObserver(() => {
                                    if (status.textContent === "Game ended.") location.reload();
                                }).observe(status, {childList: true});
                            }""")
                            with page.expect_event("load", timeout=20000):
                                page.keyboard.press("Escape")
                        else:
                            page.keyboard.press("Escape")
                            expect(page.get_by_role("status")).to_have_text("Game ended.", timeout=20000)
                        assert save in messages, messages
                        assert "browser runtime verified" in messages, messages
                        assert "default parameters verified" in messages, messages
                    assert page.evaluate("window.deletedSaves") == []
                    assert not errors, errors
                    # Reload while SDL still has its beforeunload handler installed.
                    # After a clean exit the handler is gone, hiding pointer conversion errors.
                    page.reload()
                    with page.expect_console_message(lambda message: message.text == "browser drawing"):
                        page.get_by_role("button", name="Play").click(timeout=20000)
                    page.reload()
                    expect(page.get_by_role("button", name="Play")).to_be_enabled(timeout=20000)
                    assert not errors, errors
                    if simulate_no_adapter and not headed:
                        # A local write can succeed even if the browser refuses the commit.
                        with page.expect_console_message(lambda message: message.text == "browser drawing"):
                            page.get_by_role("button", name="Play").click(timeout=20000)
                        page.evaluate("""() => {
                            IDBObjectStore.prototype.put = () => {
                                throw new DOMException("Storage full", "QuotaExceededError");
                            };
                        }""")
                        page.keyboard.press("Escape")
                        expect(page.get_by_role("status")).to_have_text(
                            "Game ended. Browser storage failed. Recent changes may be lost.", timeout=20000
                        )
                        assert not errors, errors
                        check_save_replacement(browser, url)
                        check_startup_errors(browser, url, target)
        finally:
            server.shutdown()
            worker.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blit", required=True, type=Path, help="native Blit compiler")
    parser.add_argument("--runtime-dir", required=True, type=Path, help="directory containing browser runtime targets")
    parser.add_argument("--target", choices=("web-wasm32", "web-wasm64"), default="web-wasm32")
    parser.add_argument("--renderer", choices=("webgpu", "webgl2"), default="webgpu",
                        help="expected rendering context")
    parser.add_argument("--simulate-no-adapter", action="store_true",
                        help="exercise fallback on browsers that expose WebGPU")
    parser.add_argument("--headed", action="store_true", help="use a visible browser for hardware tests")
    parser.add_argument("--chromium", help="use a specific Chromium executable")
    parser.add_argument("--browser-flag", action="append", default=[], help="repeat to pass Chromium flags")
    args = parser.parse_args()
    runtime = args.runtime_dir.resolve()
    runtime_env = {**os.environ, "BLIT_RUNTIME_DIR": str(runtime)}
    with tempfile.TemporaryDirectory(prefix="blit-browser-runtime-") as temp:
        project = Path(temp)
        architecture = args.target.removeprefix("web-")
        (project / "main.bl").write_text(
            'import "./default_parameters" as default_parameters\n' +
            PROGRAM.replace("system.architecture.WASM32", f"system.architecture.{architecture.upper()}"),
            encoding="utf-8",
        )
        (project / "room.bl").write_text("fn enter() end", encoding="utf-8")
        for name in ("default_parameters.bl", "default_parameters_button.bl"):
            shutil.copyfile(Path(__file__).with_name("modules") / name, project / name)
        shutil.copyfile(Path(__file__).with_name("fixtures") / "images/badge.svg", project / "badge.svg")
        metadata = {"name": "Browser runtime", "id": "org.blit.browser-runtime", "version": "1.0.0"}
        manifest = project / "blit.project"
        manifest.write_text(json.dumps(metadata), encoding="utf-8")
        command = [args.blit.resolve(), "build", "--project", project]
        entry = subprocess.check_output(
            [*command, "--target", args.target], env=runtime_env, text=True,
        ).strip()
        site = project / "build" / "release" / architecture
        assert Path(entry) == site / "index.html"
        assert not list(site.glob("*.bl"))
        arch64, initial, maximum = memory_limits(site / "blit-player.wasm")
        assert arch64 == (args.target == "web-wasm64") and maximum == MEMORY_LIMITS_MIB[args.target]["normal"] * 16
        replay(site, args.chromium, args.browser_flag, args.renderer, args.simulate_no_adapter, args.headed, args.target)

        other = "web-wasm64" if args.target == "web-wasm32" else "web-wasm32"
        other_player = runtime / other / "bin" / "blit-player.wasm"
        if other_player.is_file():
            manifest.write_text(json.dumps({**metadata, "mode": "debug", "targets": [args.target, other]}),
                                encoding="utf-8")
            entries = subprocess.check_output(command, env=runtime_env, text=True).splitlines()
            assert {Path(entry) for entry in entries} == {
                project / "build" / "debug" / target.removeprefix("web-") / "index.html"
                for target in (args.target, other)
            }
            wrong_runtime = project / "wrong-runtime"
            wrong_bundle = wrong_runtime / args.target
            shutil.copytree(runtime / args.target, wrong_bundle, ignore=shutil.ignore_patterns("low", "high", "maximum"))
            manifest.write_text(json.dumps({**metadata, "targets": {"compact": {"target": args.target, "memory": "low"}}}),
                                encoding="utf-8")
            wrong_env = {**runtime_env, "BLIT_RUNTIME_DIR": str(wrong_runtime)}
            failed = subprocess.run([*command, "--profile", "compact"], env=wrong_env, capture_output=True, text=True)
            assert failed.returncode and not failed.stdout and "bundle unavailable or invalid for memory mode 'low'" in failed.stderr, failed
            assert "blit-player.js" in failed.stderr, failed
            low = wrong_bundle / "bin" / "low"
            low.mkdir()
            for player_file in ("blit-player.js", "blit-player.wasm"):
                shutil.copyfile(wrong_bundle / "bin" / player_file, low / player_file)
            failed = subprocess.run([*command, "--profile", "compact"], env=wrong_env, capture_output=True, text=True)
            assert failed.returncode and not failed.stdout and "memory limit for mode 'low'" in failed.stderr, failed

            player = wrong_bundle / "bin" / "blit-player.wasm"
            payload = player.read_bytes()
            marker = b"Blit player runtime level 3 (scene inspection)"
            assert marker in payload
            player.write_bytes(payload.replace(marker, b"X" * len(marker)))
            failed = subprocess.run([*command, "--target", args.target], env=wrong_env, capture_output=True, text=True)
            assert failed.returncode and not failed.stdout and "runtime level 3" in failed.stderr, failed
            assert args.target in failed.stderr and player.name in failed.stderr, failed
            assert (site / player.name).read_bytes() == payload
            (project / "main.bl").write_text('print("a" + "b")', encoding="utf-8")
            marker = b"Blit player runtime level 2 (string addition)"
            assert marker in payload
            player.write_bytes(payload.replace(marker, b"X" * len(marker)))
            failed = subprocess.run([*command, "--target", args.target], env=wrong_env, capture_output=True, text=True)
            assert failed.returncode and not failed.stdout and "runtime level 2" in failed.stderr, failed
            assert args.target in failed.stderr and player.name in failed.stderr, failed
            assert (site / player.name).read_bytes() == payload
            shutil.copyfile(other_player, wrong_bundle / "bin" / "blit-player.wasm")
            failed = subprocess.run(
                [*command, "--target", args.target],
                env=wrong_env,
                capture_output=True, text=True, check=False,
            )
            assert failed.returncode != 0 and not failed.stdout, failed
            assert f"{args.target} runtime:" in failed.stderr and "different executable format" in failed.stderr, failed
        check_memory_profiles(project, command, runtime_env, args, initial)
    print(f"{args.target} {args.renderer} browser input, fullscreen, resize, viewport scales, readback, and save reload passed")


if __name__ == "__main__":
    main()
