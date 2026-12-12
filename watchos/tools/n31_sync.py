#!/usr/bin/env python3
"""n31_sync.py - one command that stages "my stuff" for the nano 7 watchOS 2.2.2 emulator.

    python3 watchos/tools/n31_sync.py --out /tmp/overlay \\
        --music ~/Music/Mix other.m3u \\
        --ics events.ics \\
        --world-clock Taipei London Tokyo
    N31_OVERLAY=/tmp/overlay bash watchos/rebuild/<run script>

It writes one directory tree that 03-install-shim.sh copies over the cloned image
(N31_OVERLAY: every file is copied to the same relative path, mode 644).

  music        private/var/mobile/Media/iTunes_Control/{Music,iTunes,Artwork}
               built by sync_music.py (same code, same DB template).
  calendar     private/var/mobile/Media/n31_import/<name>.ics
               the same place and file names N31_ICS uses; the in-guest importer takes
               every *.ics there (ng_route.c ics_run).
  world clock  private/var/mobile/Library/Preferences/com.apple.mobiletimer.plist
               keys "cities", "DefaultCityAdded", "citiesLastModified"
               (MobileTimer WorldClockPreferences / WorldClockManager, see WORLD_CLOCK below).
  photos       not supported yet (F-031).

NanoWorldClock is parked in /System/Library/N31InactiveApps on the slimmed image;
run the emulator with N31_RESTORE_APPS="NanoWorldClock" to see the list.
"""
from __future__ import annotations

import argparse
import datetime as _dt
import plistlib
import shutil
import sqlite3
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

MEDIA_REL = Path("private/var/mobile/Media")
IMPORT_REL = MEDIA_REL / "n31_import"
PREFS_REL = Path("private/var/mobile/Library/Preferences")

DEFAULT_IMAGE_ROOT = "/private/tmp/n31ro2"
CITY_DB_REL = "System/Library/PrivateFrameworks/AppSupport.framework/CityInfo.db"

# ---------------------------------------------------------------------------------------------
# World Clock format, from static analysis of the pristine 2.2.2 image (armv7k dyld cache):
#
#   MobileTimer.framework  -[WorldClockPreferences cities]/-setCities:
#       CFPreferences app id  "com.apple.mobiletimer"   (=> Library/Preferences/com.apple.mobiletimer.plist)
#       key "cities"             NSArray of dictionaries (one per city, list order = display order)
#       key "DefaultCityAdded"   BOOL, -defaultCitiesAdded; YES stops addDefaultCitiesIfNeeded
#       key "citiesLastModified" NSDate, -lastModified (WorldClockManager checkIfCitiesModified)
#   -[WorldClockCity properties]  /  -initWithProperties:   (per-city dictionary)
#       "type"          NSNumber int; 2 = ALCity based, 1 = legacy name/timezone city
#       "city"          ALCity properties dictionary (type 2)
#       "languageCode"  language the cached names were localized in; if it differs from the
#                       system language, WorldClockManager fixUpCityProperties drops the
#                       cached names and ALCity re-localizes them from its id
#   -[ALCity properties]  (AppSupport.framework; ALCity is identified by "identifier", the
#       primary key of the cities table in AppSupport.framework/CityInfo.db)
#       identifier(int) localeCode timeZone longitude(float) latitude(float) yahooCode
#       unlocalizedName unlocalizedCountryName name countryName countryOverride
#       unlocalizedCountryOverride
#   -[WorldClockManager canAddCity]  allows at most 24 cities.
# ---------------------------------------------------------------------------------------------
MOBILETIMER_PLIST = "com.apple.mobiletimer.plist"
WORLD_CLOCK_MAX = 24
WORLD_CLOCK_TYPE_ALCITY = 2


class SyncError(Exception):
    """A user-facing error: printed without a traceback."""


# ---------------------------------------------------------------------------------------------
# music
# ---------------------------------------------------------------------------------------------
MUSIC_WARNING = (
    "WARNING: MediaLibrary.sqlitedb comes from the watchOS 2.1 template (user_version 1330010),\n"
    "         not from a 2.2.2 library. watchOS 2.2.2 may migrate it on first open (or refuse it);\n"
    "         that has not been verified in the emulator yet."
)


def sync_music(out: Path, inputs: list[str], playlist_name: str | None, itunes_xml: str | None) -> int:
    for raw in inputs:
        if not Path(raw).expanduser().exists():
            raise SyncError(f"--music: no such file or directory: {raw}")
    import sync_music as sm  # same directory; no import-time side effects

    if not sm.DB_TEMPLATE.is_file():
        raise SyncError(f"--music: DB template missing: {sm.DB_TEMPLATE}")
    playlists = sm.collect_inputs(inputs, itunes_xml, playlist_name, None)
    if not playlists:
        raise SyncError("--music: no .mp3/.m4a tracks found in the given inputs")
    ic_root = out / MEDIA_REL / "iTunes_Control"
    n = sm.populate_itunes_control(ic_root, playlists)
    print(f"music: {n} track(s), {len(playlists)} playlist(s) -> {ic_root}")
    print(MUSIC_WARNING, file=sys.stderr)
    return n


# ---------------------------------------------------------------------------------------------
# calendar
# ---------------------------------------------------------------------------------------------
def sync_ics(out: Path, inputs: list[str]) -> list[Path]:
    files: list[Path] = []
    for raw in inputs:
        p = Path(raw).expanduser()
        if p.is_dir():
            files.extend(sorted(p.glob("*.ics")))
        elif p.is_file():
            files.append(p)
        else:
            raise SyncError(f"--ics: no such file: {raw}")
    if not files:
        raise SyncError("--ics: no .ics files given")
    dest = out / IMPORT_REL
    seen: dict[str, Path] = {}
    for f in files:
        # The importer only looks at names ending in ".ics" (ng_route.c ics_run), and
        # 03-install-shim.sh N31_ICS copies each file under its own basename.
        if not f.name.endswith(".ics"):
            raise SyncError(f"--ics: the importer only reads names ending in .ics: {f.name}")
        if b"BEGIN:VCALENDAR" not in f.read_bytes()[:4096].upper():
            raise SyncError(f"--ics: not an iCalendar file (no BEGIN:VCALENDAR): {f}")
        if f.name in seen and seen[f.name].resolve() != f.resolve():
            raise SyncError(f"--ics: two different files are named {f.name}: {seen[f.name]} and {f}")
        seen[f.name] = f
    dest.mkdir(parents=True, exist_ok=True)
    written = []
    for name, f in seen.items():
        shutil.copyfile(f, dest / name)
        written.append(dest / name)
        print(f"calendar: {name} -> {dest / name}")
    return written


# ---------------------------------------------------------------------------------------------
# world clock
# ---------------------------------------------------------------------------------------------
def _places_names(image_root: Path) -> dict[int, list[str]]:
    """Localized names per city id from every <lang>.lproj/Localizable_Places.db."""
    names: dict[int, list[str]] = {}
    base = image_root / Path(CITY_DB_REL).parent
    for db in sorted(base.glob("*.lproj/Localizable_Places.db")):
        try:
            with sqlite3.connect(f"file:{db}?mode=ro", uri=True) as c:
                for cid, name in c.execute("select id, name from city_names"):
                    names.setdefault(cid, []).append(name)
        except sqlite3.Error:
            continue
    return names


def load_city_table(image_root: Path) -> tuple[list[dict], dict[str, str]]:
    db = image_root / CITY_DB_REL
    if not db.is_file():
        raise SyncError(
            f"--world-clock: city database not found: {db}\n"
            f"  (give the pristine 2.2.2 image root with --image-root or N31_IMAGE_ROOT)"
        )
    with sqlite3.connect(f"file:{db}?mode=ro", uri=True) as c:
        c.row_factory = sqlite3.Row
        cities = [dict(r) for r in c.execute("select * from cities")]
        countries = {r[0]: r[1] for r in c.execute("select code, country_name from locales")}
    return cities, countries


def resolve_city(spec: str, cities: list[dict], localized: dict[int, list[str]]) -> dict:
    """spec: an id ("288"), a name ("Taipei", any case, or a localized name like "台北"),
    optionally narrowed with a country code ("Kingston,JM")."""
    spec = spec.strip()
    code = None
    if "," in spec:
        spec, code = [s.strip() for s in spec.rsplit(",", 1)]
        code = code.upper()
    if spec.isdigit():
        hits = [c for c in cities if c["identifier"] == int(spec)]
    else:
        key = spec.casefold()
        hits = [c for c in cities
                if c["name"].casefold() == key
                or any(n.casefold() == key for n in localized.get(c["identifier"], []))]
    if code:
        hits = [c for c in hits if (c["locale_code"] or "").upper() == code]
    if not hits:
        near = sorted({c["name"] for c in cities if spec.casefold() in c["name"].casefold()})[:8]
        hint = f" Did you mean: {', '.join(near)}?" if near else ""
        raise SyncError(f"--world-clock: no city named {spec!r} in CityInfo.db.{hint}")
    if len(hits) > 1:
        opts = ", ".join(f"{c['name']},{c['locale_code']} (id {c['identifier']})" for c in hits)
        raise SyncError(f"--world-clock: {spec!r} is ambiguous: {opts}. Use an id or NAME,CC.")
    return hits[0]


def alcity_properties(row: dict, countries: dict[str, str]) -> dict:
    """The dictionary -[ALCity properties] produces, built from a CityInfo.db row.
    Names are the unlocalized (English) ones; ALCity re-localizes them from its id."""
    country = countries.get(row["locale_code"], "")
    return {
        "identifier": int(row["identifier"]),
        "localeCode": row["locale_code"] or "",
        "timeZone": row["timezonename"],
        "longitude": float(row["longitude"]),
        "latitude": float(row["latitude"]),
        "yahooCode": row["yahoocode"] or "",
        "unlocalizedName": row["name"],
        "unlocalizedCountryName": country,
        "name": row["name"],
        "countryName": country,
        "countryOverride": row["country_override"] or "",
        "unlocalizedCountryOverride": row["country_override"] or "",
    }


def build_world_clock_plist(specs: list[str], image_root: Path, language: str,
                            now: _dt.datetime | None = None) -> dict:
    if len(specs) > WORLD_CLOCK_MAX:
        raise SyncError(f"--world-clock: WorldClockManager holds at most {WORLD_CLOCK_MAX} cities")
    cities, countries = load_city_table(image_root)
    localized = _places_names(image_root)
    entries, seen = [], set()
    for spec in specs:
        row = resolve_city(spec, cities, localized)
        if row["identifier"] in seen:
            continue
        seen.add(row["identifier"])
        entries.append({
            "type": WORLD_CLOCK_TYPE_ALCITY,
            "city": alcity_properties(row, countries),
            "languageCode": language,
        })
    return {
        "cities": entries,
        "DefaultCityAdded": True,   # otherwise addDefaultCitiesIfNeeded appends Beijing/Cupertino/...
        "citiesLastModified": now or _dt.datetime.now(_dt.timezone.utc).replace(tzinfo=None),
    }


def sync_world_clock(out: Path, specs: list[str], image_root: Path, language: str) -> Path:
    prefs = build_world_clock_plist(specs, image_root, language)
    dest = out / PREFS_REL / MOBILETIMER_PLIST
    dest.parent.mkdir(parents=True, exist_ok=True)
    with open(dest, "wb") as f:
        plistlib.dump(prefs, f, fmt=plistlib.FMT_BINARY)
    names = ", ".join(e["city"]["unlocalizedName"] for e in prefs["cities"])
    print(f"world clock: {len(prefs['cities'])} city(ies) [{names}] -> {dest}")
    print("         note: this replaces any com.apple.mobiletimer.plist already in the clone "
          "(the pristine image has none).", file=sys.stderr)
    return dest


# ---------------------------------------------------------------------------------------------
def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Stage music, calendar and World Clock cities as an N31_OVERLAY tree "
                    "for the nano 7 watchOS 2.2.2 emulator.")
    ap.add_argument("--out", required=True, help="overlay directory to write (use as N31_OVERLAY)")
    ap.add_argument("--music", nargs="+", metavar="PATH",
                    help=".mp3/.m4a files, directories, or .m3u/.m3u8 playlists")
    ap.add_argument("--playlist-name", help="playlist name for loose --music tracks")
    ap.add_argument("--itunes-xml", help="Apple Music / iTunes Library.xml to read playlists from")
    ap.add_argument("--ics", nargs="+", metavar="FILE", help=".ics files (or directories of them)")
    ap.add_argument("--world-clock", nargs="+", metavar="CITY",
                    help="city names (English or localized), ids, or NAME,CC; display order kept")
    ap.add_argument("--image-root", default=None,
                    help=f"pristine 2.2.2 image root, read only (default $N31_IMAGE_ROOT or {DEFAULT_IMAGE_ROOT})")
    ap.add_argument("--language", default="en",
                    help="languageCode stored with each city (default en; 'en' matches N31_LANG)")
    ap.add_argument("--photos", nargs="*", metavar="PATH", help="not yet supported (blocked by F-031)")
    return ap


def main(argv: list[str] | None = None) -> int:
    import os
    ap = build_parser()
    args = ap.parse_args(argv)
    if args.photos is not None:
        print("--photos: not yet supported (blocked by F-031); nothing written for photos.", file=sys.stderr)
        return 2
    if not (args.music or args.ics or args.world_clock):
        ap.error("nothing to do: give at least one of --music, --ics, --world-clock")
    out = Path(args.out).expanduser().resolve()
    image_root = Path(args.image_root or os.environ.get("N31_IMAGE_ROOT") or DEFAULT_IMAGE_ROOT)
    try:
        # Validate everything that can fail cheaply before writing anything.
        if args.world_clock:
            build_world_clock_plist(args.world_clock, image_root, args.language)
        out.mkdir(parents=True, exist_ok=True)
        if args.music:
            sync_music(out, args.music, args.playlist_name, args.itunes_xml)
        if args.ics:
            sync_ics(out, args.ics)
        if args.world_clock:
            sync_world_clock(out, args.world_clock, image_root, args.language)
    except SyncError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    print(f"overlay ready: N31_OVERLAY={out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
