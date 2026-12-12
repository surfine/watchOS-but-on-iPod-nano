"""Tests for n31_sync.py. They check real output files, not mocks.

    python3 -m pytest watchos/tools/test_n31_sync.py
"""
import plistlib
import sqlite3
import subprocess
import sys
from pathlib import Path

import pytest

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import n31_sync  # noqa: E402
import sync_music  # noqa: E402

REAL_ROOT = Path(n31_sync.DEFAULT_IMAGE_ROOT)
REAL_DB = REAL_ROOT / n31_sync.CITY_DB_REL

# Same schema as AppSupport.framework/CityInfo.db (pragma table_info checked on the 2.2.2 image).
CITY_SCHEMA = """
CREATE TABLE cities (identifier INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL,country_override TEXT,
  latitude DOUBLE,longitude DOUBLE,name TEXT NOT NULL,timezonename TEXT NOT NULL,yahoocode TEXT,locale_code TEXT);
CREATE TABLE locales (code TEXT PRIMARY KEY NOT NULL,country_name TEXT NOT NULL,map_center_longitude FLOAT,
  map_center_latitude FLOAT,map_width FLOAT,map_height FLOAT,main_city INTEGER);
"""


@pytest.fixture
def image_root(tmp_path):
    """A tiny fake image root: CityInfo.db plus a zh_TW Localizable_Places.db."""
    root = tmp_path / "img"
    fw = root / Path(n31_sync.CITY_DB_REL).parent
    (fw / "zh_TW.lproj").mkdir(parents=True)
    c = sqlite3.connect(root / n31_sync.CITY_DB_REL)
    c.executescript(CITY_SCHEMA)
    c.executemany("insert into cities values (?,?,?,?,?,?,?,?)", [
        (288, "", 25.066668, 121.48333, "Taipei", "Asia/Taipei", "TWXX0021|2306179", "TW"),
        (149, "England", 51.5, -0.166656, "London", "Europe/London", "UKXX0318|44418", "GB"),
        (295, "", 35.700001, 139.766678, "Tokyo", "Asia/Tokyo", "JAXX0085|1118370", "JP"),
        (500, "", 17.97, -76.79, "Kingston", "America/Jamaica", "JMXX0001|1", "JM"),
        (501, "", 44.23, -76.48, "Kingston", "America/Toronto", "CAON0001|2", "CA"),
    ])
    c.executemany("insert into locales values (?,?,0,0,0,0,0)",
                  [("TW", "Taiwan"), ("GB", "Great Britain"), ("JP", "Japan"), ("JM", "Jamaica"), ("CA", "Canada")])
    c.commit()
    c.close()
    p = sqlite3.connect(fw / "zh_TW.lproj" / "Localizable_Places.db")
    p.execute("CREATE TABLE city_names (id INTEGER NOT NULL PRIMARY KEY, name VARCHAR(30) NOT NULL, country_name VARCHAR(40))")
    p.execute("insert into city_names values (288, '台北', '')")
    p.commit()
    p.close()
    return root


def run_cli(*args):
    return subprocess.run([sys.executable, str(TOOLS / "n31_sync.py"), *map(str, args)],
                          capture_output=True, text=True)


# ---------------------------------------------------------------- CLI
def test_help_works():
    r = run_cli("--help")
    assert r.returncode == 0
    for flag in ("--out", "--music", "--ics", "--world-clock", "--photos"):
        assert flag in r.stdout


def test_nothing_to_do_is_an_error(tmp_path):
    r = run_cli("--out", tmp_path / "o")
    assert r.returncode != 0
    assert "nothing to do" in r.stderr


def test_photos_not_supported(tmp_path):
    r = run_cli("--out", tmp_path / "o", "--photos", "a.jpg")
    assert r.returncode == 2
    assert "not yet supported" in r.stderr
    assert not (tmp_path / "o").exists()


# ---------------------------------------------------------------- calendar
ICS = ("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:a@x\r\nDTSTART:20261231T100000Z\r\n"
       "SUMMARY:Test\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n")


def test_ics_lands_under_importer_path_with_same_name(tmp_path):
    src = tmp_path / "src"
    src.mkdir()
    (src / "work.ics").write_bytes(ICS.encode())
    (src / "My Events.ics").write_text(ICS + "X")
    out = tmp_path / "ov"
    r = run_cli("--out", out, "--ics", src / "work.ics", src / "My Events.ics")
    assert r.returncode == 0, r.stderr
    d = out / "private/var/mobile/Media/n31_import"
    assert sorted(p.name for p in d.iterdir()) == ["My Events.ics", "work.ics"]
    assert (d / "work.ics").read_bytes() == ICS.encode()          # byte-identical, like `cp "$f" "$idir/"`


def test_ics_directory_and_rejects(tmp_path):
    (tmp_path / "d").mkdir()
    (tmp_path / "d" / "a.ics").write_text(ICS)
    (tmp_path / "d" / "ignore.txt").write_text("x")
    n31_sync.sync_ics(tmp_path / "o", [str(tmp_path / "d")])
    assert [p.name for p in (tmp_path / "o/private/var/mobile/Media/n31_import").iterdir()] == ["a.ics"]
    bad = tmp_path / "bad.ics"
    bad.write_text("hello")
    with pytest.raises(n31_sync.SyncError, match="VCALENDAR"):
        n31_sync.sync_ics(tmp_path / "o2", [str(bad)])
    wrongext = tmp_path / "x.ical"
    wrongext.write_text(ICS)
    with pytest.raises(n31_sync.SyncError, match=r"\.ics"):
        n31_sync.sync_ics(tmp_path / "o3", [str(wrongext)])
    (tmp_path / "e").mkdir()
    (tmp_path / "e" / "a.ics").write_text(ICS + "different")
    with pytest.raises(n31_sync.SyncError, match="two different files"):
        n31_sync.sync_ics(tmp_path / "o4", [str(tmp_path / "d" / "a.ics"), str(tmp_path / "e" / "a.ics")])


# ---------------------------------------------------------------- world clock
def read_prefs(out):
    path = out / "private/var/mobile/Library/Preferences/com.apple.mobiletimer.plist"
    assert path.is_file()
    raw = path.read_bytes()
    assert raw.startswith(b"bplist00")                   # binary plist, as CFPreferences writes
    return plistlib.loads(raw)


def test_world_clock_plist_keys_and_values(tmp_path, image_root):
    out = tmp_path / "ov"
    r = run_cli("--out", out, "--world-clock", "Taipei", "london", "Tokyo",
                "--image-root", image_root)
    assert r.returncode == 0, r.stderr
    prefs = read_prefs(out)
    assert set(prefs) == {"cities", "DefaultCityAdded", "citiesLastModified"}
    assert prefs["DefaultCityAdded"] is True
    assert [c["city"]["identifier"] for c in prefs["cities"]] == [288, 149, 295]   # order kept
    tp = prefs["cities"][0]
    assert tp["type"] == 2 and tp["languageCode"] == "en"
    assert set(tp["city"]) == {
        "identifier", "localeCode", "timeZone", "longitude", "latitude", "yahooCode",
        "unlocalizedName", "unlocalizedCountryName", "name", "countryName",
        "countryOverride", "unlocalizedCountryOverride"}
    assert tp["city"]["timeZone"] == "Asia/Taipei"
    assert tp["city"]["unlocalizedCountryName"] == "Taiwan"
    assert prefs["cities"][1]["city"]["countryOverride"] == "England"
    assert isinstance(tp["city"]["identifier"], int)
    assert isinstance(tp["city"]["latitude"], float)


def test_world_clock_resolves_ids_localized_names_and_dedups(tmp_path, image_root):
    out = tmp_path / "ov"
    n31_sync.sync_world_clock(out, ["288", "台北", "Taipei", "tokyo"], image_root, "en")
    assert [c["city"]["identifier"] for c in read_prefs(out)["cities"]] == [288, 295]


def test_world_clock_ambiguous_and_unknown(image_root):
    with pytest.raises(n31_sync.SyncError, match="ambiguous"):
        n31_sync.build_world_clock_plist(["Kingston"], image_root, "en")
    got = n31_sync.build_world_clock_plist(["Kingston,ca"], image_root, "en")
    assert got["cities"][0]["city"]["identifier"] == 501
    with pytest.raises(n31_sync.SyncError, match="Did you mean: Taipei"):
        n31_sync.build_world_clock_plist(["Taipe"], image_root, "en")


def test_world_clock_limit_and_missing_db(tmp_path, image_root):
    with pytest.raises(n31_sync.SyncError, match="at most 24"):
        n31_sync.build_world_clock_plist(["Taipei"] * 25, image_root, "en")
    with pytest.raises(n31_sync.SyncError, match="city database not found"):
        n31_sync.build_world_clock_plist(["Taipei"], tmp_path / "nowhere", "en")


def test_failed_world_clock_writes_nothing(tmp_path, image_root):
    out = tmp_path / "ov"
    r = run_cli("--out", out, "--ics", _ics_file(tmp_path), "--world-clock", "Atlantis", "--image-root", image_root)
    assert r.returncode == 1 and "Atlantis" in r.stderr
    assert not out.exists()                              # validated before anything is written


def _ics_file(tmp_path):
    p = tmp_path / "e.ics"
    p.write_text(ICS)
    return p


@pytest.mark.skipif(not REAL_DB.is_file(), reason="pristine 2.2.2 image root not mounted")
def test_world_clock_against_real_cityinfo_db(tmp_path):
    prefs = n31_sync.build_world_clock_plist(["Taipei", "London", "Tokyo", "台北"], REAL_ROOT, "en")
    ids = [c["city"]["identifier"] for c in prefs["cities"]]
    assert ids == [288, 149, 295]
    assert prefs["cities"][0]["city"]["yahooCode"] == "TWXX0021|2306179"
    plistlib.dumps(prefs, fmt=plistlib.FMT_BINARY)       # serializable


# ---------------------------------------------------------------- music
@pytest.mark.skipif(not sync_music.DB_TEMPLATE.is_file(), reason="w2/MediaLibrary.sqlitedb.template missing")
def test_music_overlay_layout_and_warning(tmp_path):
    songs = tmp_path / "songs"
    songs.mkdir()
    (songs / "a.mp3").write_bytes(b"ID3" + b"\0" * 300)      # not decodable: probe falls back to defaults
    (songs / "b.m4a").write_bytes(b"\0\0\0\x18ftypM4A " + b"\0" * 300)
    (songs / "note.txt").write_text("ignored")
    out = tmp_path / "ov"
    r = run_cli("--out", out, "--music", songs, "--playlist-name", "Road")
    assert r.returncode == 0, r.stderr
    assert "user_version 1330010" in r.stderr and "migrate" in r.stderr     # the 2.1-template warning
    ic = out / "private/var/mobile/Media/iTunes_Control"
    assert sorted(p.suffix for p in (ic / "Music/F00").iterdir()) == [".m4a", ".mp3"]
    db = ic / "iTunes/MediaLibrary.sqlitedb"
    assert db.is_file()
    con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    assert con.execute("pragma user_version").fetchone()[0] == 1330010      # template kept, not invented
    assert con.execute("select count(*) from item").fetchone()[0] == 2
    assert con.execute("select count(*) from container where name = 'Road'").fetchone()[0] == 1


def test_music_missing_input_is_an_error(tmp_path):
    r = run_cli("--out", tmp_path / "ov", "--music", tmp_path / "nope")
    assert r.returncode == 1 and "no such file" in r.stderr


def test_combined_overlay_tree(tmp_path, image_root):
    out = tmp_path / "ov"
    r = run_cli("--out", out, "--ics", _ics_file(tmp_path), "--world-clock", "Taipei", "--image-root", image_root)
    assert r.returncode == 0, r.stderr
    files = sorted(str(p.relative_to(out)) for p in out.rglob("*") if p.is_file())
    assert files == ["private/var/mobile/Library/Preferences/com.apple.mobiletimer.plist",
                     "private/var/mobile/Media/n31_import/e.ics"]
