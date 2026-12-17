#!/usr/bin/env python3
"""Build the DeluQ GitHub Pages site into a folder (default _site).

The landing page (site/index.html) is hand-built and copied as it is. The manual and the
developer notes are rendered from the repo's markdown at build time, so the site never drifts
from them:

- docs/manual.md          -> manual/index.html
- README.md, its "## Development" section -> develop/index.html

Links between the pages are rewritten to the site's own pages; other repo-relative links go to
the file on GitHub. The build fails on a link to an anchor that does not exist, on its own page
or on another of the site's pages.

Needs markdown-it-py (pinned in site/requirements.txt). Run from anywhere:
    python3 site/build.py [out_dir]
"""

import html
import posixpath
import re
import shutil
import sys
from pathlib import Path

from markdown_it import MarkdownIt

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site"
REPO_URL = "https://github.com/ericdahl-dev/DeluQ"

# Repo files that are pages on this site: path -> page folder.
PAGES = {
    "docs/manual.md": "manual",
    "README.md": "develop",
}


def slugify(text, seen):
    """GitHub's heading anchors: lowercase, punctuation dropped, spaces to hyphens, -1, -2 on repeats."""
    slug = re.sub(r"[^\w\- ]", "", text.strip().lower()).replace(" ", "-")
    base, n = slug, 1
    while slug in seen:
        slug = f"{base}-{n}"
        n += 1
    seen.add(slug)
    return slug


def rewrite_href(href, src, page):
    """A link in src (a repo path) as it should read on page (a site folder)."""
    if re.match(r"^[a-z][a-z0-9+.-]*:", href, re.I) or href.startswith("#"):
        return href
    path, _, frag = href.partition("#")
    target = posixpath.normpath(posixpath.join(posixpath.dirname(src), path))
    frag = "#" + frag if frag else ""
    if target in PAGES:
        if PAGES[target] == page:
            return frag or "./"
        return f"../{PAGES[target]}/{frag}"
    kind = "tree" if (ROOT / target).is_dir() else "blob"
    return f"{REPO_URL}/{kind}/master/{target}{frag}"


def render(markdown_text, src, page, shift=0):
    """Render markdown. Returns (title, toc entries, html). shift raises every heading level by that much."""
    md = MarkdownIt("commonmark", {"html": False}).enable("table")
    tokens = md.parse(markdown_text)
    seen, toc, title = set(), [], None
    for i, tok in enumerate(tokens):
        if tok.type in ("heading_open", "heading_close"):
            level = max(1, int(tok.tag[1]) - shift)
            tok.tag = f"h{level}"
            if tok.type == "heading_open":
                text = "".join(
                    c.content for c in tokens[i + 1].children if c.type in ("text", "code_inline")
                )
                slug = slugify(text, seen)
                tok.attrSet("id", slug)
                if level == 1 and title is None:
                    title = text
                elif level in (2, 3):
                    toc.append((level, slug, text))
        if tok.type == "inline" and tok.children:
            for child in tok.children:
                if child.type == "link_open":
                    child.attrSet("href", rewrite_href(child.attrGet("href"), src, page))
                if child.type == "image":
                    child.attrSet("src", rewrite_href(child.attrGet("src"), src, page))
    body = md.renderer.render(tokens, md.options, {})
    body = body.replace("<table>", '<div class="table-wrap"><table>').replace("</table>", "</table></div>")
    return title, toc, body


def toc_html(toc):
    out, open_sub = ["<ol>"], False
    for level, slug, text in toc:
        if level == 3 and not open_sub:
            out[-1] = out[-1].removesuffix("</li>")
            out.append("<ol>")
            open_sub = True
        elif level == 2 and open_sub:
            out.append("</ol></li>")
            open_sub = False
        out.append(f'<li><a href="#{slug}">{html.escape(text)}</a></li>')
    if open_sub:
        out.append("</ol></li>")
    out.append("</ol>")
    return "\n".join(out)


def check_anchors(page_html, name):
    ids = set(re.findall(r'\sid="([^"]+)"', page_html))
    missing = sorted({a for a in re.findall(r'href="#([^"]+)"', page_html) if a not in ids})
    if missing:
        sys.exit(f"{name}: links to missing anchors: {', '.join(missing)}")


def write_page(out, page, title, description, toc, body, src, nav_current):
    template = (SITE / "page.html").read_text()
    text = (
        template.replace("{{title}}", html.escape(title))
        .replace("{{description}}", html.escape(description))
        .replace("{{toc}}", toc_html(toc))
        .replace("{{content}}", body)
        .replace("{{source_url}}", f"{REPO_URL}/blob/master/{src}")
        .replace("{{source}}", src)
        .replace(f'data-nav="{nav_current}"', 'aria-current="page"')
    )
    text = re.sub(r'\sdata-nav="[^"]*"', "", text)
    check_anchors(text, f"{page}/index.html")
    (out / page).mkdir(parents=True, exist_ok=True)
    (out / page / "index.html").write_text(text)
    return text


def check_cross_links(page_html, name, pages):
    """Links into another built page (manual/#x, ../manual/#x) must name an id that page has."""
    bad = []
    for folder, target_html in pages.items():
        ids = set(re.findall(r'\sid="([^"]+)"', target_html))
        for frag in re.findall(rf'href="(?:\.\./)?{folder}/#([^"]+)"', page_html):
            if frag not in ids:
                bad.append(f"{folder}/#{frag}")
    if bad:
        sys.exit(f"{name}: links to missing anchors: {', '.join(sorted(set(bad)))}")


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "_site").resolve()
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    for name in ("index.html", "home.css", "style.css", "site.js"):
        shutil.copy2(SITE / name, out / name)
    shutil.copytree(SITE / "assets", out / "assets")
    (out / ".nojekyll").write_text("")
    check_anchors((SITE / "index.html").read_text(), "index.html")

    manual = (ROOT / "docs/manual.md").read_text()
    # The manual's own contents list: the page's sidebar takes its place.
    manual = re.sub(r"^## Contents\n.*?(?=^## )", "", manual, count=1, flags=re.M | re.S)
    title, toc, body = render(manual, "docs/manual.md", "manual")
    built = {}
    built["manual"] = write_page(out, "manual", title or "DeluQ user manual",
               "The DeluQ user manual: what to plug in, what each Push 2 control does, and what the HDMI screen shows.",
               toc, body, "docs/manual.md", "manual")

    readme = (ROOT / "README.md").read_text()
    m = re.search(r"^## Development\s*$", readme, re.M)
    if not m:
        sys.exit("README.md: no '## Development' heading")
    rest = readme[m.end():]
    end = re.search(r"^## ", rest, re.M)
    dev = "# DeluQ developer notes\n\n" + (rest[: end.start()] if end else rest)
    title, toc, body = render(dev, "README.md", "develop", shift=1)
    built["develop"] = write_page(out, "develop", title,
               "DeluQ developer notes: the repo's layout, builds, the HDMI kiosk, CI, the nightly upstream sync and the engine patches.",
               toc, body, "README.md", "develop")

    check_cross_links((SITE / "index.html").read_text(), "index.html", built)
    for page, text in built.items():
        check_cross_links(text, f"{page}/index.html", built)

    print(f"built {out}")


if __name__ == "__main__":
    main()
