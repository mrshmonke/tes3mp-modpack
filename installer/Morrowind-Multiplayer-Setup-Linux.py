#!/usr/bin/env python3
"""
Morrowind Multiplayer setup + launcher for Linux (Ubuntu and friends).

First run (setup):   python3 morrowind-multiplayer.py
After that:          click "Morrowind Multiplayer" in your apps menu, or run
                     ~/Games/TES3MP/morrowind-multiplayer.py play

What it does:
  * downloads the official TES3MP 0.8.1 Linux build (checksum-checked) to ~/Games/TES3MP
  * fetches the few system libraries the build needs if your Ubuntu doesn't have them
    (from the Ubuntu 24.04 archive, unpacked next to the game: no sudo, nothing system-wide)
  * finds your Morrowind (Steam, GOG/Heroic/Lutris/Bottles, disc under Wine, other drives, or a folder you pick)
  * writes ~/.config/openmw/openmw.cfg and settings.cfg (fullscreen at your screen's resolution)
  * asks for the server password once
  * every time you play: syncs the server's mods and server address from the mod list, then starts the game

It never downloads or copies Morrowind's own game files.
Only the Python 3 standard library is used; zenity (installed on Ubuntu) is used for windows if present.
"""

import hashlib, json, os, re, shutil, subprocess, sys, tarfile, tempfile, time, urllib.request, zipfile, zlib

# ---------------------------------------------------------------- settings
SERVER_ADDRESS = "166.113.124.194"
SERVER_PORT = 25565
MANIFEST_URL = "https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/manifest.json"
ICON_URL = "https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/morrowind-multiplayer.png"

TES3MP_URL = ("https://github.com/TES3MP/TES3MP/releases/download/tes3mp-0.8.1/"
              "tes3mp-GNU+Linux-x86_64-release-0.8.1-68954091c5-6da3fdea59.tar.gz")
TES3MP_SHA256 = "3f033c3d42054ad5ce469664e7d3c513199e18a3fccf88751be3635d13dfc242"

# Qt5 & friends from Ubuntu 24.04, only fetched if the system lacks them (newer Ubuntus dropped some).
U = "https://archive.ubuntu.com/ubuntu/pool/"
EXTRA_DEBS = [
    (U + "universe/q/qtbase-opensource-src/libqt5core5t64_5.15.13%2bdfsg-1ubuntu1_amd64.deb", "78ab7d65714b6953735ad64a86a34299a1f968d16dfaef6c6616e2a3686f448943bb197a46a753c7e356d9547a72c81848b43ff9c7489c86d6b91ebf1016b695"),
    (U + "universe/q/qtbase-opensource-src/libqt5gui5t64_5.15.13%2bdfsg-1ubuntu1_amd64.deb", "3c30a42e1890f17db230762abff4c17961e094fa4c04e6f0aa102cc0d2c5f0090a169704352a5a658d26e524ad50c362e54bd3df02fc8f4c1db87e4334573eb0"),
    (U + "universe/q/qtbase-opensource-src/libqt5widgets5t64_5.15.13%2bdfsg-1ubuntu1_amd64.deb", "21b8c0579309d1685a6f3b6a94ff4c179793422fe154ee3fabd13d2d47400c64484fa9eec659eb946e9c987a43f7bd3bc19e02259cf3db0f8ec9183f060a5756"),
    (U + "main/i/icu/libicu74_74.2-1ubuntu3.2_amd64.deb", "20ec786fec774d737ff8d70944666c6481ba804ee7305abd44ce5467d91108dfa9f6187e0c15287419d7f957e03b89cd025d59554b9840bd13e1eee436eea6d8"),
    (U + "universe/d/double-conversion/libdouble-conversion3_3.3.0-1build1_amd64.deb", "634bd188a2e3547d9d326ce4312550b696c0b7f72131e5cddec09dd5008de3e90dea81048f9bf354eae53e9411bca18b37e609308100af3e263e940893b2bca5"),
    (U + "universe/m/md4c/libmd4c0_0.4.8-1build1_amd64.deb", "4b42ad033d7149f56753a0d783c8c305b05d978e578c70d0ef5101bb24ddf0f24739e6732a174553eafe944a2cf7b81e0f5eb86df20c9d56b5cc0403f9e394b4"),
    (U + "main/p/pcre2/libpcre2-16-0_10.42-4ubuntu2.2_amd64.deb", "35f4cd8181b95d9158e16006b52f88d05e6c5ef6b4d37271cc4d845ef8f4f26114af476b5eb141bb0fa73280c7fe9496e690037fe437c7d11b0cf144ca7dd448"),
    (U + "universe/libb/libb2/libb2-1_0.98.1-1.1build1_amd64.deb", "9df6a50dc6643c9f85fb6c07b62719d1a327e702a88fbfff8600dc661f4a911dcd06c8f98cad6d1edf73a87688409f4e2ad057f7e0bc3221805ad8f39b18142e"),
]

MASTERS = ["Morrowind.esm", "Tribunal.esm", "Bloodmoon.esm"]
ARCHIVES = ["Morrowind.bsa", "Tribunal.bsa", "Bloodmoon.bsa"]
KNOWN_CRC = {"morrowind.esm": (0x7B6AF5B9, 0x34282D67), "tribunal.esm": (0xF481F334, 0x211329EF), "bloodmoon.esm": (0x43DD2132, 0x9EB62F26)}

HOME = os.path.expanduser("~")
INSTALL = os.path.join(HOME, "Games", "TES3MP")          # parent of the TES3MP/ folder from the tarball
GAME = os.path.join(INSTALL, "TES3MP")
MODS = os.path.join(INSTALL, "mods")
CFG_DIR = os.path.join(os.environ.get("XDG_CONFIG_HOME", os.path.join(HOME, ".config")), "openmw")
STATE = os.path.join(INSTALL, "launcher-state.json")
LOG = os.path.join(INSTALL, "launcher-log.txt")
UA = {"User-Agent": "TES3MP-Friend-Setup-Linux/1.0"}

# ---------------------------------------------------------------- small UI helpers (zenity if there, else terminal)
HAVE_ZENITY = shutil.which("zenity") is not None and bool(os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"))
TTY = sys.stdin.isatty()


def log(msg):
    line = time.strftime("%H:%M:%S ") + msg
    print(line, flush=True)
    try:
        os.makedirs(INSTALL, exist_ok=True)
        with open(LOG, "a") as f:
            f.write(line + "\n")
    except OSError:
        pass


def zen(*args):
    try:
        r = subprocess.run(["zenity", "--title=Morrowind Multiplayer", *args], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return r.returncode, r.stdout.strip()
    except OSError:
        return 1, ""


def info(msg):
    print("\n" + msg + "\n", flush=True)
    if HAVE_ZENITY and not TTY:
        zen("--info", "--width=460", "--text=" + msg)


def error(msg):
    print("\nERROR: " + msg + "\n", file=sys.stderr, flush=True)
    if HAVE_ZENITY:
        zen("--error", "--width=460", "--text=" + msg)


def ask_yes(msg, yes="Yes", no="No"):
    if HAVE_ZENITY:
        return zen("--question", "--width=460", "--ok-label=" + yes, "--cancel-label=" + no, "--text=" + msg)[0] == 0
    if TTY:
        return input(msg + " [y/n] ").strip().lower().startswith("y")
    return True


def ask_text(msg, hidden=False, default=""):
    if HAVE_ZENITY:
        args = ["--entry", "--width=460", "--text=" + msg]
        if hidden:
            args.append("--hide-text")
        if default:
            args.append("--entry-text=" + default)
        code, out = zen(*args)
        return out if code == 0 else None
    if TTY:
        if hidden:
            import getpass
            return getpass.getpass(msg + " ")
        v = input(msg + (" [" + default + "]" if default else "") + " ").strip()
        return v or default
    return default or None


def pick_folder(msg):
    if HAVE_ZENITY:
        code, out = zen("--file-selection", "--directory", "--title=" + msg)
        return out if code == 0 else None
    return ask_text(msg + "\nType the full path:")


def choose(msg, options, default=0):
    """options: list of strings. Returns index or None."""
    if len(options) == 1:
        return 0
    if HAVE_ZENITY:
        args = ["--list", "--radiolist", "--width=520", "--height=300", "--text=" + msg, "--column=", "--column=Choice"]
        for i, o in enumerate(options):
            args += ["TRUE" if i == default else "FALSE", o]
        code, out = zen(*args)
        if code != 0:
            return None
        return options.index(out) if out in options else default
    if TTY:
        print(msg)
        for i, o in enumerate(options):
            print("  %d) %s" % (i + 1, o))
        v = input("Pick a number [%d]: " % (default + 1)).strip()
        try:
            return int(v) - 1 if v else default
        except ValueError:
            return default
    return default


# ---------------------------------------------------------------- downloads
def sha256_of(path, algo="sha256"):
    h = hashlib.new(algo)
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def download(url, dest, label="", expect_size=0):
    tmp = dest + ".part"
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=60) as r, open(tmp, "wb") as out:
        total = int(r.headers.get("Content-Length") or expect_size or 0)
        done, last = 0, 0
        while True:
            b = r.read(1 << 16)
            if not b:
                break
            out.write(b)
            done += len(b)
            if time.time() - last > 1:
                last = time.time()
                pct = " (%d%%)" % (done * 100 // total) if total else ""
                print("\r  %s %.1f MB%s   " % (label, done / 1048576, pct), end="", flush=True)
    print("\r  %s %.1f MB done.          " % (label, done / 1048576), flush=True)
    os.replace(tmp, dest)


def fetch_text(url):
    sep = "&" if "?" in url else "?"
    req = urllib.request.Request(url + sep + "t=%d" % time.time(), headers=dict(UA, **{"Cache-Control": "no-cache"}))
    with urllib.request.urlopen(req, timeout=20) as r:
        return r.read().decode("utf-8")


# ---------------------------------------------------------------- config file helpers
def cfg_path(p):
    """OpenMW 0.47 reads paths quoted, with & as the escape character."""
    return '"' + p.replace("&", "&&").replace('"', '&"') + '"'


def merge_ini(path, values):
    """Set key = value inside [Section]s of an OpenMW settings.cfg-style file, keeping everything else."""
    lines = open(path).read().splitlines() if os.path.exists(path) else []
    done, section, ends = set(), None, {}
    for i, raw in enumerate(lines):
        t = raw.strip()
        if t.startswith("[") and t.endswith("]"):
            section = t[1:-1].strip()
            ends[section.lower()] = i + 1
            continue
        if section is None:
            continue
        if t:
            ends[section.lower()] = i + 1
        if "=" not in t or t.startswith("#"):
            continue
        key = t.split("=", 1)[0].strip()
        for sec, kv in values.items():
            if sec.lower() == section.lower():
                for k in kv:
                    if k.lower() == key.lower():
                        lines[i] = "%s = %s" % (k, kv[k])
                        done.add((sec.lower(), k.lower()))
    for sec, kv in values.items():
        missing = ["%s = %s" % (k, v) for k, v in kv.items() if (sec.lower(), k.lower()) not in done]
        if not missing:
            continue
        if sec.lower() in ends:
            at = ends[sec.lower()]
            lines[at:at] = missing
            for s in ends:
                if s != sec.lower() and ends[s] >= at:
                    ends[s] += len(missing)
            ends[sec.lower()] = at + len(missing)
        else:
            if lines and lines[-1].strip():
                lines.append("")
            lines.append("[%s]" % sec)
            lines += missing
            ends[sec.lower()] = len(lines)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def write_client_cfg(address=None, port=None, password=None):
    """tes3mp reads tes3mp-client.cfg from ~/.config/openmw if it exists, else the one in the game folder."""
    targets = [os.path.join(GAME, "tes3mp-client-default.cfg")]
    home_cfg = os.path.join(CFG_DIR, "tes3mp-client.cfg")
    if os.path.exists(home_cfg):
        targets.append(home_cfg)
    vals = {}
    if address is not None:
        vals["destinationAddress"] = address
    if port is not None:
        vals["port"] = str(port)
    if password is not None:
        vals["password"] = password
    for t in targets:
        if os.path.exists(t):
            merge_ini(t, {"General": vals})


def graphics_values(preset="medium"):
    v = {
        "Shaders": {k: "true" for k in ["force shaders", "force per pixel lighting", "auto use object normal maps",
                                         "auto use object specular maps", "auto use terrain normal maps",
                                         "auto use terrain specular maps", "apply lighting to environment maps",
                                         "radial fog", "antialias alpha test"]},
        "Terrain": {"distant terrain": "true", "object paging": "true"},
        "Fog": {"use distant fog": "true"},
        "General": {"anisotropy": "16", "texture mipmap": "linear"},
        "Water": {"shader": "true"},
        "Camera": {}, "Video": {}, "Shadows": {},
    }
    v["Shaders"]["clamp lighting"] = "false"
    v["Shaders"]["lighting method"] = "shaders"
    if preset == "high":
        v["Camera"]["viewing distance"] = "24576"
        v["Video"].update({"antialiasing": "2", "vsync": "true"})
        v["Water"].update({"refraction": "true", "reflection detail": "3"})
        v["Shadows"].update({k: "true" for k in ["enable shadows", "actor shadows", "player shadows", "terrain shadows", "object shadows"]})
        v["Shadows"].update({"enable indoor shadows": "false", "shadow map resolution": "2048", "maximum shadow map distance": "8192"})
    elif preset == "low":
        v["Camera"]["viewing distance"] = "7168"
        v["Video"]["antialiasing"] = "0"
        v["Water"].update({"refraction": "false", "reflection detail": "1"})
        v["Terrain"]["distant terrain"] = "false"
        v["Shadows"].update({k: "false" for k in ["enable shadows", "actor shadows", "player shadows", "terrain shadows", "object shadows", "enable indoor shadows"]})
    else:
        v["Camera"]["viewing distance"] = "14336"
        v["Video"]["antialiasing"] = "2"
        v["Water"].update({"refraction": "false", "reflection detail": "2"})
        v["Shadows"].update({"enable shadows": "true", "actor shadows": "true", "player shadows": "true",
                             "terrain shadows": "false", "object shadows": "false", "enable indoor shadows": "false",
                             "shadow map resolution": "1024", "maximum shadow map distance": "4096"})
    return v


# ---------------------------------------------------------------- finding Morrowind
def find_ci(folder, name):
    """Case-insensitive file lookup (Linux file names are case-sensitive)."""
    try:
        for n in os.listdir(folder):
            if n.lower() == name.lower():
                return os.path.join(folder, n)
    except OSError:
        pass
    return None


def normalize_game_dir(p):
    if not p:
        return None
    p = os.path.expanduser(p.strip().strip('"').rstrip("/"))
    if os.path.isdir(p) and find_ci(p, "Morrowind.esm") and os.path.basename(p).lower() == "data files":
        return os.path.dirname(p)
    df = find_ci(p, "Data Files") if os.path.isdir(p) else None
    if df and find_ci(df, "Morrowind.esm"):
        return p
    return None


def data_files(game):
    return find_ci(game, "Data Files")


def steam_roots():
    roots = [os.path.join(HOME, x) for x in [
        ".steam/steam", ".steam/root", ".local/share/Steam",
        "snap/steam/common/.local/share/Steam", "snap/steam/common/.steam/steam",
        ".var/app/com.valvesoftware.Steam/.local/share/Steam", ".var/app/com.valvesoftware.Steam/data/Steam"]]
    libs = []
    for r in roots:
        if not os.path.isdir(r):
            continue
        libs.append(r)
        vdf = os.path.join(r, "steamapps", "libraryfolders.vdf")
        if os.path.exists(vdf):
            try:
                libs += re.findall(r'"path"\s+"([^"]+)"', open(vdf, errors="ignore").read())
            except OSError:
                pass
    return libs


def search_data_files(root, max_depth=7, budget=None):
    """Find "Data Files" folders that hold Morrowind.esm under root (bounded walk, skips hidden caches)."""
    hits = []
    budget = budget if budget is not None else [40000]
    root = root.rstrip("/") or "/"
    base = root.count("/")
    skip = {"proc", "sys", "dev", "node_modules", "__pycache__", "shadercache", "compatdata-cache", "Trash", "windows"}
    for dirpath, dirnames, filenames in os.walk(root, onerror=lambda e: None, followlinks=False):
        budget[0] -= 1
        if budget[0] <= 0:
            break
        if os.path.basename(dirpath).lower() == "data files" and any(f.lower() == "morrowind.esm" for f in filenames):
            hits.append(os.path.dirname(dirpath))
            dirnames[:] = []
            continue
        if dirpath.count("/") - base >= max_depth:
            dirnames[:] = []
            continue
        dirnames[:] = [d for d in dirnames if d not in skip and not (d.startswith(".") and d not in (".wine", ".local", ".var", ".steam", "share", "data", "app"))]
    return hits


def find_morrowind():
    """Steam, GOG (Heroic/Lutris/Wine), Bottles, disc installs under Wine, and other drives."""
    cands = [os.path.join(lib, "steamapps", "common", "Morrowind") for lib in steam_roots()]
    cands += [os.path.join(HOME, "Games", x) for x in ["Morrowind", "Heroic/Morrowind", "Heroic/The Elder Scrolls III Morrowind GOTY",
                                                       "morrowind/drive_c/GOG Games/Morrowind"]]
    cands += [os.path.join(HOME, "GOG Games", "Morrowind")]
    for pfx in [os.path.join(HOME, ".wine")]:
        cands += [os.path.join(pfx, "drive_c", x) for x in [
            "GOG Games/Morrowind", "Program Files (x86)/Bethesda Softworks/Morrowind", "Program Files/Bethesda Softworks/Morrowind",
            "Program Files (x86)/GOG Galaxy/Games/Morrowind", "Program Files (x86)/Steam/steamapps/common/Morrowind"]]
    # wider, bounded search: launcher folders, Wine prefixes, other drives
    roots = [os.path.join(HOME, x) for x in [
        "Games", "GOG Games", ".wine", "Morrowind", ".local/share/lutris", ".local/share/bottles", ".local/share/Heroic",
        ".config/heroic", ".var/app/com.heroicgameslauncher.hgl", ".var/app/com.usebottles.bottles", ".var/app/net.lutris.Lutris",
        "Downloads", "Desktop"]]
    user = os.environ.get("USER") or os.path.basename(HOME)
    roots += ["/media/" + user, "/run/media/" + user, "/mnt", "/opt", "/games"]
    budget = [60000]
    for r in roots:
        if os.path.isdir(r):
            cands += search_data_files(r, budget=budget)
    seen, real = [], set()
    for c in cands:
        n = normalize_game_dir(c)
        if n and os.path.realpath(n) not in real:
            real.add(os.path.realpath(n))
            seen.append(n)
    # prefer folders that have all three masters
    seen.sort(key=lambda g: -sum(1 for m in MASTERS if find_ci(data_files(g), m)))
    return seen


def crc32_file(path):
    c = 0
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            c = zlib.crc32(b, c)
    return c & 0xFFFFFFFF


def detect_edition(game):
    df = data_files(game)
    hits = [0, 0]
    for m in MASTERS:
        p = find_ci(df, m)
        if not p:
            return "missing"
        c = crc32_file(p)
        k = KNOWN_CRC[m.lower()]
        hits[0] += c == k[0]
        hits[1] += c == k[1]
    return "English" if hits[0] == 3 else "Russian" if hits[1] == 3 else "unknown"


# ---------------------------------------------------------------- screens
def monitors():
    """[(name, width, height, primary)] in SDL's order: primary first, then the rest as xrandr lists them."""
    out = []
    try:
        txt = subprocess.run(["xrandr", "--query"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=10).stdout
        for line in txt.splitlines():
            m = re.match(r"^(\S+) connected( primary)?\s+(\d+)x(\d+)\+", line)
            if m:
                out.append((m.group(1), int(m.group(3)), int(m.group(4)), bool(m.group(2))))
    except (OSError, subprocess.SubprocessError):
        pass
    if out and not any(p for *_, p in out):
        out[0] = out[0][:3] + (True,)
    out.sort(key=lambda m: not m[3])
    return out


def suggested_scale(h):
    return 2.5 if h >= 2880 else 2.0 if h >= 2160 else 1.5 if h >= 1440 else 1.0


# ---------------------------------------------------------------- setup
def ensure_libs():
    """Fetch Qt5 etc. into TES3MP/lib-extra if the system doesn't have them."""
    def missing():
        env = dict(os.environ, LD_LIBRARY_PATH="./lib:./lib-extra")
        r = subprocess.run(["ldd", "./tes3mp.x86_64"], cwd=GAME, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        return sorted(set(re.findall(r"^\s*(\S+) => not found", r.stdout, re.M)))
    miss = missing()
    if not miss:
        log("All system libraries are present.")
        return
    log("Your system is missing: " + ", ".join(miss) + ". Fetching them from Ubuntu 24.04 (no sudo needed)...")
    extra = os.path.join(GAME, "lib-extra")
    os.makedirs(extra, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="mm-debs-")
    try:
        for url, sha512 in EXTRA_DEBS:
            name = url.rsplit("/", 1)[1].replace("%2b", "+")
            deb = os.path.join(tmp, name)
            download(url, deb, name)
            if sha256_of(deb, "sha512") != sha512:
                raise RuntimeError("Download of %s was damaged." % name)
            unpack = os.path.join(tmp, name + ".d")
            subprocess.run(["dpkg-deb", "-x", deb, unpack], check=True)
            for root, _, files in os.walk(unpack):
                for f in files:
                    if ".so" in f:
                        src = os.path.join(root, f)
                        dst = os.path.join(extra, f)
                        if os.path.islink(src):
                            if os.path.lexists(dst):
                                os.remove(dst)
                            os.symlink(os.readlink(src), dst)
                        else:
                            shutil.copy2(src, dst)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    still = missing()
    if still:
        log("WARNING: still missing " + ", ".join(still) + ". The game may not start. Try: sudo apt install " +
            " ".join(sorted(set(re.sub(r"\.so.*", "", m).replace("lib", "lib", 1) for m in still))))
    else:
        log("Libraries OK.")


def setup():
    print("=== Morrowind Multiplayer setup (TES3MP 0.8.1) ===\n")
    # 1) Morrowind
    log("Looking for Morrowind (Steam, GOG, disc, Wine, other drives)...")
    found = [] if os.environ.get("MM_FORCE_PICK") else find_morrowind()
    game = None
    if len(found) == 1:
        game = found[0]
    elif len(found) > 1:
        i = choose("Found more than one Morrowind. Which one?", found + ["None of these, let me pick the folder"])
        game = found[i] if i is not None and i < len(found) else None
    if game:
        log("Found Morrowind: " + game)
    else:
        info("Couldn't find Morrowind automatically. That's fine for GOG, disc or other copies.\n\n"
             "Next, pick the Morrowind folder: the one that contains a folder called \"Data Files\" "
             "(you can also pick \"Data Files\" itself).\n\n"
             "Common places: GOG/Heroic: ~/Games/Heroic/...  Wine/disc: ~/.wine/drive_c/Program Files (x86)/Bethesda Softworks/Morrowind\n"
             "Copied from a Windows PC: wherever you put the folder.")
    while not game:
        p = pick_folder("Pick your Morrowind folder (it contains \"Data Files\")")
        if p is None:
            error("Setup needs your own copy of Morrowind (with Tribunal and Bloodmoon), from Steam, GOG, or disc. Install it, then run setup again.")
            return 1
        game = normalize_game_dir(p)
        if not game:
            error("That folder doesn't contain \"Data Files/Morrowind.esm\". Try again.\n(Tip: in the picker, press Ctrl+H to show hidden folders like .wine)")
    df = data_files(game)
    miss = [f for f in MASTERS + ARCHIVES if not find_ci(df, f)]
    if miss:
        error("Morrowind is missing: " + ", ".join(miss) + ".\nYou need the Game of the Year edition (with Tribunal and Bloodmoon).")
        return 1
    ed = detect_edition(game)
    log("Edition: " + ed)
    if ed == "unknown" and not ask_yes("Your Morrowind files aren't the English or Russian Game of the Year version, so the server will probably refuse you. Continue anyway?"):
        return 1

    # 2) screen
    mons = monitors()
    mon = None
    if mons:
        labels = ["%s  %dx%d%s" % (n, w, h, "  (main)" if p else "") for n, w, h, p in mons]
        i = choose("Which screen will you play on?", labels)
        mon = (mons[i if i is not None else 0], i if i is not None else 0)
    else:
        log("Couldn't read your screens; the game will pick its own size (change it in Options > Video).")

    # 3) password
    pw = os.environ.get("MM_PASSWORD")
    while not pw:
        pw = ask_text("Type the server password (ask whoever sent you this):", hidden=True)
        if pw is None:
            error("Setup needs the server password. Ask the host, then run setup again.")
            return 1
        pw = pw.strip()

    # 4) TES3MP
    os.makedirs(INSTALL, exist_ok=True)
    tarball = os.path.join(INSTALL, "tes3mp-0.8.1-linux.tar.gz")
    if not (os.path.exists(tarball) and sha256_of(tarball) == TES3MP_SHA256):
        log("Downloading TES3MP 0.8.1 (about 58 MB)...")
        download(TES3MP_URL, tarball, "TES3MP")
        if sha256_of(tarball) != TES3MP_SHA256:
            os.remove(tarball)
            error("The TES3MP download was damaged. Run setup again.")
            return 1
    log("Unpacking...")
    with tarfile.open(tarball) as t:
        root = os.path.realpath(INSTALL)
        members = [m for m in t.getmembers() if os.path.realpath(os.path.join(INSTALL, m.name)).startswith(root + os.sep)]
        t.extractall(INSTALL, members=members)
    os.remove(tarball)
    if not os.path.exists(os.path.join(GAME, "tes3mp.x86_64")):
        error("Unpacking failed (tes3mp.x86_64 missing).")
        return 1
    ensure_libs()

    # 5) openmw.cfg
    os.makedirs(CFG_DIR, exist_ok=True)
    cfg = os.path.join(CFG_DIR, "openmw.cfg")
    if os.path.exists(cfg):
        bak = cfg + time.strftime(".backup-%Y%m%d-%H%M%S")
        shutil.copy2(cfg, bak)
        log("Backed up your existing openmw.cfg to " + bak)
    keep = []
    if os.path.exists(cfg):
        for line in open(cfg).read().splitlines():
            k = line.split("=", 1)[0].strip().lower()
            if k in ("data", "data-local", "content", "fallback-archive", "encoding") or line.startswith("# Morrowind Multiplayer"):
                continue
            keep.append(line)
    enc = "win1251" if ed == "Russian" else "win1252"
    with open(cfg, "w") as f:
        f.write("\n".join(keep + ["# Morrowind Multiplayer: Morrowind data", "data=" + cfg_path(df)]
                          + ["fallback-archive=" + a for a in ARCHIVES] + ["content=" + c for c in MASTERS]
                          + ["encoding=" + enc]) + "\n")
    ini = find_ci(game, "Morrowind.ini")
    if ini:
        r = subprocess.run(["./openmw-iniimporter.x86_64", "--ini", ini, "--cfg", cfg, "--no-archives", "--encoding", enc],
                           cwd=GAME, env=dict(os.environ, LD_LIBRARY_PATH="./lib:./lib-extra"),
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        log("Imported Morrowind.ini settings." if r.returncode == 0 else "Note: couldn't import Morrowind.ini (" + r.stderr.strip()[:200] + "); using defaults.")
    with open(STATE_TMP(), "w") as f:
        json.dump({"data": df, "encoding": enc}, f)
    os.replace(STATE_TMP(), STATE)

    # 6) settings.cfg: screen + graphics
    sv = graphics_values("medium")
    if mon:
        (name, w, h, _), idx = mon
        sv["Video"].update({"resolution x": str(w), "resolution y": str(h), "fullscreen": "true", "window border": "true", "screen": str(idx)})
        sv.setdefault("GUI", {})["scaling factor"] = "%.1f" % suggested_scale(h)
        log("Screen: fullscreen %dx%d on %s, menu size %.1fx" % (w, h, name, suggested_scale(h)))
    merge_ini(os.path.join(CFG_DIR, "settings.cfg"), sv)

    # 7) server address + password
    write_client_cfg(SERVER_ADDRESS, SERVER_PORT, pw)

    # 8) launcher + menu entry
    me = os.path.realpath(__file__)
    launcher = os.path.join(INSTALL, "morrowind-multiplayer.py")
    if me != launcher:
        shutil.copy2(me, launcher)
    os.chmod(launcher, 0o755)
    icon = os.path.join(INSTALL, "morrowind-multiplayer.png")
    try:
        download(ICON_URL, icon, "icon")
    except Exception:
        icon = "applications-games"
    desktop = ("[Desktop Entry]\nType=Application\nName=Morrowind Multiplayer\nComment=Join Big Dawg's Vvardenfell\n"
               "Exec=python3 \"%s\" play\nIcon=%s\nTerminal=false\nCategories=Game;\n" % (launcher, icon))
    apps = os.path.join(HOME, ".local", "share", "applications")
    os.makedirs(apps, exist_ok=True)
    entry = os.path.join(apps, "morrowind-multiplayer.desktop")
    with open(entry, "w") as f:
        f.write(desktop)
    os.chmod(entry, 0o755)
    try:
        d = subprocess.run(["xdg-user-dir", "DESKTOP"], stdout=subprocess.PIPE, text=True).stdout.strip() or os.path.join(HOME, "Desktop")
        if os.path.isdir(d):
            dst = os.path.join(d, "morrowind-multiplayer.desktop")
            shutil.copy2(entry, dst)
            os.chmod(dst, 0o755)
            subprocess.run(["gio", "set", dst, "metadata::trusted", "true"], stderr=subprocess.DEVNULL)
    except OSError:
        pass

    log("Setup finished.")
    msg = ("Morrowind Multiplayer is installed in " + GAME + ".\n\n"
           "To play: open your apps menu and click \"Morrowind Multiplayer\" (there may also be an icon on your desktop; "
           "if it asks, right-click it and pick \"Allow Launching\").\n\n"
           "First time you join: make up a character name and a password, and remember the password. "
           "You have 60 seconds. Press Y to chat.")
    info(msg)
    if not os.environ.get("MM_NO_START") and ask_yes("Play now? (The first start downloads the server's mods, about 225 MB.)", "Play now", "Later"):
        return play()
    return 0


def STATE_TMP():
    return STATE + ".tmp"


# ---------------------------------------------------------------- play (mod sync + start)
def load_json(p, default):
    try:
        with open(p) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def save_json(p, v):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p + ".tmp", "w") as f:
        json.dump(v, f)
    os.replace(p + ".tmp", p)


def safe_rel(name):
    n = name.replace("\\", "/")
    if n.startswith("/") or ".." in n.split("/") or ":" in n:
        raise RuntimeError("Unsafe file name in the mod list: " + name)
    return n


def data_root(d, subdirs):
    if subdirs:
        return [os.path.join(d, s) for s in subdirs if os.path.isdir(os.path.join(d, s))]
    names = {"meshes", "textures", "icons", "bookart", "sound", "music", "fonts", "splash", "video", "shaders"}

    def find(x, depth):
        try:
            ents = os.listdir(x)
        except OSError:
            return None
        if any(e.lower() in names and os.path.isdir(os.path.join(x, e)) for e in ents) or \
                any(os.path.splitext(e)[1].lower() in (".esp", ".esm", ".omwaddon", ".bsa") for e in ents):
            return x
        if depth >= 3:
            return None
        for e in sorted(ents):
            p = os.path.join(x, e)
            if os.path.isdir(p) and not e.startswith("."):
                r = find(p, depth + 1)
                if r:
                    return r
        return None
    return [find(d, 0) or d]


def extract(archive, dest):
    with open(archive, "rb") as f:
        head = f.read(6)
    if head[:2] == b"PK":
        root = os.path.realpath(dest)
        with zipfile.ZipFile(archive) as z:
            for m in z.infolist():
                target = os.path.realpath(os.path.join(dest, m.filename.replace("\\", "/")))
                if not target.startswith(root + os.sep):
                    continue
                if m.is_dir():
                    os.makedirs(target, exist_ok=True)
                    continue
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with z.open(m) as src, open(target, "wb") as out:
                    shutil.copyfileobj(src, out)
    elif head[:4] == b"7z\xbc\xaf":
        exe = shutil.which("7z") or shutil.which("7za") or shutil.which("7zr")
        if not exe:
            raise RuntimeError("This mod is a .7z file. Install 7-Zip with:  sudo apt install p7zip-full   then try again.")
        subprocess.run([exe, "x", "-y", "-bso0", "-o" + dest, archive], check=True)
    else:
        raise RuntimeError("Unknown archive type: " + os.path.basename(archive))


def sync():
    m = json.loads(fetch_text(MANIFEST_URL))
    base = m.get("baseUrl") or MANIFEST_URL.rsplit("/", 1)[0] + "/"
    if not base.endswith("/"):
        base += "/"
    log("Mod list version %s" % m.get("version", "?"))

    srv = m.get("server") or {}
    if srv.get("address"):
        write_client_cfg(srv["address"], int(srv.get("port") or SERVER_PORT), srv.get("password") if "password" in srv else None)
        log("Server: %s:%s" % (srv["address"], srv.get("port")))

    pack = os.path.join(MODS, "pack")
    os.makedirs(pack, exist_ok=True)
    st = load_json(os.path.join(MODS, ".state.json"), {"files": {}, "dirs": {}})
    # loose files
    wanted = set()
    for f in m.get("files") or []:
        rel = safe_rel(f["name"])
        wanted.add(rel)
        local = os.path.join(pack, rel)
        cached = st["files"].get(rel)
        if os.path.exists(local) and cached and cached.get("sha") == f["sha256"] and cached.get("mtime") == os.path.getmtime(local):
            continue
        if os.path.exists(local) and sha256_of(local) == f["sha256"]:
            st["files"][rel] = {"sha": f["sha256"], "mtime": os.path.getmtime(local)}
            continue
        os.makedirs(os.path.dirname(local), exist_ok=True)
        url = f.get("url") or base + "/".join(urllib.request.quote(p) for p in rel.split("/"))
        download(url, local + ".dl", rel, f.get("size", 0))
        if sha256_of(local + ".dl") != f["sha256"]:
            os.remove(local + ".dl")
            raise RuntimeError("Download of %s was damaged." % rel)
        os.replace(local + ".dl", local)
        st["files"][rel] = {"sha": f["sha256"], "mtime": os.path.getmtime(local)}
    for rel in list(st["files"]):
        if rel not in wanted:
            try:
                os.remove(os.path.join(pack, rel))
            except OSError:
                pass
            del st["files"][rel]
    # whole mod folders
    dirs = sorted(m.get("dataDirs") or [], key=lambda d: d.get("order", 0))
    names = set()
    for d in dirs:
        name = d["name"]
        if "/" in name or name in ("pack", "extras") or name.startswith("."):
            raise RuntimeError("Bad folder name in the mod list: " + name)
        names.add(name)
        fp = ",".join(f["name"] + ":" + f["sha256"] for f in d.get("files", [])) + "|" + ",".join(d.get("subdirs") or [])
        target = os.path.join(MODS, name)
        if os.path.isdir(target) and st["dirs"].get(name) == fp:
            continue
        log("Installing mod folder " + name)
        staging = target + ".new"
        shutil.rmtree(staging, ignore_errors=True)
        os.makedirs(staging)
        for f in d.get("files", []):
            rel = safe_rel(f["name"])
            url = f.get("url") or base + "/".join(urllib.request.quote(p) for p in rel.split("/"))
            tmp = os.path.join(MODS, ".download-" + os.path.basename(rel))
            download(url, tmp, name, f.get("size", 0))
            if sha256_of(tmp) != f["sha256"]:
                os.remove(tmp)
                raise RuntimeError("Download of %s was damaged." % rel)
            with open(tmp, "rb") as fh:
                h = fh.read(4)
            if h[:2] == b"PK" or h == b"7z\xbc\xaf":
                extract(tmp, staging)
            else:
                dst = os.path.join(staging, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copy2(tmp, dst)
            os.remove(tmp)
        shutil.rmtree(target, ignore_errors=True)
        os.replace(staging, target)
        st["dirs"][name] = fp
        save_json(os.path.join(MODS, ".state.json"), st)
    for old in list(st["dirs"]):
        if old not in names:
            shutil.rmtree(os.path.join(MODS, old), ignore_errors=True)
            del st["dirs"][old]
    save_json(os.path.join(MODS, ".state.json"), st)

    # graphics preset from the host (only when it changes)
    g = (m.get("graphics") or {}).get("preset")
    if g:
        last = st.get("graphics")
        if last is None:
            st["graphics"] = g          # first time: keep what setup chose
        elif last != g:
            merge_ini(os.path.join(CFG_DIR, "settings.cfg"), graphics_values(g))
            st["graphics"] = g
            log("Graphics set to " + g)
        save_json(os.path.join(MODS, ".state.json"), st)

    # load order
    cfg = os.path.join(CFG_DIR, "openmw.cfg")
    lines = []
    for line in open(cfg).read().splitlines():
        k = line.split("=", 1)[0].strip().lower()
        if k in ("content", "fallback-archive") or line.startswith("# Mods from the server"):
            continue
        if k == "data" and cfg_path(MODS).rstrip('"') in line:
            continue
        lines.append(line)
    lines.append("# Mods from the server (managed by morrowind-multiplayer.py)")
    for d in dirs:
        for r in data_root(os.path.join(MODS, d["name"]), d.get("subdirs")):
            lines.append("data=" + cfg_path(r))
    lines.append("data=" + cfg_path(pack))
    lines += ["fallback-archive=" + a for a in ARCHIVES + list(m.get("archives") or [])]
    seen = set()
    for c in MASTERS + list(m.get("loadOrder") or []):
        if c.lower() not in seen:
            seen.add(c.lower())
            lines.append("content=" + c)
    with open(cfg, "w") as f:
        f.write("\n".join(lines) + "\n")
    log("Mods are up to date.")


def play():
    if not os.path.exists(os.path.join(GAME, "tes3mp.x86_64")):
        error("TES3MP isn't installed yet. Run the setup first.")
        return 1
    zp = None
    if HAVE_ZENITY:
        try:
            zp = subprocess.Popen(["zenity", "--progress", "--pulsate", "--no-cancel", "--auto-close", "--title=Morrowind Multiplayer",
                                   "--text=Checking for mod updates...\n(The first time this downloads about 225 MB.)"],
                                  stdin=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        except OSError:
            zp = None
    err = None
    try:
        sync()
    except Exception as e:  # noqa
        err = str(e)
        log("ERROR: " + err)
    finally:
        if zp:
            try:
                zp.stdin.write("100\n")
                zp.stdin.close()
                zp.wait(timeout=5)
            except Exception:
                zp.kill()
    if err and not ask_yes("Couldn't update the mods:\n" + err + "\n\nIf the server's mods changed, it may not let you in.", "Play anyway", "Cancel"):
        return 1
    env = dict(os.environ, LD_LIBRARY_PATH="./lib:./lib-extra")
    log("Starting the game...")
    subprocess.Popen(["bash", "./tes3mp-prelaunch", "tes3mp"], cwd=GAME, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).wait()
    if os.environ.get("MM_NO_START"):
        return 0
    os.chdir(GAME)
    os.execve("./tes3mp.x86_64", ["./tes3mp.x86_64"], dict(env, PWD=GAME))


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    try:
        if cmd == "play":
            sys.exit(play())
        if cmd == "sync":
            sync()
            sys.exit(0)
        sys.exit(setup())
    except KeyboardInterrupt:
        sys.exit(1)
    except Exception as e:  # noqa
        error(str(e))
        log("ERROR: " + repr(e))
        sys.exit(1)
