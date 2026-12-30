"""Exercise the served production output. Bind a private local port for each run."""

import os
import tempfile
from base64 import b64encode
from contextlib import nullcontext
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread

from playwright.sync_api import sync_playwright

from test_navigation import check_library_navigation
from ui import (
    DOC, GIT, LIB, OUT, PUBLISHED_VERSION, RELEASE_PENDING, SITE_VERSION, VERSION, slug, version_label,
)


class Site(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def header_typography(page):
    return page.locator("header .brand, .primary-nav a").evaluate_all(
        """elements => elements.map(el => {
            const style = getComputedStyle(el);
            const rect = el.getBoundingClientRect();
            return [style.fontSize, style.fontWeight, style.lineHeight, rect.x, rect.y];
        })"""
    )


def artwork_sample(page, clip):
    # Compare downsampled pixels to allow for subpixel rasterization differences.
    data = b64encode(page.screenshot(clip=clip)).decode("ascii")
    return page.evaluate("""async data => {
        const img = new Image();
        img.src = "data:image/png;base64," + data;
        await img.decode();
        const ctx = document.createElement("canvas").getContext("2d");
        ctx.imageSmoothingQuality = "high";
        ctx.drawImage(img, 0, 0, 32, 32);
        return Array.from(ctx.getImageData(0, 0, 32, 32).data);
    }""", data)


def check_artwork(page, selector, width):
    section = page.locator(selector)
    image = section.locator(".art")
    image.evaluate("img => img.decode()")
    image.scroll_into_view_if_needed()
    box = image.bounding_box()
    # Compare the illustration away from text and interactive controls.
    clip = {
        "x": box["x"] + box["width"] * 0.5,
        "y": box["y"] + box["height"] * 0.12,
        "width": box["width"] * 0.4,
        "height": box["height"] * 0.76,
    }
    context = (width, page.url, selector)
    page.mouse.move(1, 1)
    idle = artwork_sample(page, clip)
    assert max(idle[2::4]) > 100, (*context, "missing bright artwork at rest")
    for button in section.locator(".actions .btn").all():
        button.hover()
        for state in ("during hover", "after hover"):
            if state == "after hover":
                page.mouse.move(1, 1)
            sample = artwork_sample(page, clip)
            delta = sum(abs(a - b) for a, b in zip(idle, sample)) / len(idle)
            assert delta < 1, (*context, state, delta)


def check_menus(page, origin):
    menus = {
        "/": ("/examples/", "/showcase/"),
        "/why-blit/": ("/why-blit/", "/performance/"),
        "/docs/": ("/docs/", "/stdlib/", "/docs/types/", "/search/"),
        "/tools/": ("/tools/", "/tools/texture-font-editor/", "/tools/debugger/", "/tools/profiler/",
                    "/tools/formatter/", "/tools/blitls/", "/tools/editors/", "/tools/publishing/"),
        "/community/": ("/community/", "/contributing/", "/partners/", "/changelog/", "/license/", GIT),
    }
    primary = page.locator(".primary-nav")
    context = page.locator(".context-nav")

    def check_active(parent, child):
        assert primary.locator("[aria-current]").evaluate_all(
            "links => links.map(a => a.getAttribute('href'))"
        ) == [parent]
        assert context.locator("[aria-current]").evaluate_all(
            "links => links.map(a => a.getAttribute('href'))"
        ) == ([child] if child else [])
        assert context.locator("a").evaluate_all(
            "links => links.map(a => a.getAttribute('href'))"
        ) == list(menus[parent])

    # Record the outgoing navigation without loading GitHub into the test site.
    page.route(GIT, lambda route: route.fulfill(status=204))
    for width in (1280, 390):
        page.set_viewport_size({"width": width, "height": 900})
        page.goto(origin + "/")
        for parent, items in menus.items():
            parent_link = primary.locator(f'a[href="{parent}"]')
            parent_link.click()
            page.wait_for_url(origin + parent)
            check_active(parent, parent if parent in items else None)
            pos = context.locator("a").first.bounding_box()
            for item in items:
                parent_link.click()
                page.wait_for_url(origin + parent)
                target = context.locator(f'a[href="{item}"]')
                if item == GIT:
                    with page.expect_request(GIT):
                        target.click()
                elif item == "/search/":
                    target.click()
                    assert page.locator("dialog input:focus").count() == 1
                    page.keyboard.press("Escape")
                    check_active(parent, parent)
                else:
                    target.click()
                    page.wait_for_url(origin + item)
                    check_active(parent, item)
                    if parent == "/":
                        assert context.locator("a").first.bounding_box() == pos
        for source, target in [("/examples/", "/examples/grove/"), ("/showcase/", "/examples/road/")]:
            page.goto(origin + source)
            page.locator(f'main a[href="{target}"]').first.click()
            page.wait_for_url(origin + target)
            check_active("/", "/examples/")
        for route, parent, child in [
            (LIB + "draw/", "/docs/", "/stdlib/"),
            ("/docs/types/vec2/", "/docs/", "/docs/types/"),
            ("/docs/0.2.1/", "/docs/", "/docs/"),
            ("/search/", "/docs/", "/search/"),
        ]:
            page.goto(origin + route)
            if route == "/search/":
                page.keyboard.press("Escape")
            check_active(parent, child)

        # The site logo keeps the blue stroke and can still be used with the keyboard.
        for route in ("/examples/", "/stdlib/"):
            page.goto(origin + route)
            for brand in page.locator("a.brand").all():
                brand.hover()
                assert brand.evaluate("""el => getComputedStyle(el).textDecorationLine === 'none'
                    && getComputedStyle(el, '::after').backgroundColor === 'rgb(0, 140, 255)'""")
            brand = page.locator(".site-header .brand")
            brand.press("Tab")
            page.keyboard.press("Shift+Tab")
            assert brand.evaluate("el => el.matches(':focus-visible')")
            page.keyboard.press("Enter")
            page.wait_for_url(origin + "/")
            check_active("/", None)
    page.unroute(GIT)


def check_project_controls(page, origin):
    for width in (1440, 768, 390):
        page.set_viewport_size({"width": width, "height": 900})
        page.goto(origin + "/examples/")
        categories = page.get_by_role("group", name="Example categories")
        headings = page.locator("main.examples > h2")
        assert categories.get_by_role("link").all_text_contents() == headings.all_text_contents()
        for shortcut in categories.get_by_role("link").all():
            target = shortcut.get_attribute("href")
            shortcut.click()
            page.wait_for_url(origin + "/examples/" + target)
            assert page.locator(target).evaluate("el => el.getBoundingClientRect().top < innerHeight")
        page.goto(origin + "/showcase/")
        filters = page.get_by_role("group", name="Filter showcase projects")
        cards = page.locator("[data-project-kind]")
        assert cards.count() > 0
        all_projects = filters.get_by_role("button", name="All Projects")
        assert all_projects.get_attribute("aria-pressed") == "true"
        assert cards.filter(visible=True).count() == cards.count()
        choices = [("Games", '[data-project-kind="game"]'),
                   ("Engine Demos", '[data-project-kind="demo"]')]
        playable = cards.and_(page.locator("[data-browser-game]"))
        browser = filters.get_by_role("button", name="Play in Browser")
        assert browser.count() == bool(playable.count())
        if playable.count():
            choices.append(("Play in Browser", "[data-browser-game]"))
        for label, selector in choices:
            selected = filters.get_by_role("button", name=label, exact=True)
            selected.press("Enter")
            assert selected.get_attribute("aria-pressed") == "true"
            assert filters.locator('[aria-pressed="true"]').count() == 1
            expected = cards.and_(page.locator(selector))
            assert 0 < expected.count() == cards.filter(visible=True).count()
            assert expected.filter(visible=True).count() == expected.count()
        for card in cards.all():
            links = card.locator('a[href^="/play/"]')
            assert links.count() == (card.get_attribute("data-browser-game") is not None)
        all_projects.click()
        assert cards.filter(visible=True).count() == cards.count()
        assert page.evaluate("document.documentElement.scrollWidth === innerWidth")


server = ThreadingHTTPServer(("127.0.0.1", 0), partial(Site, directory=OUT))
Thread(target=server.serve_forever, daemon=True).start()
origin = "http://127.0.0.1:" + str(server.server_port)
cases = [
    "/",
    "/why-blit/",
    "/docs/",
    "/stdlib/",
    "/examples/",
    "/downloads/",
    "/showcase/",
    "/examples/grove/",
    "/partners/",
    LIB + "math/",
    LIB + "draw/",
    DOC + "graphics/window-and-drawing-surface/",
    "/examples/platformer/",
    "/examples/ferry-main/",
    "/examples/tidelight-main/",
    "/examples/scene-callbacks-main/",
    DOC + "migration/",
    DOC + "interfaces/layered-scenes/",
    "/performance/",
    "/contributing/",
    "/tools/",
    "/tools/texture-font-editor/",
    "/tools/debugger/",
    "/tools/profiler/",
    "/tools/formatter/",
    "/tools/blitls/",
    "/tools/editors/",
    "/tools/publishing/",
    "/docs/types/",
    "/docs/types/vec2/",
    "/community/",
    "/docs/0.2.1/",
]
captures = os.getenv("CAPTURES")
output = nullcontext(captures) if captures else tempfile.TemporaryDirectory(prefix="blit-site-")
failures = []
with output as directory, sync_playwright() as pw:
    out = Path(directory)
    out.mkdir(exist_ok=True, parents=True)
    browser = pw.chromium.launch(executable_path=os.getenv("CHROMIUM"))
    ctx = browser.new_context(permissions=["clipboard-read", "clipboard-write"])
    page = ctx.new_page()
    page.on("pageerror", lambda error: failures.append(str(error)))
    page.on(
        "response", lambda response: failures.append(response.url) if response.status >= 400 else None
    )
    page.add_init_script("""window.metrics={cls:0,lcp:0}
        new PerformanceObserver(l=>l.getEntries().forEach(e=>{if(!e.hadRecentInput)metrics.cls+=e.value})).observe({type:'layout-shift',buffered:true})
        new PerformanceObserver(l=>l.getEntries().forEach(e=>metrics.lcp=e.startTime)).observe({type:'largest-contentful-paint',buffered:true})""")
    check_menus(page, origin)
    check_project_controls(page, origin)
    check_library_navigation(page, origin)
    for width, height in [(2088, 1416), (1024, 900), (390, 900)]:
        page.set_viewport_size({"width": width, "height": height})
        page.goto(origin + "/")
        page.evaluate("document.fonts.ready")
        check_artwork(page, ".hero", width)
        check_artwork(page, ".outro", width)
    for width in [1608, 1440, 1024, 820, 768, 390, 320]:
        page.set_viewport_size({"width": width, "height": 900})
        for route in cases:
            page.goto(origin + route)
            page.evaluate("document.fonts.ready")
            if route == "/":
                home_type = header_typography(page)
                bolt = page.locator("#language + .feature-spacing .strip > a:first-child svg")
                assert bolt.evaluate("icon => icon.getBBox().width > 8")
                assert page.locator(".effects img").evaluate(
                    'img => getComputedStyle(img).imageRendering === "pixelated"'
                )
                assert page.locator(".beacon").evaluate("img => img.naturalWidth >= 1536")
                assert page.locator(".hero [href^='/downloads/']").count() == 0
                assert page.locator("#language").evaluate(
                    "el => getComputedStyle(el, '::after').backgroundImage.includes('lookout.webp')"
                )
            elif route == "/docs/0.2.1/":
                assert page.locator("#language").evaluate(
                    """el => [getComputedStyle(el), getComputedStyle(el, '::after')]
                        .every(style => style.backgroundImage === 'none')"""
                )
            elif route == "/why-blit/":
                assert header_typography(page) == home_type, (width, "Home and Why Blit header typography")
            dark = route == "/" or route == "/showcase/" or route.startswith("/examples/")
            assert page.locator("body").evaluate("el => el.classList.contains('dark')") == dark
            if dark:
                hero = page.locator(".coastal-hero")
                assert hero.locator(".beacon").get_attribute("src") == "/assets/beacon.webp"
                picture = hero.locator(".beacon").bounding_box()
                assert abs(picture["width"] - hero.bounding_box()["width"]) < 1
                if width >= 1024:
                    assert picture["y"] <= page.locator(".site-header").bounding_box()["y"] + 1
            assert page.locator('img[src$="/scout.webp"]').count() == 0
            if route == "/examples/grove/":
                shot = page.locator('.reading > img[src$="/signal.webp"]')
                assert shot.evaluate("""img => {
                    const width = img.getBoundingClientRect().width;
                    const column = img.parentElement.clientWidth;
                    return width >= Math.min(640, column) - 1 && width <= column + 1
                        && getComputedStyle(img).imageRendering === 'pixelated';
                }""")
            if not dark:
                assert page.locator(".site-header").evaluate(
                    "el => getComputedStyle(el, '::before').backgroundImage === 'none'"
                )
            if route == "/community/":
                assert page.locator(".primary-nav").evaluate(
                    "nav => nav.scrollWidth === nav.clientWidth"
                ), (width, "Community primary navigation scrolls")
            if route.startswith("/stdlib/"):
                if page.locator(".banner").count():
                    assert page.locator(".banner").evaluate(
                        "el => getComputedStyle(el).backgroundImage === 'none'"
                    )
            overflow = page.evaluate("document.documentElement.scrollWidth-innerWidth")
            if overflow > 0:
                failures.append((width, route, "overflow", overflow))
            badge = page.locator(".sdk-release")
            if SITE_VERSION:
                assert badge.inner_text() == version_label(SITE_VERSION)
                if route == "/":
                    assert f"Blit {SITE_VERSION}" in page.locator(".hero .facts").inner_text()
            else:
                assert badge.count() == 0
            if route == "/downloads/" and RELEASE_PENDING:
                message = f"Blit {VERSION} downloads will be available after publication."
                assert message in page.locator("main").inner_text()
            download = page.locator(".header-download")
            assert download.get_attribute("href") == "/downloads/"
            assert download.locator("svg > path").evaluate("path => path.getBBox().width > 8")
            assert page.locator(".primary-nav [aria-current]").count() == 1
            assert page.locator("footer .brand").evaluate(
                "el => el.offsetHeight < 2 * parseFloat(getComputedStyle(el).lineHeight)"
            )
            assert page.locator(".site-header nav").evaluate_all("""rows => {
                const bounds = rows.map(row => row.getBoundingClientRect());
                const start = rows.map(row => row.firstElementChild.getBoundingClientRect().left);
                return start[1] - start[0] >= 16 && bounds[0].bottom <= bounds[1].top &&
                    bounds.every(box => box.left >= 0 && box.right <= innerWidth) &&
                    rows.every(row => {
                        const links = [...row.querySelectorAll('a')];
                        return links.every((link, i) => {
                            const rect = link.getBoundingClientRect();
                            const label = document.createRange();
                            label.selectNodeContents(link);
                            return link.offsetTop === links[0].offsetTop &&
                                (!i || rect.left >= links[i - 1].getBoundingClientRect().right) &&
                                label.getBoundingClientRect().width <= rect.width;
                        });
                    });
            }"""), (width, route, "horizontal navigation")
            if width in [1440, 390]:
                if route in cases[:6] or route in ("/tools/texture-font-editor/", "/docs/types/vec2/"):
                    page.wait_for_timeout(110)
                    print(width, route, page.evaluate("metrics"), flush=True)
                    page.screenshot(path=out / f"{width}-{slug(route) or 'home'}.png", full_page=True)
                if os.getenv("AXE") and (route in cases[:12] or route.startswith(("/tools/", "/docs/types/"))):
                    page.add_script_tag(path=os.environ["AXE"])
                    errors = page.evaluate(
                        """async () => (await axe.run({runOnly:{type:'tag',values:['wcag2a','wcag2aa','wcag21a','wcag21aa','wcag22aa']}})).violations.map(v=>[v.id,v.nodes[0].target,v.nodes[0].failureSummary])"""
                    )
                    if errors:
                        print(width, route, errors, flush=True)
                        failures.append((width, route, "accessibility"))
    page.goto(origin + "/")
    tools_link = page.get_by_role("navigation", name="Primary").get_by_role("link", name="Tools")
    tools_link.press("Enter")
    page.wait_for_url(origin + "/tools/")
    current = page.locator(".primary-nav [aria-current]")
    assert current.inner_text() == "Tools"
    profiler = page.get_by_role("navigation", name="Tools sections").get_by_role("link", name="Profiler")
    profiler.press("Tab")
    focused = page.locator(":focus")
    assert focused.inner_text() == "Formatter"
    assert focused.evaluate("""link => {
        const r = link.getBoundingClientRect();
        const nav = link.closest('nav').getBoundingClientRect();
        return r.left >= nav.left && r.right <= nav.right;
    }"""), "keyboard focus is clipped by the tools row"
    page.keyboard.press("Enter")
    page.wait_for_url(origin + "/tools/formatter/")
    assert page.locator(".context-nav [aria-current=page]").inner_text() == "Formatter"
    page.get_by_role("navigation", name="Primary").get_by_role("link", name="Docs").click()
    page.locator(".contents > summary").click()
    page.locator("summary").filter(has_text="Language").first.click()
    page.get_by_role("link", name="Programs and bindings", exact=True).first.click()
    page.locator(".contents > summary").click()
    assert page.locator(".contents .selected").is_visible()
    page.set_viewport_size({"width": 1280, "height": 800})
    page.goto(origin + "/docs/")
    page.locator(".copy").first.click()
    assert "blit new" in page.evaluate("navigator.clipboard.readText()")
    page.locator(f'.edition-links a[href="{DOC}"]').click()
    page.wait_for_url(origin + DOC, wait_until="load")
    if VERSION == "next":
        page.goto(origin + DOC + "interfaces/fonts-and-text/")
        assert page.get_by_text("Development documentation for the unreleased SDK.", exact=False).is_visible()
        assert page.get_by_role("heading", name="Fonts and text", exact=True).first.is_visible()
        response = page.goto(origin + f"/docs/{PUBLISHED_VERSION}/")
        assert response.ok
        page.goto(origin + DOC)
    for term, want in [
        ("math.clamp", LIB + "math/#clamp"),
        ("convert", LIB + "core/#convert"),
        ("array sort", LIB + "array/#sort"),
        ("free memory", LIB + "core/#free"),
        ("load a map", LIB + "tilemap/#load"),
        ("mode 7", LIB + "blit/#mode7"),
        ("publishing profiles", DOC + "publishing/build-a-game/#publishing-profiles"),
        ("BL5001", DOC + "tools/diagnostics/#bl5001"),
    ]:
        page.keyboard.press("/")
        page.locator("dialog input").fill(term)
        page.locator(".results a").first.wait_for()
        page.keyboard.press("ArrowDown")
        page.keyboard.press("Enter")
        page.wait_for_url(origin + want)
        page.goto(origin + "/docs/")
    page.goto(origin + LIB + "draw/")
    page.keyboard.press("Control+k")
    page.locator("dialog input").fill("draw")
    page.locator(".results a").first.wait_for()
    assert page.locator(".results a").first.get_attribute("href") == LIB + "draw/"
    page.locator("dialog input").fill("draw.clear")
    page.keyboard.press("Enter")
    page.wait_for_url(origin + LIB + "draw/#clear")
    page.locator('.onpage a[href="#clear"][aria-current]').wait_for()
    assert page.locator(".listing img, pre img").count() == 0
    page.locator('a[href="#rect"]').first.click()
    page.locator('.onpage a[href="#rect"][aria-current]').wait_for()
    page.set_viewport_size({"width": 320, "height": 900})
    assert page.locator(".scroll").evaluate_all(
        "tables => tables.length && tables.every(t => t.getBoundingClientRect().right <= innerWidth)"
    )
    page.locator(".library .find").click()
    assert page.locator("dialog input:focus").count() == 1
    page.keyboard.press("Escape")
    page.set_viewport_size({"width": 1440, "height": 900})
    page.goto(origin + "/tools/texture-font-editor/")
    assert page.get_by_role("heading", name="Texture Font Editor", exact=True).is_visible()
    assert "fontedit assets/fonts/alphabet.texturefont" in page.locator("main").inner_text()
    assert page.locator('img[src$="/texture-font-editor.webp"]').evaluate("img => img.complete && img.naturalWidth")
    page.get_by_role("link", name="Download the SDK").click()
    page.wait_for_url(origin + "/downloads/")
    basic = browser.new_page(java_script_enabled=False)
    basic.goto(origin + "/")
    basic.locator(".hero").get_by_role("link", name="Get Started", exact=True).click()
    assert basic.locator(".chapter").is_visible()
    basic.locator(".contents > summary").click()
    basic.locator(".contents summary").filter(has_text="Graphics").first.click()
    basic.locator(".contents a").filter(has_text="Canvases").first.click()
    assert basic.url.endswith("graphics/canvases/")
    # A cold mobile load must start with the same rail geometry before and after JS.
    for tab in (page, basic):
        tab.set_viewport_size({"width": 390, "height": 900})
    for route in ("/docs/", "/stdlib/"):
        offsets = []
        for tab in (basic, page):
            tab.goto(origin + route)
            tab.evaluate("document.fonts.ready")
            assert tab.locator(".manual > details[open]").count() == 0
            offsets.append(tab.locator(".chapter").bounding_box()["y"])
            tab.locator(".onpage > summary").click()
            assert tab.locator(".onpage nav").is_visible()
        assert abs(offsets[0] - offsets[1]) < 1, (route, offsets)
    browser.close()
server.shutdown()
print("Browser checks", failures or "passed")
assert not failures
