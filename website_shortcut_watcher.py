import argparse
import atexit
import hashlib
import json
import os
import re
import shutil
import sqlite3
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path
from urllib.parse import urlparse


APP_DIR = Path(__file__).resolve().parent
SHORTCUTS_DIR = APP_DIR / "website_shortcuts"
STATE_FILE = APP_DIR / "seen_urls.json"
LOG_FILE = APP_DIR / "watcher.log"
PID_FILE = APP_DIR / "watcher.pid"

POLL_SECONDS = 20
MAX_TITLE = 80


def log(message):
    timestamp = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    line = f"[{timestamp}] {message}"
    if sys.stdout:
        try:
            print(line, flush=True)
        except UnicodeEncodeError:
            safe_line = line.encode(sys.stdout.encoding or "utf-8", errors="replace").decode(
                sys.stdout.encoding or "utf-8"
            )
            print(safe_line, flush=True)
    try:
        with LOG_FILE.open("a", encoding="utf-8") as f:
            f.write(line + "\n")
    except OSError:
        pass


def write_pid_file():
    PID_FILE.write_text(str(os.getpid()), encoding="ascii")


def remove_pid_file():
    try:
        if PID_FILE.exists() and PID_FILE.read_text(encoding="ascii").strip() == str(os.getpid()):
            PID_FILE.unlink()
    except OSError:
        pass


def sanitize_filename(text):
    text = re.sub(r"[<>:\"/\\|?*\x00-\x1f]", " ", text or "")
    text = re.sub(r"\s+", " ", text).strip(" .")
    return text[:MAX_TITLE].strip(" .") or "website"


def shortcut_name(url, title, visited_at):
    parsed = urlparse(url)
    host = parsed.netloc.replace("www.", "") or "website"
    label = sanitize_filename(title) if title else sanitize_filename(host)
    digest = hashlib.sha1(url.encode("utf-8")).hexdigest()[:8]
    date_part = visited_at.strftime("%Y-%m-%d_%H-%M-%S")
    return f"{date_part} - {label} - {digest}.url"


def write_url_shortcut(path, url):
    escaped_url = url.replace("\r", "").replace("\n", "")
    content = "[InternetShortcut]\nURL=" + escaped_url + "\n"
    path.write_text(content, encoding="utf-8")


def load_seen():
    if not STATE_FILE.exists():
        return set()
    try:
        data = json.loads(STATE_FILE.read_text(encoding="utf-8"))
        return set(data.get("urls", []))
    except (OSError, json.JSONDecodeError):
        return set()


def save_seen(seen):
    STATE_FILE.write_text(
        json.dumps({"urls": sorted(seen)}, indent=2),
        encoding="utf-8",
    )


def copy_sqlite_db(source):
    if not source.exists():
        return None
    suffix = source.suffix or ".sqlite"
    temp = tempfile.NamedTemporaryFile(delete=False, suffix=suffix)
    temp.close()
    try:
        shutil.copy2(source, temp.name)
        return Path(temp.name)
    except OSError:
        try:
            os.unlink(temp.name)
        except OSError:
            pass
        return None


def chrome_time_to_datetime(value):
    # Chrome stores microseconds since 1601-01-01 UTC.
    unix_seconds = (int(value) / 1_000_000) - 11644473600
    return datetime.fromtimestamp(max(unix_seconds, 0), tz=timezone.utc).astimezone()


def firefox_time_to_datetime(value):
    # Firefox stores microseconds since Unix epoch.
    unix_seconds = int(value) / 1_000_000
    return datetime.fromtimestamp(max(unix_seconds, 0), tz=timezone.utc).astimezone()


def chromium_profiles(base):
    profiles = []
    if not base.exists():
        return profiles
    for child in base.iterdir():
        if child.is_dir() and (child.name == "Default" or child.name.startswith("Profile ")):
            history = child / "History"
            if history.exists():
                profiles.append(history)
    return profiles


def browser_history_files():
    local = Path(os.environ.get("LOCALAPPDATA", ""))
    roaming = Path(os.environ.get("APPDATA", ""))

    histories = []
    chromium_bases = [
        local / "Google" / "Chrome" / "User Data",
        local / "Microsoft" / "Edge" / "User Data",
        local / "BraveSoftware" / "Brave-Browser" / "User Data",
        local / "Vivaldi" / "User Data",
        local / "Chromium" / "User Data",
    ]
    for base in chromium_bases:
        for history in chromium_profiles(base):
            histories.append(("chromium", history))

    firefox_profiles = roaming / "Mozilla" / "Firefox" / "Profiles"
    if firefox_profiles.exists():
        for profile in firefox_profiles.iterdir():
            history = profile / "places.sqlite"
            if history.exists():
                histories.append(("firefox", history))

    return histories


def read_chromium(history_file, since_epoch):
    temp_db = copy_sqlite_db(history_file)
    if temp_db is None:
        return []
    rows = []
    try:
        with sqlite3.connect(f"file:{temp_db}?mode=ro", uri=True) as conn:
            conn.row_factory = sqlite3.Row
            query = """
                SELECT url, title, last_visit_time
                FROM urls
                WHERE last_visit_time > ?
                  AND url LIKE 'http%'
                ORDER BY last_visit_time ASC
            """
            chromium_since = int((since_epoch + 11644473600) * 1_000_000)
            for row in conn.execute(query, (chromium_since,)):
                rows.append(
                    {
                        "url": row["url"],
                        "title": row["title"],
                        "visited_at": chrome_time_to_datetime(row["last_visit_time"]),
                    }
                )
    except sqlite3.Error as exc:
        log(f"Could not read Chromium history {history_file}: {exc}")
    finally:
        try:
            temp_db.unlink()
        except OSError:
            pass
    return rows


def read_firefox(history_file, since_epoch):
    temp_db = copy_sqlite_db(history_file)
    if temp_db is None:
        return []
    rows = []
    try:
        with sqlite3.connect(f"file:{temp_db}?mode=ro", uri=True) as conn:
            conn.row_factory = sqlite3.Row
            query = """
                SELECT p.url, p.title, MAX(v.visit_date) AS last_visit_time
                FROM moz_places p
                JOIN moz_historyvisits v ON v.place_id = p.id
                WHERE v.visit_date > ?
                  AND p.url LIKE 'http%'
                GROUP BY p.url, p.title
                ORDER BY last_visit_time ASC
            """
            firefox_since = int(since_epoch * 1_000_000)
            for row in conn.execute(query, (firefox_since,)):
                rows.append(
                    {
                        "url": row["url"],
                        "title": row["title"],
                        "visited_at": firefox_time_to_datetime(row["last_visit_time"]),
                    }
                )
    except sqlite3.Error as exc:
        log(f"Could not read Firefox history {history_file}: {exc}")
    finally:
        try:
            temp_db.unlink()
        except OSError:
            pass
    return rows


def create_missing_shortcuts(since_epoch):
    SHORTCUTS_DIR.mkdir(exist_ok=True)
    seen = load_seen()
    created = 0

    histories = browser_history_files()
    if not histories:
        log("No supported browser history files found yet.")
        return 0

    for kind, history_file in histories:
        if kind == "chromium":
            visits = read_chromium(history_file, since_epoch)
        else:
            visits = read_firefox(history_file, since_epoch)

        for visit in visits:
            url = visit["url"]
            if url in seen:
                continue
            name = shortcut_name(url, visit["title"], visit["visited_at"])
            path = SHORTCUTS_DIR / name
            write_url_shortcut(path, url)
            seen.add(url)
            created += 1
            log(f"Created shortcut: {path.name}")

    save_seen(seen)
    return created


def run_once(hours_back):
    since_epoch = time.time() - (hours_back * 3600)
    created = create_missing_shortcuts(since_epoch)
    log(f"Done. Created {created} new shortcut(s).")


def run_forever(hours_back):
    write_pid_file()
    atexit.register(remove_pid_file)
    since_epoch = time.time() - (hours_back * 3600)
    log("Website shortcut watcher started.")
    log(f"Shortcut folder: {SHORTCUTS_DIR}")
    while True:
        try:
            create_missing_shortcuts(since_epoch)
            since_epoch = time.time() - 60
        except Exception as exc:
            log(f"Unexpected error: {exc}")
        time.sleep(POLL_SECONDS)


def parse_args():
    parser = argparse.ArgumentParser(
        description="Create Windows .url shortcuts for websites visited in common browsers."
    )
    parser.add_argument(
        "--once",
        action="store_true",
        help="Scan once and exit instead of running forever.",
    )
    parser.add_argument(
        "--hours-back",
        type=float,
        default=24,
        help="On first run, import visits from this many past hours. Default: 24.",
    )
    return parser.parse_args()


def main():
    args = parse_args()
    if args.once:
        run_once(args.hours_back)
    else:
        run_forever(args.hours_back)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        log("Stopped by user.")
        sys.exit(0)
