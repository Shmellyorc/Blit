"""Replay packaged games over loopback with the requested browser renderer."""

import argparse
from functools import partial
from http.server import ThreadingHTTPServer
from io import BytesIO
import os
from pathlib import Path
import shutil
import tempfile
from threading import Thread

from PIL import Image
from playwright.sync_api import expect, sync_playwright

from browser_runtime import QuietServer
from release_examples import GAMES, game_files, prepare_project, run


def build(blit, runtime, target, root, name, source, output):
    with tempfile.TemporaryDirectory(prefix="blit-web-project-") as directory:
        project = Path(directory) / name
        prepare_project(project, name, game_files(root, source))
        env = dict(os.environ, BLIT_RUNTIME_DIR=str(runtime))
        entry = Path(run([blit, "build", "--target", target], project, environment=env).strip())
        assert entry.is_file() and entry.name == "index.html" and entry.is_relative_to(project)
        shutil.copytree(entry.parent, output)
    assert (output / "game.blpk").is_file() and not list(output.rglob("*.bl"))
    for filename in ("blit-player.wasm", "blit-player.js", "blit-web.js"):
        assert (output / filename).read_bytes() == (runtime / target / "bin" / filename).read_bytes()


def check_backpressure(page):
    # Delay fence notifications on a settled island. A full queue must yield
    # to browser events instead of accumulating more offscreen submissions.
    page.evaluate("""() => {
        const queue = GPUQueue.prototype;
        const submit = queue.submit;
        const done = queue.onSubmittedWorkDone;
        const state = window.pressure = {submitted: 0, held: 0, frames: 0, timer: false};
        let release;
        const gate = new Promise(resolve => { release = resolve; });
        queue.submit = function(...args) {
            ++state.submitted;
            return submit.apply(this, args);
        };
        queue.onSubmittedWorkDone = function(...args) {
            ++state.held;
            return done.apply(this, args).then(() => gate);
        };
        const tick = () => {
            if (state.held && !state.frames) setTimeout(() => { state.timer = true; }, 0);
            if (!state.held || ++state.frames < 10) requestAnimationFrame(tick);
        };
        requestAnimationFrame(tick);
        window.resumeQueue = () => {
            queue.submit = submit;
            queue.onSubmittedWorkDone = done;
            release();
            return state;
        };
    }""")
    try:
        page.wait_for_function("pressure.frames >= 10 && pressure.timer", timeout=10000)
    finally:
        state = page.evaluate("resumeQueue()")
    # The standard SDL WebGPU queue allows two frames in flight.
    assert 0 < state["submitted"] <= 2, state
    print("WebGPU queue yielded to browser events", state, flush=True)


def cross_channel(page, renderer):
    # Wait for the sun or moon to be fully visible after each fade.
    canvas = page.locator("#blit-canvas")
    for trip in range(4):
        if trip == 1 and renderer == "webgpu":
            check_backpressure(page)
        if trip:
            page.keyboard.press("Space", delay=100)
        x, expected = (161, (255, 227, 171)) if trip % 2 else (338, (255, 230, 165))
        for _ in range(100):
            with Image.open(BytesIO(canvas.screenshot(timeout=10000))) as frame:
                sample = frame.getpixel((frame.width * x // 480, frame.height * 100 // 270))
            if sample[:3] == expected:
                break
        else:
            raise AssertionError(f"Ferry arrival {trip} expected {expected}, saw {sample}")
    page.keyboard.press("Escape", delay=100)


def play(browser, url, directory, renderer, marker):
    page = browser.new_page(viewport={"width": 480, "height": 270})
    messages, errors = [], []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.on("console", lambda message: messages.append(message.text))
    if renderer == "webgl2":
        page.add_init_script("if (navigator.gpu) navigator.gpu.requestAdapter = async () => null;")
    if marker:
        # Only the test response adds the same argument as the native harness.
        launcher = (directory / "blit-web.js").read_text(encoding="utf-8")
        call = 'player.callMain(["--package"])'
        assert launcher.count(call) == 1
        script = launcher.replace(call, 'player.callMain(["--package", "--smoke"])')
        page.route("**/blit-web.js", lambda route: route.fulfill(body=script, content_type="text/javascript"))
    page.add_init_script("""{
        window.renderers = [];
        if (navigator.gpu) {
            const request = navigator.gpu.requestAdapter.bind(navigator.gpu);
            navigator.gpu.requestAdapter = async (...args) => {
                const adapter = await request(...args);
                if (adapter) {
                    const {vendor, architecture, isFallbackAdapter} = adapter.info;
                    window.adapter = [vendor, architecture, isFallbackAdapter];
                }
                return adapter;
            };
        }
        const original = HTMLCanvasElement.prototype.getContext;
        HTMLCanvasElement.prototype.getContext = function(kind, ...args) {
            const context = original.call(this, kind, ...args);
            if (context && this.id === "blit-canvas") {
                window.renderers.push(kind);
                if (kind === "webgl2") {
                    const ext = context.getExtension("WEBGL_debug_renderer_info");
                    window.adapter = context.getParameter(ext ? ext.UNMASKED_RENDERER_WEBGL : context.RENDERER);
                }
            }
            return context;
        };
    }""")
    try:
        assert page.goto(url).ok
        page.get_by_role("button", name="Play").click(timeout=30000)
        if not marker:
            cross_channel(page, renderer)
        page.wait_for_function("document.getElementById('play').hidden", timeout=90000)
        expect(page.get_by_role("status")).to_have_text("Game ended.", timeout=2000)
        assert renderer in page.evaluate("window.renderers")
        adapter = page.evaluate("window.adapter")
        assert adapter, "No graphics adapter recorded"
        assert not errors and not any("error[BL" in m or "WebGPU uncaptured error" in m for m in messages)
        if marker:
            assert marker in messages
        print(directory.name, renderer, adapter, marker or "three ferry crossings and exit verified", flush=True)
    except Exception:
        print(directory.name, [m[:400] for m in messages[-10:]], [e[:400] for e in errors[-10:]], flush=True)
        raise
    finally:
        page.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blit", required=True, type=Path)
    parser.add_argument("--runtime-dir", required=True, type=Path)
    parser.add_argument("--target", required=True, choices=("web-wasm32", "web-wasm64"))
    parser.add_argument("--renderer", required=True, choices=("webgpu", "webgl2"))
    parser.add_argument("--chromium", required=True)
    parser.add_argument("--browser-flag", action="append", default=[])
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="blit-browser-games-") as temporary, sync_playwright() as pw:
        with ThreadingHTTPServer(("127.0.0.1", 0), partial(QuietServer, directory=temporary)) as server:
            thread = Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                with pw.chromium.launch(executable_path=args.chromium, args=args.browser_flag,
                                        chromium_sandbox=True, headless=True) as browser:
                    print(args.target, browser.version, args.renderer, flush=True)
                    for name, (source, marker) in GAMES.items():
                        directory = Path(temporary) / name
                        build(args.blit.resolve(), args.runtime_dir.resolve(), args.target, root, name, source, directory)
                        play(browser, f"http://127.0.0.1:{server.server_port}/{name}/", directory, args.renderer,
                             None if name == "ferry" else marker)
                        shutil.rmtree(directory)
            finally:
                server.shutdown()
                thread.join()


if __name__ == "__main__":
    main()
