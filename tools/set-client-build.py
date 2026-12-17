#!/usr/bin/env python3
"""Switch the custom client (Version 2, "Test Client") on or off for friends.

Writes the "client" entry of manifest.json from the client-<N>-windows / client-<N>-linux prereleases:
    {"client": {"build": N, "windows": {"url", "sha256"}, "linux": {"url", "sha256"}}}

    python3 tools/set-client-build.py          newest build that has both Windows and Linux files
    python3 tools/set-client-build.py 16       that build
    python3 tools/set-client-build.py --off    remove the entry
    python3 tools/set-client-build.py --show   print what is set now

It only edits manifest.json in this checkout. Friends see the change after it is committed and pushed to main.
"""
import json
import os
import re
import sys
import urllib.error
import urllib.request

REPO = "mrshmonke/tes3mp-modpack"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MANIFEST = os.path.join(ROOT, "manifest.json")
BASE = "https://github.com/%s/releases/download/" % REPO
FILES = {"windows": "client-%d-windows/tes3mp-client-windows-%d.zip", "linux": "client-%d-linux/tes3mp-client-linux-%d.tar.gz"}


def get(url):
    req = urllib.request.Request(url, headers={"User-Agent": "set-client-build"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read().decode()


def entry(build):
    """the manifest entry for a build, or None if either platform's file is missing"""
    out = {"build": build}
    for plat, pattern in FILES.items():
        url = BASE + pattern % (build, build)
        try:
            sha = get(url + ".sha256").split()[0].lower()
        except urllib.error.HTTPError:
            return None
        if not re.fullmatch(r"[0-9a-f]{64}", sha):
            raise SystemExit("Bad checksum file for build %d (%s)" % (build, plat))
        out[plat] = {"url": url, "sha256": sha}
    return out


def newest():
    builds = set()
    for page in range(1, 6):
        rels = json.loads(get("https://api.github.com/repos/%s/releases?per_page=100&page=%d" % (REPO, page)))
        for r in rels:
            m = re.fullmatch(r"client-(\d+)-(windows|linux)", r.get("tag_name", ""))
            if m:
                builds.add(int(m.group(1)))
        if len(rels) < 100:
            break
    for b in sorted(builds, reverse=True):
        e = entry(b)
        if e:
            return e
        print("Build %d doesn't have both Windows and Linux files yet, skipping." % b)
    raise SystemExit("No build has both Windows and Linux files.")


def main():
    arg = sys.argv[1] if len(sys.argv) > 1 else ""
    with open(MANIFEST) as f:
        text = f.read()
    m = json.loads(text)
    if arg == "--show":
        print(json.dumps(m.get("client"), indent=2) if m.get("client") else "Custom client is off (no \"client\" entry).")
        return
    if arg == "--off":
        if m.pop("client", None) is None:
            print("Already off.")
            return
        print("Custom client switched off.")
    else:
        if arg and not arg.isdigit():
            raise SystemExit(__doc__)
        e = entry(int(arg)) if arg else newest()
        if not e:
            raise SystemExit("Build %s doesn't have both Windows and Linux files." % arg)
        m["client"] = e
        print("Custom client set to build %d." % e["build"])
    indent = 2
    found = re.search(r"\n( +)\"", text)
    if found:
        indent = len(found.group(1))
    with open(MANIFEST, "w") as f:
        json.dump(m, f, indent=indent)
        f.write("\n" if text.endswith("\n") else "")
    print("Now commit manifest.json and push to main for friends to get it.")


if __name__ == "__main__":
    main()
