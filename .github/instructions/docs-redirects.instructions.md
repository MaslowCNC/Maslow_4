---
applyTo: "docs/**"
---

# Documentation site rules (documentation.maslowcnc.com)

These rules apply to Copilot code review and to the Copilot coding agent whenever a
change touches `docs/`. The documentation site is built by Jekyll from `docs/` and
published at https://documentation.maslowcnc.com/.

## 1. Keep existing links working

Existing links to documentation pages live in forum posts, emails, private bookmarks,
the main website, and search engines. When a pull request **renames, moves, or deletes**
a page under `docs/`, the old published URL must keep working.

If a PR renames, moves, or deletes a file under `docs/` and does not leave a redirect or
placeholder at the old path:

1. **Flag it** in the review, naming the old published URL that would stop working.
2. **Suggest a concrete change**: add a placeholder page at the old path that redirects
   to the new location (or, for a deleted page, to the closest replacement page, such as
   the documentation home page `/`).

Published URL rules:

- `docs/Name.md` is published at `/Name.html`.
- `docs/folder/README.md` is published at `/folder/`.
- `docs/folder/index.html` is published at `/folder/`.

To keep an old URL working, leave a file that is published at that same URL:

| Old file | Placeholder to leave at the old path |
|---|---|
| `docs/Name.md` (URL `/Name.html`) | `docs/Name.html` |
| `docs/folder/README.md` (URL `/folder/`) | `docs/folder/index.html` (or keep a `README.md` that redirects) |
| `docs/folder/index.html` (URL `/folder/`) | `docs/folder/index.html` |

Placeholder template (replace `/NEW-LOCATION/` with the new published URL):

```html
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <title>This page has moved</title>
  <meta http-equiv="refresh" content="0; url=/NEW-LOCATION/">
  <link rel="canonical" href="https://documentation.maslowcnc.com/NEW-LOCATION/">
</head>
<body>
  <p>This page has moved to <a href="/NEW-LOCATION/">/NEW-LOCATION/</a>.</p>
</body>
</html>
```

If the `jekyll-redirect-from` plugin is enabled in `docs/_config.yml`, a `redirect_from:`
entry in the front matter of the new page is also acceptable.

Also flag renames of **images or downloads** under `docs/` that other pages reference,
and suggest updating those references.

## 2. Check links and images

- Relative links between docs pages should point to files that exist, for example
  `[User Guide](../user-guide/README.md)`.
- Images and other assets must be stored **inside `docs/`**, for example in `docs/assets/`.
  Paths such as `../assets/...` or `../../assets/...` from a file in `docs/` point outside
  `docs/`, to the repository-root `assets/` folder, which GitHub Pages does not publish,
  so the image is broken on documentation.maslowcnc.com. Flag these and suggest moving
  the asset into `docs/assets/` and updating the relative path.
- Do not add new images or other assets under the repository-root `assets/` folder as
  part of a documentation change. Put them under `docs/assets/` instead.
- Check both Markdown (`![alt](path)`, `[text](path)`) and HTML (`<img src>`, `<a href>`,
  `<source src>`) references.
- Flag links whose target is literally `url` (a leftover placeholder), and links to
  pages that do not exist.

## 3. New pages need a way in

The page template has no navigation menu. If a PR adds a new page under `docs/`, check
that `docs/index.md` or a related page links to it, and suggest adding the link if not.

## 4. Automated check

The workflow `.github/workflows/check-docs-links.yml` runs `scripts/check_docs_links.py`
on pull requests that touch `docs/` or `assets/`. If it reports a problem, include its
suggested fix in your review.
