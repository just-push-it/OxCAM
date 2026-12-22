#!/usr/bin/env python3
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the whole documentation site: a copy for each release, `latest` and `dev` (DL-0130).

    python -m pip install -r docs/requirements.txt
    python tools/docs-site/build_docs_site.py --out site

The working tree's docs/user becomes dev/. Each release's docs are built from its git tag, with
the MkDocs versions that tag's docs/requirements.txt names. The releases are those given with
--release, or else the version tags of the repository; those before 0.5.0 have no documentation.
"""

import argparse
import hashlib
import html
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
BASE_URL = "https://just-push-it.github.io/OxCAM/"
FIRST_RELEASE = (0, 5, 0)
DEV = "dev"
LATEST = "latest"

# What the version switch needs, on top of the mkdocs.yml of the version being built (releases up
# to 0.5.3 know nothing of it). "mike" names the format of versions.json; mike itself isn't used.
CONFIG = """\
INHERIT: mkdocs.yml
site_url: {url}
extra:
  version:
    provider: mike
    alias: true
"""

REDIRECT = """\
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>OxCAM</title>
<link rel="canonical" href="{url}">
<script>location.replace("{target}" + location.search + location.hash)</script>
<meta http-equiv="refresh" content="1; url={target}">
</head>
<body><a href="{target}">{url}</a></body>
</html>
"""


def documented_releases(tags):
    """The releases with documentation among `tags`, newest first: [("0.5.3", "v0.5.3"), ...]."""
    found = {}
    for tag in tags:
        match = re.fullmatch(r"v(\d+)\.(\d+)\.(\d+)", tag)
        if match:
            number = tuple(int(part) for part in match.groups())
            if number >= FIRST_RELEASE:
                found[number] = tag
    return [(tag[1:], tag) for _, tag in sorted(found.items(), reverse=True)]


def versions_json(releases):
    """The version switch's list: the development docs, then the releases, newest first."""
    entries = [{"version": DEV, "title": DEV, "aliases": []}]
    for i, (version, _) in enumerate(releases):
        entries.append({"version": version, "title": version, "aliases": [] if i else [LATEST]})
    return entries


def write_redirects(out, folders, base_url):
    """Keeps the addresses from before the versions working: a page at the root that leads to the
    same page in the first of `folders` that has it. A page's ?query and #heading are kept."""
    done = set()
    for folder in folders:
        for page in sorted((out / folder).rglob("*.html")):
            path = page.relative_to(out / folder)
            if path in done or path.name == "404.html":
                continue
            done.add(path)
            place = path.as_posix().removesuffix("index.html")
            target = "../" * (len(path.parts) - 1) + f"{folder}/{place}"
            stub = out / path
            stub.parent.mkdir(parents=True, exist_ok=True)
            stub.write_text(
                REDIRECT.format(url=html.escape(f"{base_url}{folder}/{place}"),
                                target=html.escape(target)),
                encoding="utf-8", newline="\n")


def python_for(requirements, work):
    """A Python with `requirements` installed: this one when they are the working tree's."""
    text = requirements.read_text(encoding="utf-8")
    if text == (REPO / "docs/requirements.txt").read_text(encoding="utf-8"):
        return sys.executable
    venv = work / f"venv-{hashlib.sha256(text.encode()).hexdigest()[:12]}"
    python = venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    if not venv.exists():
        subprocess.run([sys.executable, "-m", "venv", venv], check=True)
        subprocess.run([python, "-m", "pip", "install", "-q", "-r", requirements], check=True)
    return python


def build(source, out, url, python, strict):
    """Builds the site of `source` (mkdocs.yml and docs/) into `out`."""
    # Beside mkdocs.yml, because MkDocs takes the paths in it from the configuration's folder.
    config = source / ".mkdocs-version.yml"
    config.write_text(CONFIG.format(url=url), encoding="utf-8")
    try:
        subprocess.run([python, "-m", "mkdocs", "build", "-q", "-f", config, "-d", out]
                       + (["--strict"] if strict else []),
                       cwd=source, check=True)
    finally:
        config.unlink()


def extract(tag, folder):
    """Writes the documentation's sources as they were at `tag` into `folder`."""
    data = subprocess.run(["git", "archive", "--format=tar", f"refs/tags/{tag}",
                           "mkdocs.yml", "docs"], cwd=REPO, check=True, stdout=subprocess.PIPE)
    with tarfile.open(fileobj=io.BytesIO(data.stdout)) as archive:
        archive.extractall(folder, filter="data")


def build_site(out, tags, base_url):
    releases = documented_releases(tags)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    print(DEV, flush=True)
    build(REPO, out / DEV, f"{base_url}{DEV}/", sys.executable, strict=True)
    with tempfile.TemporaryDirectory() as work:
        for version, tag in releases:
            print(version, flush=True)
            source = Path(work) / version
            extract(tag, source)
            # Not strict: a published tag can't be mended, so a warning must not stop the site.
            build(source, out / version, f"{base_url}{version}/",
                  python_for(source / "docs/requirements.txt", Path(work)), strict=False)
    folders = [DEV]
    if releases:
        # A copy, so the address stays while the release behind it changes.
        shutil.copytree(out / releases[0][0], out / LATEST)
        folders = [LATEST, DEV] + [version for version, _ in releases[1:]]
    write_redirects(out, folders, base_url)
    # GitHub Pages shows the root's 404 page for every address it doesn't have. Its links are
    # absolute, into the version it was built for.
    shutil.copyfile(out / folders[0] / "404.html", out / "404.html")
    (out / "versions.json").write_text(json.dumps(versions_json(releases), indent=2) + "\n",
                                       encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--out", type=Path, default=REPO / "site", help="folder to write")
    parser.add_argument("--release", action="append", metavar="TAG",
                        help="a release's tag (repeat it); default: the repository's tags")
    parser.add_argument("--base-url", default=BASE_URL, help="where the site will be served")
    args = parser.parse_args()
    tags = args.release
    if tags is None:
        tags = subprocess.run(["git", "tag", "--list", "v*"], cwd=REPO, check=True, text=True,
                              stdout=subprocess.PIPE).stdout.split()
    build_site(args.out.resolve(), tags, args.base_url.rstrip("/") + "/")


if __name__ == "__main__":
    main()
