#!/usr/bin/env python3
"""Builds the website into site/dist, for GitHub Pages.

    pip install -r site/requirements.txt
    python3 site/build.py
    python3 -m http.server -d site/dist

Pages are Markdown, and the reference is docs/protocol.md itself. Each of them is also
published as Markdown, with llms.txt as the list, for programs that read the site.
"""

import html
import re
import shutil
from pathlib import Path

from markdown_it import MarkdownIt

SITE = Path(__file__).resolve().parent
DOCS = SITE.parent / "docs"
DIST = SITE / "dist"
URL = "https://revvia.github.io/can-bridge/"
SOURCE = "https://github.com/Revvia/can-bridge/blob/master/"

# File name without the ending, where it comes from, name in the menu, description
PAGES = [
    (
        "index",
        SITE / "pages/index.html",
        "Overview",
        "An open-source CAN bus adapter with Bluetooth and USB that you build from two parts "
        "without soldering, for about $15 to $19.",
    ),
    (
        "build",
        SITE / "pages/build.md",
        "Build",
        "The parts, installing the firmware, putting it together and connecting it to a CAN bus.",
    ),
    (
        "use",
        SITE / "pages/use.md",
        "Use",
        "Pairing, recording and sending over Bluetooth and USB, with python-can, SavvyCAN, "
        "slcand or Revvia, and what the light and the button mean.",
    ),
    (
        "program",
        SITE / "pages/program.md",
        "Write software",
        "How to write a program for it, with tested examples for Python and Web Bluetooth.",
    ),
    (
        "protocol",
        DOCS / "protocol.md",
        "Protocol",
        "Every command, answer and byte: slcan, Bluetooth, USB, status and frames.",
    ),
]


def read_markdown(path):
    """Returns the text with the examples in it, and with links that work on the website."""
    text = re.sub(
        r"^\{\{example (\S+) (\w+)\}\}$",
        lambda match: (
            f"```{match[2]}\n{(SITE / 'examples' / match[1]).read_text().rstrip()}\n```"
        ),
        path.read_text(),
        flags=re.MULTILINE,
    )

    if path.parent != DOCS:
        return text

    # What isn't on the website is on GitHub.
    def absolute(match):
        target = (DOCS / match[1]).resolve().relative_to(SITE.parent)

        return f"]({SOURCE}{target}{match[2] or ''})"

    return re.sub(r"\]\((?!https?:|#)([^)#\s]+)(#[^)\s]*)?\)", absolute, text)


def slug(title):
    """The same as on GitHub, because docs/ has links to it"""
    return re.sub(r"[^\w\- ]", "", title.lower()).replace(" ", "-")


def render(text):
    """Returns the HTML, and the headings of the second level as anchor and title."""
    markdown = MarkdownIt("commonmark", {"html": True}).enable("table")
    tokens = markdown.parse(text)
    headings = []
    used = set()
    title = ""

    for token, inline in zip(tokens, tokens[1:]):
        if token.type == "heading_open":
            title = "".join(
                part.content for part in inline.children if part.type in ("text", "code_inline")
            )
            anchor = slug(title)

            if anchor in used:
                raise ValueError(f"Two headings have the anchor {anchor}")

            used.add(anchor)
            token.attrSet("id", anchor)

            if token.tag == "h2":
                headings.append((anchor, title))

        elif token.type == "table_open":
            token.attrSet("aria-label", title)

        for part in inline.children or []:
            if part.type == "link_open":
                part.attrSet("href", re.sub(r"^(\w+)\.md\b", r"\1.html", part.attrGet("href")))

    body = markdown.renderer.render(tokens, markdown.options, {})
    # Wide tables scroll by themselves on a phone. Their headings are often empty here.
    body = re.sub(
        r"<table( aria-label=.*?)>", r'<div class="scroll" tabindex="0" role="region"\1><table>', body
    )
    body = body.replace("</table>", "</table></div>")
    body = re.sub(r"<thead>\s*<tr>(\s*<th></th>)+\s*</tr>\s*</thead>", "", body)

    return body, headings


def page(name, path, description):
    template = (SITE / "template.html").read_text()
    is_article = path.suffix == ".md"
    title = "Revvia CAN Bridge"

    if is_article:
        text = read_markdown(path)
        (DIST / f"{name}.md").write_text(text)
        body, headings = render(text)
        title = re.search(r"^# (.+)$", text, re.MULTILINE)[1] + " – " + title
        contents = "".join(
            f'<li><a href="#{anchor}">{html.escape(heading)}</a></li>'
            for anchor, heading in headings
        )
        body = (
            f'<nav class="contents" aria-label="On this page"><ul>{contents}</ul>'
            f'<a class="raw" href="{name}.md">This page as Markdown</a></nav>'
            f"<article>{body}</article>"
        )
    else:
        body = path.read_text()

    menu = "".join(
        f'<a href="{"./" if other == "index" else other + ".html"}"'
        f'{" aria-current=page" if other == name else ""}>{label}</a>'
        for other, _, label, _ in PAGES
    )
    values = {
        "title": html.escape(title),
        "description": html.escape(description),
        "url": URL + ("" if name == "index" else f"{name}.html"),
        "site": URL,
        "menu": menu,
        "class": "article" if is_article else "overview",
        "body": body,
    }

    return re.sub(r"\{\{(\w+)\}\}", lambda match: values[match[1]], template)


def main():
    shutil.rmtree(DIST, ignore_errors=True)
    shutil.copytree(SITE / "static", DIST)
    shutil.copytree(SITE / "examples", DIST / "examples")

    for name, path, _, description in PAGES:
        (DIST / f"{name}.html").write_text(page(name, path, description))

    summary = (SITE / "pages/llms.txt").read_text()
    articles = [entry for entry in PAGES if entry[1].suffix == ".md"]
    links = "".join(
        f"- [{label}]({URL}{name}.md): {description}\n"
        for name, _, label, description in articles
    )
    summary = summary.replace("{{pages}}", links.rstrip())
    (DIST / "llms.txt").write_text(summary)
    everything = [summary] + [(DIST / f"{name}.md").read_text() for name, *_ in articles]
    (DIST / "llms-full.txt").write_text("\n\n---\n\n".join(everything))


if __name__ == "__main__":
    main()
