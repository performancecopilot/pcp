#!/usr/bin/env python3
"""Delete old releases from Packagecloud to reclaim storage space.

The free Packagecloud plan has a small storage quota, and a couple of PCP
releases are enough to exhaust it.  This tool lists the packages in a
repository through the public Packagecloud API and removes every package that
belongs to an older release, keeping the most recent release (and any
explicitly protected versions) behind.

Releases are kept or removed as a whole, regardless of the distribution they
were uploaded for, so packages for distributions that no longer receive
builds are reclaimed as soon as a newer release exists.

Nothing is deleted without --delete, and the planned changes are printed
first, so a run without arguments is always a safe dry run.

Usage:
    export PACKAGECLOUD_TOKEN=...
    build/ci/packagecloud-cleanup.py
    build/ci/packagecloud-cleanup.py --delete
"""

import argparse
import base64
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request
from collections import namedtuple
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone

API_ROOT = "https://packagecloud.io/api/v1"
SITE_ROOT = "https://packagecloud.io"
USER_AGENT = "pcp-packagecloud-cleanup/1.0"
PAGE_SIZE = 100
DEFAULT_MAX_DELETE = 5000
SIZE_WORKERS = 16

# A PCP release is a dotted upstream version (7.2.3).  Packagecloud reports it
# directly for RPMs, but for DEBs it keeps the packaging revision in the
# version field too (7.2.3-1), so we strip an optional "-<revision>" suffix and
# group both forms under the same release.  Anything that does not look like a
# release is never deleted, since we cannot order it reliably.
RELEASE_RE = re.compile(r"^([0-9]+(?:\.[0-9]+)*)(?:-.+)?$")

Plan = namedtuple("Plan", "by_release ordered kept delete age_protected")


class PackagecloudError(Exception):
    def __init__(self, message, status=None):
        super().__init__(message)
        self.status = status


def release_of(version):
    """Return the upstream release for a package version, or None.

    Both the RPM form (7.2.3) and the DEB form (7.2.3-1) map to "7.2.3".
    Versions that do not look like a release return None and are kept.
    """
    if not isinstance(version, str):
        return None
    match = RELEASE_RE.match(version)
    return match.group(1) if match else None


def version_key(release):
    """Natural sort key so 7.2.10 sorts after 7.2.9."""
    key = []
    for part in re.split(r"([0-9]+)", release):
        if not part:
            continue
        if part.isdigit():
            key.append((0, int(part)))
        else:
            key.append((1, part))
    return key


def display_version(version):
    return version if isinstance(version, str) else "(unknown)"


def plural(count, word):
    return f"{count} {word}" + ("" if count == 1 else "s")


def parse_created_at(value):
    for fmt in ("%Y-%m-%dT%H:%M:%S.%fZ", "%Y-%m-%dT%H:%M:%SZ"):
        try:
            return datetime.strptime(value, fmt).replace(tzinfo=timezone.utc)
        except (TypeError, ValueError):
            pass
    return None


def release_has_recent_upload(packages, cutoff):
    """True if any package in a release was uploaded after the cutoff."""
    for package in packages:
        created = parse_created_at(package.get("created_at"))
        if created is not None and created > cutoff:
            return True
    return False


def retry_after(headers):
    value = headers.get("Retry-After") if headers else None
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


class PackagecloudClient:
    def __init__(self, user, repo, token, verbose=False):
        self.user = user
        self.repo = repo
        self.verbose = verbose
        self._authorization = "Basic " + base64.b64encode(
            f"{token}:".encode("utf-8")).decode("ascii")

    @staticmethod
    def _url(path):
        if path.startswith(("http://", "https://")):
            return path
        if path.startswith("/"):
            return SITE_ROOT + path
        return f"{API_ROOT}/{path.lstrip('/')}"

    def _request(self, method, path, retries=5):
        url = self._url(path)
        headers = {
            "Authorization": self._authorization,
            "User-Agent": USER_AGENT,
            "Accept": "application/json",
        }
        delay = 1.0
        for attempt in range(retries + 1):
            request = urllib.request.Request(url, headers=headers, method=method)
            try:
                with urllib.request.urlopen(request, timeout=60) as response:
                    return response.getcode(), response.headers, response.read()
            except urllib.error.HTTPError as error:
                body = error.read().decode("utf-8", "replace").strip()
                if error.code in (429, 500, 502, 503, 504) and attempt < retries:
                    wait = retry_after(error.headers)
                    if wait is None:
                        wait = delay
                        delay = min(delay * 2, 60)
                    if self.verbose:
                        print(f"{method} {url} returned HTTP {error.code}, "
                              f"retrying in {wait:.0f}s", file=sys.stderr)
                    time.sleep(wait)
                    continue
                raise PackagecloudError(
                    f"{method} {url}: HTTP {error.code}: {body}", error.code)
            except urllib.error.URLError as error:
                if attempt < retries:
                    if self.verbose:
                        print(f"{method} {url} failed ({error.reason}), "
                              f"retrying in {delay:.0f}s", file=sys.stderr)
                    time.sleep(delay)
                    delay = min(delay * 2, 60)
                    continue
                raise PackagecloudError(f"{method} {url}: {error.reason}")
        raise AssertionError("unreachable")

    def iter_packages(self):
        page = 1
        seen = 0
        while True:
            path = (f"repos/{self.user}/{self.repo}/packages.json"
                    f"?per_page={PAGE_SIZE}&page={page}")
            _, headers, body = self._request("GET", path)
            try:
                packages = json.loads(body.decode("utf-8"))
            except ValueError as error:
                raise PackagecloudError(f"invalid JSON from {path}: {error}")
            if not packages:
                return
            for package in packages:
                yield package
            seen += len(packages)
            total = headers.get("Total")
            if total is not None:
                try:
                    if seen >= int(total):
                        return
                except ValueError:
                    pass
            elif len(packages) < PAGE_SIZE:
                return
            page += 1

    def delete(self, package):
        self._request("DELETE", package["destroy_url"], retries=3)


def package_size(package):
    """Return the stored size of a package, or None if it cannot be fetched.

    Download URLs are public for public repositories and redirect to the
    storage backend, so a HEAD request gives us the exact byte count without
    needing a token or downloading anything.
    """
    url = package.get("download_url")
    if not url:
        return None
    try:
        request = urllib.request.Request(
            url, method="HEAD", headers={"User-Agent": USER_AGENT})
        with urllib.request.urlopen(request, timeout=60) as response:
            length = response.headers.get("Content-Length")
    except (urllib.error.URLError, OSError, ValueError):
        return None
    try:
        return int(length)
    except (TypeError, ValueError):
        return None


def estimate_sizes(plan):
    """Return {release: [size or None, ...]} for every package to be deleted."""
    victims = [(release, package)
               for release, packages in plan.delete.items()
               for package in packages]
    sizes = {}
    if not victims:
        return sizes
    with ThreadPoolExecutor(max_workers=SIZE_WORKERS) as pool:
        results = pool.map(lambda victim: package_size(victim[1]), victims)
        for (release, _), size in zip(victims, results):
            sizes.setdefault(release, []).append(size)
    return sizes


def human_size(total):
    for unit in ("B", "KiB", "MiB", "GiB", "TiB"):
        if total < 1024 or unit == "TiB":
            if unit == "B":
                return f"{total:.0f} B"
            return f"{total:.1f} {unit}"
        total /= 1024
    raise AssertionError("unreachable")


def build_plan(packages, keep, keep_versions, min_age_days, now=None):
    if now is None:
        now = datetime.now(timezone.utc)

    by_release = {}
    for package in packages:
        by_release.setdefault(release_of(package.get("version")), []).append(package)

    recognized = [release for release in by_release if release is not None]
    recognized.sort(key=version_key, reverse=True)
    unknown = None in by_release
    ordered = recognized + ([None] if unknown else [])

    cutoff = now - timedelta(days=min_age_days)
    kept = {}
    delete = {}
    age_protected = []

    for index, release in enumerate(recognized):
        if release in keep_versions:
            kept[release] = "protected"
            continue
        if index < keep:
            kept[release] = "newest"
            continue
        # Keep or delete a release as a whole, so a release's RPMs and DEBs
        # never get split: one recently uploaded package protects every
        # package in the release.
        packages = by_release[release]
        if min_age_days and release_has_recent_upload(packages, cutoff):
            age_protected.extend(packages)
            kept[release] = "recently uploaded"
        else:
            delete[release] = packages

    if unknown:
        kept[None] = "unrecognised version"

    return Plan(by_release, ordered, kept, delete, age_protected)


def print_plan(plan, args, sizes):
    package_count = sum(len(packages) for packages in plan.by_release.values())
    print(f"Repository: {args.user}/{args.repo}")
    print(f"Packages:   {package_count}")
    retention = f"keep newest {plural(args.keep, 'release')}"
    if plan.kept and any(reason == "protected" for reason in plan.kept.values()):
        protected = sorted(release for release, reason in plan.kept.items()
                           if reason == "protected")
        retention += ", protected: " + ", ".join(protected)
    print(f"Retention:  {retention}")
    print()

    print(f"{'Release':<16} {'Packages':>8} {'Distros':>7} {'Size':>11}  Action")
    total_delete = 0
    for release in plan.ordered:
        packages = plan.by_release[release]
        distributions = len({package.get("distro_version") for package in packages})
        if release in plan.delete:
            deleted = plan.delete[release]
            total_delete += len(deleted)
            if sizes:
                values = sizes.get(release, [])
                total = sum(value for value in values if value is not None)
                known = sum(1 for value in values if value is not None)
                size = human_size(total) if known else "?"
                if known and known < len(values):
                    size = "~" + size
            else:
                size = ""
            action = "delete"
        else:
            size = ""
            action = f"keep ({plan.kept.get(release, 'newest')})"
        print(f"{display_version(release):<16} {len(packages):>8} "
              f"{distributions:>7} {size:>11}  {action}")

    print()
    kept_count = package_count - total_delete
    if sizes:
        values = [value for version in sizes for value in sizes[version]]
        total = sum(value for value in values if value is not None)
        known = sum(1 for value in values if value is not None)
        if known:
            total_delete_size = human_size(total)
            if known < len(values):
                total_delete_size = "~" + total_delete_size
        else:
            total_delete_size = "size unknown"
    else:
        total_delete_size = "not estimated"
    print(f"Total: keep {plural(kept_count, 'package')}, "
          f"delete {plural(total_delete, 'package')} "
          f"({total_delete_size}, {plural(len(plan.delete), 'release')})")
    if plan.age_protected:
        recent = sum(1 for release, reason in plan.kept.items()
                     if reason == "recently uploaded")
        print(f"Note: {plural(recent, 'release')} "
              f"({plural(len(plan.age_protected), 'package')}) uploaded within "
              f"{args.min_age_days} days will be kept.")


def apply_plan(client, plan, args):
    total = sum(len(packages) for packages in plan.delete.values())
    if total > args.max_delete and not args.force:
        sys.stdout.flush()
        print(f"Refusing to delete {total} packages; --max-delete is "
              f"{args.max_delete} (use --force to override).", file=sys.stderr)
        return 1

    if not args.yes and sys.stdin.isatty():
        answer = input(f"Delete {total} packages from "
                       f"{args.user}/{args.repo}? [y/N] ")
        if answer.strip().lower() not in ("y", "yes"):
            print("Aborted, nothing deleted.")
            return 1

    deleted = 0
    failures = []
    for release in sorted(plan.delete, key=version_key, reverse=True):
        packages = plan.delete[release]
        print(f"Deleting {release} ({plural(len(packages), 'package')}) ... ",
              end="", flush=True)
        ok = 0
        for package in packages:
            filename = package.get("filename", "(unknown)")
            try:
                client.delete(package)
            except PackagecloudError as error:
                if error.status == 404:
                    ok += 1
                else:
                    failures.append((filename, error))
                    if args.verbose:
                        print(f"failed: {filename}: {error}", file=sys.stderr)
                    continue
            else:
                ok += 1
            if args.verbose:
                print(f"deleted: {filename}", file=sys.stderr)
        deleted += ok
        print(f"done ({ok} deleted, {len(packages) - ok} failed)")

    print()
    print(f"Deleted {plural(deleted, 'package')}.")
    if failures:
        sys.stdout.flush()
        print(f"{plural(len(failures), 'deletion')} failed:", file=sys.stderr)
        for filename, error in failures:
            print(f"  {filename}: {error}", file=sys.stderr)
        return 1
    return 0


def load_packages(path):
    with open(path, encoding="utf-8") as stream:
        packages = json.load(stream)
    if not isinstance(packages, list):
        raise ValueError(f"{path} does not contain a JSON array of packages")
    return packages


def main():
    parser = argparse.ArgumentParser(
        description="Delete old releases from Packagecloud to reclaim storage.")
    parser.add_argument("--user", default="performancecopilot",
                        help="repository owner (default: %(default)s)")
    parser.add_argument("--repo", default="pcp",
                        help="repository name (default: %(default)s)")
    parser.add_argument("--token",
                        help="Packagecloud API token "
                             "(default: $PACKAGECLOUD_TOKEN)")
    parser.add_argument("--keep", type=int, default=1, metavar="N",
                        help="number of newest releases to keep "
                             "(default: %(default)s)")
    parser.add_argument("--keep-version", action="append", default=[],
                        metavar="RELEASE",
                        help="never delete RELEASE, e.g. 7.2.2 (repeatable, "
                             "comma-separated)")
    parser.add_argument("--min-age-days", type=int, default=0, metavar="DAYS",
                        help="never delete packages uploaded in the last DAYS days")
    parser.add_argument("--max-delete", type=int, default=DEFAULT_MAX_DELETE,
                        metavar="N",
                        help="refuse to delete more than N packages "
                             "(default: %(default)s)")
    parser.add_argument("--force", action="store_true",
                        help="ignore --max-delete")
    parser.add_argument("--delete", action="store_true",
                        help="actually delete the packages (default is a dry run)")
    parser.add_argument("--yes", action="store_true",
                        help="do not ask for confirmation before deleting")
    parser.add_argument("--no-sizes", dest="sizes", action="store_false",
                        help="skip the download size estimate")
    parser.add_argument("--packages-json", metavar="FILE",
                        help="read a saved packages.json response instead of "
                             "querying the API")
    parser.add_argument("--verbose", action="store_true",
                        help="print every deleted package")
    args = parser.parse_args()

    if args.keep < 0:
        parser.error("--keep must not be negative")
    if args.min_age_days < 0:
        parser.error("--min-age-days must not be negative")
    if args.max_delete < 0:
        parser.error("--max-delete must not be negative")

    keep_versions = set()
    for value in args.keep_version:
        for part in value.split(","):
            part = part.strip()
            if not part:
                continue
            # --keep-version takes a release (7.2.2), not a package version
            # such as the DEB form 7.2.2-1, which would silently match no
            # release and leave that release eligible for deletion.
            if release_of(part) != part:
                parser.error(f"--keep-version {part} is not a release "
                             "(expected a form like 7.2.2)")
            keep_versions.add(part)

    token = args.token or os.environ.get("PACKAGECLOUD_TOKEN")
    if args.delete and not token:
        parser.error("PACKAGECLOUD_TOKEN is not set (or pass --token)")

    client = None
    if args.packages_json:
        try:
            packages = load_packages(args.packages_json)
        except (OSError, ValueError) as error:
            parser.error(str(error))
    else:
        client = PackagecloudClient(args.user, args.repo, token, args.verbose)
        print(f"Fetching packages from {args.user}/{args.repo} ...",
              file=sys.stderr)
        try:
            packages = list(client.iter_packages())
        except PackagecloudError as error:
            print(f"error: {error}", file=sys.stderr)
            if error.status == 401:
                print("Check that PACKAGECLOUD_TOKEN is valid.", file=sys.stderr)
            return 1

    if not packages:
        print(f"No packages found in {args.user}/{args.repo}.")
        return 0

    known_releases = {release_of(package.get("version")) for package in packages}
    known_releases.discard(None)
    for release in sorted(keep_versions - known_releases):
        print(f"warning: --keep-version {release} is not in the repository",
              file=sys.stderr)

    plan = build_plan(packages, args.keep, keep_versions, args.min_age_days)
    sizes = estimate_sizes(plan) if args.sizes and plan.delete else {}
    print_plan(plan, args, sizes)

    if not plan.delete:
        print("Nothing to delete.")
        return 0
    if not args.delete:
        print()
        print("dry run: no packages deleted (use --delete to apply)")
        return 0

    if client is None:
        client = PackagecloudClient(args.user, args.repo, token, args.verbose)

    try:
        return apply_plan(client, plan, args)
    except PackagecloudError as error:
        print(f"error: {error}", file=sys.stderr)
        if error.status == 401:
            print("Check that PACKAGECLOUD_TOKEN is valid.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print("\nInterrupted.", file=sys.stderr)
        sys.exit(130)
