"""Auto-loaded by Python's site.py after `uv sync` installs this project (see Dockerfile).

Runs before app.py:
  1) OpenTelemetry auto-instrumentation (providers + library instrumentors)
  2) scrape-parity process/GC metrics (same catalog as old :8000/metrics)
"""

from __future__ import annotations

import gc
import os
import resource
import time
from typing import Iterable

# OTel's sitecustomize initializes the MeterProvider; import it first.
import opentelemetry.instrumentation.auto_instrumentation.sitecustomize  # noqa: F401
from opentelemetry import metrics
from opentelemetry.metrics import CallbackOptions, Observation


def _rss_vms_bytes() -> tuple[int, int]:
    # Linux: ru_maxrss is KB; macOS: bytes. Docker demo is Linux.
    usage = resource.getrusage(resource.RUSAGE_SELF)
    rss = int(usage.ru_maxrss) * 1024
    vms = 0
    try:
        with open("/proc/self/status", encoding="utf-8") as fh:
            for line in fh:
                if line.startswith("VmSize:"):
                    vms = int(line.split()[1]) * 1024
                    break
                if line.startswith("VmRSS:"):
                    rss = int(line.split()[1]) * 1024
    except OSError:
        pass
    return rss, vms


def _fd_counts() -> tuple[int, int]:
    soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
    open_fds = 0
    try:
        open_fds = len(os.listdir("/proc/self/fd"))
    except OSError:
        pass
    max_fds = hard if hard != resource.RLIM_INFINITY else soft
    return open_fds, int(max_fds)


_START_TIME = time.time()


def _setup_process_metrics() -> None:
    meter = metrics.get_meter("demo-python-app.process", "1.0.0")

    def observe_rss(_: CallbackOptions) -> Iterable[Observation]:
        rss, _ = _rss_vms_bytes()
        yield Observation(rss)

    def observe_vms(_: CallbackOptions) -> Iterable[Observation]:
        _, vms = _rss_vms_bytes()
        yield Observation(vms)

    def observe_cpu(_: CallbackOptions) -> Iterable[Observation]:
        usage = resource.getrusage(resource.RUSAGE_SELF)
        yield Observation(usage.ru_utime + usage.ru_stime)

    def observe_open_fds(_: CallbackOptions) -> Iterable[Observation]:
        open_fds, _ = _fd_counts()
        yield Observation(open_fds)

    def observe_max_fds(_: CallbackOptions) -> Iterable[Observation]:
        _, max_fds = _fd_counts()
        yield Observation(max_fds)

    def observe_start(_: CallbackOptions) -> Iterable[Observation]:
        yield Observation(_START_TIME)

    def observe_gc_collections(_: CallbackOptions) -> Iterable[Observation]:
        for i, st in enumerate(gc.get_stats()):
            yield Observation(st.get("collections", 0), {"generation": str(i)})

    def observe_gc_collected(_: CallbackOptions) -> Iterable[Observation]:
        for i, st in enumerate(gc.get_stats()):
            yield Observation(st.get("collected", 0), {"generation": str(i)})

    def observe_gc_uncollectable(_: CallbackOptions) -> Iterable[Observation]:
        for i, st in enumerate(gc.get_stats()):
            yield Observation(st.get("uncollectable", 0), {"generation": str(i)})

    def observe_python_info(_: CallbackOptions) -> Iterable[Observation]:
        import platform
        import sys

        yield Observation(
            1,
            {
                "version": platform.python_version(),
                "implementation": platform.python_implementation(),
                "major": str(sys.version_info.major),
                "minor": str(sys.version_info.minor),
                "patchlevel": str(sys.version_info.micro),
            },
        )

    meter.create_observable_gauge(
        "process.resident_memory.bytes",
        callbacks=[observe_rss],
        description="Resident memory size in bytes",
        unit="By",
    )
    meter.create_observable_gauge(
        "process.virtual_memory.bytes",
        callbacks=[observe_vms],
        description="Virtual memory size in bytes",
        unit="By",
    )
    meter.create_observable_counter(
        "process.cpu.seconds",
        callbacks=[observe_cpu],
        description="Total user and system CPU time spent in seconds",
        unit="s",
    )
    meter.create_observable_gauge(
        "process.open_fds",
        callbacks=[observe_open_fds],
        description="Number of open file descriptors",
    )
    meter.create_observable_gauge(
        "process.max_fds",
        callbacks=[observe_max_fds],
        description="Maximum number of open file descriptors",
    )
    meter.create_observable_gauge(
        "process.start_time.seconds",
        callbacks=[observe_start],
        description="Start time of the process since unix epoch in seconds",
        unit="s",
    )
    meter.create_observable_counter(
        "python.gc.collections",
        callbacks=[observe_gc_collections],
        description="Number of times this generation was collected",
    )
    meter.create_observable_counter(
        "python.gc.objects.collected",
        callbacks=[observe_gc_collected],
        description="Objects collected by generation",
    )
    meter.create_observable_counter(
        "python.gc.objects.uncollectable",
        callbacks=[observe_gc_uncollectable],
        description="Uncollectable objects by generation",
    )
    meter.create_observable_gauge(
        "python.info",
        callbacks=[observe_python_info],
        description="Python platform information",
    )


_setup_process_metrics()
