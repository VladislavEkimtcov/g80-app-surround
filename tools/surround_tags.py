#!/usr/bin/env python3
"""Validate, apply, and preview genre/vibe tag catalogs for the Surround app.

    surround_tags.py vocab
    surround_tags.py validate CATALOG.json
    surround_tags.py apply    CATALOG.json CARD_SURROUND_DIR [--mode album|sidecar|both] [--dry-run]
    surround_tags.py suggest  CATALOG.json "Artist - Album" [--n 10]
    surround_tags.py mood     CATALOG.json MOOD_ID [--n 10]

CATALOG.json formats accepted:
  {"albums": {"Artist - Album": {"genres": [...], "vibes": [...], "year": 1975, "aliases": [...]}}}
  {"Artist - Album": {"genres": [...], "vibes": [...]}}

Using --mode sidecar writes CARD_SURROUND_DIR/tags.json (single file, no album.json edits).
Using --mode album updates each matched album's album.json, preserving tracks and other fields.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

CANON_GENRES = (
    "rock", "classic-rock", "prog-rock", "space-rock", "psychedelic-rock", "art-rock",
    "hard-rock", "southern-rock", "blues-rock", "soft-rock", "yacht-rock", "garage-rock", "jam-rock",
    "alt-rock", "grunge", "post-punk", "new-wave", "britpop", "punk-rock", "pop-punk",
    "heavy-metal", "nu-metal", "industrial", "industrial-metal", "experimental",
    "pop", "synth-pop", "sophisti-pop", "art-pop", "dance-pop", "hyperpop", "pop-rock",
    "disco", "nu-disco", "easy-listening",
    "electronic", "ambient", "downtempo", "trance", "big-beat", "trip-hop", "new-age", "krautrock",
    "jazz", "modal-jazz", "hard-bop", "jazz-fusion", "cool-jazz", "smooth-jazz",
    "funk", "soul", "philly-soul", "rnb", "hip-hop", "blues", "reggae", "dub",
    "country", "americana", "folk", "acoustic",
    "soundtrack", "score", "classical", "orchestral", "lounge", "latin", "world",
    "russian-rock", "russian-pop", "live",
)

CANON_VIBES = (
    "driving", "high-energy", "upbeat", "laid-back", "chill", "meditative",
    "dark", "melancholic", "moody", "warm", "sunny", "euphoric", "dramatic", "rebellious",
    "atmospheric", "spatial", "hypnotic", "psychedelic", "cinematic", "nocturnal", "epic",
    "groovy", "funky", "danceable", "heavy", "raw", "polished", "intimate",
    "soulful", "virtuosic", "playful", "nostalgic", "anthemic", "experimental", "smooth", "acoustic",
)

MOODS = (
    "late-night", "road-trip", "showcase", "groove",
    "heavy-dark", "chill-warm", "space", "epic",
)

GENRE_SET = set(CANON_GENRES)
VIBE_SET = set(CANON_VIBES)


def norm_key(s):
    """A name for comparing: letters and digits, without accents. As sr_lib.c's tag_key(): a folder cannot be called "Where? Volume 1: Here", its name has '-' there."""
    s = unicodedata.normalize("NFKD", s or "")
    s = "".join(c for c in s if not unicodedata.combining(c))
    return re.sub(r"[\W_]", "", s.lower().replace("&", "and"))


def norm_tag(s):
    s = (s or "").strip().lower().replace("&", "n")
    s = re.sub(r"[\s_/]+", "-", s)
    s = re.sub(r"[^a-z0-9-]", "", s)
    s = re.sub(r"-+", "-", s).strip("-")
    return s


def load_catalog(path):
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    if not isinstance(data, dict):
        raise SystemExit("catalog must be a JSON object")
    albums = data["albums"] if isinstance(data.get("albums"), dict) else data
    return data, albums


def cmd_vocab(_args):
    print("Genres (%d):" % len(CANON_GENRES))
    print("  " + ", ".join(CANON_GENRES))
    print("\nVibes (%d):" % len(CANON_VIBES))
    print("  " + ", ".join(CANON_VIBES))
    print("\nMoods (%d):" % len(MOODS))
    print("  " + ", ".join(MOODS))
    return 0


def cmd_validate(args):
    _, albums = load_catalog(args.catalog)
    errors = warnings = 0
    g_hist, v_hist = {}, {}
    for name, entry in sorted(albums.items()):
        if not isinstance(entry, dict):
            print("ERROR %s: entry is not an object" % name)
            errors += 1
            continue
        gs = entry.get("genres", [])
        vs = entry.get("vibes", [])
        if not isinstance(gs, list) or not all(isinstance(x, str) for x in gs):
            print("ERROR %s: genres must be a list of strings" % name)
            errors += 1
            continue
        if not isinstance(vs, list) or not all(isinstance(x, str) for x in vs):
            print("ERROR %s: vibes must be a list of strings" % name)
            errors += 1
            continue
        if not gs:
            print("WARN  %s: empty genres" % name)
            warnings += 1
        if not vs:
            print("WARN  %s: empty vibes" % name)
            warnings += 1
        if len(gs) > 12 or len(vs) > 12:
            print("WARN  %s: >12 tags (app caps at 12)" % name)
            warnings += 1
        for t in gs:
            nt = norm_tag(t)
            g_hist[nt] = g_hist.get(nt, 0) + 1
            if nt not in GENRE_SET:
                print("WARN  %s: custom/unknown genre '%s'" % (name, t))
                warnings += 1
        for t in vs:
            nt = norm_tag(t)
            v_hist[nt] = v_hist.get(nt, 0) + 1
            if nt not in VIBE_SET:
                print("WARN  %s: custom/unknown vibe '%s'" % (name, t))
                warnings += 1
        if "year" in entry and not isinstance(entry["year"], int):
            print("ERROR %s: year must be int" % name)
            errors += 1
        if "aliases" in entry and (not isinstance(entry["aliases"], list) or not all(isinstance(x, str) for x in entry["aliases"])):
            print("ERROR %s: aliases must be a list of strings" % name)
            errors += 1
    print("Validated %d albums: %d errors, %d warnings" % (len(albums), errors, warnings))
    print("Unique genres used: %d/%d | Unique vibes used: %d/%d" % (
        len(set(g_hist) & GENRE_SET), len(CANON_GENRES),
        len(set(v_hist) & VIBE_SET), len(CANON_VIBES)))
    print("Top genres:", ", ".join("%s(%d)" % kv for kv in sorted(g_hist.items(), key=lambda x: -x[1])[:12]))
    print("Top vibes: ", ", ".join("%s(%d)" % kv for kv in sorted(v_hist.items(), key=lambda x: -x[1])[:12]))
    return 1 if errors else 0


def build_index(albums):
    idx = {}
    for k, e in albums.items():
        if not isinstance(e, dict):
            continue
        idx[norm_key(k)] = (k, e)
        for al in e.get("aliases", []):
            idx[norm_key(al)] = (k, e)
    return idx


def cmd_apply(args):
    _, albums = load_catalog(args.catalog)
    root = args.surround_dir
    if not os.path.isdir(root):
        raise SystemExit("not a directory: %s" % root)
    idx = build_index(albums)
    matched = unmatched = 0
    sidecar = {"albums": {}}
    for d in sorted(os.listdir(root)):
        p = os.path.join(root, d)
        if d.startswith(".") or not os.path.isdir(p):
            continue
        aj_path = os.path.join(p, "album.json")
        aj = None
        if os.path.isfile(aj_path):
            with open(aj_path, encoding="utf-8") as f:
                aj = json.load(f)
        candidates = [d]
        if aj and aj.get("artist") and aj.get("album"):
            candidates.append("%s - %s" % (aj["artist"], aj["album"]))
        hit = None
        for c in candidates:
            if norm_key(c) in idx:
                hit = idx[norm_key(c)]
                break
        if not hit:
            print("UNMATCHED: %s" % d)
            unmatched += 1
            continue
        key, entry = hit
        matched += 1
        rec = {
            "genres": [norm_tag(x) for x in entry.get("genres", []) if norm_tag(x)][:12],
            "vibes": [norm_tag(x) for x in entry.get("vibes", []) if norm_tag(x)][:12],
        }
        if entry.get("genre"):
            rec["genre"] = entry["genre"]
        if entry.get("year"):
            rec["year"] = entry["year"]
        sidecar["albums"][d] = rec
        if args.mode in ("album", "both") and aj is not None:
            aj["genres"] = rec["genres"]
            aj["vibes"] = rec["vibes"]
            if not aj.get("genre") and rec.get("genre"):
                aj["genre"] = rec["genre"]
            if not aj.get("year") and rec.get("year"):
                aj["year"] = rec["year"]
            if not args.dry_run:
                tmp = aj_path + ".tmp"
                with open(tmp, "w", encoding="utf-8") as f:
                    json.dump(aj, f, ensure_ascii=False, indent=1)
                os.replace(tmp, aj_path)
    if args.mode in ("sidecar", "both") and not args.dry_run:
        out = os.path.join(root, "tags.json")
        tmp = out + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(sidecar, f, ensure_ascii=False, indent=1)
        os.replace(tmp, out)
    total = matched + unmatched
    pct = (100.0 * matched / total) if total else 0.0
    print("Matched %d / %d album folders (%.1f%%)%s" % (matched, total, pct, " [dry-run]" if args.dry_run else ""))
    return 0


def ensure_t_suggest():
    exe = os.path.join(REPO, "build", "host", "surround", "t_suggest")
    if not os.path.isfile(exe):
        subprocess.run([os.path.join(REPO, "build.sh"), "tests"], check=True)
    return exe


def make_synthetic_lib(albums, tmp):
    for k, e in albums.items():
        if not isinstance(e, dict):
            continue
        folder = re.sub(r'[\\/:*?"<>|\x00-\x1f]', "-", k).strip(" .")[:120]
        if not folder:
            continue
        d = os.path.join(tmp, folder)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "01 track.ac3"), "wb") as f:
            f.write(b"x")
        artist, title = (k.split(" - ", 1) + [""])[:2] if " - " in k else ("Unknown", k)
        aj = {
            "artist": e.get("artist", artist),
            "album": e.get("album", title),
            "year": e.get("year", 0),
            "genre": e.get("genre", ""),
            "genres": [norm_tag(x) for x in e.get("genres", []) if norm_tag(x)][:12],
            "vibes": [norm_tag(x) for x in e.get("vibes", []) if norm_tag(x)][:12],
            "tracks": [{"title": "Track 1", "file": "01 track.ac3", "secs": 200}],
        }
        with open(os.path.join(d, "album.json"), "w", encoding="utf-8") as f:
            json.dump(aj, f, ensure_ascii=False)


def cmd_preview(args):
    _, albums = load_catalog(args.catalog)
    exe = ensure_t_suggest()
    with tempfile.TemporaryDirectory() as tmp:
        make_synthetic_lib(albums, tmp)
        flag = "--like" if args.cmd == "suggest" else "--mood"
        target = args.target
        if args.cmd == "suggest":
            target = re.sub(r'[\\/:*?"<>|\x00-\x1f]', "-", target).strip(" .")[:120]
        r = subprocess.run([exe, tmp, flag, target])
        return r.returncode


def main():
    p = argparse.ArgumentParser(description="Surround tag catalog tool")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("vocab").set_defaults(fn=cmd_vocab)
    pv = sub.add_parser("validate")
    pv.add_argument("catalog")
    pv.set_defaults(fn=cmd_validate)
    pa = sub.add_parser("apply")
    pa.add_argument("catalog")
    pa.add_argument("surround_dir")
    pa.add_argument("--mode", choices=("album", "sidecar", "both"), default="sidecar")
    pa.add_argument("--dry-run", action="store_true")
    pa.set_defaults(fn=cmd_apply)
    ps = sub.add_parser("suggest")
    ps.add_argument("catalog")
    ps.add_argument("target")
    ps.set_defaults(fn=cmd_preview)
    pm = sub.add_parser("mood")
    pm.add_argument("catalog")
    pm.add_argument("target")
    pm.set_defaults(fn=cmd_preview)
    args = p.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
