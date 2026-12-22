# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""python -m unittest discover -s tools/docs-site (the docs workflow runs it)."""

import tempfile
import unittest
from pathlib import Path

import build_docs_site as site


class Releases(unittest.TestCase):
    def test_from_0_5_newest_first(self):
        tags = ["v0.4.0", "v0.5.0", "v0.10.0", "v0.5.2", "v0.9.1", "v0.6.0-rc1", "other"]
        self.assertEqual([v for v, _ in site.documented_releases(tags)],
                         ["0.10.0", "0.9.1", "0.5.2", "0.5.0"])

    def test_latest_is_the_newest_release(self):
        entries = site.versions_json(site.documented_releases(["v0.5.0", "v0.5.1"]))
        self.assertEqual([(e["version"], e["aliases"]) for e in entries],
                         [("dev", []), ("0.5.1", ["latest"]), ("0.5.0", [])])


class Redirects(unittest.TestCase):
    def test_old_addresses_lead_to_the_first_version_with_the_page(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            for page in ("latest/index.html", "latest/posts/api/index.html", "latest/404.html",
                         "dev/index.html", "dev/new/index.html", "0.5.0/gone/index.html"):
                (out / page).parent.mkdir(parents=True, exist_ok=True)
                (out / page).write_text("page")
            site.write_redirects(out, ["latest", "dev", "0.5.0"], "https://example.org/docs/")

            def target(page):
                return (out / page).read_text(encoding="utf-8")

            self.assertIn('location.replace("latest/"', target("index.html"))
            self.assertIn('location.replace("../../latest/posts/api/"',
                          target("posts/api/index.html"))
            self.assertIn('location.replace("../dev/new/"', target("new/index.html"))
            self.assertIn('location.replace("../0.5.0/gone/"', target("gone/index.html"))
            self.assertIn('href="https://example.org/docs/dev/new/"', target("new/index.html"))
            self.assertFalse((out / "404.html").exists())


if __name__ == "__main__":
    unittest.main()
