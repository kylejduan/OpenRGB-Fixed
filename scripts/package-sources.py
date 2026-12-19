#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Package the pinned dependency sources that accompany a Windows release."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[1]
ARCHIVE = "OpenRGB-Fixed-Third-Party-Sources.zip"


def read_source(item, source_dir):
    name = item["file"]
    if not re.fullmatch(r"[a-zA-Z0-9._-]+\.tar\.(gz|xz)", name):
        raise ValueError(f"Unexpected source filename {name}")
    if source_dir is None:
        data = subprocess.check_output([
            "curl", "-q", "--fail", "--silent", "--show-error", "--location",
            "--proto", "=https", "--proto-redir", "=https", "--retry", "3",
            "--max-time", "180", item["url"],
        ])
    else:
        data = (source_dir / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != item["sha256"]:
        raise ValueError(f"Source checksum mismatch for {name}")
    return data


def entry(name):
    # Pin the timestamp, platform and mode. All source tarballs are already compressed.
    info = zipfile.ZipInfo(name)
    info.create_system = 3
    info.external_attr = 0o100644 << 16
    return info


def package(output, source_dir):
    project = (ROOT / "OpenRGB.pro").read_text(encoding="utf-8")
    suffix, = re.findall(r"^SUFFIX[ \t]*=[ \t]*([^\s#]+)", project, re.MULTILINE)
    revision = subprocess.check_output(
        ["git", "rev-parse", "HEAD"], cwd=ROOT, text=True
    ).strip()
    manifest = (ROOT / "scripts/third-party-sources.json").read_text(encoding="utf-8")
    sources = json.loads(manifest)
    if not sources or len({s["file"] for s in sources}) != len(sources):
        raise ValueError("Empty or duplicate dependency list")
    readme = (
        f"Dependency sources for OpenRGB Fixed v{suffix}\n"
        f"https://github.com/kylejduan/OpenRGB-Fixed/tree/{revision}\n\n"
        "Each component retains the license notices in its source archive.\n"
        "Check the source archives with SHA256SUMS. The sources.json file\n"
        "lists their original URLs. The PawnIO kernel driver is installed separately.\n"
    )
    notices = sorted((ROOT / "licenses").glob("*.txt"))
    if not notices:
        raise ValueError("Missing dependency license notices")
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temp:
        path = Path(temp) / ARCHIVE
        with zipfile.ZipFile(path, "w") as archive:
            for item in sources:
                archive.writestr(entry(item["file"]), read_source(item, source_dir))
            sums = "".join(f"{s['sha256']}  {s['file']}\n" for s in sources)
            archive.writestr(entry("SHA256SUMS"), sums)
            archive.writestr(entry("sources.json"), manifest)
            archive.writestr(entry("README.txt"), readme)
            for notice in notices:
                info = entry("licenses/" + notice.name)
                archive.writestr(info, notice.read_text(encoding="utf-8"))
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        checksum = Path(temp) / (ARCHIVE + ".sha256")
        checksum.write_bytes(f"{digest}  {ARCHIVE}\n".encode("ascii"))
        path.replace(output / path.name)
        checksum.replace(output / checksum.name)
    print(f"Packaged {len(sources)} dependencies for v{suffix} at {revision}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "build/dist")
    parser.add_argument("--source-dir", type=Path, help="Read local source archives instead of downloading")
    args = parser.parse_args()
    package(args.output, args.source_dir)
