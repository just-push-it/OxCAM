# DL-0130: A copy of the documentation for each release

- **Status:** implemented
- **Module:** tools/docs-site, .github/workflows/docs.yml
- **Patent gate:** low (citation only)
- **Author(s):** OxCAM contributors

## Problem

The documentation site showed main only, so someone running 0.5.1 read about things 0.5.1 does
not have. Issue #384 asks for a copy for each release from 0.5 on, `latest`, the development
docs, and a switch between them on each page. Addresses from before must keep working.

## Approach

Every publish builds the whole site again and deploys it in one piece:

| Address | Built from |
|---|---|
| `/OxCAM/dev/` | main |
| `/OxCAM/0.5.3/` and so on | the release's tag, `v0.5.3` |
| `/OxCAM/latest/` | a copy of the newest release's |
| `/OxCAM/<page>/` | a page that leads to the same page of `latest`, or of `dev` or the newest release that has it, keeping the heading |

A release's tag never changes, so building it again gives the same pages, and nothing but the tags
has to be stored. Each copy is built with the MkDocs versions its own `docs/requirements.txt`
names. A copy takes about 2.5 s and 6 MB, so this stays cheap for many releases (GitHub Pages
allows 1 GB).

The switch is Material for MkDocs's own. It reads `versions.json` in the site's root and stays on
the same page when the other version has it. The builder adds its setting to each version's
`mkdocs.yml`, because the tags of 0.5.0 to 0.5.3 don't have it.

A push to main publishes, and so does the end of a release workflow run. That second run is on
main (`workflow_run`), because the `github-pages` environment takes deployments from main only. The
list of versions is GitHub's published releases, without drafts and pre-releases, so a tag whose
release failed gets no copy.

**Not `mike`.** The issue suggests it. It keeps the built versions on a `gh-pages` branch and
commits to it on each publish. The site is deployed by a workflow today, so `mike` would need
either the Pages source changed in the repository settings, or a workflow that may push to the
repository and then deploys that branch. The built pages of each push to main would also stay in
the repository's history. The site layout and `versions.json` are the same as `mike`'s, so moving to it
later would not change any address.

## Sources

- Material for MkDocs, *Setting up versioning*,
  https://squidfunk.github.io/mkdocs-material/setup/setting-up-versioning/
- GitHub Docs, *Events that trigger workflows: workflow_run* and *Deployment branches and tags*,
  https://docs.github.com/en/actions

## Deviations from sources

`latest` is a copy instead of an alias made by `mike`, and the root holds a page for every old
address instead of one redirect for the home page.

## Correctness and tests

`tools/docs-site/test_build_docs_site.py` checks which tags get a copy and their order, that
`latest` is the newest release, and where the old addresses lead. The docs workflow runs it on each
pull request and then builds the whole site, all releases included.

## Known limitations

- A mistake in a release's documentation stays until the next release: its copy is the tag's.
- Old addresses of images (not pages) lead to the 404 page.
- Links from a release's pages to source files on GitHub go to main, as they were written.
