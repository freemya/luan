"""SQLite-backed runtime event history with paginated reads."""
import sqlite3
from contextlib import closing
from pathlib import Path

def create_event_store(path):
    path=Path(path); path.parent.mkdir(parents=True,exist_ok=True)
    with closing(sqlite3.connect(str(path),timeout=30)) as db:
        db.execute("""CREATE TABLE IF NOT EXISTS events (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            time TEXT NOT NULL, pid INTEGER NOT NULL,
            kind TEXT NOT NULL, detail TEXT NOT NULL
        )""")
        db.execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_events_dedupe ON events(pid,kind,detail)")
        db.execute("CREATE INDEX IF NOT EXISTS idx_events_id ON events(id)")
        db.commit()
    return str(path)

def insert_event(path,row):
    with closing(sqlite3.connect(path,timeout=30)) as db:
        db.execute("INSERT OR IGNORE INTO events(time,pid,kind,detail) VALUES(?,?,?,?)",row)
        db.commit()

def read_event_page(path,page=0,page_size=150,pid_filter="",kind_filter="",detail_filter=""):
    page=max(0,int(page)); page_size=max(1,min(500,int(page_size)))
    clauses=[]; params=[]
    if pid_filter:
        try:
            clauses.append("pid=?"); params.append(int(pid_filter,0))
        except ValueError:
            return 0,[]
    if kind_filter:
        clauses.append("kind LIKE ?"); params.append("%"+kind_filter+"%")
    if detail_filter:
        clauses.append("detail LIKE ?"); params.append("%"+detail_filter+"%")
    where=(" WHERE "+" AND ".join(clauses)) if clauses else ""
    with closing(sqlite3.connect(path,timeout=30)) as db:
        total=db.execute("SELECT COUNT(*) FROM events"+where,params).fetchone()[0]
        rows=db.execute("SELECT time,pid,kind,detail FROM events"+where+
                        " ORDER BY id LIMIT ? OFFSET ?",
                        params+[page_size,page*page_size]).fetchall()
    return total,rows

def export_events_csv(path,output,checkpoint):
    import csv
    with closing(sqlite3.connect(path,timeout=30)) as db, open(output,"w",newline="",encoding="utf-8-sig") as f:
        writer=csv.writer(f); writer.writerow(("时间","PID","类型","详情"))
        cur=db.execute("SELECT time,pid,kind,detail FROM events ORDER BY id")
        while True:
            checkpoint()
            rows=cur.fetchmany(500)
            if not rows: break
            writer.writerows(rows)
