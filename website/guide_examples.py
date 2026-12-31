"""Pair the Docs walkthroughs with their matching SDK reference sections."""

import re
from itertools import groupby

from lxml import html
from ui import DATA, md, slug


def load_examples():
    examples = {}
    for path in sorted((DATA / "guides").glob("*.md")):
        for entry in re.split(r"^## ", path.read_text(), flags=re.MULTILINE):
            if not entry.strip():
                continue
            key, body = entry.split("\n", 1)
            if key in examples:
                raise ValueError(f"Duplicate walkthrough in {path}: {key}")
            examples[key] = body.strip()
    return examples


def illustrate(title, body, examples):
    """Keep section anchors and code visible. Fold long technical notes after examples."""
    article = html.fragment_fromstring(body, create_parent="article")
    groups = [(title, [])]
    for node in list(article):
        if node.tag in ("h2", "h3", "h4"):
            groups.append((title + " / " + node.text_content().strip(), []))
        groups[-1][1].append(node)
        article.remove(node)

    for key, nodes in groups:
        if key != title:
            heading = nodes.pop(0)
            article.append(heading)
        guide = examples.pop(key, None)
        if guide:
            tasks = html.fragment_fromstring(md(guide), create_parent="div")
            for task in tasks:
                if key != title and heading.tag == "h3" and task.tag == "h3":
                    task.tag = "h4"
                article.append(task)
        # A final task heading introduces the original reference content.
        show_intro = guide and article[-1].tag in ("h3", "h4")
        add_reference(article, nodes, key.split(" / ")[-1], bool(show_intro))
    return "".join(html.tostring(el, encoding="unicode") for el in article)


def add_reference(article, nodes, section, show_intro):
    """Collapse only consecutive reference notes. Keep headings and listings in the flow."""

    def is_note(node):
        return node.tag in {"p", "ul", "ol", "table", "blockquote"} and not node.get("id")

    reference_count = 0
    for prose, group in groupby(nodes, is_note):
        items = list(group)
        if not prose:
            article.extend(items)
            show_intro = False
            continue
        last = items[-1] is nodes[-1]
        words = sum(len(n.text_content().split()) for n in items)
        if show_intro or words <= (100 if last else 150):
            article.extend(items)
            continue
        details = html.Element("details", {"class": "uses ruled"})
        summary = html.Element("summary")
        summary.text = section + (" reference" if last else " details")
        details.append(summary)
        reference_count += 1
        anchor = "reference-" + slug(section)
        if reference_count > 1:
            anchor += f"-{reference_count}"
        notes = html.Element("div", {"class": "reading", "id": anchor, "data-reference": summary.text})
        notes.extend(items)
        details.append(notes)
        article.append(details)
