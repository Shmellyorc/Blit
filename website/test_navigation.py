"""Exercise the real Standard Library and practical guide navigation in Chromium."""

import argparse
import os
from pathlib import Path
from urllib.parse import urlsplit

from playwright.sync_api import sync_playwright

from manual import LIB_GROUPS, PRACTICAL_INDEX
from ui import CATALOG, DOC, LIB, slug


def in_view(locator):
    return locator.evaluate("""el => {
        const rect = el.getBoundingClientRect();
        const panel = el.closest('.contents');
        const bounds = panel ? panel.getBoundingClientRect() : null;
        const x = rect.left + rect.width / 2, y = rect.top + rect.height / 2;
        return rect.width > 0 && rect.height > 0 && y >= 0 && y < innerHeight &&
            x >= 0 && x < innerWidth && (!bounds || (y >= bounds.top && y < bounds.bottom)) &&
            el.contains(document.elementFromPoint(x, y));
    }""")


def check_task(page, href, title):
    anchor = urlsplit(href).fragment
    heading = page.locator(f'.chapter [id="{anchor}"]')
    heading.scroll_into_view_if_needed()
    assert in_view(heading), (href, title)
    assert heading.inner_text() == title
    assert heading.evaluate("""heading => {
        let explanation = false, listing = false;
        for (let block = heading.nextElementSibling; block && !/^H[234]$/.test(block.tagName);
                block = block.nextElementSibling) {
            if (block.tagName === 'P' && block.innerText.trim()) explanation = true;
            if (block.classList.contains('listing') && block.querySelector('pre code')?.innerText.trim())
                listing = true;
        }
        return explanation && listing;
    }"""), (href, title, "guide task must include visible prose and a listing")


def check_outline_follow(page, origin, captures=None):
    page.set_viewport_size({"width": 1440, "height": 600})
    for route, anchor, name in (
        ("/stdlib/", "wrap", "stdlib"),
        (DOC, "build-publish", "guides"),
    ):
        page.goto(origin + route)
        page.evaluate("document.fonts.ready")
        panel = page.locator(".onpage")
        assert panel.evaluate("el => el.scrollHeight > el.clientHeight")
        assert panel.locator(".tip").count() == 1 or route == DOC
        assert panel.locator(".related").count() == 1
        first = panel.locator("nav a").first.get_attribute("href")
        # Scroll the article using the wheel, without touching the outline.
        page.mouse.move(314, 250)
        distance = page.locator(f'[id="{anchor}"]').bounding_box()["y"] - 100
        page.mouse.wheel(0, distance)
        active = panel.locator(f'nav a[href="#{anchor}"][aria-current]')
        active.wait_for()
        assert panel.evaluate("el => el.scrollTop > 0"), route
        assert active.evaluate("""link => {
            const item = link.getBoundingClientRect();
            const panel = link.closest('.onpage');
            const bounds = panel.getBoundingClientRect();
            return item.top >= Math.max(0, bounds.top) - 1
                && item.bottom <= Math.min(innerHeight, bounds.top + panel.clientHeight) + 1;
        }"""), route
        if captures:
            page.screenshot(path=captures / f"outline-{name}-down.png")
        page.mouse.wheel(0, -page.evaluate("scrollY"))
        panel.locator(f'nav a[href="{first}"][aria-current]').wait_for()
        assert panel.evaluate("el => el.scrollTop === 0"), route
        if captures:
            page.screenshot(path=captures / f"outline-{name}-up.png")
    print("Outline followed page scrolling down and up on Stdlib and Guides", flush=True)


def check_library_navigation(page, origin, captures=None):
    check_outline_follow(page, origin, captures)
    inventory = {row[0] for row in CATALOG}
    targets = {}
    for width in (1440, 1024, 390):
        page.set_viewport_size({"width": width, "height": 900})
        page.goto(origin + LIB)
        page.evaluate("sessionStorage.clear()")
        page.reload()
        page.evaluate("document.fonts.ready")
        sidebar = page.locator(".contents")
        if width == 390:
            sidebar.locator(":scope > summary").click()
        # The categories must be the first module navigation, and their headings
        # must actually appear in the first desktop viewport at normal zoom.
        groups = sidebar.locator("nav > details[data-group]")
        assert groups.count() == len(LIB_GROUPS)
        assert not sidebar.locator(f'nav > a[href^="{LIB}"]:not([href="{LIB}"])').count()
        if width == 1440:
            assert all(in_view(group.locator(":scope > summary")) for group in groups.all())
        if captures:
            page.screenshot(path=captures / f"stdlib-categories-{width}.png")
        visited = set()
        for group, (_, names) in LIB_GROUPS.items():
            for index, module in enumerate(names.split()):
                if width == 1024 and index != 0:
                    continue
                page.evaluate("sessionStorage.clear()")
                page.goto(origin + LIB)
                sidebar = page.locator(".contents")
                if width == 390:
                    sidebar.locator(":scope > summary").click()
                details = sidebar.locator(f'details[data-group="/stdlib/{slug(group)}"]')
                summary = details.locator(":scope > summary")
                summary.scroll_into_view_if_needed()
                assert in_view(summary), (width, group)
                if not details.evaluate("el => el.open"):
                    summary.click()
                assert details.evaluate("el => el.open")
                assert details.locator(":scope > a").all_text_contents() == names.split()
                if captures and width == 1440 and index == 0:
                    # Use a real page scroll to reveal the full expanded sidebar.
                    page.mouse.move(650, 550)
                    page.mouse.wheel(0, 410)
                    page.wait_for_timeout(200)
                    details.locator(":scope > a").last.scroll_into_view_if_needed()
                    assert in_view(summary)
                    assert all(in_view(link) for link in details.locator(":scope > a").all())
                    page.screenshot(path=captures / f"stdlib-expanded-{slug(group)}.png")
                item = details.get_by_role("link", name=module, exact=True)
                item.scroll_into_view_if_needed()
                assert in_view(item), (width, group, module)
                item.click()
                page.wait_for_url(origin + LIB + module + "/")
                assert page.locator(".chapter-title").inner_text() == module
                assert page.locator(
                    ".library .chapter article td:first-child code, .library .entry th:nth-child(2)"
                ).evaluate_all(
                    """names => names.every(name => {
                        const range = document.createRange();
                        range.selectNodeContents(name);
                        return new Set([...range.getClientRects()].map(rect => Math.round(rect.top))).size === 1;
                    })"""
                ), (width, module, "API name or Type heading split across lines")
                if width == 390:
                    page.locator(".contents > summary").click()
                active = page.locator(".contents .selected")
                assert active.inner_text() == module
                active.scroll_into_view_if_needed()
                assert in_view(active), (width, "active", module)
                guide_links = page.locator(".module-guides a")
                assert guide_links.count() > 0
                if width == 1440:
                    targets[module] = guide_links.evaluate_all(
                        "links => links.map(a => [a.getAttribute('href'), a.textContent])"
                    )
                guide = guide_links.first
                href = guide.get_attribute("href")
                title = guide.inner_text()
                guide.scroll_into_view_if_needed()
                assert in_view(guide), (width, module, href)
                guide.click()
                page.wait_for_url(origin + href)
                check_task(page, href, title)
                visited.add(module)
        expected = inventory if width != 1024 else {names.split()[0] for _, names in LIB_GROUPS.values()}
        assert visited == expected
        print(f"{width}px: interacted with {len(visited)} module links and their practical guides", flush=True)

    # Start from the actual Guides sidebar, then follow every listed task link.
    page.set_viewport_size({"width": 1440, "height": 900})
    page.goto(origin + "/docs/")
    page.evaluate("sessionStorage.clear()")
    page.reload()
    entry = page.locator(".contents").get_by_role("link", name="Practical guides by module")
    assert in_view(entry)
    if captures:
        page.screenshot(path=captures / "guides-sidebar.png")
    entry.click()
    page.wait_for_url(origin + PRACTICAL_INDEX)
    index = page.locator(".guide-coverage tbody tr")
    assert index.count() == len(inventory)
    if captures:
        page.screenshot(path=captures / "guides-module-directory.png")
    for module, tasks in targets.items():
        page.goto(origin + PRACTICAL_INDEX)
        row = index.filter(has=page.locator(f'a[href="{LIB + module}/"]'))
        assert row.count() == 1
        assert row.locator("td:nth-child(2) a").evaluate_all(
            "links => links.map(a => [a.getAttribute('href'), a.textContent])"
        ) == tasks
        for href, title in tasks:
            page.goto(origin + PRACTICAL_INDEX)
            guide = row.get_by_role("link", name=title, exact=True)
            guide.scroll_into_view_if_needed()
            assert in_view(guide), (module, title)
            guide.click()
            page.wait_for_url(origin + href)
            check_task(page, href, title)
    page.goto(origin + DOC)
    page.evaluate("sessionStorage.clear()")
    page.reload()
    group = page.locator('.contents details[data-group="/docs/core-libraries"]')
    summary = group.locator(":scope > summary")
    summary.scroll_into_view_if_needed()
    if not group.evaluate("el => el.open"):
        summary.click()
    chapter = group.get_by_role("link", name="Random", exact=True)
    chapter.scroll_into_view_if_needed()
    assert in_view(chapter)
    if captures:
        page.screenshot(path=captures / "guides-expanded-core-libraries.png")
    chapter.click()
    page.wait_for_url(origin + DOC + "libraries/random/")
    assert page.locator(".contents .selected").inner_text() == "Random"
    if captures:
        page.locator("#isolate-level-generation").scroll_into_view_if_needed()
        page.screenshot(path=captures / "guides-random-worked-task.png")
    print(f"Guides sidebar and directory: {len(targets)} modules, "
          f"{sum(map(len, targets.values()))} task links clicked", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("origin")
    parser.add_argument("--captures", type=Path)
    args = parser.parse_args()
    if args.captures:
        args.captures.mkdir(parents=True, exist_ok=True)
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(executable_path=os.getenv("CHROMIUM"))
        page = browser.new_page()
        check_library_navigation(page, args.origin.rstrip("/"), args.captures)
        browser.close()
