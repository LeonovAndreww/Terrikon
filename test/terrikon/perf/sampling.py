"""Sample a Terrikon process group while UI automation is in progress."""

import os
from pathlib import Path
import statistics
from threading import Event, Lock, Thread
import time


TICKS = os.sysconf("SC_CLK_TCK")
PAGE_KIB = os.sysconf("SC_PAGE_SIZE") // 1024
INTERVAL = 0.5
TAIL_SECONDS = 5


def process_stat(path):
    # The parenthesized command name can include spaces and closing parentheses.
    fields = path.read_bytes().rsplit(b")", 1)[1].split()
    group = int(fields[2])
    ticks = sum(int(field) for field in fields[11:15])
    return group, ticks, int(fields[21]) * PAGE_KIB


def snapshot(group):
    members = {}
    for entry in Path("/proc").iterdir():
        if not entry.name.isdecimal():
            continue
        try:
            pgid, ticks, rss = process_stat(entry / "stat")
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue
        if pgid == group:
            members[entry] = (ticks, rss)
    if Path(f"/proc/{group}") not in members:
        return None
    total_ticks = total_rss = total_pss = 0
    has_pss = True
    for entry, (ticks, rss) in members.items():
        total_ticks += ticks
        try:
            memory = {}
            with (entry / "smaps_rollup").open() as stream:
                for line in stream:
                    name, _, value = line.partition(":")
                    if name in ("Rss", "Pss"):
                        memory[name] = int(value.split()[0])
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            # Keep the stat snapshot if smaps_rollup is missing or inaccessible.
            memory = {}

        total_rss += memory.get("Rss", rss)
        total_pss += memory.get("Pss", 0)
        # A zombie or exited process that had no resident memory needs no PSS.
        has_pss &= "Pss" in memory or rss == 0
    return {"rss_kib": total_rss, "pss_kib": total_pss if has_pss else None,
            "cpu_ticks": total_ticks, "processes": len(members)}


class Sampler:
    def __init__(self, group, started_at):
        self.group = group
        self.started_at = started_at
        self.samples = []
        self.error = None
        self.stop = Event()
        self.lock = Lock()
        self.thread = Thread(target=self._loop, daemon=True)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.stop.set()
        self.thread.join()

    def checkpoint(self):
        with self.lock:
            sample = snapshot(self.group)
            if sample is None:
                raise RuntimeError("Terrikon exited while sampling")
            sample["t_s"] = time.monotonic() - self.started_at
            self.samples.append(sample)
            return sample

    def _loop(self):
        deadline = time.monotonic()
        while not self.stop.is_set():
            try:
                self.checkpoint()
            except (OSError, RuntimeError) as error:
                self.error = error
                return
            deadline = max(deadline + INTERVAL, time.monotonic())
            self.stop.wait(deadline - time.monotonic())


def percentile(values, fraction):
    # Inclusive linear interpolation works for a single sample as well.
    if not values:
        return None
    ordered = sorted(values)
    index = fraction * (len(ordered) - 1)
    lower = int(index)
    upper = min(lower + 1, len(ordered) - 1)
    return ordered[lower] + (index - lower) * (ordered[upper] - ordered[lower])


def summarize(samples, start, end):
    elapsed = end["t_s"] - start["t_s"]
    measured = [sample for sample in samples if start["t_s"] <= sample["t_s"] <= end["t_s"]]
    tail = [sample for sample in measured if sample["t_s"] >= end["t_s"] - TAIL_SECONDS]
    # Small monotonicity violations can occur if a child is reaped while /proc
    # is being read. Use phase endpoints rather than summing per-sample deltas.
    cpu_seconds = (end["cpu_ticks"] - start["cpu_ticks"]) / TICKS
    if cpu_seconds < 0:
        raise RuntimeError("Process-group CPU counters went backwards")
    metrics = {
        "phase_seconds": elapsed,
        "cpu_seconds": cpu_seconds,
        "cpu_mean_pct": 100 * cpu_seconds / elapsed,
    }
    coverage = {"sample_count": len(measured), "tail_sample_count": len(tail),
                "start_s": start["t_s"], "end_s": end["t_s"]}
    for memory in ("rss", "pss"):
        field = f"{memory}_kib"
        values = [sample[field] for sample in measured if sample[field] is not None]
        tail_values = [sample[field] for sample in tail if sample[field] is not None]
        metrics[f"{memory}_peak_mib"] = max(values) / 1024 if values else None
        metrics[f"{memory}_tail_mib"] = statistics.median(tail_values) / 1024 if tail_values else None
        if memory == "pss":
            coverage.update(pss_sample_count=len(values), tail_pss_sample_count=len(tail_values))
    return metrics, coverage
