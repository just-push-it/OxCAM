# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reports, verifies and collects the vcpkg binaries a CI job took from the NuGet feed.

vcpkg restores and uploads ports on its own (.github/actions/vcpkg-nuget-cache) but checks
nothing about what it downloads: a package is found by name and ABI hash, and the hash comes
from the build inputs, not from the binary. Anyone holding a token that can write packages
could replace one. So main's CI attests every package it uploads (a Sigstore-signed statement
that ci.yml on refs/heads/main produced that exact file), and every job runs this after
Configure, before anything restored is executed:

  --verify   downloads each restored package again and checks its attestation with
             `gh attestation verify`. A package without one fails the job. The exception is a
             package uploaded by another job of this same run after it started: that job
             attests it when its own Configure ends, and later runs check it.
  --collect  downloads the packages this job built (and so uploaded) into --out, for the
             attest step that follows.

It also writes the restored and built counts to the job summary.
"""

import argparse
import base64
import concurrent.futures
import datetime
import json
import os
import re
import subprocess
import sys
import urllib.parse
import urllib.request


def log_text(build_dir):
    path = os.path.join(build_dir, "vcpkg-manifest-install.log")
    if not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read().replace("\r", "")


def installed_packages(build_dir):
    """(port, triplet, abi) of every package in the manifest's installed tree."""
    path = os.path.join(build_dir, "vcpkg_installed", "vcpkg", "status")
    with open(path, encoding="utf-8") as f:
        paragraphs = f.read().replace("\r", "").split("\n\n")
    result = []
    for paragraph in paragraphs:
        fields = {}
        for line in paragraph.splitlines():
            key, sep, value = line.partition(": ")
            if sep and not line.startswith(" "):
                fields[key] = value.strip()
        if "Feature" in fields or "Abi" not in fields:
            continue
        if fields.get("Status") != "install ok installed":
            continue
        result.append((fields["Package"], fields["Architecture"], fields["Abi"]))
    return result


class Feed:
    """The parts of the NuGet v3 protocol this needs, with basic auth."""

    def __init__(self, url, user, token):
        self.auth = "Basic " + base64.b64encode(f"{user}:{token}".encode()).decode()
        index = self.get_json(url)
        bases = [r["@id"] for r in index["resources"] if r["@type"].startswith("RegistrationsBaseUrl")]
        if not bases:
            raise RuntimeError(f"{url} lists no RegistrationsBaseUrl resource")
        self.registrations = bases[0].rstrip("/")

    def open(self, url):
        request = urllib.request.Request(url, headers={"Authorization": self.auth})
        opener = urllib.request.build_opener(StripAuthOnRedirect())
        return opener.open(request, timeout=600)

    def get_json(self, url):
        with self.open(url) as response:
            return json.load(response)

    def find(self, package_id, abi):
        """(version, published, download URL) of the version with this ABI hash, or None."""
        index = self.get_json(f"{self.registrations}/{package_id.lower()}/index.json")
        suffix = f"-vcpkg{abi}".lower()
        for page in index.get("items", []):
            leaves = page.get("items")
            if leaves is None:
                leaves = self.get_json(page["@id"]).get("items", [])
            for leaf in leaves:
                entry = leaf["catalogEntry"]
                if entry["version"].lower().endswith(suffix):
                    return entry["version"], entry.get("published"), leaf["packageContent"]
        return None

    def download(self, url, path):
        with self.open(url) as response, open(path, "wb") as out:
            while chunk := response.read(1 << 20):
                out.write(chunk)


class StripAuthOnRedirect(urllib.request.HTTPRedirectHandler):
    """Package downloads redirect to storage that must not receive the token."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        new = super().redirect_request(req, fp, code, msg, headers, newurl)
        if new is not None and urllib.parse.urlsplit(newurl).netloc != urllib.parse.urlsplit(req.full_url).netloc:
            new.remove_header("Authorization")
        return new


def run_started_at():
    out = subprocess.run(
        ["gh", "api", f"repos/{os.environ['GITHUB_REPOSITORY']}/actions/runs/{os.environ['GITHUB_RUN_ID']}",
         "--jq", ".run_started_at"],
        capture_output=True, text=True, check=True).stdout.strip()
    return parse_time(out)


def parse_time(text):
    if not text:
        return None
    return datetime.datetime.fromisoformat(text.replace("Z", "+00:00"))


def verify(path, repo):
    result = subprocess.run(
        ["gh", "attestation", "verify", path, "--repo", repo,
         "--signer-workflow", f"{repo}/.github/workflows/ci.yml",
         "--source-ref", "refs/heads/main", "--deny-self-hosted-runners"],
        capture_output=True, text=True)
    return result.returncode == 0, (result.stderr or result.stdout).strip().splitlines()[-1:] or [""]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--title", required=True)
    parser.add_argument("--out", required=True, help="where downloaded packages go")
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--collect", action="store_true")
    args = parser.parse_args()

    summary = []
    log = log_text(args.build_dir)
    if log is None:
        print(f"No vcpkg-manifest-install.log in {args.build_dir}: vcpkg did not run.")
        return 0

    total = re.search(r"^Installing 1/(\d+) ", log, re.M)
    restored = sum(int(n) for n in re.findall(r"^Restored (\d+) package\(s\) from", log, re.M))
    built_specs = re.findall(r"^Building (.+)\.\.\.$", log, re.M)
    built = set()
    for spec in built_specs:
        m = re.match(r"([^\[:]+)(?:\[[^\]]*\])?:([^@]+)@", spec)
        if m:
            built.add((m.group(1), m.group(2)))
    # vcpkg warns "<nuget> push ... failed with exit code N" when an upload fails. A failed
    # "install" is only a restore that did not find every package.
    upload_failures = [line for line in log.splitlines()
                       if re.search(r"\spush\s.*failed with exit code", line)]

    summary += [f"### vcpkg ports: {args.title}", "",
                "| Installed | Restored | Built | Upload failures |", "|---|---|---|---|",
                f"| {total.group(1) if total else 0} | {restored} | {len(built_specs)} | {len(upload_failures)} |"]
    if built_specs:
        summary += ["", "Built:"] + [f"- {s}" for s in built_specs]
    for line in upload_failures:
        print(f"::warning::{line}")

    status = 0
    packages = installed_packages(args.build_dir)
    to_verify = [p for p in packages if (p[0], p[1]) not in built] if args.verify else []
    to_collect = [p for p in packages if (p[0], p[1]) in built] if args.collect else []

    if to_verify or to_collect:
        repo = os.environ["GITHUB_REPOSITORY"]
        owner = os.environ["GITHUB_REPOSITORY_OWNER"]
        feed = Feed(f"https://nuget.pkg.github.com/{owner}/index.json", owner, os.environ["GH_TOKEN"])
        started = run_started_at() if to_verify else None
        verify_dir = os.path.join(args.out, "verify")
        collect_dir = os.path.join(args.out, "attest")
        os.makedirs(verify_dir, exist_ok=True)
        os.makedirs(collect_dir, exist_ok=True)

        def fetch(package, directory):
            port, triplet, abi = package
            package_id = f"{port}_{triplet}"
            found = feed.find(package_id, abi)
            if found is None:
                return package_id, None, None
            version, published, url = found
            path = os.path.join(directory, f"{package_id}.{version}.nupkg")
            feed.download(url, path)
            return package_id, path, parse_time(published)

        def check(package):
            package_id, path, published = fetch(package, verify_dir)
            if path is None:
                return package_id, "missing", "not on the feed"
            ok, detail = verify(path, repo)
            if ok:
                return package_id, "ok", ""
            if published and started and published >= started:
                return package_id, "pending", "uploaded during this run by another job; later runs verify it"
            return package_id, "fail", detail[0]

        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            checked = list(pool.map(check, to_verify))
            collected = list(pool.map(lambda p: fetch(p, collect_dir), to_collect))

        failed = [c for c in checked if c[1] in ("fail", "missing")]
        pending = [c for c in checked if c[1] == "pending"]
        if to_verify:
            summary += ["", f"Verified {len(checked) - len(failed) - len(pending)} of {len(checked)} restored "
                            "packages against main's attestations."]
        for package_id, state, detail in failed + pending:
            kind = "error" if state != "pending" else "warning"
            print(f"::{kind}::vcpkg binary {package_id}: {detail}")
            summary.append(f"- **{state}** `{package_id}`: {detail}")
        if failed:
            summary += ["", "A restored vcpkg binary has no attestation from main's CI. It may have been "
                            "replaced on the feed: check the owner's Packages page and security log, delete "
                            "the package, and rerun."]
            status = 1

        if to_collect:
            missing = [c[0] for c in collected if c[1] is None]
            for package_id in missing:
                print(f"::warning::built {package_id} but it is not on the feed (upload failed?)")
            count = len(collected) - len(missing)
            summary += ["", f"Uploaded and collected for attestation: {count} of {len(collected)} built packages."]
            if "GITHUB_OUTPUT" in os.environ:
                with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as out:
                    out.write(f"attest-count={count}\n")

    print("\n".join(summary))
    if "GITHUB_STEP_SUMMARY" in os.environ:
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as out:
            out.write("\n".join(summary) + "\n\n")
    return status


if __name__ == "__main__":
    sys.exit(main())
