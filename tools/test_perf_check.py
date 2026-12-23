import os
import subprocess
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import perf_check as p


class PerfCheck(unittest.TestCase):
    def test_small_changes_are_noise(self):
        self.assertFalse(p.worse("memory (MB)", 400, 450))  # 12 %
        self.assertFalse(p.worse("memory (MB)", 100, 130))  # 30 MB
        self.assertFalse(p.worse("idle CPU (%)", 0.2, 1.0))
        self.assertFalse(p.worse("start-up (s)", 5, 3))
        self.assertTrue(p.worse("memory (MB)", 400, 500))

    def test_report_names_what_got_worse(self):
        rows, bad = p.report({"memory (MB)": 400, "idle CPU (%)": 1},
                             {"memory (MB)": 600, "idle CPU (%)": 1,
                              "start-up (s)": 4})
        self.assertEqual(bad, ["memory (MB)"])
        text = p.table(rows)
        self.assertIn("| start-up (s) | ? | 4.0 | not measured |", text)
        self.assertIn("+50% ⚠️", text)

    def test_nothing_before_is_not_a_division_by_zero(self):
        rows, bad = p.report({"idle CPU (%)": 0}, {"idle CPU (%)": 9})
        self.assertEqual(bad, ["idle CPU (%)"])

    def test_median_skips_failed_runs(self):
        runs = [{"memory (MB)": 1}, {}, {"memory (MB)": 3}]
        self.assertEqual(p.median(runs), {"memory (MB)": 2})
        self.assertEqual(p.median([{}]), {})

    def test_the_whole_tree_is_measured_and_stopped(self):
        process = subprocess.Popen(["sh", "-c", "sleep 60 & sleep 60"],
                                   start_new_session=True)
        try:
            for _ in range(50):
                pids = p.tree(process.pid)
                if len(pids) >= 3:
                    break
                p.time.sleep(0.1)
            self.assertGreaterEqual(len(pids), 3)
            self.assertGreater(p.memory_mb(pids), 0)
        finally:
            p.stop(process)
        for pid in pids - {process.pid}:
            alive = os.path.exists(f"/proc/{pid}") and "Z" not in open(
                f"/proc/{pid}/stat").read().rsplit(")", 1)[1].split()[0]
            self.assertFalse(alive)


if __name__ == "__main__":
    unittest.main()
