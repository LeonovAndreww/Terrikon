# SPDX-License-Identifier: GPL-2.0-or-later
import contextlib
import io
import os
import tempfile
import unittest
from pathlib import Path
from bench import REVISION, compare, metric_rows, metrics, proc_sample, tagged_mp3


class BenchmarkTest(unittest.TestCase):
    def test_peak_and_tail_are_not_the_same_quantity(self):
        samples = [{"t": t, "rss_kib": rss, "pss_kib": pss, "cpu_seconds": cpu}
                   for t, rss, pss, cpu in [(0, 50, None, .1), (1, 300, 110, .2),
                                             (2, 100, 80, .3), (3, 99, 75, .4),
                                             (4, 99, None, .6)]]
        result = metrics(samples, 0, 4)
        self.assertEqual(result["peak_rss_kib"], 300)
        self.assertEqual(result["steady_rss_kib"], 99)
        self.assertEqual(result["peak_pss_kib"], 110)
        self.assertEqual(result["steady_pss_kib"], 75)
        self.assertAlmostEqual(result["cpu_pct"], 12.5)
        self.assertIsNone(metrics(samples, 8, 9)["peak_rss_kib"])

    def test_live_proc_parser(self):
        sample = proc_sample(os.getpid())
        self.assertGreater(sample["rss_kib"], 0)
        self.assertGreaterEqual(sample["cpu_seconds"], 0)
        if sample["pss_kib"] is not None:
            self.assertGreater(sample["pss_kib"], 0)

    def test_median_and_spread_on_raw_trials(self):
        runs = [{"idle": {"peak_pss_kib": n}} for n in (103, 110, 105)]
        runs += [{"idle": {"failure": "could not start", "peak_pss_kib": 4}}]
        row = dict(metric_rows(runs))[("idle", "peak_pss_kib")]
        self.assertEqual(row, {"median": 105, "min": 103, "max": 110, "mad": 2, "n": 3})

    def test_counter_warning_omits_presentation_metrics(self):
        runs = [{"4k": {"frame_warning": "no frames", "frames": {"lost": 0}, "cpu_pct": 50}}]
        self.assertNotIn(("4k", "frames_lost"), dict(metric_rows(runs)))
        self.assertIn(("4k", "cpu_pct"), dict(metric_rows(runs)))

    def test_comparison_rejects_a_different_renderer_and_filters_overlap(self):
        env = {key: None for key in ("host", "system", "affinity", "fixtures", "backend", "compositor",
                                      "vout", "sample_interval_s", "quick", "rhi_backend")}
        def trial(values, **changed):
            return {"revision": REVISION, "environment": {**env, **changed},
                    "runs": [{"idle": {"steady_rss_kib": v}} for v in values]}
        before = trial([100, 101, 104])
        s = io.StringIO()
        with contextlib.redirect_stdout(s):
            compare(before, trial([100, 101, 103]), 5)
            compare(before, trial([60, 61, 62]), 5)
            compare(before, trial([60, 61]), 5)
        self.assertIn("within threshold/spread", s.getvalue())
        self.assertIn("above observed noise", s.getvalue())
        self.assertIn("fewer than three trials", s.getvalue())
        with self.assertRaisesRegex(ValueError, "backend"):
            compare(before, trial([100, 101, 103], backend="software"), 5)

    def test_track_metadata_is_distinct_and_stable(self):
        a = tagged_mp3(b"mpeg", 21)
        self.assertTrue(a.startswith(b"ID3\x03"))
        self.assertTrue(a.endswith(b"mpeg"))
        self.assertIn(b"Album 01", a)
        self.assertIn(b"Track 0021", a)
        self.assertNotEqual(a, tagged_mp3(b"mpeg", 22))
        self.assertEqual(a, tagged_mp3(b"mpeg", 21))


if __name__ == "__main__":
    unittest.main()
