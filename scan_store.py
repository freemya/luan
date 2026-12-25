"""Disk-backed scan result storage with bounded, paginated reads."""
from __future__ import annotations
import sqlite3
from pathlib import Path

def create_store(path):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with sqlite3.connect(str(path)) as db:
        db.execute("""CREATE TABLE IF NOT EXISTS strings (
            id INTEGER PRIMARY KEY,
            file TEXT NOT NULL,
            offset INTEGER NOT NULL,
            encoding TEXT NOT NULL,
            text TEXT NOT NULL
        )""")
        db.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_strings_dedupe ON strings(offset, encoding, text)")
        db.execute("CREATE INDEX IF NOT EXISTS idx_strings_text ON strings(text)")
        db.execute("CREATE INDEX IF NOT EXISTS idx_strings_file_offset ON strings(file, offset)")
        db.execute("""CREATE TABLE IF NOT EXISTS metadata (
            key TEXT PRIMARY KEY, value TEXT NOT NULL
        )""")
    return str(path)

def insert_rows(path, rows):
    if not rows:
        return 0
    with sqlite3.connect(path, timeout=30) as db:
        db.executemany(
            "INSERT OR IGNORE INTO strings(file, offset, encoding, text) VALUES(?,?,?,?)",
            rows
        )
    return len(rows)

def set_metadata(path, key, value):
    with sqlite3.connect(path, timeout=30) as db:
        db.execute("INSERT OR REPLACE INTO metadata(key,value) VALUES(?,?)", (key, str(value)))

def get_metadata(path):
    with sqlite3.connect(path, timeout=30) as db:
        return dict(db.execute("SELECT key,value FROM metadata"))

def list_stores(root):
    root = Path(root)
    if not root.exists():
        return []
    return sorted(root.glob("*/strings.sqlite3"), key=lambda p: p.parent.name, reverse=True)

def page_rows(path, page=0, page_size=150):
    page = max(0, int(page))
    page_size = max(1, min(500, int(page_size)))
    with sqlite3.connect(path, timeout=30) as db:
        total = db.execute("SELECT COUNT(*) FROM strings").fetchone()[0]
        rows = db.execute(
            "SELECT file, offset, encoding, text FROM strings ORDER BY id LIMIT ? OFFSET ?",
            (page_size, page * page_size)
        ).fetchall()
    return total, rows

def search_page(path, term="", page=0, page_size=150):
    page = max(0, int(page))
    page_size = max(1, min(500, int(page_size)))
    where = ""
    args = []
    if term:
        where = " WHERE instr(lower(text), lower(?)) > 0"
        args.append(term)
    with sqlite3.connect(path, timeout=30) as db:
        total = db.execute("SELECT COUNT(*) FROM strings" + where, args).fetchone()[0]
        rows = db.execute(
            "SELECT file, offset, encoding, text FROM strings" + where +
            " ORDER BY id LIMIT ? OFFSET ?",
            args + [page_size, page * page_size]
        ).fetchall()
    return total, rows
