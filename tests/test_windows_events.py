import unittest
from windows_events import parse_sysmon_xml

class SysmonParserTests(unittest.TestCase):
    def test_process_and_file_events_for_target_tree(self):
        xml = """<Event><System><EventID>1</EventID><EventRecordID>101</EventRecordID><TimeCreated SystemTime="2026-12-25T12:00:00.000Z"/></System><EventData><Data Name="ProcessId">456</Data><Data Name="ParentProcessId">123</Data><Data Name="Image">C:\\child.exe</Data></EventData></Event><Event><System><EventID>11</EventID><EventRecordID>102</EventRecordID><TimeCreated SystemTime="2026-12-25T12:00:01.000Z"/></System><EventData><Data Name="ProcessId">456</Data><Data Name="TargetFilename">C:\\temp\\a.txt</Data></EventData></Event>"""
        rows = parse_sysmon_xml(xml, {123})
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[0][1], 456)
        self.assertEqual(rows[0][2], "系统事件·进程创建")
        self.assertIn("C:\\temp\\a.txt", rows[1][3])

    def test_ignores_unrelated_pid(self):
        xml = """<Event><System><EventID>11</EventID><EventRecordID>201</EventRecordID></System><EventData><Data Name="ProcessId">999</Data><Data Name="TargetFilename">C:\\other.txt</Data></EventData></Event>"""
        self.assertEqual(parse_sysmon_xml(xml, {123}), [])

if __name__ == "__main__":
    unittest.main()
