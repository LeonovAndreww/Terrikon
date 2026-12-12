"""Summarize benchmark repetitions and compare two compatible reports."""

import json
import math
import statistics


# (display label, unit, absolute noise floor, direction of improvement)
METRICS = {
    "rss_tail_mib": ("RSS tail", "MiB", 5, -1),
    "rss_peak_mib": ("RSS peak", "MiB", 5, -1),
    "pss_tail_mib": ("PSS tail", "MiB", 5, -1),
    "pss_peak_mib": ("PSS peak", "MiB", 5, -1),
    "cpu_mean_pct": ("CPU mean", "%", 1, -1),
    "cpu_seconds": ("CPU time", "s", 0.15, -1),
    "startup_ms": ("Window ready", "ms", 100, -1),
    "media_open_ms": ("Media open", "ms", 100, -1),
    "library_index_ms": ("Library index", "ms", 250, -1),
    "seek_p95_ms": ("Seek p95", "ms", 100, -1),
    "style_apply_p95_ms": ("Style apply p95", "ms", 25, -1),
    "ui_rtt_p50_ms": ("UI RTT p50", "ms", 2, -1),
    "ui_rtt_p95_ms": ("UI RTT p95", "ms", 2, -1),
    "ui_timeouts": ("UI timeouts", "", 0, -1),
    "video_decoded": ("Video decoded", "frames", 5, 0),
    "video_displayed": ("Video displayed", "frames", 5, 1),
    "video_late": ("Video late", "frames", 5, -1),
    "video_lost": ("Video lost", "frames", 5, -1),
    "phase_seconds": ("Phase length", "s", 0.5, 0),
}


def samples_by_scenario(runs):
    groups = {}
    for run in runs:
        groups.setdefault(run["scenario"], []).append(run)
    return groups


def aggregate(runs):
    summary = {}
    for scenario, group in samples_by_scenario(runs).items():
        successes = [run for run in group if run["status"] == "ok"]
        stats = {}
        for metric in METRICS:
            values = [run["metrics"].get(metric) for run in successes]
            values = [value for value in values if value is not None]
            if values:
                stats[metric] = {"n": len(values), "median": statistics.median(values),
                                 "min": min(values), "max": max(values)}
        summary[scenario] = {"runs": len(group), "ok": len(successes), "metrics": stats}
    return summary


def save(path, report):
    report["summary"] = aggregate(report["runs"])
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n")
    temp.replace(path)


def format_range(stats, decimals=1):
    if stats is None:
        return "—"
    med, low, high = (f"{stats[key]:.{decimals}f}" for key in ("median", "min", "max"))
    return f"{med} [{low}–{high}]" if stats["n"] > 1 else med


def print_summary(report):
    print("\nAcross successful repetitions: median [min–max]")
    columns = (
        ("rss_peak_mib", "RSS peak", 0), ("rss_tail_mib", "RSS tail", 0),
        ("pss_peak_mib", "PSS peak", 0), ("pss_tail_mib", "PSS tail", 0),
        ("cpu_mean_pct", "CPU %", 1), ("startup_ms", "Start ms", 0),
        ("video_lost", "Lost frames", 0), ("ui_rtt_p95_ms", "UI p95 ms", 1),
    )
    print(f"{'Scenario':<10} {'OK':>5} " + " ".join(f"{label:>16}" for _, label, _ in columns))
    for scenario, entry in report["summary"].items():
        passed = f"{entry['ok']}/{entry['runs']}"
        values = (format_range(entry["metrics"].get(key), decimals)
                  for key, _, decimals in columns)
        print(f"{scenario:<10} {passed:>5} " + " ".join(f"{value:>16}" for value in values))
    print("Memory in MiB. CPU 100% equals one logical CPU. — means unavailable or inapplicable.")


def classify(before, after, relative, floor, direction):
    delta = after["median"] - before["median"]
    limit = max(floor, abs(before["median"]) * relative / 100)
    overlap = before["min"] <= after["max"] and after["min"] <= before["max"]
    if abs(delta) <= limit or overlap:
        return delta, limit, "noise"
    if direction == 0:
        return delta, limit, "changed"
    return delta, limit, "improved" if delta * direction > 0 else "regressed"


def compare(args, schema_version):
    before, after = (json.loads(path.read_text()) for path in (args.before, args.after))
    for report in (before, after):
        if report.get("schema") != schema_version or not report.get("complete"):
            raise ValueError("Comparison requires complete reports with the current schema")
    left, right = (aggregate(report["runs"]) for report in (before, after))
    common = left.keys() & right.keys()
    selected = list(dict.fromkeys(args.scenario)) if args.scenario else [key for key in left if key in common]
    if not selected or set(selected) - common:
        raise ValueError("Requested scenarios must exist in both reports")
    if any(left[key]["ok"] != left[key]["runs"] or right[key]["ok"] != right[key]["runs"]
           for key in selected):
        raise ValueError("Selected scenarios contain failed repetitions")
    mismatches = []
    for key in ("protocol", "host"):
        if before[key] != after[key]:
            mismatches.append(key)
    if before["fixtures"]["sha256"] != after["fixtures"]["sha256"]:
        mismatches.append("fixture hashes")
    graphics = [{scenario: {run["qt_graphics_api"] for run in report["runs"]
                            if run["scenario"] == scenario} for scenario in selected}
                for report in (before, after)]
    if graphics[0] != graphics[1] or any(len(apis) != 1 for apis in graphics[0].values()):
        mismatches.append("observed Qt graphics API")
    if mismatches:
        message = "Different benchmark conditions: " + ", ".join(mismatches)
        if not args.allow_mismatch:
            raise ValueError(message + " (use --allow-mismatch to compare anyway)")
        print("Warning:", message)
    if before["build"]["extra_args"] != after["build"]["extra_args"]:
        print("Player arguments differ:", before["build"]["extra_args"], "→", after["build"]["extra_args"])
    if any(entry["runs"] < 2 for group in (left, right) for scenario, entry in group.items()
           if scenario in selected):
        print("Warning: repeat at least twice on each build to estimate within-run spread.")

    print(f"{before['build']['label']} → {after['build']['label']}")
    print(f"Noise: ±{args.noise_percent:g}% or the metric's absolute floor, "
          "whichever is larger, plus overlap of observed ranges.")
    for scenario in selected:
        first, second = left[scenario]["metrics"], right[scenario]["metrics"]
        print(f"\n{scenario} ({left[scenario]['runs']} → {right[scenario]['runs']} runs)")
        noise = 0
        rows = []
        for key, (label, unit, floor, direction) in METRICS.items():
            a, b = first.get(key), second.get(key)
            if a is None and b is None:
                continue
            if (a is None or a["n"] < left[scenario]["runs"]
                    or b is None or b["n"] < right[scenario]["runs"]):
                rows.append((label, unit, a, b, "—", "—", "incomplete"))
                continue
            delta, limit, status = classify(a, b, args.noise_percent, floor, direction)
            noise += status == "noise"
            if args.all or status != "noise":
                change = f"{delta:+.2f}"
                if a["median"]:
                    change += f" ({100 * delta / abs(a['median']):+.1f}%)"
                rows.append((label, unit, a, b, change, f"{limit:.2f}", status))
        if rows:
            print(f"{'Metric':<23} {'Before':>24} {'After':>24} {'Δ':>21} {'Threshold':>11}  Result")
            for label, unit, a, b, change, limit, status in rows:
                name = f"{label} ({unit})" if unit else label
                print(f"{name:<23} {format_range(a):>24} {format_range(b):>24} "
                      f"{change:>21} {limit:>11}  {status}")
        if not args.all:
            print(f"{noise} metrics within noise")
    return 0


def noise_percent(text):
    value = float(text)
    if value < 0 or not math.isfinite(value):
        raise ValueError("Noise percentage must be finite and nonnegative")
    return value
