"""Render social cards with the site's typography and full-size illustrations."""

import os

from playwright.sync_api import sync_playwright

from ui import BASE

with sync_playwright() as pw:
    browser = pw.chromium.launch(executable_path=os.getenv("CHROMIUM"))
    page = browser.new_page(viewport={"width": 1200, "height": 630})
    page.goto("http://127.0.0.1:4173/")
    for title, card, scene in [
        ("Blit", "lighthouse", "beacon"),
        ("Why Blit", "ridge", "lookout"),
        ("Docs", "books", "beacon"),
        ("Stdlib", "toolbox", "inlet"),
        ("Examples", "gamepad", "lookout"),
        ("Downloads", "headland", "beacon"),
    ]:
        page.set_content(f"""<!doctype html>
        <link rel="stylesheet" href="/assets/style.css">
        <style>
        body {{overflow:hidden}}
        .home {{padding:140px 60px;height:630px;position:relative;isolation:isolate}}
        .home img {{position:absolute;bottom:0;right:0;height:100%;object-fit:cover;
                    object-position:78% center;z-index:-1;mask:linear-gradient(90deg,transparent,#000 62%)}}
        .home h1 {{font-size:112px}}
        .home h1:after {{content:"";display:block;background:var(--blue);mask:var(--mark);
                         width:180px;height:18px;transform:rotate(-6deg)}}
        .home p {{margin-top:52px;font:600 38px var(--serif)}}
        </style>
        <body class="dark"><main class="home"><img src="/assets/{scene}.webp" alt="">
        <h1>{title}</h1><p>{"Code-first 2D game framework" if title == "Blit" else "Blit"}</p></main>""")
        page.evaluate("document.fonts.ready")
        page.locator("img").evaluate("img => img.decode()")
        page.screenshot(path=BASE / "assets" / f"share-{card}.jpg", quality=92)
    browser.close()
