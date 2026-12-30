"""Compile the rendered source text, including the dependencies used in the manual."""

import subprocess
import sys
import tempfile
from pathlib import Path

from lxml import html

from manual import DIAGS
from test_guides import file_example
from ui import DATA, OUT, VERSION


def check_exports(blit, root):
    chapter = OUT / "docs" / VERSION / "language/imports-and-exports/index.html"
    page = html.fromstring(chapter.read_text())
    for name in ("score.bl", "main.bl"):
        block, = page.xpath(
            '//div[@class="listing"][.//button[@aria-label=$label]]/pre/code',
            label=f"Copy {name}",
        )
        (root / name).write_text(block.text_content())
    expected, = page.xpath('//pre[@aria-label="text source"]/code')
    run = subprocess.run([blit, root / "main.bl"], capture_output=True, text=True, check=True)
    assert run.stdout.strip() == expected.text_content().strip() == "10\n20\n40", run
    for statement, diagnostic in [("print(points.total)", "BL3001"), ("points.coin_value = 20", "BL2002")]:
        probe = root / "probe.bl"
        probe.write_text(f'import "./score" as points\n{statement}\n')
        run = subprocess.run([blit, "--check", probe], capture_output=True, text=True)
        assert run.returncode and diagnostic in run.stderr, run
    print("Export example output, private access and constant assignment verified")


def check(blit):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        check_exports(blit, root)
        script = root / "main.bl"
        (root / "world").mkdir()
        (root / "world/map.bl").write_text("export size := vec2(320, 192)\n")
        (root / "enemy.bl").write_text("export health := 3\n")
        (root / "player.bl").write_bytes((DATA / "player.bl").read_bytes())
        (root / "ores.bl").write_text(file_example("language/imports-and-exports", "ores.bl"))
        # Scene callbacks can accept data only outside the game's main module.
        scenes = {
            file_example("interfaces/layered-scenes", "transition.bl"): "transition",
            file_example("publishing/build-an-expansion", "level.bl"): "level",
        }
        for source, module in scenes.items():
            (root / f"{module}.bl").write_text(source)
        count = 0
        for folder in ["docs", "stdlib", "tools"]:
            for path in (OUT / folder).rglob("*.html"):
                edition = path.relative_to(OUT / folder).parts[0]
                if folder in ("docs", "stdlib") and path.parent != OUT / folder and edition not in (VERSION, "types"):
                    continue
                for block in html.fromstring(path.read_text()).xpath(
                    '//pre[@aria-label="blit source"]/code'
                ):
                    source = block.text_content()
                    script.write_text(f'import "./{scenes[source]}"\n' if source in scenes else source)
                    run = subprocess.run([blit, "--check", script], capture_output=True, text=True)
                    assert not run.returncode and not run.stderr, (path, run.stderr)
                    count += 1
        print(count, "rendered listings compiled")
        for key in ["BL1002", "BL1003", "BL2001", "BL2002", "BL2003", "BL2004", "BL3001", "BL5001", "BL5002"]:
            for i, text in enumerate(DIAGS[key][1:]):
                script.write_text(text)
                run = subprocess.run([blit, script], capture_output=True, text=True)
                if i:
                    assert not run.returncode and not run.stderr, (key, run.stderr)
                else:
                    assert key in run.stderr, (key, run.stderr)
        print("Nine intentional diagnostics and their corrections verified")


if __name__ == "__main__":
    check(sys.argv[1])
