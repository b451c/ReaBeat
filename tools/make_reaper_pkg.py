#!/usr/bin/env python3
"""Build ReaBeat-<version>.ReaperPkg: one installer file for every platform.

.ReaperPkg is REAPER's own package format (REAPER 7.86+). It is installed with
"File: Import configuration/package..." and needs neither ReaPack nor a network.
Format: https://www.reaper.fm/sdk/reaper-package-info.txt

File names and platforms are taken from index.xml, so the package always installs
exactly the files ReaPack would install, under the same names.

Usage at release time: tools/README.md. Python 3.8+, standard library only.
"""

import argparse
import time
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

from make_reapack_archive import die, find_asset, sniff_machine, target_path

# ReaPack platform -> directory prefix in the package. win64 maps to os_win_64
# because both ReaPack and REAPER use the x64 build on ARM64EC Windows too.
PREFIX = {
    "darwin-arm64": "os_mac_arm64/", "darwin64": "os_mac_x86_64/",
    "win64": "os_win_64/", "linux64": "os_linux_x86_64/",
    "linux-aarch64": "os_linux_aarch64/", "all": "",
}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("index", type=Path)
    ap.add_argument("version")
    ap.add_argument("assets", type=Path, help="folder with the release assets")
    ap.add_argument("--repo-root", type=Path, help="checkout (toolbar icons)")
    ap.add_argument("--model", type=Path, help="beat_this_final0.onnx to include")
    ap.add_argument("--license", type=Path, action="append", default=[],
                    help="text file to install in Docs/ReaBeat; repeatable")
    ap.add_argument("-o", "--out-dir", type=Path, default=Path("."))
    args = ap.parse_args()

    root = ET.parse(args.index).getroot()
    repo = root.get("name")
    files, stamp, changelog = {}, None, ""

    for cat in root.findall("category"):
        for pkg in cat.findall("reapack"):
            versions = pkg.findall("version")
            if pkg.get("type") == "extension":
                versions = [v for v in versions if v.get("name") == args.version]
                if len(versions) != 1:
                    die("version %s not in the index" % args.version)
                stamp = time.strptime(versions[0].get("time")[:19],
                                      "%Y-%m-%dT%H:%M:%S")[:6]
                changelog = versions[0].findtext("changelog") or ""
            elif args.repo_root is None:
                continue  # icons are repository files
            for src in versions[-1].findall("source"):
                platform = src.get("platform", "all")
                if platform not in PREFIX:
                    die("no package prefix for platform " + platform)
                url = src.text.strip()
                in_repo = "/releases/download/" not in url
                local = find_asset(url, args.assets,
                                   args.repo_root if in_repo else None)
                got = sniff_machine(local.read_bytes())
                if got and got != platform:
                    die("%s is a %s binary, listed for %s" % (local, got, platform))
                target = target_path(src.get("type") or pkg.get("type"), repo,
                                     cat.get("name"), src.get("file") or pkg.get("name"))
                files[PREFIX[platform] + target] = local.read_bytes()

    if args.model:
        # ModelManager::getModelPath looks next to the plugin first
        files["UserPlugins/beat_this_final0.onnx"] = args.model.read_bytes()
    for text in args.license:
        files["Docs/ReaBeat/" + text.name] = text.read_bytes()

    info = ('NAME "ReaBeat"\nAUTHOR "b451c"\nVERSION "%s"\n'
            'URL "https://github.com/b451c/ReaBeat"\nINFO "changelog.txt"\n'
            % args.version)
    out = args.out_dir / ("ReaBeat-%s%s.ReaperPkg"
                          % (args.version, "-with-model" if args.model else ""))
    args.out_dir.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in [("reaper-package-info.txt", info.encode()),
                           ("changelog.txt", changelog.encode())] + sorted(files.items()):
            entry = zipfile.ZipInfo(name, stamp)
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o644 << 16
            z.writestr(entry, data)
    print("%s (%.1f MB)" % (out, out.stat().st_size / 1e6))
    for name in sorted(files):
        print("  " + name)


if __name__ == "__main__":
    main()
