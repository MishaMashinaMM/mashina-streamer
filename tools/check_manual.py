#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Reject stale/missing user documentation before an FWSC is packaged."""
import argparse
from html.parser import HTMLParser
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
MANUAL = ROOT / "docs" / "USER-MANUAL.html"
REQUIRED = {
    "start", "controls", "storage", "home", "sel", "glo", "env", "fx",
    "lfo", "rec", "wifi", "multisample", "edit", "chop", "loop", "save",
    "seq", "seq-length", "pattern-banks", "song", "arrange", "song-live",
    "song-file", "scene", "scene-live", "combos", "scene-file",
    "takes", "automation", "midi", "trouble", "formats",
}


class Manual(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.links = set()
        self.versions = []
        self.in_title = False
        self.title = ""

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if "id" in a:
            if a["id"] in self.ids:
                raise ValueError("duplicate manual anchor: " + a["id"])
            self.ids.add(a["id"])
        if tag == "a" and a.get("href", "").startswith("#"):
            self.links.add(a["href"][1:])
        if tag == "meta" and a.get("name") == "firmware-version":
            self.versions.append(a.get("content"))
        if tag == "title":
            self.in_title = True
        if tag in ("script", "link", "iframe", "img", "audio", "video"):
            if "src" in a or "href" in a:
                raise ValueError("manual must be usable offline; embed its assets")

    def handle_endtag(self, tag):
        if tag == "title":
            self.in_title = False

    def handle_data(self, data):
        if self.in_title:
            self.title += data


def validate(manual=MANUAL, package_filename=None):
    splash = (ROOT / "firmware" / "splash_ui.h").read_text()
    match = re.search(r'^#define\s+STREAMER_VERSION\s+"V(\d+\.\d+\.\d+)"', splash, re.M)
    if not match:
        raise ValueError("firmware version not found")
    version = match.group(1)
    expected_filename = f"MASHINA-STREAMER-v{version}.fwsc"
    if package_filename is None:
        package = (ROOT / "tools" / "package_stream.py").read_text()
        match = re.search(r'^FILENAME\s*=\s*"([^"]+)"', package, re.M)
        package_filename = match.group(1) if match else ""
    if package_filename != expected_filename:
        raise ValueError(f"FWSC filename must match firmware version: {expected_filename}")
    source = Path(manual).read_text(encoding="utf-8")
    parsed = Manual()
    parsed.feed(source)
    parsed.close()
    if parsed.versions != [version] or f"v{version}" not in parsed.title:
        raise ValueError(f"update USER-MANUAL.html content, title and firmware-version to {version}")
    if f'Firmware v{version}</p>' not in source or f'MASHINA STREAMER v{version}</strong>' not in source:
        raise ValueError("update the visible manual version in the header and footer")
    missing = (REQUIRED | parsed.links) - parsed.ids
    if missing:
        raise ValueError("missing manual sections/anchors: " + ", ".join(sorted(missing)))
    if not REQUIRED.issubset(parsed.links):
        raise ValueError("manual navigation must link to all required references")
    return version


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manual", type=Path, default=MANUAL)
    args = parser.parse_args()
    print("USER-MANUAL.html version", validate(args.manual), "and navigation verified")
