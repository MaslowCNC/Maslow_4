#!/usr/bin/env python3
"""Build the Maslow documentation website (docs/) locally, with a --test mode.

The live site, https://documentation.maslowcnc.com, is built by GitHub Pages
(Jekyll, see .github/workflows/deploy-docs.yml). This script builds the same
site on your own machine so changes can be reviewed before they are published.

Usage (from the repository root):

    python3 scripts/build_docs.py --test
        Builds a TEST copy into ./_site-test (or --out DIR). In the test copy:
          * every link inside the documentation site is relative, so the copy
            works the same under any sub-path (e.g. https://maslow.lang.hm/docs-test/)
            or straight from a local folder, and never jumps to the live site;
          * every page carries a prominent "TEST BUILD" banner;
          * every link that leaves the test copy is marked
            "external: domain" and asks for confirmation before opening.

    python3 scripts/build_docs.py
        Builds a normal copy into ./_site, with the same root-relative links
        the live site uses.

    python3 scripts/build_docs.py --test --serve [--port 8000]
        Builds, then serves the result at http://localhost:8000/ .

Engines:
    --engine auto    (default) use Jekyll when "jekyll" or "bundle" is on PATH,
                     otherwise use the built-in Python renderer.
    --engine jekyll  require Jekyll (runs "bundle exec jekyll build" when
                     docs/Gemfile exists, otherwise "jekyll build").
    --engine python  always use the built-in renderer (Python 3 + the
                     "markdown" package; no Ruby needed). It reproduces the
                     GitHub Pages behaviour this site relies on: kramdown-style
                     Markdown, .md links rewritten to the published .html URLs
                     (jekyll-relative-links), README.md folders published as
                     index.html (jekyll-readme-index), titles taken from the
                     first heading (jekyll-titles-from-headings) and the
                     docs/_layouts/default.html layout with the Cayman theme.

Only the Python standard library is required, plus the "markdown" package for
the Python renderer (pip install markdown).
"""

import argparse
import html
import os
import posixpath
import re
import shutil
import subprocess
import sys
import tempfile
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit, urlunsplit

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent
VENDORED_CSS = SCRIPT_DIR / "docs_build_assets" / "cayman-style.css"

SITE_HOSTS = {"documentation.maslowcnc.com"}
GITHUB_REPO = "MaslowCNC/Maslow_4"
GITHUB_OWNER = "MaslowCNC"

# Files/directories Jekyll does not publish (docs/_config.yml "exclude", plus
# Jekyll's own special folders).
EXCLUDED_NAMES = {"_config.yml", "_layouts", "_includes", "_site", "Gemfile",
                  "Gemfile.lock", "vendor", ".jekyll-cache", ".sass-cache",
                  ".git", ".DS_Store"}


# --------------------------------------------------------------------------
# Small helpers
# --------------------------------------------------------------------------

def warn(msg):
    print("warning: " + msg, file=sys.stderr)


def read_text(path):
    return Path(path).read_text(encoding="utf-8")


def split_front_matter(text):
    """Return (dict, body). Only simple 'key: value' front matter is parsed."""
    meta = {}
    if text.startswith("---"):
        m = re.match(r"^---[ \t]*\r?\n(?:(.*?)\r?\n)?---[ \t]*(?:\r?\n|$)", text, re.S)
        if m:
            for line in (m.group(1) or "").splitlines():
                if ":" in line and not line.lstrip().startswith("#"):
                    k, v = line.split(":", 1)
                    meta[k.strip()] = v.strip().strip('"').strip("'")
            return meta, text[m.end():]
    return meta, text


def url_quote_path(path):
    return quote(path, safe="/-_.~!$&'()*+,;=:@%")


# --------------------------------------------------------------------------
# Site model: which source file becomes which output URL
# --------------------------------------------------------------------------

class Site:
    def __init__(self, docs_dir):
        self.docs = Path(docs_dir)
        self.config, _ = split_front_matter("")
        cfg = self.docs / "_config.yml"
        if cfg.exists():
            self.config = parse_simple_yaml(read_text(cfg))
        self.title = self.config.get("title", "Documentation")
        self.description = self.config.get("description", "")
        self.baseurl = (self.config.get("baseurl") or "").rstrip("/")
        # source path relative to docs -> published URL path relative to site root
        self.src_to_url = {}
        self.url_to_src = {}

    def published_files(self):
        for root, dirs, files in os.walk(self.docs):
            dirs[:] = sorted(d for d in dirs if d not in EXCLUDED_NAMES and not d.startswith("."))
            for f in sorted(files):
                if f in EXCLUDED_NAMES or f.startswith("."):
                    continue
                full = Path(root) / f
                yield full, full.relative_to(self.docs).as_posix()

    def output_for(self, rel):
        """Published path (relative to site root) for a source file."""
        full = self.docs / rel
        if rel.lower().endswith((".md", ".markdown", ".html")) and full.exists():
            meta, _ = split_front_matter(read_text(full))
            perm = meta.get("permalink")
            if perm:
                perm = perm.lstrip("/")
                if perm.endswith("/") or perm == "":
                    perm += "index.html"
                return perm
        d, name = posixpath.split(rel)
        if name.lower().endswith((".md", ".markdown")):
            stem = name.rsplit(".", 1)[0]
            if stem.lower() == "readme" and d:
                # jekyll-readme-index: README.md becomes the folder's index.html,
                # unless the folder already has its own index page.
                folder = self.docs / d
                if (folder / "index.html").exists() or (folder / "index.md").exists():
                    return d + "/README.html"
                return d + "/index.html"
            if stem.lower() == "index":
                return (d + "/" if d else "") + "index.html"
            return (d + "/" if d else "") + stem + ".html"
        return rel

    def index(self):
        for _, rel in self.published_files():
            out = self.output_for(rel)
            self.src_to_url[rel] = out
            self.url_to_src.setdefault(out, rel)

    def resolve_md_link(self, src_rel, target):
        """jekyll-relative-links: turn a link to a .md file into its published URL.

        Returns the site-root-relative URL (starting with '/') or None if the
        link does not point at a Markdown file in docs/.
        """
        parts = urlsplit(target)
        if parts.scheme or parts.netloc:
            # Absolute link to a .md file on the live documentation site.
            if parts.netloc.lower() not in SITE_HOSTS or parts.scheme not in ("http", "https", ""):
                return None
        if not parts.path:
            return None
        path = unquote(parts.path)
        if (parts.scheme or parts.netloc) and not path.startswith("/"):
            return None
        if parts.scheme or parts.netloc:
            path = "/" + path.lstrip("/")
        if not path.lower().endswith((".md", ".markdown")):
            return None
        if path.startswith("/"):
            src_target = path.lstrip("/")
            if self.baseurl and path.startswith(self.baseurl + "/"):
                src_target = path[len(self.baseurl) + 1:]
        else:
            src_target = posixpath.normpath(posixpath.join(posixpath.dirname(src_rel), path))
        if src_target not in self.src_to_url:
            return None
        out = self.src_to_url[src_target]
        if out.endswith("/index.html"):
            out = out[: -len("index.html")]
        elif out == "index.html":
            out = ""
        url = self.baseurl + "/" + url_quote_path(out)
        return urlunsplit(("", "", url, parts.query, parts.fragment))


def parse_simple_yaml(text):
    """Tiny YAML reader for top-level scalar keys (enough for docs/_config.yml)."""
    cfg = {}
    for line in text.splitlines():
        if not line or line[0] in " \t#" or ":" not in line:
            continue
        k, v = line.split(":", 1)
        cfg[k.strip()] = v.strip().strip('"').strip("'")
    return cfg


# --------------------------------------------------------------------------
# Python renderer (fallback when Jekyll is not installed)
# --------------------------------------------------------------------------

def kramdown_slug(text, used):
    s = text.strip().lower()
    s = re.sub(r"[^\w\- ]", "", s)
    s = s.replace(" ", "-")
    if not s:
        s = "section"
    base, n = s, 1
    while s in used:
        s = "%s-%d" % (base, n)
        n += 1
    used.add(s)
    return s


class PythonRenderer:
    def __init__(self, site):
        try:
            import markdown  # noqa: F401
        except ImportError:
            sys.exit("The Python renderer needs the 'markdown' package: pip install markdown")
        self.site = site
        layout = site.docs / "_layouts" / "default.html"
        self.layout = split_front_matter(read_text(layout))[1] if layout.exists() else (
            "<!DOCTYPE html><html><head><title>{{ page.title }}</title></head>"
            "<body>{{ content }}</body></html>")

    def markdown_to_html(self, body):
        import markdown
        md = markdown.Markdown(extensions=["extra", "sane_lists", "toc"],
                               extension_configs={"toc": {"slugify": lambda v, sep: v}})
        out = md.convert(body)
        # Give headings kramdown-style ids so #anchors match the live site.
        used = set()

        def fix(m):
            attrs, inner = m.group(2), m.group(3)
            text = html.unescape(re.sub(r"<[^>]+>", "", inner))
            slug = kramdown_slug(text, used)
            attrs = re.sub(r'\s*id="[^"]*"', "", attrs)
            return "<h%s%s id=\"%s\">%s</h%s>" % (m.group(1), attrs, html.escape(slug), inner, m.group(1))

        self._fix_ids = fix
        return out

    def add_heading_ids(self, out):
        return re.sub(r"<h([1-6])([^>]*)>(.*?)</h\1>", self._fix_ids, out, flags=re.S)

    def strip_title_heading(self, body_html):
        cfg = self.site.config
        if str(cfg.get("strip_title", "true")).lower() == "false":
            return body_html
        return re.sub(r"\A\s*<h([1-6])[^>]*>.*?</h\1>\s*", "", body_html, count=1, flags=re.S)

    def title_from_heading(self, body_html):
        """jekyll-titles-from-headings: the title is the heading the document starts with."""
        m = re.match(r"\s*<h([1-6])[^>]*>(.*?)</h\1>", body_html, re.S)
        if not m:
            return None
        return html.unescape(re.sub(r"<[^>]+>", "", m.group(2))).strip()

    def apply_layout(self, content, page_title, page_desc, revision):
        site = self.site
        page_title = page_title or site.title
        full_title = page_title if page_title == site.title else "%s | %s" % (page_title, site.title)
        desc = page_desc or site.description
        seo = "\n".join([
            "<!-- Local build by scripts/build_docs.py (Python renderer) -->",
            "<title>%s</title>" % html.escape(full_title),
            '<meta name="description" content="%s" />' % html.escape(desc),
        ])
        values = {
            "site.title": site.title,
            "site.description": site.description,
            "site.github.repository_name": GITHUB_REPO.split("/")[1],
            "site.github.repository_url": "https://github.com/" + GITHUB_REPO,
            "site.github.owner_name": GITHUB_OWNER,
            "site.github.owner_url": "https://github.com/" + GITHUB_OWNER,
            "site.github.is_project_page": "true",
            "site.github.build_revision": revision,
            "site.show_downloads": "",
            "page.title": page_title,
            "page.description": desc,
            "content": content,
            "seo": seo,
        }

        def lookup(expr):
            expr = expr.strip()
            # '/assets/css/style.css?v=' | append: site.github.build_revision | relative_url
            m = re.match(r"^'(.*)'\s*\|\s*append:\s*(\S+)\s*\|\s*relative_url$", expr)
            if m:
                return site.baseurl + m.group(1) + values.get(m.group(2), "")
            m = re.match(r"^'(.*)'\s*\|\s*relative_url$", expr)
            if m:
                return site.baseurl + m.group(1)
            m = re.match(r"^(.*?)\s*\|\s*default:\s*(.*)$", expr)
            if m:
                v = lookup(m.group(1))
                return v if v else lookup(m.group(2))
            if (expr.startswith('"') and expr.endswith('"')) or (expr.startswith("'") and expr.endswith("'")):
                return expr[1:-1]
            return values.get(expr, "")

        def render(tmpl):
            tmpl = tmpl.replace("{% seo %}", seo)
            def cond(m):
                return render(m.group(2)) if lookup(m.group(1)) else ""
            tmpl = re.sub(r"{%\s*if\s+(.*?)\s*%}(.*?){%\s*endif\s*%}", cond, tmpl, flags=re.S)
            return re.sub(r"{{\s*(.*?)\s*}}", lambda m: lookup(m.group(1)), tmpl)

        return render(self.layout)

    def build(self, out_dir, revision):
        site = self.site
        out_dir = Path(out_dir)
        for full, rel in site.published_files():
            dest = out_dir / site.output_for(rel)
            dest.parent.mkdir(parents=True, exist_ok=True)
            if rel.lower().endswith((".md", ".markdown")):
                meta, body = split_front_matter(read_text(full))
                body_html = self.markdown_to_html(body)
                heading_title = self.title_from_heading(body_html)
                title = meta.get("title") or heading_title
                if heading_title and not meta.get("title"):
                    body_html = self.strip_title_heading(body_html)
                body_html = self.add_heading_ids(body_html)
                page = self.apply_layout(body_html, title, meta.get("description"), revision)
                dest.write_text(page, encoding="utf-8")
            elif rel.endswith(".scss") and rel == "assets/css/style.scss":
                self.build_css(full, dest.with_suffix(".css"), revision)
            else:
                shutil.copy2(full, dest)

    def build_css(self, scss, dest, revision):
        dest.parent.mkdir(parents=True, exist_ok=True)
        sass = shutil.which("sass") or shutil.which("sassc")
        if sass:
            try:
                subprocess.run([sass, str(scss), str(dest)], check=True,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                return
            except Exception:
                pass
        if not VENDORED_CSS.exists():
            sys.exit("No Sass compiler and no vendored stylesheet at %s" % VENDORED_CSS)
        css = read_text(VENDORED_CSS)
        # Keep the site's own overrides from style.scss (plain CSS after the @import).
        own = read_text(scss)
        own = re.sub(r"^---.*?---\s*", "", own, flags=re.S)
        own = re.sub(r'@import\s+"{{ site.theme }}";', "", own)
        own = own.replace('{{ "/images/Background.jpg" | relative_url }}',
                          self.site.baseurl + "/images/Background.jpg")
        dest.write_text(css.rstrip() + "\n\n/* docs/assets/css/style.scss */\n" + own.strip() + "\n",
                        encoding="utf-8")


# --------------------------------------------------------------------------
# Jekyll engine
# --------------------------------------------------------------------------

def jekyll_command(docs_dir):
    if (Path(docs_dir) / "Gemfile").exists() and shutil.which("bundle"):
        return ["bundle", "exec", "jekyll", "build"]
    if shutil.which("jekyll"):
        return ["jekyll", "build"]
    return None


def run_jekyll(docs_dir, out_dir):
    cmd = jekyll_command(docs_dir)
    if not cmd:
        sys.exit("Jekyll was requested but neither 'jekyll' nor 'bundle' is installed.")
    cmd = cmd + ["--source", str(docs_dir), "--destination", str(Path(out_dir).resolve())]
    print("Running: " + " ".join(cmd))
    subprocess.run(cmd, check=True, cwd=str(docs_dir))


# --------------------------------------------------------------------------
# Link rewriting of .md links (both engines; harmless if Jekyll already did it)
# --------------------------------------------------------------------------

ATTR_RE = re.compile(r"""(\s(?:href|src|poster|data-src)\s*=\s*)("[^"]*"|'[^']*')""", re.I)


def rewrite_md_links(site, out_dir):
    """Make sure links to .md sources point at the published pages."""
    out_dir = Path(out_dir)
    changed = 0
    for out_rel, src_rel in site.url_to_src.items():
        if not src_rel.lower().endswith((".md", ".markdown")):
            continue
        f = out_dir / out_rel
        if not f.exists():
            continue
        text = read_text(f)

        def repl(m):
            nonlocal changed
            q = m.group(2)[0]
            val = html.unescape(m.group(2)[1:-1])
            new = site.resolve_md_link(src_rel, val)
            if new is None or new == val:
                return m.group(0)
            changed += 1
            return m.group(1) + q + html.escape(new, quote=True) + q

        new_text = ATTR_RE.sub(repl, text)
        if new_text != text:
            f.write_text(new_text, encoding="utf-8")
    return changed


# --------------------------------------------------------------------------
# --test mode
# --------------------------------------------------------------------------

TEST_CSS = """
<style id="test-build-style">
  .test-build-banner{position:fixed;top:0;left:0;right:0;box-sizing:border-box;z-index:2147483647;background:repeating-linear-gradient(135deg,#ffcc00 0 18px,#1a1a1a 18px 36px);padding:6px;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Helvetica,Arial,sans-serif}
  .test-build-banner .test-build-inner{background:#1a1a1a;color:#ffcc00;padding:10px 16px;text-align:center;font-size:16px;line-height:1.4}
  .test-build-banner strong{font-size:20px;letter-spacing:2px;color:#ffcc00}
  .test-build-banner .test-build-sub{display:block;color:#fff;font-size:14px;margin-top:2px}
  .test-build-banner .test-build-sub b{color:#ffcc00}
  a.test-external{outline:2px dashed #d9480f;outline-offset:2px;border-radius:2px}
  .test-external-badge{display:inline-block;margin:0 2px 0 4px;padding:0 6px;border-radius:9px;background:#d9480f;color:#fff !important;font:bold 11px/17px -apple-system,BlinkMacSystemFont,"Segoe UI",Helvetica,Arial,sans-serif;text-decoration:none;white-space:nowrap;vertical-align:baseline;letter-spacing:.2px}
  .test-internal-live{outline:2px dotted #1c7ed6;outline-offset:2px}
  body.test-build-page{padding-top:var(--test-banner-h,84px) !important;box-sizing:border-box}
  .test-internal-live-badge{display:inline-block;margin:0 2px 0 4px;padding:0 6px;border-radius:9px;background:#1c7ed6;color:#fff !important;font:bold 11px/17px -apple-system,BlinkMacSystemFont,"Segoe UI",Helvetica,Arial,sans-serif;white-space:nowrap}
</style>
"""

TEST_JS = r"""
<script id="test-build-script">
(function () {
  // Keep the fixed banner from covering page content, even on pages whose
  // <body> is a flex or grid container (e.g. the layout simulator).
  function fitBanner() {
    var b = document.querySelector('.test-build-banner');
    if (!b) return;
    document.body.classList.add('test-build-page');
    document.body.style.setProperty('--test-banner-h', b.offsetHeight + 'px');
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', fitBanner);
  else fitBanner();
  window.addEventListener('resize', fitBanner);

  document.addEventListener('click', function (ev) {
    var a = ev.target && ev.target.closest ? ev.target.closest('a[data-test-leaves]') : null;
    if (!a || ev.defaultPrevented || ev.button !== 0) return;
    var msg = a.getAttribute('data-test-leaves');
    if (!window.confirm(msg + '\n\n' + a.href + '\n\nOpen it?')) {
      ev.preventDefault();
      ev.stopPropagation();
    }
  }, true);
})();
<\/script>
"""

BANNER = """
<div class="test-build-banner" role="alert">
  <div class="test-build-inner">
    <strong>&#9888; TEST BUILD &#9888;</strong> &mdash; review copy of the Maslow documentation, <b>not</b> the live site documentation.maslowcnc.com
    <span class="test-build-sub">Links inside this copy stay in the test copy. A link marked <span class="test-external-badge">&#8599; external: &hellip;</span> <b>leaves the test copy</b> and asks before opening. Built from {source}.</span>
  </div>
</div>
"""

SKIP_SCHEMES = ("mailto:", "tel:", "javascript:", "data:", "blob:", "sms:")
URL_ATTRS = {"href", "src", "poster", "action", "data-src", "formaction"}


def rel_from(page_out, target_path):
    """Relative URL from the page at output path page_out to site path target_path."""
    page_dir = posixpath.dirname(page_out)
    rel = posixpath.relpath(target_path, page_dir or ".")
    if target_path.endswith("/") and not rel.endswith("/"):
        rel += "/"
    if rel == ".":
        rel = "./"
    return url_quote_path(rel)


class TestRewriter(HTMLParser):
    """Rewrites URLs in one HTML page for the test build."""

    def __init__(self, site, out_dir, page_out, is_markdown_page):
        super().__init__(convert_charrefs=False)
        self.site = site
        self.out_dir = Path(out_dir)
        self.page_out = page_out
        self.is_markdown_page = is_markdown_page
        self.parts = []
        self.in_a = []  # stack of dicts for open <a> tags
        self.stats = {"internal": 0, "external": 0, "live": 0}

    # -- URL classification -------------------------------------------------
    def site_path_for(self, url):
        """If url points inside the documentation site, return (path, query, frag)."""
        parts = urlsplit(url)
        if parts.scheme in ("http", "https") or (not parts.scheme and parts.netloc):
            if parts.netloc.lower() in SITE_HOSTS:
                return parts.path or "/", parts.query, parts.fragment
            return None
        if parts.scheme:
            return None
        if parts.path.startswith("/"):
            p = parts.path
            if self.site.baseurl and (p == self.site.baseurl or p.startswith(self.site.baseurl + "/")):
                p = p[len(self.site.baseurl):] or "/"
            return p, parts.query, parts.fragment
        return None

    def exists_in_output(self, site_path):
        p = unquote(site_path).lstrip("/")
        f = self.out_dir / p
        return f.exists()

    def to_relative(self, site_path, query, frag, is_link):
        p = unquote(site_path)
        trailing = p.endswith("/")
        target = p.lstrip("/")
        # Directory links -> that folder's index.html, so the copy also works
        # when opened directly from disk (file://).
        if is_link and (trailing or target == "" or (self.out_dir / target).is_dir()):
            idx = (target.rstrip("/") + "/" if target.strip("/") else "") + "index.html"
            if (self.out_dir / idx).exists():
                target = idx
        rel = rel_from(self.page_out, target if target else ".")
        if query:
            rel += "?" + query
        if frag:
            rel += "#" + frag
        return rel

    def classify_anchor(self, url):
        """Return (new_url, kind, label) for an <a href>."""
        raw = url.strip()
        low = raw.lower()
        if not raw or raw.startswith("#") or low.startswith(SKIP_SCHEMES):
            return url, "local", None
        inside = self.site_path_for(raw)
        if inside is not None:
            path, query, frag = inside
            self.stats["internal"] += 1
            return self.to_relative(path, query, frag, True), "internal", None
        parts = urlsplit(raw)
        if parts.scheme in ("http", "https") or parts.netloc:
            host = parts.netloc.lower()
            self.stats["external"] += 1
            return url, "external", host
        # Relative link.
        parts_rel = urlsplit(raw)
        if parts_rel.path:
            here = posixpath.normpath(posixpath.join(posixpath.dirname(self.page_out), unquote(parts_rel.path)))
            if here == ".":
                here = ""
            if (self.out_dir / here).is_dir() and (self.out_dir / here / "index.html").exists():
                fixed = parts_rel.path.rstrip("/") + "/index.html" if parts_rel.path.rstrip("/") not in (".", "..") or not parts_rel.path.endswith("..") else parts_rel.path
                if parts_rel.path in ("./", "."):
                    fixed = "./index.html"
                elif parts_rel.path.rstrip("/") == ".." or parts_rel.path.endswith("/.."):
                    fixed = parts_rel.path.rstrip("/") + "/index.html"
                else:
                    fixed = parts_rel.path.rstrip("/") + "/index.html"
                raw = urlunsplit(("", "", fixed, parts_rel.query, parts_rel.fragment))
                url = raw
        if self.is_markdown_page:
            self.stats["internal"] += 1
            return url, "internal", None
        # Standalone tool pages: a relative link that is not in this copy but
        # exists on the live documentation site points at the live site.
        path = unquote(parts.path)
        here = posixpath.normpath(posixpath.join(posixpath.dirname(self.page_out), path))
        if path and not (self.out_dir / here).exists() and not (self.out_dir / here / "index.html").exists():
            live = "https://documentation.maslowcnc.com/" + url_quote_path(here) + ("/" if path.endswith("/") else "")
            if parts.fragment:
                live += "#" + parts.fragment
            self.stats["live"] += 1
            return live, "live", None
        self.stats["internal"] += 1
        return url, "internal", None

    def rewrite_resource(self, url):
        raw = url.strip()
        if not raw or raw.startswith("#") or raw.lower().startswith(SKIP_SCHEMES):
            return url
        inside = self.site_path_for(raw)
        if inside is None:
            return url
        path, query, frag = inside
        self.stats["internal"] += 1
        return self.to_relative(path, query, frag, False)

    # -- parser callbacks ---------------------------------------------------
    def handle_starttag(self, tag, attrs):
        self.parts.append(self.rebuild(tag, attrs, False))

    def handle_startendtag(self, tag, attrs):
        self.parts.append(self.rebuild(tag, attrs, True))

    def rebuild(self, tag, attrs, closed):
        tag_l = tag.lower()
        new_attrs = []
        anchor_kind = None
        anchor_label = None
        raw_attrs = self.get_starttag_text() or ""
        for name, value in attrs:
            n = name.lower()
            if value is not None and n in URL_ATTRS:
                if tag_l == "a" and n == "href":
                    value, anchor_kind, anchor_label = self.classify_anchor(html.unescape(value))
                elif tag_l == "link" and n == "href":
                    rel = dict((a.lower(), (b or "")) for a, b in attrs).get("rel", "").lower()
                    if "canonical" in rel or "alternate" in rel:
                        new_attrs.append((name, value))
                        continue
                    value = self.rewrite_resource(html.unescape(value))
                elif tag_l == "base":
                    # A <base> would defeat relative links; drop it in test builds.
                    continue
                else:
                    value = self.rewrite_resource(html.unescape(value))
            elif value is not None and n == "style":
                value = self.rewrite_css(value)
            elif value is not None and n == "content" and tag_l == "meta":
                http_eq = dict((a.lower(), (b or "")) for a, b in attrs).get("http-equiv", "").lower()
                if http_eq == "refresh":
                    value = re.sub(r"(url\s*=\s*['\"]?)([^'\";]+)",
                                   lambda m: m.group(1) + self.rewrite_resource(m.group(2).strip()),
                                   value, flags=re.I)
            new_attrs.append((name, value))

        extra = ""
        if tag_l == "a" and anchor_kind in ("external", "live"):
            names = {a.lower(): i for i, (a, _) in enumerate(new_attrs)}
            if anchor_kind == "external":
                cls, leaves = "test-external", "This link leaves the TEST copy and opens an external site (%s)." % anchor_label
                title = "External link - leaves the test copy and opens %s" % anchor_label
            else:
                cls, leaves = "test-internal-live", "This link leaves the TEST copy and opens the LIVE documentation site (documentation.maslowcnc.com)."
                title = "Leaves the test copy and opens the live documentation site"
            if "class" in names:
                i = names["class"]
                new_attrs[i] = (new_attrs[i][0], ((new_attrs[i][1] or "") + " " + cls).strip())
            else:
                new_attrs.append(("class", cls))
            new_attrs.append(("data-test-leaves", leaves))
            if "title" not in names:
                new_attrs.append(("title", title))
            if anchor_kind == "external":
                self.pending_badge = '<span class="test-external-badge" aria-label="external link">&#8599; external: %s</span>' % html.escape(anchor_label)
            else:
                self.pending_badge = '<span class="test-internal-live-badge">&#8599; leaves test copy: live documentation site</span>'
        if tag_l == "a" and not closed:
            self.in_a.append(anchor_kind if anchor_kind in ("external", "live") else None)

        s = "<" + tag
        for name, value in new_attrs:
            if value is None:
                s += " " + name
            else:
                s += ' %s="%s"' % (name, html.escape(value, quote=True))
        s += " />" if closed else ">"
        # Keep original spacing? Not needed.
        return s

    def handle_endtag(self, tag):
        if tag.lower() == "a" and self.in_a:
            kind = self.in_a.pop()
            if kind:
                self.parts.append(self.pending_badge)
                self.pending_badge = ""
        self.parts.append("</%s>" % tag)

    def handle_data(self, data):
        self.parts.append(data)

    def handle_entityref(self, name):
        self.parts.append("&%s;" % name)

    def handle_charref(self, name):
        self.parts.append("&#%s;" % name)

    def handle_comment(self, data):
        self.parts.append("<!--%s-->" % data)

    def handle_decl(self, decl):
        self.parts.append("<!%s>" % decl)

    def handle_pi(self, data):
        self.parts.append("<?%s>" % data)

    def unknown_decl(self, data):
        self.parts.append("<![%s]>" % data)

    _in_style = False

    def rewrite_css(self, css):
        def fix(m):
            q, u = m.group(1), m.group(2)
            return "url(%s%s%s)" % (q, self.rewrite_resource(u), q)
        return re.sub(r"""url\(\s*(['"]?)([^'")]+)\1\s*\)""", fix, css)

    def result(self, source_desc):
        text = "".join(self.parts)
        # url(...) inside <style> blocks
        text = re.sub(r"(<style\b[^>]*>)(.*?)(</style>)",
                      lambda m: m.group(1) + self.rewrite_css(m.group(2)) + m.group(3),
                      text, flags=re.S | re.I)
        return add_test_chrome(text, source_desc)


def add_test_chrome(text, source_desc):
    banner = BANNER.replace("{source}", html.escape(source_desc))
    head_inject = TEST_CSS
    body_inject = banner
    end_inject = TEST_JS
    if re.search(r"<head\b[^>]*>", text, re.I):
        text = re.sub(r"(<head\b[^>]*>)", lambda m: m.group(1) + head_inject, text, count=1, flags=re.I)
    else:
        text = head_inject + text
    text = re.sub(r"<title>(?!\s*\[TEST)", "<title>[TEST BUILD] ", text, count=1, flags=re.I)
    if re.search(r"<body\b[^>]*>", text, re.I):
        text = re.sub(r"(<body\b[^>]*>)", lambda m: m.group(1) + body_inject, text, count=1, flags=re.I)
    else:
        text = body_inject + text
    if re.search(r"</body\s*>", text, re.I):
        text = re.sub(r"</body\s*>", lambda m: end_inject + m.group(0), text, count=1, flags=re.I)
    else:
        text += end_inject
    if not re.search(r'<meta\s+name="robots"', text, re.I):
        text = re.sub(r"(<head\b[^>]*>)", lambda m: m.group(1) + '\n<meta name="robots" content="noindex, nofollow">',
                      text, count=1, flags=re.I)
    return text


def apply_test_mode(site, out_dir, source_desc):
    out_dir = Path(out_dir)
    totals = {"internal": 0, "external": 0, "live": 0, "pages": 0}
    md_outputs = {o for o, s in site.url_to_src.items() if s.lower().endswith((".md", ".markdown"))}
    for f in sorted(out_dir.rglob("*")):
        if not f.is_file():
            continue
        rel = f.relative_to(out_dir).as_posix()
        if f.suffix.lower() in (".html", ".htm"):
            rw = TestRewriter(site, out_dir, rel, rel in md_outputs)
            rw.pending_badge = ""
            rw.feed(read_text(f))
            rw.close()
            f.write_text(rw.result(source_desc), encoding="utf-8")
            for k in ("internal", "external", "live"):
                totals[k] += rw.stats[k]
            totals["pages"] += 1
        elif f.suffix.lower() == ".css":
            css = read_text(f)
            page_out = rel

            def fix(m, page_out=page_out):
                q, u = m.group(1), m.group(2).strip()
                parts = urlsplit(u)
                if parts.scheme or parts.netloc or not parts.path.startswith("/"):
                    if not (parts.netloc.lower() in SITE_HOSTS):
                        return m.group(0)
                path = parts.path
                if parts.netloc:
                    pass
                p = path
                if site.baseurl and p.startswith(site.baseurl + "/"):
                    p = p[len(site.baseurl):]
                new = rel_from(page_out, unquote(p).lstrip("/"))
                return "url(%s%s%s)" % (q, new, q)
            new_css = re.sub(r"""url\(\s*(['"]?)([^'")]+)\1\s*\)""", fix, css)
            if new_css != css:
                f.write_text(new_css, encoding="utf-8")
    return totals


# --------------------------------------------------------------------------
# Verification
# --------------------------------------------------------------------------

def verify_test_build(out_dir):
    """Check a test build: banner on every page, no root-relative or live-site
    internal URLs left, and every relative link resolves inside the output."""
    out_dir = Path(out_dir)
    problems = []
    pages = 0
    for f in sorted(out_dir.rglob("*.htm*")):
        rel = f.relative_to(out_dir).as_posix()
        text = read_text(f)
        pages += 1
        if 'class="test-build-banner"' not in text:
            problems.append("%s: missing TEST BUILD banner" % rel)
        for m in ATTR_RE.finditer(text):
            val = html.unescape(m.group(2)[1:-1]).strip()
            attr = m.group(1).strip().split("=")[0].lower()
            if not val or val.startswith("#") or val.lower().startswith(SKIP_SCHEMES):
                continue
            parts = urlsplit(val)
            if parts.scheme or parts.netloc:
                if parts.netloc.lower() in SITE_HOSTS and attr != "href":
                    problems.append("%s: %s still points at the live site: %s" % (rel, attr, val))
                if parts.netloc.lower() in SITE_HOSTS and attr == "href":
                    # allowed only when explicitly marked as leaving the test copy
                    tag_start = text.rfind("<", 0, m.start())
                    tag_end = text.find(">", m.end())
                    if text[tag_start:tag_start + 5].lower().startswith("<link"):
                        continue  # <link rel="canonical"> is metadata, not clickable
                    if "data-test-leaves" not in text[tag_start:tag_end]:
                        problems.append("%s: unmarked link to the live site: %s" % (rel, val))
                continue
            if parts.path.startswith("/"):
                problems.append("%s: root-relative %s: %s" % (rel, attr, val))
                continue
            if not parts.path:
                continue
            target = posixpath.normpath(posixpath.join(posixpath.dirname(rel), unquote(parts.path)))
            if target.startswith(".."):
                problems.append("%s: %s escapes the test copy: %s" % (rel, attr, val))
            elif not (out_dir / target).exists():
                problems.append("%s: %s does not resolve: %s" % (rel, attr, val))
    return pages, problems


# --------------------------------------------------------------------------
# Main
# --------------------------------------------------------------------------

def git_revision(repo):
    try:
        return subprocess.run(["git", "-C", str(repo), "rev-parse", "--short", "HEAD"],
                              capture_output=True, text=True, check=True).stdout.strip()
    except Exception:
        return "local"


def git_describe(repo):
    try:
        rev = subprocess.run(["git", "-C", str(repo), "rev-parse", "--short", "HEAD"],
                             capture_output=True, text=True, check=True).stdout.strip()
        branch = subprocess.run(["git", "-C", str(repo), "rev-parse", "--abbrev-ref", "HEAD"],
                                capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(repo), "status", "--porcelain", "--", "docs"],
                               capture_output=True, text=True).stdout.strip()
        return "%s @ %s%s" % (branch, rev, " (with uncommitted changes)" if dirty else "")
    except Exception:
        return "local files"


def main(argv=None):
    ap = argparse.ArgumentParser(description="Build the Maslow documentation website locally.",
                                 formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("Usage", 1)[1] if "Usage" in __doc__ else None)
    ap.add_argument("--test", action="store_true",
                    help="make a review copy: relative links only, TEST BUILD banner, external links marked")
    ap.add_argument("--out", metavar="DIR", help="output directory (default: _site-test with --test, else _site)")
    ap.add_argument("--docs", metavar="DIR", default=str(REPO_ROOT / "docs"), help="docs source directory")
    ap.add_argument("--engine", choices=["auto", "jekyll", "python"], default="auto")
    ap.add_argument("--serve", action="store_true", help="serve the output on localhost after building")
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--verify", action="store_true", help="after a --test build, check links and banners")
    args = ap.parse_args(argv)

    docs = Path(args.docs).resolve()
    if not docs.is_dir():
        sys.exit("docs directory not found: %s" % docs)
    out = Path(args.out) if args.out else (REPO_ROOT / ("_site-test" if args.test else "_site"))
    out = out.resolve()
    if out == docs or docs in out.parents:
        sys.exit("Refusing to write the output inside docs/")

    engine = args.engine
    if engine == "auto":
        engine = "jekyll" if jekyll_command(docs) else "python"

    site = Site(docs)
    site.index()

    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)

    revision = git_revision(REPO_ROOT)
    if engine == "jekyll":
        run_jekyll(docs, out)
    else:
        PythonRenderer(site).build(out, revision)
    n = rewrite_md_links(site, out)
    print("Engine: %s. Rewrote %d link(s) to .md files." % (engine, n))

    if args.test:
        totals = apply_test_mode(site, out, git_describe(REPO_ROOT))
        print("Test build: %d pages, %d internal links made relative, %d external links marked, "
              "%d links to the live documentation site marked." %
              (totals["pages"], totals["internal"], totals["external"], totals["live"]))
        if args.verify:
            pages, problems = verify_test_build(out)
            for p in problems:
                print("  " + p)
            print("Verify: %d pages checked, %d problem(s)." % (pages, len(problems)))
    print("Output: %s" % out)

    if args.serve:
        import http.server
        import functools
        handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(out))
        print("Serving %s at http://localhost:%d/  (Ctrl+C to stop)" % (out, args.port))
        http.server.ThreadingHTTPServer(("127.0.0.1", args.port), handler).serve_forever()


if __name__ == "__main__":
    main()
