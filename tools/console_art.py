#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""
Makes the folder of game pictures that Kilobyte Console's "Get pictures" downloads from.

It's run on the web server, or on anything else with git, Python 3.8 or later, and Pillow:

    sudo apt install git python3-pil
    python3 console_art.py --out /var/www/kilobyte-emu.com/console_art

The first time, it says how much there is and asks before it copies anything. After that it only fetches what has
changed. The pictures are from the libretro-thumbnails project on GitHub (https://github.com/libretro-thumbnails);
RetroArch's own picture server is never used.

What it makes, for each console:

    <out>/<console>/list.txt      a line for each game: the picture's name, a tab, and the game's
    <out>/<console>/<name>.webp   the pictures, made smaller. Games that share one have it once

The console folders' names are the app's, in small letters, with - for anything that isn't a letter or a digit.
"""
import argparse, io, json, os, re, shutil, subprocess, sys, tempfile, urllib.request
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

# The app's name for each, and the collection's. It has none for the Gamate, Mega Duck or GP2X.
CONSOLES = {
    "Atari 2600": "Atari_-_2600",
    "ColecoVision": "Coleco_-_ColecoVision",
    "SG-1000": "Sega_-_SG-1000",
    "NES": "Nintendo_-_Nintendo_Entertainment_System",
    "Master System": "Sega_-_Master_System_-_Mark_III",
    "PC Engine": "NEC_-_PC_Engine_-_TurboGrafx_16",
    "Mega Drive": "Sega_-_Mega_Drive_-_Genesis",
    "Atari Lynx": "Atari_-_Lynx",
    "Game Boy": "Nintendo_-_Game_Boy",
    "Game Gear": "Sega_-_Game_Gear",
    "Watara Supervision": "Watara_-_Supervision",
    "Game.com": "Tiger_-_Game.com",
    "Neo Geo Pocket": "SNK_-_Neo_Geo_Pocket",
    "Game Boy Color": "Nintendo_-_Game_Boy_Color",
    "WonderSwan": "Bandai_-_WonderSwan",
    "Neo Geo Pocket Color": "SNK_-_Neo_Geo_Pocket_Color",
    "WonderSwan Color": "Bandai_-_WonderSwan_Color",
    "Super Nintendo": "Nintendo_-_Super_Nintendo_Entertainment_System",
    "Game Boy Advance": "Nintendo_-_Game_Boy_Advance",
    "Pokemon Mini": "Nintendo_-_Pokemon_Mini",
    "GP32": "GamePark_-_GP32",
}
KINDS = ["Named_Boxarts", "Named_Snaps", "Named_Titles"]  # the first of these that there is, for each game
FROM = "https://github.com/libretro-thumbnails/"
CREDIT = """Pictures of games, for Kilobyte Console (https://github.com/pjwalton1972/KilobyteConsole).

Gathered by the libretro-thumbnails project and its contributors, and made smaller here:
https://github.com/libretro-thumbnails/libretro-thumbnails
The art itself is the work of each game's developers and publishers.
"""


def folder(console):
    return re.sub(r"[^a-z0-9]+", "-", console.lower()).strip("-")


def git(*args, at=None):
    return subprocess.run(["git", *(["-C", str(at)] if at else []), *args], check=True, stdout=subprocess.PIPE,
                          env={**os.environ, "GIT_TERMINAL_PROMPT": "0", "GIT_LFS_SKIP_SMUDGE": "1"}).stdout


def size_of(repo):
    """What GitHub says it takes up, in MB, or None if it won't say."""
    try:
        q = urllib.request.Request("https://api.github.com/repos/libretro-thumbnails/" + repo, headers={"User-Agent": "KilobyteConsole-art"})
        with urllib.request.urlopen(q, timeout=20) as r:
            return json.load(r)["size"] / 1024
    except Exception:
        return None


def fetch(repo, work):
    """Copies it, or what's changed in it. Only the latest of each picture."""
    at = work / repo
    if not (at / ".git").is_dir():
        shutil.rmtree(at, ignore_errors=True)
        part = work / (repo + ".part")
        shutil.rmtree(part, ignore_errors=True)
        git("clone", "--quiet", "--depth", "1", "--no-checkout", FROM + repo, part)
        part.rename(at)
    else:
        git("fetch", "--quiet", "--depth", "1", "origin", "HEAD", at=at)
        git("update-ref", "--no-deref", "HEAD", "FETCH_HEAD", at=at)
        git("gc", "--quiet", "--prune=now", at=at)
    return at


def pictures(at):
    """Each game's name, and which picture (git's own name for it) it has."""
    blobs, links = {}, {}
    for e in git("ls-tree", "-r", "-z", "HEAD", at=at).decode("utf-8", "replace").split("\0"):
        if not e:
            continue
        info, path = e.split("\t", 1)
        mode, kind, sha = info.split()
        if kind == "blob" and path.lower().endswith(".png") and path.split("/")[0] in KINDS:
            (links if mode == "120000" else blobs)[path] = sha
    # Many are links to another's
    if links:
        order = list(links)
        said = subprocess.run(["git", "-C", str(at), "cat-file", "--batch"], input="".join(links[p] + "\n" for p in order).encode(), stdout=subprocess.PIPE, check=True).stdout
        to, i = {}, 0
        for p in order:
            end = said.index(b"\n", i)
            n = int(said[i:end].split()[2])
            to[p] = os.path.normpath(os.path.join(os.path.dirname(p), said[end + 1:end + 1 + n].decode("utf-8", "replace")))
            i = end + 1 + n + 1
        for p in order:
            t = p
            for _ in range(5):
                if t not in to:
                    break
                t = to[t]
            if t in blobs:
                blobs[p] = blobs[t]
    games = {}
    for k in KINDS:
        for p, sha in blobs.items():
            if p.startswith(k + "/") and p.count("/") == 1:
                games.setdefault(p[len(k) + 1:-4], sha)
    return games


def shrink(job):
    at, sha, to, size, quality = job
    from PIL import Image
    Image.MAX_IMAGE_PIXELS = 60_000_000
    try:
        raw = subprocess.run(["git", "-C", at, "cat-file", "blob", sha], stdout=subprocess.PIPE, check=True).stdout
        with Image.open(io.BytesIO(raw), formats=["PNG", "JPEG", "WEBP", "GIF", "BMP"]) as i:
            i = i.convert("RGBA" if i.mode in ("RGBA", "LA", "PA") or "transparency" in i.info else "RGB")
        if max(i.size) > size:
            i.thumbnail((size, size), Image.LANCZOS)
        part = to + ".part"
        i.save(part, "WEBP", quality=quality, method=4)
        os.chmod(part, 0o644)
        os.replace(part, to)
        return None
    except Exception as e:
        return "%s: %s" % (sha[:10], str(e)[:100])


def write(path, text):
    fd, part = tempfile.mkstemp(dir=path.parent, prefix=".")
    with os.fdopen(fd, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.chmod(part, 0o644)
    os.replace(part, path)


def main():
    a = argparse.ArgumentParser(description="Makes the folder of game pictures that Kilobyte Console downloads from.")
    a.add_argument("--out", required=True, type=Path, help="the folder on the web site")
    a.add_argument("--work", type=Path, default=Path.home() / ".cache" / "console_art", help="where to keep the copies from GitHub: not on the web site")
    a.add_argument("--only", nargs="+", metavar="CONSOLE", help='just these, such as "Mega Drive" "Game Boy"')
    a.add_argument("--size", type=int, default=480, help="the longest side of each picture (480)")
    a.add_argument("--quality", type=int, default=78)
    a.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    a.add_argument("--yes", action="store_true", help="don't ask first")
    o = a.parse_args()
    try:
        import PIL  # noqa: F401
    except ImportError:
        sys.exit("It needs Pillow: sudo apt install python3-pil")
    if not shutil.which("git"):
        sys.exit("It needs git: sudo apt install git")
    chosen = {k: v for k, v in CONSOLES.items() if not o.only or k.lower() in [n.lower() for n in o.only]}
    if not chosen or (o.only and len(chosen) < len(o.only)):
        sys.exit("The consoles are: " + ", ".join(CONSOLES))
    work, out = o.work.expanduser().resolve(), o.out.expanduser().resolve()
    work.mkdir(parents=True, exist_ok=True)

    new = {k: r for k, r in chosen.items() if not (work / r / ".git").is_dir()}
    if new and not o.yes:
        print("To copy from GitHub, which is only done once:\n")
        total, unknown = 0, False
        for k, r in new.items():
            mb = size_of(r)
            total += mb or 0
            unknown |= mb is None
            print("  %-22s %s" % (k, "%7.0f MB" % mb if mb is not None else "  not known"))
        free = shutil.disk_usage(work).free / 1024 ** 2
        print("\n  %-22s %7.0f MB%s, into %s, which has %.0f MB free" % ("In all, at most", total, " and more" if unknown else "", work, free))
        print("  What goes on the web site is much smaller.\n")
        if total > free * .9:
            print("There may not be room for that. Use --only to do a few at a time.")
        try:
            if input("Go on? [y/N] ").strip().lower() not in ("y", "yes"):
                return
        except EOFError:
            sys.exit("Use --yes to go on without being asked.")

    out.mkdir(parents=True, exist_ok=True)
    write(out / "README.txt", CREDIT)
    failed = []
    for console, repo in chosen.items():
        print(console + ": ", end="", flush=True)
        try:
            at = fetch(repo, work)
            games = pictures(at)
        except (subprocess.CalledProcessError, OSError) as e:
            print("couldn't be copied. What's on the web site is as it was. (%s)" % e)
            failed.append(console)
            continue
        if not games:
            print("has nothing in it. What's on the web site is as it was.")
            failed.append(console)
            continue
        to = out / folder(console)
        to.mkdir(exist_ok=True)
        want = {sha: sha[:16] for sha in games.values()}
        have = {f.stem for f in to.glob("*.webp")}
        jobs = [(str(at), sha, str(to / (n + ".webp")), o.size, o.quality) for sha, n in want.items() if n not in have]
        bad = []
        if jobs:
            with ProcessPoolExecutor(o.jobs) as pool:
                for n, e in enumerate(pool.map(shrink, jobs, chunksize=8), 1):
                    if e:
                        bad.append(e)
                    if n % 100 == 0 or n == len(jobs):
                        print("\r%s: %d of %d new pictures" % (console, n, len(jobs)), end="", flush=True)
        have = {f.stem for f in to.glob("*.webp")}
        # The list goes last, so that it never has one in it that isn't there
        lines = sorted("%s\t%s" % (want[s], n) for n, s in games.items() if want[s] in have and "\n" not in n)
        write(to / "list.txt", "".join(l + "\n" for l in lines))
        for n in have - set(want.values()):
            (to / (n + ".webp")).unlink()
        mb = sum(f.stat().st_size for f in to.iterdir()) / 1024 ** 2
        print("\r%s: %d games, %d pictures, %.0f MB on the web site%s" % (console, len(lines), len(have & set(want.values())), mb, ", %d that couldn't be read" % len(bad) if bad else ""))
        for e in bad[:5]:
            print("    " + e)
    if failed:
        sys.exit("Not done: " + ", ".join(failed))


if __name__ == "__main__":
    main()
