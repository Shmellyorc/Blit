"""Render the six social cards with the same fonts and artwork as the site."""

import os

from playwright.sync_api import sync_playwright

from ui import BASE

with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.getenv("CHROMIUM"))
    page = browser.new_page(viewport={"width": 1200, "height": 630})
    for title, art in [
        ("Blit", "lighthouse"),
        ("Why Blit", "ridge"),
        ("Docs", "books"),
        ("Stdlib", "toolbox"),
        ("Examples", "gamepad"),
        ("Downloads", "headland"),
    ]:
        page.goto("http://127.0.0.1:4173/")
        page.set_content(f"""<link rel="stylesheet" href="/assets/style.css">
        <style>body{{padding:60px;overflow:hidden}}h1{{font-size:136px;position:relative;z-index:1}}
        .art{{width:85%;bottom:0;right:0;z-index:0}}.lighthouse{{width:76%;clip-path:polygon(0 0,100% 0,100% 100%,0 100%,0 94%,12% 93%,12% 81%,19% 73%,19% 48%,18% 37%,0 37%)}}
        .slash{{font-size:48px;margin-left:30px}}</style>
        <h1>{title}</h1><p class="slash">{"2D game engine and toolkit" if title == "Blit" else "Blit"}</p>
        <img src="/assets/{art}.webp" class="art {art}" alt="">""")
        page.evaluate("document.fonts.ready")
        page.screenshot(path=BASE / "assets" / f"share-{art}.jpg", quality=87)
    browser.close()
