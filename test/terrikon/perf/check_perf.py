"""Tests for benchmark aggregation and noise classification."""

import statistics
import unittest

import report
import sampling


class ResourceSummaryTest(unittest.TestCase):
    def test_uses_phase_boundaries_and_tail_median(self):
        samples = [
            {"t_s": time, "pss_kib": pss * 1024, "rss_kib": (pss + 20) * 1024,
             "cpu_ticks": time * sampling.TICKS}
            for time, pss in [(0, 1000), (1, 90), (6, 200), (9, 110), (10, 120), (12, 130)]
        ]
        metrics, coverage = sampling.summarize(samples, samples[1], samples[-1])
        self.assertEqual(metrics["pss_peak_mib"], 200)
        self.assertEqual(metrics["pss_tail_mib"], statistics.median([110, 120, 130]))
        self.assertEqual(metrics["rss_peak_mib"], 220)
        self.assertEqual(metrics["cpu_mean_pct"], 100)
        self.assertEqual(coverage["tail_sample_count"], 3)

    def test_unavailable_pss_keeps_rss(self):
        def sample(time, pss):
            return {"t_s": time, "pss_kib": pss, "rss_kib": 1024, "cpu_ticks": 1}
        first, last = sample(1, None), sample(3, None)
        metrics, _ = sampling.summarize([first, last], first, last)
        self.assertIsNone(metrics["pss_peak_mib"])
        self.assertIsNone(metrics["pss_tail_mib"])
        self.assertEqual(metrics["rss_peak_mib"], 1)

        before_tail, end = sample(1.5, 768), sample(7, 512)
        metrics, coverage = sampling.summarize([first, before_tail, last, end], first, end)
        self.assertEqual(metrics["pss_peak_mib"], 0.75)
        self.assertEqual(metrics["pss_tail_mib"], 0.5)
        self.assertEqual(coverage["pss_sample_count"], 2)
        self.assertEqual(coverage["tail_pss_sample_count"], 1)


class ComparisonTest(unittest.TestCase):
    def test_floor_and_overlapping_ranges_are_noise(self):
        baseline = {"median": 100, "min": 99, "max": 140}
        self.assertEqual(report.classify(baseline, {"median": 90, "min": 90, "max": 91},
                                         relative=5, floor=10, direction=-1), (-10, 10, "noise"))
        self.assertEqual(report.classify(baseline, {"median": 150, "min": 139, "max": 160},
                                         relative=15, floor=10, direction=-1), (50, 15, "noise"))

    def test_direction_and_zero_baseline(self):
        baseline = {"median": 0, "min": 0, "max": 0}
        after = {"median": 7, "min": 6, "max": 8}
        for direction, expected in ((1, "improved"), (-1, "regressed"), (0, "changed")):
            self.assertEqual(report.classify(baseline, after, relative=5, floor=5,
                                             direction=direction), (7, 5, expected))

    def test_missing_and_failed_metrics_do_not_turn_into_zeroes(self):
        runs = [
            {"scenario": "idle", "status": "failed"},
            {"scenario": "idle", "status": "ok", "metrics": {"pss_peak_mib": None, "cpu_mean_pct": 1}},
            {"scenario": "idle", "status": "ok", "metrics": {"pss_peak_mib": 200, "cpu_mean_pct": 2}},
        ]
        idle = report.aggregate(runs)["idle"]
        self.assertEqual((idle["runs"], idle["ok"]), (3, 2))
        self.assertEqual(idle["metrics"]["pss_peak_mib"]["n"], 1)
        self.assertEqual(idle["metrics"]["cpu_mean_pct"],
                         {"n": 2, "median": 1.5, "min": 1, "max": 2})


if __name__ == "__main__":
    unittest.main()
