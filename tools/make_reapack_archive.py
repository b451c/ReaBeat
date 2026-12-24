#!/usr/bin/env python3
"""Build a ReaPack offline archive (.ReaPackArchive) without a running REAPER.

Input : a ReaPack index.xml, a package version, target platform(s) and a folder
        with the release assets (named as in the source URLs).
Output: <index name>-<version>-<platform>.ReaPackArchive

The format is what ReaPack itself writes in ExportTask::start()
(src/archive_tasks.cpp:39-94) and reads in Archive::import()
(src/archive.cpp:73-162). Line numbers: github.com/cfillion/reapack, 1b5ef48.

  * plain ZIP, deflate, '/' separators, no directory entries
    (archive.cpp:247-301, path.join(false))
  * "toc"                        table of contents (archive_tasks.cpp:32,79)
  * "ReaPack/cache/<repo>.xml"   the repository index (index.cpp pathFor)
  * "<target path>"              each installed file, relative to the REAPER
                                 resource path, e.g. UserPlugins/reaper_x.dll

  toc lines (5 character prefix, archive.cpp:87-105):
    REPO <name>|<url>|<enabled 0/1>|<autoinstall 0/1/2>   (Remote::toString)
    PACK "<category>" "<package>" "<version>" <flags>     (std::quoted)
         flags: 0 = none, 1 = pinned, 2 = pre-releases enabled

On import ReaPack loads the embedded index, keeps the sources that match the
RUNNING platform and extracts only those target paths. Files of other platforms
in the ZIP are ignored, so one archive may serve several platforms as long as no
two of them use the same target path for different content (this script refuses
to build such an archive).

Usage at release time: tools/README.md. Python 3.8+, standard library only.
"""

import argparse
import hashlib
import re
import sys
import time
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path
from urllib.parse import unquote, urlsplit

# The URL from the README: importing the archive overwrites the user's entry
DEFAULT_URL = "https://raw.githubusercontent.com/b451c/ReaBeat/main/index.xml"

# Platform::parse (platform.cpp:65-96): index string -> machines it matches.
# win64 also matches windows-arm64ec when the version has no explicit
# windows-arm64ec source (index_v1.cpp:120-131).
MACHINES = {
    "all": {"darwin32", "darwin64", "darwin-arm64", "linux32", "linux64",
            "linux-armv7l", "linux-aarch64", "win32", "win64", "windows-arm64ec"},
    "darwin": {"darwin32", "darwin64", "darwin-arm64"},
    "linux": {"linux32", "linux64", "linux-armv7l", "linux-aarch64"},
    "windows": {"win32", "win64", "windows-arm64ec"},
}
for _m in list(MACHINES["all"]):
    MACHINES[_m] = {_m}

# Source::targetPath (source.cpp:92-171); types whose path has no category.
FLAT_DIRS = {
    "extension": "UserPlugins", "data": "Data", "theme": "ColorThemes",
    "langpack": "LangPack", "webinterface": "reaper_www_root",
    "projecttpl": "ProjectTemplates", "tracktpl": "TrackTemplates",
    "midinotenames": "MIDINoteNames",
}
TREE_DIRS = {"script": "Scripts", "effect": "Effects",
             "autoitem": "AutomationItems", "keymap": "KeyMaps"}

# First bytes of a binary -> machine, to catch an asset under the wrong name.
def sniff_machine(data):
    if data[:4] == b"\xcf\xfa\xed\xfe":
        return {0x0100000C: "darwin-arm64", 0x01000007: "darwin64"}.get(
            int.from_bytes(data[4:8], "little"))
    if data[:4] == b"\x7fELF":
        return {0x3E: "linux64", 0xB7: "linux-aarch64", 0x28: "linux-armv7l",
                0x03: "linux32"}.get(int.from_bytes(data[18:20], "little"))
    if data[:2] == b"MZ":
        pe = int.from_bytes(data[0x3C:0x40], "little")
        return {0x8664: "win64", 0x14C: "win32"}.get(
            int.from_bytes(data[pe + 4:pe + 6], "little"))
    return None


def die(msg):
    sys.exit("error: " + msg)


def check_binary(local, platform, version):
    """Contents of a release binary. Stops unless it is one for this platform and,
    for the plugin itself, of this version: its window title contains "v<version>"."""
    data = local.read_bytes()
    got = sniff_machine(data)
    if got != platform:
        die("%s is %s, listed for %s"
            % (local, "a %s binary" % got if got else "not a binary", platform))
    if local.name.startswith("reaper_") and b"v%s\0" % version.encode() not in data:
        found = re.search(rb"\0v(\d+\.\d+\.\d+)\0", data)
        die("%s is not version %s%s" % (local, version, ", it is version %s"
            % found.group(1).decode() if found else ""))
    return data


def verify(package, expected):
    """Compare a finished package with the files it was made from.
    expected: name in the package -> (source as text, contents)"""
    if not package.is_file():
        die("missing file %s" % package)
    bad = 0
    with zipfile.ZipFile(package) as z:
        names = z.namelist()
        print("%s (%.1f MB)" % (package, package.stat().st_size / 1e6))
        for name in names + sorted(set(expected) - set(names)):
            data = z.read(name) if name in names else None
            source, wanted = expected.get(name, ("nothing", None))
            state = "ok" if data is not None and data == wanted else "BAD"
            bad += state != "ok"
            print("%-3s %s\n      %s\n   <- %s\n      %s"
                  % (state, name, describe(data), source, describe(wanted)))
        if len(names) != len(set(names)):
            die("%s contains a name twice" % package)
    if bad:
        die("%d of the files in %s are wrong" % (bad, package))
    print("verified: %d files" % len(names))


def describe(data):
    return "missing" if data is None else "%10d bytes  sha256 %s" % (
        len(data), hashlib.sha256(data).hexdigest())


def quoted(text):
    """std::quoted, used for the PACK fields (archive_tasks.cpp:67-71)."""
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def split_path(path):
    """Path::append(input, traversal=false): '.' and '..' are dropped."""
    return [p for p in re.split(r"[\\/]+", path) if p not in ("", ".", "..")]


def target_path(pkg_type, repo, category, filename):
    if pkg_type in FLAT_DIRS:
        return "/".join([FLAT_DIRS[pkg_type]] + split_path(filename))
    if pkg_type in TREE_DIRS:
        parts = []
        for p in re.split(r"[\\/]+", category + "/" + filename):
            if p == "..":
                parts = parts[:-1]
            elif p not in ("", "."):
                parts.append(p)
        return "/".join([TREE_DIRS[pkg_type], repo] + parts)
    die("unsupported type '%s'" % pkg_type)


def check_remote(name, url):
    """validateName / validateUrl (remote.cpp:29-55). ReaPack silently drops
    the whole repository when one of them fails (remote.cpp:73-74, 145)."""
    if not re.fullmatch(r'[^*\\:<>?/|"\x00-\x1f\x7f]+', name) or re.fullmatch(
            r"[. ].*|.+[. ]|CLOCK\$|COM\d|LPT\d", name, re.I):
        die("invalid repository name %r" % name)
    if not re.fullmatch(r"(?:[a-zA-Z0-9._~:/?#\[\]@!$&'()*+,;=-]|%[a-f0-9]{2})+", url):
        die("invalid repository url %r" % url)


def find_asset(url, assets, repo_root):
    parts = [unquote(p) for p in urlsplit(url).path.split("/") if p]
    if ("releases" in parts and "download" in parts) or repo_root is None:
        candidate = assets / parts[-1]
    else:
        # github.com/<user>/<repo>/raw/<ref>/<path>, raw.githubusercontent.com/
        # <user>/<repo>/<ref>/<path>
        skip = 4 if len(parts) > 2 and parts[2] == "raw" else 3
        candidate = repo_root.joinpath(*parts[skip:])
    if not candidate.is_file():
        die("missing file %s (for %s)" % (candidate, url))
    return candidate


def write_zip(out, content, stamp):
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name, (_, data) in content.items():
            info = zipfile.ZipInfo(name, stamp)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, data)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("index", type=Path)
    ap.add_argument("version", help="version name exactly as in the index")
    ap.add_argument("platform", help="win64, darwin-arm64, ..., a comma "
                    "separated list, or 'all' (every platform the version has)")
    ap.add_argument("assets", type=Path, help="folder with the release assets")
    ap.add_argument("-o", "--out-dir", type=Path, default=Path("."))
    ap.add_argument("--url", default=DEFAULT_URL,
                    help="repository URL stored in the archive (updates come "
                         "from it); default: %(default)s")
    ap.add_argument("--package", default="reaper_reabeat",
                    help="package name (reapack name=...); default: %(default)s")
    ap.add_argument("--extra", action="append", default=[], metavar="PACKAGE",
                    help="also include the latest version of this package "
                         "(e.g. the toolbar icons); repeatable")
    ap.add_argument("--repo-root", type=Path,
                    help="checkout used for sources that are repository files")
    ap.add_argument("--verify", action="store_true",
                    help="build nothing; compare the package in OUT_DIR with the assets")
    args = ap.parse_args()

    index_bytes = args.index.read_bytes()
    root = ET.fromstring(index_bytes)
    if root.tag != "index" or root.get("version") != "1":
        die("not a version 1 ReaPack index")
    repo = root.get("name") or die("the index has no name")
    check_remote(repo, args.url)

    def lookup(name):
        for cat in root.findall("category"):
            for pkg in cat.findall("reapack"):
                if pkg.get("name") == name:
                    return cat, pkg
        die("package %r not found" % name)

    jobs = [(args.package, args.version)]
    for extra in args.extra:
        jobs.append((extra, lookup(extra)[1].findall("version")[-1].get("name")))

    # machines to serve
    versions = {}
    for name, wanted in jobs:
        cat, pkg = lookup(name)
        match = [v for v in pkg.findall("version") if v.get("name") == wanted]
        if len(match) != 1:
            die("version %s of %s: found %d times" % (wanted, name, len(match)))
        versions[name] = (cat.get("name"), pkg, match[0])

    main_sources = versions[args.package][2].findall("source")
    if args.platform == "all":
        machines = sorted(set().union(*(
            MACHINES.get(s.get("platform", "all"), set()) for s in main_sources)))
    else:
        machines = args.platform.split(",")
        for m in machines:
            if MACHINES.get(m) != {m}:
                die("unknown platform %r (use one of: %s)"
                    % (m, ", ".join(sorted(MACHINES["all"]))))

    toc = ["REPO %s|%s|1|2" % (repo, args.url)]
    files = {}  # target path -> local file

    for name, _ in jobs:
        category, pkg, ver = versions[name]
        toc.append("PACK %s %s %s 0" % (
            quoted(category), quoted(name), quoted(ver.get("name"))))

        for machine in machines:
            count, seen = 0, set()
            for src in ver.findall("source"):
                if machine not in MACHINES.get(src.get("platform", "all"), set()):
                    continue
                target = target_path(src.get("type") or pkg.get("type"), repo,
                                     category, src.get("file") or name)
                if target in seen:  # Version::addSource, version.cpp:65-66
                    continue
                seen.add(target)
                count += 1
                url = src.text.strip()
                local = find_asset(url, args.assets, args.repo_root)
                data = (check_binary(local, machine, args.version)
                        if pkg.get("type") == "extension" else local.read_bytes())
                digest = "1220" + hashlib.sha256(data).hexdigest()
                if src.get("hash") and src.get("hash") != digest:
                    die("%s does not match its hash in the index" % local)
                if target in files and files[target].read_bytes() != data:
                    die("%s differs between platforms (%s, %s): build separate "
                        "archives or give the file a unique name per platform"
                        % (target, files[target].name, local.name))
                files.setdefault(target, local)
            if not count:
                die("%s has no files for %s" % (name, machine))

    # fixed timestamps: the same input always gives the same archive
    stamp = time.strptime((versions[args.package][2].get("time")
                           or "2026-01-01T00:00:00Z")[:19], "%Y-%m-%dT%H:%M:%S")[:6]
    label = "all" if args.platform == "all" else "+".join(machines)
    out = args.out_dir / ("%s-%s-%s.ReaPackArchive" % (repo, args.version, label))

    content = {"toc": ("(generated)", ("\n".join(toc) + "\n").encode("utf-8")),
               "ReaPack/cache/%s.xml" % repo: (args.index, index_bytes)}
    content.update((target, (local, local.read_bytes())) for target, local in files.items())
    if not args.verify:
        write_zip(out, content, stamp)
    print("\n".join(toc))
    verify(out, content)


if __name__ == "__main__":
    main()
