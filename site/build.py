#!/usr/bin/env python3
"""Build the DeluQ GitHub Pages site into a folder (default _site).

The landing page (site/index.html) is hand-built, but its roadmap is not: the build reads the
manual's "## Coming" list (groups as ### headings, items as bullets with a bold lead) and puts it
in place of the page's <!-- roadmap --> marker, with the Dex task IDs left out. The manual and the
developer notes are rendered from the repo's markdown at build time, so the site never drifts
from them:

- docs/manual.md          -> manual/index.html
- README.md, its "## Development" section -> develop/index.html
- docs/manual.md, its "## Coming" list -> the landing page's roadmap

The roadmap's parser has its tests in site/build_test.py (python3 site/build_test.py).

Links between the pages are rewritten to the site's own pages; other repo-relative links go to
the file on GitHub. The build fails on a link to an anchor that does not exist, on its own page
or on another of the site's pages.

Needs markdown-it-py (pinned in site/requirements.txt). Run from anywhere:
    python3 site/build.py [out_dir]
"""

import html
import itertools
import posixpath
import re
import shutil
import sys
from pathlib import Path

from markdown_it import MarkdownIt

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site"
REPO_URL = "https://github.com/ericdahl-dev/DeluQ"
SITE_URL = "https://ericdahl-dev.github.io/DeluQ/"
UNOFFICIAL = ("DeluQ is an unofficial project. It is not affiliated with or endorsed by Synthstrom Audible or "
              "Ableton, nor by Arduino or Audient.")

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


def fill_template(page, title, description, toc, body, src, nav_current, head_title, alternate=""):
    """site/page.html filled in for one page; head_title is the <title>, title the page's own heading."""
    template = (SITE / "page.html").read_text()
    text = (
        template.replace("{{head_title}}", html.escape(head_title or title))
        .replace("{{title}}", html.escape(title))
        .replace("{{url}}", f"{SITE_URL}{page}/")
        .replace("{{alternate}}", alternate)
        .replace("{{description}}", html.escape(description))
        .replace("{{toc}}", toc_html(toc))
        .replace("{{content}}", body)
        .replace("{{source_url}}", f"{REPO_URL}/blob/master/{src}")
        .replace("{{source}}", src)
        .replace(f'data-nav="{nav_current}"', 'aria-current="page"')
    )
    return re.sub(r'\sdata-nav="[^"]*"', "", text)


def write_page(out, page, title, description, toc, body, src, nav_current, head_title, alternate=""):
    text = fill_template(page, title, description, toc, body, src, nav_current, head_title, alternate)
    check_anchors(text, f"{page}/index.html")
    (out / page).mkdir(parents=True, exist_ok=True)
    (out / page / "index.html").write_text(text)
    return text


def absolute(href, page):
    """A link as rewrite_href() gives it for page, made absolute, for a file read on its own."""
    if href.startswith("#"):
        return f"{SITE_URL}{page}/{href}"
    if href.startswith("./"):
        return f"{SITE_URL}{page}/{href[2:]}"
    if href.startswith("../"):
        return SITE_URL + href[3:]
    return href


MD_LINK = re.compile(r"(!?\[[^\]]*\]\()([^)\s]+)(\))")


def manual_markdown(text):
    """docs/manual.md as the site serves it raw (manual.md): every link absolute, so it reads on its own."""
    return MD_LINK.sub(
        lambda m: m.group(1) + absolute(rewrite_href(m.group(2), "docs/manual.md", "manual"), "manual") + m.group(3),
        text)


def llms_txt(manual_text, toc):
    """llms.txt: the manual's first paragraph as the summary, the unofficial note, and links to the pages and the
    manual's sections, all from the manual, so it never drifts."""
    paragraphs = [p.strip() for p in re.split(r"\n\s*\n", manual_text) if p.strip()]
    first = next(p for p in paragraphs if not p.startswith(("#", ">", "|", "-", "1.")))
    summary = " ".join(re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", first).split())
    lines = [
        "# DeluQ", "", f"> {summary}", "", UNOFFICIAL, "",
        "## Docs", "",
        f"- [User manual, Markdown]({SITE_URL}manual.md): what to plug in, what each Push 2 control does, and what "
        "the HDMI screen shows",
        f"- [User manual]({SITE_URL}manual/)",
        f"- [Developer notes]({SITE_URL}develop/)",
        f"- [Source on GitHub]({REPO_URL})", "",
        "## Manual sections", "",
    ]
    lines += [f"- [{text}]({SITE_URL}manual/#{slug})" for level, slug, text in toc if level == 2 and slug != "contents"]
    return "\n".join(lines) + "\n"


def sitemap_xml(pages):
    """sitemap.xml for the site's pages ("" for the home page, "manual/", ...)."""
    urls = "".join(f"  <url><loc>{html.escape(SITE_URL + p)}</loc></url>\n" for p in pages)
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n' + urls + "</urlset>\n")


ROADMAP_MARKER = "<!-- roadmap -->"
PATCH_COUNT_MARKER = "<!-- patch-count -->"
NUMBER_WORDS = "zero one two three four five six seven eight nine ten".split()


def patch_count(series_text):
    """How many engine patches deluge/patches/series lists: its lines, less blanks and # comments."""
    return sum(1 for line in series_text.splitlines() if line.strip() and not line.lstrip().startswith("#"))


def count_words(n):
    """A count as the home page's prose writes it: a word up to ten, digits above."""
    return NUMBER_WORDS[n] if 0 <= n < len(NUMBER_WORDS) else str(n)
# A Dex reference: "(Dex 0vla6e1z)", "(Dex jgxd6vmf, yl3gthpd)" or "(Dex h7kcfnoi; a note)", which keeps the note.
DEX_REF = re.compile(r"\s*\(Dex [a-z0-9]+(?:,\s*[a-z0-9]+)*(?:;\s*([^)]*))?\)")
# And one after a note, "(a note; Dex liw2iywv)", which keeps the note (it may hold a link, so it isn't matched).
DEX_AFTER_NOTE = re.compile(r";\s*Dex [a-z0-9]+(?:,\s*[a-z0-9]+)*(?=\))")


def strip_dex(text):
    """Text with its Dex references dropped (a note after a semicolon stays, in parentheses)."""
    text = DEX_REF.sub(lambda m: f" ({m.group(1).strip()})" if m.group(1) else "", text)
    return DEX_AFTER_NOTE.sub("", text).strip()


def parse_coming(manual_text):
    """The manual's "## Coming" list as [(group, [(title, description), ...]), ...].

    Groups are its ### headings; items are its "- **Title:** description" bullets, wrapped lines
    joined. The title loses its trailing ":" or ",", and a link in it is its words; the description loses its Dex references, and is
    "" when nothing but those followed the title. Raises ValueError when the section is missing, has
    no groups, has a group with no items, or has a bullet outside a group or with no bold lead.
    """
    m = re.search(r"^## Coming[ \t]*$", manual_text, re.M)
    if not m:
        raise ValueError("no '## Coming' section")
    rest = manual_text[m.end():]
    end = re.search(r"^## ", rest, re.M)
    section = rest[: end.start()] if end else rest

    groups, item = [], None

    def close_item():
        nonlocal item
        if item is not None:
            lead = re.match(r"\*\*(.+?)\*\*(.*)$", item, re.S)
            if not lead:
                raise ValueError(f"Coming item with no bold lead: {item[:60]!r}")
            title = re.sub(r"\[([^]]*)\]\([^)]*\)", r"\1", lead.group(1)).strip().rstrip(":,").strip()
            desc = strip_dex(lead.group(2)).lstrip(":,").strip()
            if re.fullmatch(r"[.;:,]*", desc):
                desc = ""
            groups[-1][1].append((title, desc))
            item = None

    for line in section.splitlines():
        if line.startswith("### "):
            close_item()
            groups.append((line[4:].strip(), []))
        elif line.startswith("- "):
            close_item()
            if not groups:
                raise ValueError(f"Coming item before any ### group: {line[:60]!r}")
            item = line[2:].strip()
        elif item is not None and line.strip():
            item += " " + line.strip()
        else:
            close_item()
    close_item()
    if not groups:
        raise ValueError("'## Coming' has no ### groups")
    for name, items in groups:
        if not items:
            raise ValueError(f"Coming group {name!r} has no items")
    return groups


# An aside in parentheses, one pair of parentheses inside it allowed (a link's), but not a link's own address.
ASIDE = re.compile(r"\s*(?<!\])\((?:[^()]|\([^()]*\))*\)")


POINT_LENGTH = 68  # characters: two lines of a roadmap column on a wide screen, so the list keeps to its screen as it grows


def first_point(desc):
    """A Coming item's description as the home page shows it: its first sentence, without asides.
    The list grows with the manual and the page has two screens for it; the manual, linked above it, has the rest."""
    point = re.split(r"(?<=\.)\s+(?=[A-Z])", ASIDE.sub("", desc), maxsplit=1)[0].strip()
    if point == ".":  # the full stop of a description that was only an aside
        return ""
    if len(point) <= POINT_LENGTH:
        return point
    # After a whole word, and never inside `code` or a [link](...)
    kept = [space.start() for space in re.finditer(r"`[^`]*`|\[[^]]*\]\([^)]*\)|\s", point)
            if space.group().isspace() and space.start() <= POINT_LENGTH]
    return point[:kept[-1]].rstrip(",;:") + "…" if kept else point


DESC_LINE = 34  # about the characters a roadmap column's line holds at 1440
ROADMAP_COLUMNS = 4


def split_columns(groups, n=ROADMAP_COLUMNS):
    """Where the roadmap's groups split into its columns: the index of the first group of each column after the
    first, chosen so the tallest column is as short as it can be, then so the columns are as even as they can be.
    A group counts one line for its name and, for each item, one for its title and one for every DESC_LINE
    characters of its description (shown at 1280 and wider), so a group of long items weighs what it takes on the
    page. Groups keep the manual's order; with fewer groups than columns, each group has a column."""
    weights = [1 + sum(1 + len(desc) // DESC_LINE for _, desc in items) for _, items in groups]
    k = min(n, len(groups)) - 1
    if k <= 0:
        return []

    def heights(cuts):
        edges = (0, *cuts, len(groups))
        return [sum(weights[a:b]) for a, b in zip(edges, edges[1:])]

    best = min(itertools.combinations(range(1, len(groups)), k),
               key=lambda cuts: (max(heights(cuts)), max(heights(cuts)) - min(heights(cuts))))
    return list(best)


def roadmap_html(groups):
    """The landing page's roadmap: its groups in four equal columns, each group's name and
    count over its items. Links in an item that point into the manual go to the manual's page."""
    groups = [(name, [(title, first_point(desc)) for title, desc in items]) for name, items in groups]
    md = MarkdownIt("commonmark", {"html": False})

    def inline(text):
        tokens = md.parseInline(text)
        for tok in tokens:
            for child in tok.children or []:
                if child.type == "link_open":
                    href = child.attrGet("href")
                    href = "manual/" + href if href.startswith("#") else rewrite_href(href, "docs/manual.md", "")
                    child.attrSet("href", href.removeprefix("../"))
        return md.renderer.render(tokens, md.options, {})

    def group_html(name, items):
        later = " roadmap__group--later" if "later" in name.lower() else ""
        out = [f'<div class="roadmap__group{later}">',
               f'<div class="roadmap__name"><h3>{html.escape(name)}</h3>'
               f'<span class="roadmap__count" aria-label="{len(items)} item{"s" * (len(items) != 1)}">{len(items)}</span></div>',
               '<ul class="roadmap__items">']
        for title, desc in items:
            body = f"<strong>{html.escape(title)}</strong>"
            if desc:
                end = "" if desc.endswith((".", "!", "?", "…")) else "."
                body += f"<span>{inline(desc[0].upper() + desc[1:] + end)}</span>"
            out.append(f"<li>{body}</li>")
        out.append("</ul></div>")
        return "\n".join(out)

    edges = (0, *split_columns(groups), len(groups))
    cols = [("span-3", groups[a:b]) for a, b in zip(edges, edges[1:])]
    out = ['<div class="grid grid--top roadmap">']
    for cls, part in cols:
        out.append(f'<div class="{cls} roadmap__col">')
        out.extend(group_html(name, items) for name, items in part)
        out.append("</div>")
    out.append("</div>")
    return "\n".join(out)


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


# Home-network (RFC 1918), carrier-NAT and tailnet (100.64/10) addresses: a board's or a share's address never goes
# on the public site. Written as <board> in the manual and README (scripts/address-check.sh checks them in CI too).
PRIVATE_ADDRESS = re.compile(
    r"(?<![\d.])(?:10\.\d{1,3}|192\.168|172\.(?:1[6-9]|2\d|3[01])|100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7]))"
    r"\.\d{1,3}\.\d{1,3}(?!\.?\d)")
TEXT_SUFFIXES = {".html", ".txt", ".md", ".xml", ".css", ".js", ".json", ".svg"}


def private_addresses(text):
    """The private addresses in text, in order."""
    return [m.group(0) for m in PRIVATE_ADDRESS.finditer(text)]


def site_private_addresses(site):
    """Every private address in the built site's text files, as "path: address"."""
    found = []
    for path in sorted(site.rglob("*")):
        if path.is_file() and path.suffix in TEXT_SUFFIXES:
            rel = path.relative_to(site).as_posix()
            found += [f"{rel}: {a}" for a in private_addresses(path.read_text(errors="replace"))]
    return found


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "_site").resolve()
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    # googlee….html: Google Search Console's ownership file (Eric, 2026-12-17); it must stay at the root.
    for name in ("home.css", "style.css", "site.js", "404.html", "googlee236977f9e6a5a2b.html"):
        shutil.copy2(SITE / name, out / name)
    shutil.copytree(SITE / "assets", out / "assets")
    (out / ".nojekyll").write_text("")

    manual = (ROOT / "docs/manual.md").read_text()
    index = (SITE / "index.html").read_text()
    if index.count(ROADMAP_MARKER) != 1:
        sys.exit(f"site/index.html: needs exactly one {ROADMAP_MARKER} marker")
    try:
        groups = parse_coming(manual)
    except ValueError as e:
        sys.exit(f"docs/manual.md: {e}")
    index = index.replace(ROADMAP_MARKER, roadmap_html(groups))
    # The patch count follows the series, so the home page can't drift from it
    if index.count(PATCH_COUNT_MARKER) != 1:
        sys.exit(f"site/index.html: needs exactly one {PATCH_COUNT_MARKER} marker")
    index = index.replace(PATCH_COUNT_MARKER, count_words(patch_count((ROOT / "deluge/patches/series").read_text())))
    check_anchors(index, "index.html")
    (out / "index.html").write_text(index)

    # The manual, raw, with absolute links, for readers that take Markdown (llms.txt points at it).
    (out / "manual.md").write_text(manual_markdown(manual))
    # The manual's own contents list: the page's sidebar takes its place.
    manual = re.sub(r"^## Contents\n.*?(?=^## )", "", manual, count=1, flags=re.M | re.S)
    title, toc, body = render(manual, "docs/manual.md", "manual")
    built = {}
    built["manual"] = write_page(out, "manual", title or "DeluQ user manual",
               "How to use DeluQ, the Synthstrom Deluge firmware on an Arduino UNO Q: what to plug in, what each Ableton "
               "Push 2 control does, and what the HDMI screen shows.",
               toc, body, "docs/manual.md", "manual",
               "DeluQ manual: the Synthstrom Deluge firmware with a Push 2",
               '<link rel="alternate" type="text/markdown" href="../manual.md">')
    (out / "llms.txt").write_text(llms_txt(manual, toc))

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
               toc, body, "README.md", "develop",
               "DeluQ developer notes: the Deluge firmware on an Arduino UNO Q")
    (out / "sitemap.xml").write_text(sitemap_xml(["", "manual/", "develop/"]))

    check_cross_links(index, "index.html", built)
    for page, text in built.items():
        check_cross_links(text, f"{page}/index.html", built)

    leaks = site_private_addresses(out)
    if leaks:
        sys.exit("private network addresses in the built site (write <board> instead):\n  " + "\n  ".join(leaks))

    print(f"built {out} (roadmap: {', '.join(f'{n} {len(i)}' for n, i in groups)})")


if __name__ == "__main__":
    main()
