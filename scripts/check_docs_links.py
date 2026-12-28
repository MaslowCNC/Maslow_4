#!/usr/bin/env python3
"""Check documentation pull requests for broken links and lost URLs.

Runs on pull requests that touch docs/ or the repository-root assets/ folder in
MaslowCNC/Maslow_4. It checks three things:

1. Old URLs keep working. If a page under docs/ is deleted or renamed (moved), the
   published URL of the old path changes or disappears. Links to it from forum posts,
   emails, bookmarks and search engines would break. The check fails unless a redirect
   or placeholder page is left at the old path. The report shows the placeholder
   file to add and its contents.

2. Internal links and images. In docs/ pages added or changed by the pull request, every
   relative link to a page, and every relative image, must point to something that is
   published. Images stored outside docs/ (for example ../assets/...) are not published.
   Both Markdown (![alt](path), [text](path), [id]: path) and HTML (<img src>, <a href>,
   <source src>, srcset, poster, video) references are checked.

3. Assets in the right place. The site is built by GitHub Pages from docs/ only, so a
   file stored outside docs/ (for example in the repository-root assets/ folder) is
   never published. Besides links to such files, the check fails if a pull request that
   changes docs/ also adds image or asset files directly under the repository-root
   assets/ folder.

Only the Python standard library and the git command are used.

Usage:
  python3 scripts/check_docs_links.py --base origin/Maslow-Main [--head HEAD|WORKTREE]
                                     [--markdown report.md] [--warn-only]

Exit status is 1 when problems are found (0 with --warn-only).
In GitHub Actions it also writes annotations (::error). The workflow copies the
Markdown report to the job summary.
"""

import argparse
import collections
import os
import posixpath
import re
import subprocess
import sys
import urllib.parse

DOCS_SITE = "https://documentation.maslowcnc.com"
PAGE_EXTS = (".md", ".markdown", ".html", ".htm")

MD_LINK = re.compile(r"(!?)\[([^\]]*)\]\(\s*<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\s*\)")
HTML_HREF = re.compile(r"<a\s[^>]*?href\s*=\s*[\"']([^\"']+)[\"']", re.I)
HTML_IMG = re.compile(r"<(?:img|script|source|video|audio|embed)\s[^>]*?(?:src|poster)\s*=\s*[\"']([^\"']+)[\"']", re.I)
HTML_SRCSET = re.compile(r"<(?:img|source)\s[^>]*?srcset\s*=\s*[\"']([^\"']+)[\"']", re.I)
HTML_VIDEO_SRC = re.compile(r"<video\s[^>]*?src\s*=\s*[\"']([^\"']+)[\"']", re.I)
MD_REF_DEF = re.compile(r"^\s{0,3}\[([^\]\n]+)\]:\s*<?([^>\s]+)>?", re.M)
ASSET_EXTS = (".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg", ".bmp", ".ico", ".avif",
              ".pdf", ".mp4", ".webm", ".mov", ".zip", ".stl", ".dxf")


def srcset_urls(value):
    return [part.strip().split()[0] for part in value.split(",") if part.strip()]


FENCE_LINE = re.compile(r"^\s{0,3}(```|~~~)")


def git(*args):
    return subprocess.run(["git"] + list(args), check=True, capture_output=True, text=True).stdout


def strip_code(text):
    out, fence = [], None
    for line in text.splitlines():
        m = FENCE_LINE.match(line)
        if fence is None and m:
            fence = m.group(1)
            continue
        if fence is not None:
            if m and m.group(1) == fence:
                fence = None
            continue
        out.append(line)
    return re.sub(r"`[^`\n]*`", "", "\n".join(out))


def is_published_path(path):
    if not path.startswith("docs/"):
        return False
    return not any(part.startswith(("_", ".")) for part in path.split("/")[1:])


class Tree:
    """Files at one commit, plus the URL rules of the docs site."""

    def __init__(self, rev=None):
        self.rev = rev
        if rev is None:
            files = []
            for base, dirs, names in os.walk("."):
                dirs[:] = [d for d in dirs if d not in (".git", "node_modules")]
                for n in names:
                    files.append(os.path.relpath(os.path.join(base, n)).replace(os.sep, "/"))
        else:
            files = git("ls-tree", "-r", "--name-only", rev).splitlines()
        self.files = set(files)
        self.pages = {}        # src -> url
        self.url_to_src = {}
        self.dir_index = {}
        self._map_pages()

    def read(self, path):
        if self.rev is None:
            with open(path, encoding="utf-8", errors="replace") as fh:
                return fh.read()
        return git("show", "%s:%s" % (self.rev, path))

    def exists(self, path):
        return path in self.files

    def is_dir(self, path):
        prefix = path.rstrip("/") + "/"
        return any(p.startswith(prefix) for p in self.files)

    def _map_pages(self):
        docs_files = sorted(p for p in self.files if is_published_path(p))
        by_dir = collections.defaultdict(set)
        for p in docs_files:
            by_dir[posixpath.dirname(p)].add(posixpath.basename(p).lower())
        for p in docs_files:
            if not p.lower().endswith(PAGE_EXTS):
                continue
            d = posixpath.dirname(p)
            fn = posixpath.basename(p)
            low = fn.lower()
            rel_dir = d[len("docs"):].strip("/")
            prefix = "/" + (rel_dir + "/" if rel_dir else "")
            names = by_dir[d]
            if low in ("index.md", "index.markdown", "index.html", "index.htm"):
                url = prefix
                self.dir_index[d] = p
            elif low == "readme.md":
                if names & {"index.html", "index.htm", "index.md"}:
                    url = prefix + "README.html"
                else:
                    url = prefix
                    self.dir_index[d] = p
            elif low.endswith((".md", ".markdown")):
                url = prefix + fn.rsplit(".", 1)[0] + ".html"
            else:
                url = prefix + fn
            self.pages[p] = url
            self.url_to_src.setdefault(url, p)

    def url_served_at(self, path):
        """Which source file is served at the URL that `path` used to produce."""
        return path


def placeholder_target(tree, src):
    """If src is a redirect/placeholder page, return the URL it redirects to, else None."""
    if src not in tree.files or not src.lower().endswith(PAGE_EXTS):
        return None
    text = tree.read(src)
    m = re.search(r"""<meta[^>]+http-equiv\s*=\s*["']?refresh["']?[^>]*url\s*=\s*([^"'>\s]+)""", text, re.I)
    if m:
        return m.group(1)
    m = re.search(r"^redirect_to:\s*(\S+)", text, re.M)
    if m:
        return m.group(1)
    m = re.search(r"^redirect_from:", text, re.M)
    if m:
        return "(redirect_from)"
    return None


def redirect_snippet(old_src, new_url):
    """Suggest a placeholder file that keeps the old URL working."""
    d = posixpath.dirname(old_src)
    fn = posixpath.basename(old_src)
    low = fn.lower()
    if low == "readme.md" or low.startswith("index."):
        placeholder = posixpath.join(d, "index.html")
    elif low.endswith((".md", ".markdown")):
        placeholder = posixpath.join(d, fn.rsplit(".", 1)[0] + ".html")
    else:
        placeholder = old_src
    body = """<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <title>This page has moved</title>
  <meta http-equiv="refresh" content="0; url=%(new)s">
  <link rel="canonical" href="%(site)s%(new)s">
</head>
<body>
  <p>This page has moved to <a href="%(new)s">%(new)s</a>.</p>
</body>
</html>
""" % {"new": new_url or "/NEW-LOCATION/", "site": DOCS_SITE}
    return placeholder, body


def changed_files(base, head):
    out = git("diff", "--name-status", "-M", "%s...%s" % (base, head) if head != "WORKTREE" else base)
    changes = []
    for line in out.splitlines():
        parts = line.split("\t")
        status = parts[0]
        if status.startswith("R") or status.startswith("C"):
            changes.append((status[0], parts[1], parts[2]))
        else:
            changes.append((status[0], parts[1], parts[1]))
    return changes


def check_moves(base_tree, head_tree, changes):
    problems = []
    for status, old, new in changes:
        if status not in ("D", "R"):
            continue
        if old not in base_tree.pages:
            continue
        old_url = base_tree.pages[old]
        if status == "R" and new in head_tree.pages and head_tree.pages[new] == old_url:
            continue  # renamed but published at the same URL (e.g. README.md -> index.md)
        new_url = head_tree.pages.get(new) if status == "R" else None
        # Is something still served at the old URL?
        served = head_tree.url_to_src.get(old_url)
        if served:
            target = placeholder_target(head_tree, served)
            if served == old or target:
                if target and new_url and target not in (new_url, "(redirect_from)") and target.rstrip("/") != new_url.rstrip("/"):
                    problems.append({
                        "kind": "redirect-mismatch", "file": served, "old": old, "old_url": old_url,
                        "message": "The placeholder at %s redirects to %s, but the page moved to %s." % (served, target, new_url),
                    })
                continue
            problems.append({
                "kind": "replaced", "file": served, "old": old, "old_url": old_url,
                "message": "%s was %s, and %s is now served at the old URL %s but is not a redirect/placeholder."
                           % (old, "deleted" if status == "D" else "renamed to " + new, served, old_url),
            })
            continue
        # a redirect_from in the new file also keeps the old URL
        if status == "R" and new in head_tree.files and new.lower().endswith((".md", ".markdown", ".html")):
            text = head_tree.read(new)
            if re.search(r"^redirect_from:", text, re.M) and old_url in text:
                continue
        placeholder, body = redirect_snippet(old, new_url)
        problems.append({
            "kind": "lost-url",
            "file": old,
            "old": old,
            "old_url": old_url,
            "new": new if status == "R" else None,
            "new_url": new_url,
            "placeholder": placeholder,
            "snippet": body,
            "message": "%s was %s, so the published URL %s%s no longer exists. Leave a redirect/placeholder at %s so existing links keep working."
                       % (old, "deleted" if status == "D" else "renamed to " + new, DOCS_SITE, old_url,
                          placeholder),
        })
    return problems


def resolve_link(tree, src, target):
    """Return (kind, detail): ok | broken | outside | skip."""
    t = target.strip()
    if not t or t.startswith(("#", "mailto:", "tel:", "javascript:", "data:")):
        return "skip", None
    if "{{" in t or "{%" in t:
        return "skip", None
    if t == "url":
        return "broken", "placeholder target 'url'"
    parsed = urllib.parse.urlparse(t)
    if parsed.scheme in ("http", "https"):
        host = parsed.netloc.lower()
        if host == "documentation.maslowcnc.com" or (host == "maslowcnc.github.io" and parsed.path.startswith("/Maslow_4")):
            path = urllib.parse.unquote(parsed.path or "/")
            if host == "maslowcnc.github.io":
                path = path[len("/Maslow_4"):] or "/"
            for cand in (path, path + "/", path.rstrip("/")):
                if cand in tree.url_to_src:
                    return "ok", None
            if tree.exists(posixpath.normpath("docs" + path)):
                return "ok", None
            return "broken", "no published page at " + path
        return "skip", None
    if parsed.scheme:
        return "skip", None
    path = urllib.parse.unquote(parsed.path)
    if not path:
        return "skip", None
    if path.startswith("/"):
        repo_target = posixpath.normpath("docs" + path)
    else:
        repo_target = posixpath.normpath(posixpath.join(posixpath.dirname(src), path))
    if path.startswith("/") and not path.endswith("/") and "." not in posixpath.basename(path):
        # site URL such as /Bits.html or /user-guide
        for cand in (path, path + "/"):
            if cand in tree.url_to_src:
                return "ok", None
    outside = not repo_target.startswith("docs/") and repo_target != "docs"
    if repo_target in tree.pages or tree.exists(repo_target):
        if outside:
            return "outside", repo_target
        return "ok", None
    if path.startswith("/") and repo_target.endswith(".html"):
        stem = repo_target[:-5]
        if stem + ".md" in tree.pages or (posixpath.basename(stem) == "index" and posixpath.dirname(stem) in tree.dir_index):
            return "ok", None
    if (tree.is_dir(repo_target) or path.endswith("/")) and repo_target in tree.dir_index:
        return "ok", None
    if tree.is_dir(repo_target) and repo_target.startswith("docs"):
        return "ok", None
    if outside:
        return "outside", repo_target
    return "broken", "missing: " + repo_target


def outside_docs_message(target, repo_target, what):
    """Explain why a path outside docs/ fails on the published site, and how to fix it."""
    name = posixpath.basename(repo_target) or "the file"
    return ("%s %s resolves to %s, which is outside docs/. GitHub Pages builds "
            "documentation.maslowcnc.com from the docs/ folder only, so files outside docs/ "
            "(such as the repository-root assets/ folder) are never published and this %s "
            "shows as broken on the site. To fix it, move the referenced file into docs/assets/ "
            "(for example docs/assets/%s) and update the relative path so it stays inside docs/."
            % (what.capitalize(), target, repo_target, what, name))


def check_links(head_tree, changes):
    problems = []
    todo = []
    for status, old, new in changes:
        if status in ("A", "M", "R", "C") and new.startswith("docs/") and new.lower().endswith(PAGE_EXTS) \
                and is_published_path(new) and new in head_tree.files:
            todo.append(new)
    for src in sorted(set(todo)):
        text = head_tree.read(src)
        links, images = [], []
        if src.lower().endswith((".md", ".markdown")):
            body = strip_code(text)
            for bang, _label, target in MD_LINK.findall(body):
                (images if bang else links).append(target)
            for _label, target in MD_REF_DEF.findall(body):
                if target.lower().split("?")[0].endswith(ASSET_EXTS):
                    images.append(target)
                else:
                    links.append(target)
            links += HTML_HREF.findall(body)
            images += HTML_IMG.findall(body)
            for value in HTML_SRCSET.findall(body):
                images += srcset_urls(value)
        else:
            links += HTML_HREF.findall(text)
            images += HTML_IMG.findall(text)
            for value in HTML_SRCSET.findall(text):
                images += srcset_urls(value)
        for target in links:
            kind, detail = resolve_link(head_tree, src, target)
            if kind == "broken":
                if detail == "placeholder target 'url'":
                    problems.append({"kind": "placeholder-link", "file": src,
                                     "message": "Link target is the literal placeholder (url). Replace it with the real page or remove the link."})
                else:
                    problems.append({"kind": "broken-link", "file": src,
                                     "message": "Broken link %s (%s)" % (target, detail)})
            elif kind == "outside":
                problems.append({"kind": "outside-docs", "file": src,
                                 "message": outside_docs_message(target, detail, "link")})
        for target in images:
            t = target.strip()
            parsed = urllib.parse.urlparse(t)
            if parsed.scheme or "{{" in t or "{%" in t or t.startswith("data:"):
                continue
            path = urllib.parse.unquote(parsed.path)
            if not path:
                continue
            repo_target = posixpath.normpath("docs" + path) if path.startswith("/") else \
                posixpath.normpath(posixpath.join(posixpath.dirname(src), path))
            if not repo_target.startswith("docs/") and repo_target != "docs":
                problems.append({"kind": "unpublished-image", "file": src,
                                 "message": outside_docs_message(target, repo_target, "image")})
            elif not head_tree.exists(repo_target):
                problems.append({"kind": "missing-image", "file": src,
                                 "message": "Image %s not found (%s). Add the image under docs/ (for example docs/assets/) or correct the path."
                                            % (target, repo_target)})
    return problems


def check_root_assets(changes):
    """Flag new asset files added under the repository-root assets/ folder by a docs change."""
    touches_docs = any(old.startswith("docs/") or new.startswith("docs/") for _s, old, new in changes)
    if not touches_docs:
        return []
    problems = []
    for status, _old, new in changes:
        if status not in ("A", "C", "R"):
            continue
        if not new.startswith("assets/"):
            continue
        if not new.lower().endswith(ASSET_EXTS):
            continue
        problems.append({
            "kind": "root-asset",
            "file": new,
            "message": "%s was added under the repository-root assets/ folder. GitHub Pages builds "
                       "documentation.maslowcnc.com from the docs/ folder only, so this file will not be "
                       "published. Move it into docs/assets/ (for example docs/assets/%s) and link to it "
                       "with a path that stays inside docs/."
                       % (new, posixpath.basename(new)),
        })
    return problems


def format_report(move_problems, link_problems, asset_problems=()):
    L = ["# Documentation link check", ""]
    if not move_problems and not link_problems and not asset_problems:
        L.append("No problems found. Old URLs are preserved, internal links and images resolve, and assets stay inside docs/.")
        return "\n".join(L) + "\n"
    if move_problems:
        L.append("## Old URLs that would stop working (%d)" % len(move_problems))
        L.append("")
        for p in move_problems:
            L.append("- " + p["message"])
            if p.get("snippet"):
                L.append("")
                L.append("  Suggested fix: add `%s` with this content:" % p["placeholder"])
                L.append("")
                L.append("  ```html")
                for line in p["snippet"].rstrip().splitlines():
                    L.append("  " + line)
                L.append("  ```")
            L.append("")
    if link_problems:
        L.append("## Broken links and images in changed pages (%d)" % len(link_problems))
        L.append("")
        for p in link_problems:
            L.append("- `%s`: %s" % (p["file"], p["message"]))
        L.append("")
    if asset_problems:
        L.append("## Assets stored outside docs/ (%d)" % len(asset_problems))
        L.append("")
        for p in asset_problems:
            L.append("- `%s`: %s" % (p["file"], p["message"]))
        L.append("")
    L.append("GitHub Pages publishes only the `docs/` folder as documentation.maslowcnc.com. "
             "Keep images and other assets under `docs/` (for example `docs/assets/`), "
             "and when a docs page is moved, renamed or deleted, leave a redirect/placeholder at the old path "
             "so existing links keep working.")
    return "\n".join(L) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", required=True, help="base revision of the pull request (e.g. origin/Maslow-Main)")
    ap.add_argument("--head", default="HEAD", help="head revision (default HEAD), or WORKTREE for uncommitted files")
    ap.add_argument("--markdown", default=None, help="write the report to this Markdown file")
    ap.add_argument("--warn-only", action="store_true", help="report problems but exit with 0")
    args = ap.parse_args(argv)

    root = git("rev-parse", "--show-toplevel").strip()
    os.chdir(root)

    base_tree = Tree(args.base)
    head_tree = Tree(None if args.head == "WORKTREE" else args.head)
    changes = changed_files(args.base, args.head)
    doc_changes = [c for c in changes if c[1].startswith("docs/") or c[2].startswith("docs/")]

    move_problems = check_moves(base_tree, head_tree, doc_changes)
    link_problems = check_links(head_tree, doc_changes)
    asset_problems = check_root_assets(changes)
    report = format_report(move_problems, link_problems, asset_problems)
    print(report)

    if args.markdown:
        with open(args.markdown, "w", encoding="utf-8") as fh:
            fh.write(report)

    if os.environ.get("GITHUB_ACTIONS"):
        for p in move_problems + link_problems + asset_problems:
            msg = p["message"].replace("\n", " ")
            print("::error file=%s::%s" % (p["file"], msg))
        # The workflow appends the Markdown report (--markdown) to $GITHUB_STEP_SUMMARY.
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a", encoding="utf-8") as fh:
            fh.write("problems=%d\n" % (len(move_problems) + len(link_problems) + len(asset_problems)))

    if (move_problems or link_problems or asset_problems) and not args.warn_only:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
