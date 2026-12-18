# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reports, verifies and collects the vcpkg binaries a CI job took from the NuGet feed.

vcpkg restores and uploads ports on its own (.github/actions/vcpkg-nuget-cache) but checks
nothing about what it downloads: a package is found by name and ABI hash, and the hash comes
from the build inputs, not from the binary. Anyone holding a token that can write packages
could replace one. So main's CI attests every package it uploads (a Sigstore-signed statement
that ci.yml on refs/heads/main produced that exact file), and every job runs this after
Configure, before anything restored is executed:

  --verify   downloads each restored package again and looks up its attestations.
             - Attested by ci.yml on main: kept.
             - No attestation (or no longer on the feed): a cache miss. The port and the ports
               that depend on it are removed from the installed tree, and the workflow
               configures again to build them from source (outputs rebuild=true, and the binary
               sources for that second Configure in rebuild-sources).
             - Attested, but the attestation does not verify (made by another workflow, ref or
               a self-hosted runner): someone made it on purpose. The job fails.
             - The verifier itself cannot run (gh cannot load Sigstore's trust root, the network
               fails) even after retries: a cache miss with a warning, never a failure, since
               the binary is not used.
             - GitHub's API rate limit stops a lookup: the job fails with an error that says so,
               to be run again later. The remaining packages are not looked up (each call would
               spend more of the limit), and nothing is built from source.
  --replace  (main, with --verify) first deletes each unattested version from the feed, so the
             rebuild uploads an attested one in its place; otherwise the feed keeps the
             unattested version (GitHub refuses a second upload of a version) and every run
             rebuilds the port.
  --collect  downloads the packages this job built and uploaded into --out, for the attest step
             that follows. A package whose upload failed because the feed already had that
             version (another job uploaded it first) is left to the job that uploaded it.

It also writes the restored and built counts to the job summary.
"""

import argparse
import base64
import concurrent.futures
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys
import threading
import time
import urllib.error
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
        try:
            index = self.get_json(f"{self.registrations}/{package_id.lower()}/index.json")
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None
            raise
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


def gh(*args):
    return subprocess.run(["gh", *args], capture_output=True, text=True)


def run_started_at():
    out = gh("api", f"repos/{os.environ['GITHUB_REPOSITORY']}/actions/runs/{os.environ['GITHUB_RUN_ID']}",
             "--jq", ".run_started_at")
    return parse_time(out.stdout.strip()) if out.returncode == 0 else None


def parse_time(text):
    if not text:
        return None
    return datetime.datetime.fromisoformat(text.replace("Z", "+00:00"))


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


# GitHub's answer when the job's token has used up its API requests: the primary limit ("HTTP 403:
# API rate limit exceeded for installation"), shared by every job of the repository, or the
# secondary one ("You have exceeded a secondary rate limit", formerly "abuse detection mechanism").
# Retrying soon does not help.
RATE_LIMITED = re.compile(r"rate.?limit|abuse detection", re.I)

# Set once any lookup hits the rate limit: the packages not checked yet are not looked up (each
# call would spend more of the limit and fail the same way), and the job fails.
RATE_LIMIT_HIT = threading.Event()


def attestation_count(path, repo):
    """How many attestations the repository holds for the file: 0 on a 404, None if unknown."""
    digest = sha256(path)
    for attempt in range(3):
        if RATE_LIMIT_HIT.is_set():
            return None
        result = gh("api", f"repos/{repo}/attestations/sha256:{digest}", "--jq", ".attestations | length")
        if result.returncode == 0:
            return int(result.stdout.strip() or 0)
        if "HTTP 404" in result.stderr:
            return 0
        if RATE_LIMITED.search(result.stderr + "\n" + result.stdout):
            RATE_LIMIT_HIT.set()
            return None
        time.sleep(5 * (attempt + 1))
    return None


# gh's output when the verifier cannot run at all, as opposed to a verification that ran and
# failed: Sigstore's trust root (TUF) could not be loaded, or the network failed. Anything else,
# except a rate limit (RATE_LIMITED), counts as a failed verification.
VERIFIER_UNAVAILABLE = re.compile(
    r"verifier (is )?not available|verifiers? could (not|n't) be initiali[sz]ed|creating sigstore verifier"
    r"|choose verifier|initiali[sz]ation may have failed|\btuf\b|trusted.?root"
    r"|HTTP (408|429|5\d\d)|timed? ?out|timeout|connection (reset|refused)|no such host"
    r"|TLS handshake|unexpected EOF|temporary failure",
    re.I)


def verifier_outcome(output):
    """How to read a failed `gh attestation verify` from its output: "rate-limited", "unavailable"
    (the verifier could not run; worth retrying) or "verdict" (it ran and said no)."""
    if RATE_LIMITED.search(output):
        return "rate-limited"
    if VERIFIER_UNAVAILABLE.search(output):
        return "unavailable"
    return "verdict"


# How the summary starts the detail of a package that could not be checked, which it warns about.
UNVERIFIED = "the attestation verifier could not run:"

# gh keeps Sigstore's trust root in a cache shared by every `gh attestation verify`: run one at a
# time, so parallel first runs do not race to fill it (which fails as "verifier not available").
VERIFY_LOCK = threading.Lock()


def verify(path, repo):
    """("ok" | "fail" | "unavailable" | "rate-limited", detail): whether one of the file's
    attestations comes from ci.yml on main on a hosted runner, or that the verifier could not run,
    even after retries, or that GitHub's API rate limit stopped it."""
    detail = ""
    for attempt in range(5):
        with VERIFY_LOCK:
            if RATE_LIMIT_HIT.is_set():
                return "rate-limited", detail
            result = gh("attestation", "verify", path, "--repo", repo,
                        "--signer-workflow", f"{repo}/.github/workflows/ci.yml",
                        "--source-ref", "refs/heads/main", "--deny-self-hosted-runners")
        if result.returncode == 0:
            return "ok", ""
        output = (result.stderr or "") + "\n" + (result.stdout or "")
        detail = (output.strip().splitlines() or [""])[-1]
        outcome = verifier_outcome(output)
        if outcome == "rate-limited":
            RATE_LIMIT_HIT.set()
            return "rate-limited", detail
        if outcome == "verdict":
            # It ran and said no. Check once more, in case the failure was not a verdict.
            if attempt >= 1:
                return "fail", detail
        if attempt < 4:
            time.sleep(10 * 2 ** attempt)
    return "unavailable", detail


def delete_version(owner, package_id, version):
    """Deletes one version of a NuGet package with the job's token. Returns an error or None."""
    kind = gh("api", f"users/{owner}", "--jq", ".type").stdout.strip()
    base = f"/orgs/{owner}" if kind == "Organization" else f"/users/{owner}"
    listing = gh("api", "--paginate", f"{base}/packages/nuget/{package_id}/versions",
                 "--jq", '.[] | "\\(.id) \\(.name)"')
    if listing.returncode != 0:
        return f"listing its versions failed: {listing.stderr.strip()}"
    versions = [line.split(" ", 1) for line in listing.stdout.splitlines() if " " in line]
    ids = [vid for vid, name in versions if name.lower() == version.lower()]
    if not ids:
        return f"version {version} is not listed"
    # GitHub refuses to delete the last version of a package: delete the package instead.
    if len(versions) == 1:
        result = gh("api", "-X", "DELETE", f"{base}/packages/nuget/{package_id}")
    else:
        result = gh("api", "-X", "DELETE", f"{base}/packages/nuget/{package_id}/versions/{ids[0]}")
    return None if result.returncode == 0 else result.stderr.strip()


def remove_ports(build_dir, specs):
    """Removes ports, and the ports that depend on them, from the manifest's installed tree."""
    vcpkg = os.path.join(os.environ["VCPKG_ROOT"], "vcpkg.exe" if os.name == "nt" else "vcpkg")
    install_root = os.path.abspath(os.path.join(build_dir, "vcpkg_installed"))
    # Outside the source tree: vcpkg would find vcpkg.json and refuse to remove in manifest mode.
    cwd = os.environ.get("RUNNER_TEMP") or os.path.dirname(os.path.dirname(install_root))
    subprocess.run([vcpkg, "remove", "--recurse", f"--x-install-root={install_root}", *specs],
                   cwd=cwd, check=True)


def push_failed(package_id, failures):
    pattern = re.compile(r"(?<![\w.-])" + re.escape(package_id) + r"\.", re.I)
    return any(pattern.search(line) for line in failures)


def rebuild_sources(replace):
    """Binary sources for the Configure that builds the removed ports: never restore from the feed
    (it may still hold a version that could not be deleted); on main, upload what is built."""
    if not replace:
        return "clear"
    parts = ["clear"]
    for source in os.environ.get("VCPKG_BINARY_SOURCES", "").split(";"):
        if source.startswith("nuget,"):
            parts.append(re.sub(r",(readwrite|read|write)$", "", source) + ",write")
        elif source.startswith("nugettimeout,"):
            parts.append(source)
    return ";".join(parts)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--title", required=True)
    parser.add_argument("--out", required=True, help="where downloaded packages go")
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--replace", action="store_true")
    parser.add_argument("--collect", action="store_true")
    args = parser.parse_args()

    summary = []
    outputs = {}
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
                return package_id, None, None, None
            version, published, url = found
            path = os.path.join(directory, f"{package_id}.{version}.nupkg")
            feed.download(url, path)
            return package_id, path, version, parse_time(published)

        def check(package):
            """(package id, state, detail, version, whether --replace may delete it)."""
            package_id, path, version, published = fetch(package, verify_dir)
            if path is None:
                return package_id, "miss", "no longer on the feed", None, False
            # Verify first: for an attested package (nearly all of them, since only main uploads)
            # it answers alone, so the job spends one API call per package, not two.
            state, detail = verify(path, repo)
            if state == "rate-limited":
                return package_id, state, detail, version, False
            if state == "unavailable":
                return package_id, "miss", f"{UNVERIFIED} {detail}", version, False
            if state == "ok":
                return package_id, state, detail, version, False
            # It did not verify: no attestation at all is a cache miss, not a forgery.
            count = attestation_count(path, repo)
            if count is None and RATE_LIMIT_HIT.is_set():
                return package_id, "rate-limited", "", version, False
            if count is None:
                return package_id, "miss", f"{UNVERIFIED} its attestations could not be looked up", version, False
            if count == 0:
                # Uploaded by another job of this run, which attests it: leave it on the feed.
                ours = bool(published and started and published >= started)
                detail = "no attestation yet (uploaded during this run)" if ours else "no attestation"
                return package_id, "miss", detail, version, not ours
            # It has attestations: verify again, in case one was made since (by the job of this
            # run that uploaded the package). Only a second "no" fails the job.
            state, detail = verify(path, repo)
            if state == "unavailable":
                return package_id, "miss", f"{UNVERIFIED} {detail}", version, False
            return package_id, state, detail, version, False

        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            checked = list(pool.map(check, to_verify))
            collected = list(pool.map(lambda p: fetch(p, collect_dir), to_collect))

        if to_verify:
            ok = [c for c in checked if c[1] == "ok"]
            misses = [(p, c) for p, c in zip(to_verify, checked) if c[1] == "miss"]
            failed = [c for c in checked if c[1] == "fail"]
            limited = [c for c in checked if c[1] == "rate-limited"]
            summary += ["", f"Verified {len(ok)} of {len(checked)} restored packages against main's attestations."]
            for package_id, _, detail, _, _ in failed:
                print(f"::error::vcpkg binary {package_id} has an attestation that does not verify: {detail}")
                summary.append(f"- **attestation does not verify** `{package_id}`: {detail}")
            if failed:
                summary += ["", "A restored vcpkg binary carries an attestation that ci.yml on main did not "
                                "make: someone made it on purpose. Check the owner's Packages page and "
                                "security log before deleting the package."]
                status = 1
            if limited:
                reason = next((c[2] for c in limited if c[2]), "")
                print(f"::error::GitHub's API rate limit stopped the check of {len(limited)} restored vcpkg "
                      f"binaries: run the job again later. {reason}")
                summary += ["", f"GitHub's API rate limit stopped the check of {len(limited)} restored "
                                f"packages; nothing was built from source. Run the job again later. {reason}"]
                status = 1
            elif misses and not failed:
                summary += ["", "Not used; built from source instead, with the ports that depend on them:"]
                for _, (package_id, _, detail, version, deletable) in misses:
                    unverified = detail.startswith(UNVERIFIED)
                    line = f"- {'**warning** ' if unverified else ''}`{package_id}` {version or ''}: {detail}"
                    if args.replace and deletable:
                        error = delete_version(owner, package_id, version)
                        if error:
                            print(f"::warning::could not delete the unattested {package_id} {version} "
                                  f"from the feed: {error}. Every run rebuilds it until it is deleted "
                                  f"(gh api -X DELETE /user/packages/nuget/{package_id}).")
                            line += f"; **could not delete it from the feed**: {error}"
                        else:
                            line += "; deleted from the feed, the rebuild uploads an attested one"
                    if unverified:
                        print(f"::warning::vcpkg binary {package_id}: {detail}; building it from source")
                    else:
                        print(f"vcpkg binary {package_id} {version or ''}: {detail}; building it from source")
                    summary.append(line)
                remove_ports(args.build_dir, sorted({f"{p[0]}:{p[1]}" for p, _ in misses}))
                outputs["rebuild"] = "true"
                outputs["rebuild-sources"] = rebuild_sources(args.replace)

        if to_collect:
            attested = 0
            for package_id, path, _, _ in collected:
                if path is None:
                    print(f"::warning::built {package_id} but it is not on the feed (upload failed?)")
                elif push_failed(package_id, upload_failures):
                    os.remove(path)
                    print(f"{package_id}: the feed already had this version; the job that uploaded it attests it")
                else:
                    attested += 1
            summary += ["", f"Uploaded and collected for attestation: {attested} of {len(collected)} built packages."]
            outputs["attest-count"] = str(attested)

    if "GITHUB_OUTPUT" in os.environ and outputs:
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as out:
            out.writelines(f"{k}={v}\n" for k, v in outputs.items())
    print("\n".join(summary))
    if "GITHUB_STEP_SUMMARY" in os.environ:
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as out:
            out.write("\n".join(summary) + "\n\n")
    return status


if __name__ == "__main__":
    sys.exit(main())
