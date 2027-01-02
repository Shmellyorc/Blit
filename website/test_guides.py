"""Run the worked examples from the generated Docs in fresh project folders."""

import argparse
import json
import os
import shutil
import subprocess
import tempfile
import time
import zipfile
from contextlib import ExitStack
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread

from lxml import html
from ui import DATA, OUT, ROOT, VERSION

# Catch silent failures such as a connection timeout followed by a clean exit.
EXPECTED = {
    "types-and-numbers#borrow-a-row": "7",
    "layered-scenes#inspect-and-close-two-menus": "Open menu\nOpen menu\nClose menu\nClose menu",
    "layered-scenes#open-and-close-the-overlay": "Open menu\nWorld tick\nClose menu",
    "types-and-numbers#supply-a-missing-score": "0\n50",
    "types-and-numbers#set-a-default-per-instance": "1 0",
    "imports-and-exports#use-the-exports": "10\n20\n40",
    "imports-and-exports#private-names-and-constants": "10\n30",
    "errors#release-on-an-early-return": "Leaving\n10",
    "errors#listen-once": "Level 2",
    "audio-playback#play-a-chime": "Chime finished",
    "audio-playback#mix-without-speakers": "960",
    "enet-multiplayer#send-a-ready-message": "Ready",
    "remote-procedure-calls#send-a-notification": "12",
    "remote-procedure-calls#wait-for-a-reply": "24",
    "tcp-and-udp#accept-a-connection": "Accepted",
    "tcp-and-udp#send-a-udp-datagram": "4",
    "http-and-websockets#exchange-a-message": "ready",
    "build-an-expansion#start-a-scene-from-a-trusted-pack": "Bonus level 2",
    "tilemaps#place-an-unused-tiled-image": "true",
    "migration#binary-byte-order": "1\n256",
}


def file_example(chapter, name):
    page = html.parse(str(OUT / "docs" / VERSION / chapter / "index.html"))
    (block,) = page.xpath(
        '//div[@class="listing"][.//button[@aria-label=$label]]/pre/code',
        label=f"Copy {name}",
    )
    return block.text_content()


def run(blit, source, root):
    script = root / "main.bl"
    if 'import "./enemy"' in source:
        (root / "enemy.bl").write_text("export health := 3\n")
        (root / "world").mkdir()
        (root / "world/map.bl").write_text("export size := vec2(320, 192)\n")
    if 'import "./score"' in source:
        (root / "score.bl").write_text(file_example("language/imports-and-exports", "score.bl"))
    if 'import "./ores"' in source:
        (root / "ores.bl").write_text(file_example("language/imports-and-exports", "ores.bl"))
    if "menu.bl" in source:
        (root / "menu.bl").write_text(file_example("interfaces/layered-scenes", "menu.bl"))
    if '"world.bl"' in source:
        (root / "world.bl").write_text(file_example("interfaces/layered-scenes", "world.bl"))
    if '"scenes/transition.bl"' in source:
        (root / "scenes").mkdir()
        (root / "scenes/transition.bl").write_text(
            file_example("interfaces/layered-scenes", "transition.bl")
        )
    if "en.json" in source:
        page = html.parse(str(OUT / "docs" / VERSION / "interfaces/localization/index.html"))
        (catalog,) = page.xpath('//pre[@aria-label="json source"]/code')
        (root / "en.json").write_text(catalog.text_content())
    if "maps/dock.tmj" in source:
        maps = root / "maps"
        maps.mkdir()
        shutil.copy(DATA / "blue.png", maps)
        dock = {
            "type": "map", "orientation": "orthogonal", "width": 4, "height": 1,
            "tilewidth": 4, "tileheight": 4,
            "tilesets": [{"name": "Singles", "firstgid": 5, "tilewidth": 4, "tileheight": 4,
                          "tiles": [{"id": i, "image": "blue.png"} for i in (2, 7)]}],
            "layers": [{"type": "tilelayer", "name": "Dock", "width": 4, "height": 1,
                        "data": [7, 0, 0, 0]}],
        }
        (maps / "dock.tmj").write_text(json.dumps(dock))
    if "maps/game.ldtk" in source:
        with zipfile.ZipFile(OUT / "source/actors.zip") as archive:
            archive.extractall(root)
    if "bonus.xpack" in source or "expansion.xpack" in source:
        with zipfile.ZipFile(OUT / "source/expansion.zip") as archive:
            archive.extractall(root)
        pack = "bonus.xpack"
        if "expansion.xpack" in source:
            pack = "expansion.xpack"
            (root / "blit.project").write_text(
                file_example("publishing/build-an-expansion", "blit.project")
            )
            levels = root / "bonus/scenes"
            levels.mkdir()
            (levels / "level.bl").write_text(file_example("publishing/build-an-expansion", "level.bl"))
        target = subprocess.check_output([blit, "build", "--xpack"], cwd=root / "bonus", text=True)
        shutil.copy(target.strip(), root / pack)
    if "coin.wav" in source:
        shutil.copy(OUT / "assets/coin.wav", root)
    script.write_text(source)
    args = [blit]
    if "import test\n" in source:
        args.append("test")
    args.append(script.name)
    with ExitStack() as stack:
        if "http://127.0.0.1:8000/" in source:
            handler = partial(SimpleHTTPRequestHandler, directory=root)
            server = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", 8000), handler))
            Thread(target=server.serve_forever, daemon=True).start()
            stack.callback(server.shutdown)
        if "ws://127.0.0.1:8765" in source:
            from websockets.sync.server import serve

            def echo(connection):
                for message in connection:
                    connection.send(message)

            server = stack.enter_context(serve(echo, "127.0.0.1", 8765))
            Thread(target=server.serve_forever, daemon=True).start()
            stack.callback(server.shutdown)
        proc = stack.enter_context(
            subprocess.Popen(
                args,
                cwd=root,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
        )
        try:
            if "window.create(" in source:
                for _ in range(100):
                    if proc.poll() is not None:
                        break
                    windows = subprocess.run(
                        ["xdotool", "search", "--onlyvisible", "--pid", str(proc.pid)],
                        capture_output=True,
                        check=False,
                    )
                    if windows.stdout:
                        time.sleep(0.25)
                        proc.terminate()  # SDL delivers a close request.
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError("No visible window")
            stdout, stderr = proc.communicate(timeout=8)
        finally:
            if proc.poll() is None:
                proc.kill()
    if proc.returncode or stderr:
        raise RuntimeError(f"{proc.returncode}: {stdout} {stderr}")
    return stdout.strip()


def check(blit, match):
    failed = []
    checked = set()
    total = 0
    docs = OUT / "docs"
    paths = [OUT / "index.html", docs / "index.html", *sorted((docs / VERSION).rglob("index.html")),
             *sorted((docs / "types").rglob("index.html")),
             *sorted((OUT / "stdlib" / VERSION).rglob("index.html"))]
    for path in paths:
        if match and match not in str(path):
            continue
        doc = html.fromstring(path.read_bytes().decode())
        for i, listing in enumerate(doc.xpath('//div[@class="listing"]'), 1):
            lang = listing.find("pre").get("aria-label").split()[0]
            source = listing.find("pre/code").text_content() + "\n"
            key = f"{path.parent.name}/{i}"
            if lang == "json":
                json.loads(source)
            elif lang in ("sh", "bash"):
                subprocess.run(["bash", "-n"], text=True, input=source, check=True)
            elif lang == "python":
                compile(source, key, "exec")
            if lang != "blit":
                continue
            scene_files = {
                "layered-scenes": ("menu.bl", "transition.bl"),
                "build-an-expansion": ("level.bl",),
            }.get(path.parent.name, ())
            if any(listing.xpath('.//button[@aria-label=$label]', label=f"Copy {name}") for name in scene_files):
                continue  # The host example runs these files as scenes.
            total += 1
            with tempfile.TemporaryDirectory() as tmp:
                try:
                    output = run(blit, source, Path(tmp))
                    headings = listing.xpath("preceding::*[self::h2 or self::h3 or self::h4][1]/@id")
                    if headings and docs in path.parents:
                        anchor = f"{path.parent.name}#{headings[0]}"
                        if anchor in EXPECTED:
                            assert output == EXPECTED[anchor], (
                                anchor,
                                output,
                                EXPECTED[anchor],
                            )
                            checked.add(anchor)
                        elif anchor == "http-and-websockets#read-a-response":
                            assert output == f"200 {len(source.encode())}", output
                    print(key, output[:130], flush=True)
                except (AssertionError, RuntimeError, OSError, subprocess.SubprocessError) as exc:
                    failed.append(key)
                    print("FAILED", key, exc, flush=True)
    if not match:
        assert checked == EXPECTED.keys(), EXPECTED.keys() - checked
    print(total, "Blit examples,", len(failed), "failures", failed)
    if failed:
        raise SystemExit(1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("blit", type=Path)
    parser.add_argument("--match", default="")
    args = parser.parse_args()
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    check(args.blit.resolve(), args.match)
