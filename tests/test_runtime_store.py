import unittest
import tempfile
from pathlib import Path
from runtime_store import create_event_store, insert_event, read_event_page

class RuntimeFilterTests(unittest.TestCase):
    def test_filters_and_invalid_pid(self):
        with tempfile.TemporaryDirectory() as folder:
            db = create_event_store(Path(folder) / "events.sqlite3")
            insert_event(db, ("2026-01-01 00:00:00", 123, "系统事件·文件创建", "C:/test/a.txt"))
            insert_event(db, ("2026-01-01 00:00:01", 456, "网络连接（采样）", "1.2.3.4:443"))
            total, rows = read_event_page(db, 0, 150, "123", "文件", "a.txt")
            self.assertEqual(total, 1)
            self.assertEqual(rows[0][1], 123)
            self.assertEqual(read_event_page(db, 0, 150, "bad"), (0, []))

if __name__ == "__main__":
    unittest.main()
