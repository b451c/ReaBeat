# Release tools

Two scripts build the offline packages of a release. Python 3.8+, no other modules. Both read file names and platforms from `index.xml`, so it must already contain the block of the new version (a local, unpushed change is fine).

Run them after CI has published the release, from the repository root. Work in directories outside the checkout:

```bash
V=2.1.0; OUT=/tmp/reabeat-$V
gh release download v$V --repo b451c/ReaBeat -D $OUT/assets
gh release download v2.0.0-model --repo b451c/ReaBeat -p beat_this_final0.onnx -D $OUT/model

# Each function builds its package, or only checks it with --verify
pkg() { python3 tools/make_reaper_pkg.py index.xml $V $OUT/assets --repo-root . -o $OUT/dist \
  --license LICENSE --license LICENSES/AGPL-3.0.txt --license THIRD_PARTY_NOTICES.md "$@"; }
archive() { python3 tools/make_reapack_archive.py index.xml $V all $OUT/assets --repo-root . -o $OUT/dist \
  --extra "ReaBeat toolbar icons" "$@"; }

# REAPER 7.86+ without and with the model; ReaPack
pkg && pkg --model $OUT/model/beat_this_final0.onnx && archive

# After the packages in $OUT/dist passed the install tests (published files are never replaced):
gh release upload v$V --repo b451c/ReaBeat $OUT/dist/*
```

The scripts write nothing when a file is missing or is not a binary, when a binary is listed for the wrong platform, when the plugin is not of version `$V` (its window title contains the version), or when two platforms would install different files under one name. The same input gives the same package.

Every build ends with a check: the package is opened again, and each file is listed with size and SHA-256 next to the file it came from. `--verify` runs only this check on an existing package and builds nothing. To check what users download, fetch the packages from the release into `$OUT/dist` and run `pkg --verify`, `pkg --verify --model ...` and `archive --verify`. GitHub's own checksums of the release files:

```bash
gh release view v$V --repo b451c/ReaBeat --json assets -q '.assets[] | .digest + "  " + .name'
```

## `.ReaperPkg`

Format: <https://www.reaper.fm/sdk/reaper-package-info.txt>.

- License texts are installed in `Docs/ReaBeat` in the REAPER resource path.
- Updating while ReaBeat is loaded works. On Windows REAPER renames the locked files to `.<name>-removed`, and they stay in UserPlugins.
- A package never deletes files that it does not contain. A 2.0.3 install keeps its old ONNX Runtime file, which ReaBeat ignores because it looks for the new name first.
- ReaPack does not know about the package. It can take over the files later without a conflict. When a package removes files that ReaPack installed, ReaPack still lists ReaBeat as installed.

## `.ReaPackArchive`

The script writes what ReaPack itself exports (Manage repositories > Import/export > Export offline archive).

- Importing an older archive downgrades a newer install without asking.
- The import overwrites the user's repository entry, so the archive carries the URL from the README (`--url`).
- Files of other platforms in the archive are ignored. On a platform that ReaBeat does not support only the toolbar icons are installed; the error is on the Errors tab of the report.
- `all` works because the installed names differ between platforms. For versions up to 2.0.3 build one archive per platform (`win64`, `darwin-arm64`, `darwin64`, `linux64`, `linux-aarch64`).
