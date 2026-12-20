"""Run a source-free WebAssembly lifecycle and persistence check in Chromium."""

import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import tempfile
from threading import Thread

from playwright.sync_api import expect, sync_playwright


PROGRAM = """
import canvas
import draw
import fs
import image
import system
import window

target := canvas.create(57, 37)
frames := 0

fn enter()
    assert(system.platform() == system.platform.WEB)
    assert(system.architecture() == system.architecture.WASM32)
    assert(system.has_feature("web"))
    if fs.exists("state.txt") then
        assert(fs.read_text("state.txt") == "saved")
        print("save restored")
    else
        fs.write_text("state.txt", "saved")
        print("save written")
    end
    window.create(114, 74, "Browser runtime")
end

fn update(delta : float)
    assert(delta >= 0)
    frames += 1
    if frames == 6 then window.close() end
end

fn draw()
    draw.target(target)
    draw.clear(#3a2554)
    draw.rect(rect(12, 19, 10, 9), #50c8aa)
    draw.target(nil)
    pixels := canvas.to_image(target)
    assert(image.get_pixel(pixels, 1, 1) == #3a2554)
    assert(image.get_pixel(pixels, 15, 23) == #50c8aa)
    assert(image.get_pixel(pixels, 56, 36) == #3a2554)
    free(pixels)
    draw.blit(target, vec2(0, 0))
end

fn exit()
    assert(frames == 6)
    free(target)
    print("browser runtime verified")
end
"""


class QuietServer(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def replay(site, chromium, flags):
    with ThreadingHTTPServer(("127.0.0.1", 0), partial(QuietServer, directory=site)) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            with sync_playwright() as playwright:
                with playwright.chromium.launch(executable_path=chromium, args=flags) as browser:
                    page = browser.new_page()
                    errors = []
                    messages = []
                    page.on("pageerror", lambda error: errors.append(str(error)))

                    def console(message):
                        messages.append(message.text)
                        if "WebGPU uncaptured error" in message.text or "error[BL" in message.text:
                            errors.append(message.text)

                    page.on("console", console)
                    for save in ("save written", "save restored"):
                        messages.clear()
                        page.goto(f"http://127.0.0.1:{server.server_port}/")
                        expect(page.get_by_role("button", name="Play")).to_be_enabled(timeout=20000)
                        page.get_by_role("button", name="Play").click()
                        expect(page.get_by_role("status")).to_have_text("Game ended.", timeout=20000)
                        assert save in messages, messages
                        assert "browser runtime verified" in messages, messages
                    assert not errors, errors
        finally:
            server.shutdown()
            worker.join()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blit", required=True, type=Path, help="native Blit compiler")
    parser.add_argument("--runtime-dir", required=True, type=Path, help="directory containing web-wasm32")
    parser.add_argument("--chromium", help="use a specific Chromium executable")
    parser.add_argument("--browser-flag", action="append", default=[], help="repeat to pass Chromium flags")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="blit-browser-runtime-") as temp:
        project = Path(temp)
        (project / "main.bl").write_text(PROGRAM, encoding="utf-8")
        metadata = {"name": "Browser runtime", "id": "org.blit.browser-runtime", "version": "1.0.0"}
        (project / "blit.project").write_text(json.dumps(metadata), encoding="utf-8")
        entry = subprocess.check_output(
            [args.blit.resolve(), "build", "--project", project, "--target", "web-wasm32"],
            env={**os.environ, "BLIT_RUNTIME_DIR": str(args.runtime_dir.resolve())}, text=True,
        ).strip()
        site = Path(entry).parent
        assert not list(site.glob("*.bl"))
        replay(site, args.chromium, args.browser_flag)
    print("Browser lifecycle, SDL_GPU readback, and save reload passed")


if __name__ == "__main__":
    main()
