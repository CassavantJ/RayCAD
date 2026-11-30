"""The M8 performance pass (task T-100): measures every row of PLAN.md section 9 on this machine.

    python tools/perf_pass.py [--build build/windows-msvc] [--step50 <file>] [--no-proxy] [--only <row,...>]

Run it from a plain prompt after a Release build (tools/verify.cmd builds one), on a machine nobody else is using:
it takes about 20 minutes and shows windows (on the screen RAY_TEST_SCREEN names; DISPLAY1 when unset, never the
primary one). It

  1. runs, for each row, the benchmark or test that measures it: the existing ones (with RAY_BENCH_ABSOLUTE=1, so
     the compute-bound checks print and assert their absolute times) and the measuring cases of
     tests/benchmarks/perf (ray_bench_perf) and tests/benchmarks/ui (ray_bench_ui) for the rows nothing else measures;
  2. samples the machine's overall CPU load for one second before and one second after each measurement, and marks
     the measurement "not quiet" when either sample is over 15 % (the numbers are then provisional);
  3. for the compute-bound rows, measures again with the process pinned to the E-cores of a hybrid CPU, as a rough
     proxy for a slower machine (it is NOT the Low reference machine), and the GPU rows again on a second graphics
     adapter when there is one (QT_D3D_ADAPTER_INDEX=1; on the development machine the integrated GPU);
  4. writes docs/reports/performance.json (every measurement, machine and load) and regenerates the table between
     the "perf-table" markers of docs/reports/performance.md.

A measurement whose program fails still records what it printed; the row then says so. Exit code 0 when every row
was measured (met or not), 1 when one could not be measured, 2 for a usage error. Python standard library only;
Windows only (docs/PORTING_DEBT.md).
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import datetime
import json
import os
import platform
import re
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPORT = os.path.join(ROOT, "docs", "reports", "performance.md")
RESULT = os.path.join(ROOT, "docs", "reports", "performance.json")
QUIET_LIMIT = 15.0  # % overall CPU
TABLE_BEGIN = "<!-- perf-table:begin (tools/perf_pass.py writes this table) -->"
TABLE_END = "<!-- perf-table:end -->"

k32 = ctypes.WinDLL("kernel32", use_last_error=True) if os.name == "nt" else None


# ---------------------------------------------------------------- machine
class FILETIME(ctypes.Structure):
    _fields_ = [("lo", wt.DWORD), ("hi", wt.DWORD)]


def _ft(f):
    return (f.hi << 32) | f.lo


def system_times():
    idle, kernel, user = FILETIME(), FILETIME(), FILETIME()
    k32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
    return _ft(idle), _ft(kernel), _ft(user)


def cpu_load(seconds=1.0):
    """Overall CPU use, in %, over `seconds` (kernel time includes idle time)."""
    i0, k0, u0 = system_times()
    time.sleep(seconds)
    i1, k1, u1 = system_times()
    total = (k1 - k0) + (u1 - u0)
    return 100.0 * (1.0 - (i1 - i0) / total) if total > 0 else 0.0


def core_masks():
    """(P-core mask, E-core mask) of logical processors in group 0, from GetLogicalProcessorInformationEx; the E mask
    is 0 on a machine with one kind of core."""
    size = wt.DWORD(0)
    k32.GetLogicalProcessorInformationEx(0, None, ctypes.byref(size))  # RelationProcessorCore
    buf = ctypes.create_string_buffer(size.value)
    if not k32.GetLogicalProcessorInformationEx(0, buf, ctypes.byref(size)):
        return 0, 0
    cores = []
    offset = 0
    raw = buf.raw
    while offset < size.value:
        relationship, entry = struct.unpack_from("<II", raw, offset)
        if relationship == 0:
            _flags, eff = struct.unpack_from("<BB", raw, offset + 8)
            group_count = struct.unpack_from("<H", raw, offset + 8 + 22)[0]
            for g in range(group_count):
                mask, group = struct.unpack_from("<QH", raw, offset + 8 + 24 + g * 16)
                if group == 0:
                    cores.append((eff, mask))
        offset += entry
    classes = sorted({eff for eff, _ in cores})
    if len(classes) < 2:
        return sum(m for _, m in cores), 0
    p = sum(m for eff, m in cores if eff == classes[-1])
    e = sum(m for eff, m in cores if eff == classes[0])
    return p, e


def set_affinity(mask):
    """Sets this process's affinity (children inherit it); returns the previous mask. Raises if Windows refuses."""
    k32.GetCurrentProcess.restype = wt.HANDLE
    k32.GetProcessAffinityMask.argtypes = [wt.HANDLE, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]
    k32.SetProcessAffinityMask.argtypes = [wt.HANDLE, ctypes.c_size_t]
    proc_mask = ctypes.c_size_t()
    sys_mask = ctypes.c_size_t()
    me = k32.GetCurrentProcess()
    if not k32.GetProcessAffinityMask(me, ctypes.byref(proc_mask), ctypes.byref(sys_mask)):
        raise OSError(ctypes.get_last_error(), "GetProcessAffinityMask failed")
    if mask and not k32.SetProcessAffinityMask(me, mask):
        raise OSError(ctypes.get_last_error(), "SetProcessAffinityMask failed")
    return proc_mask.value


def machine_info():
    def ps(command):
        try:
            out = subprocess.run(["powershell", "-NoProfile", "-Command", command], capture_output=True, text=True,
                                 timeout=60)
            return [line.strip() for line in out.stdout.splitlines() if line.strip()]
        except (OSError, subprocess.SubprocessError):
            return []

    p, e = core_masks()
    return {
        "cpu": " ".join(ps("(Get-CimInstance Win32_Processor).Name")),
        "logical_processors": os.cpu_count(),
        "p_core_logical": bin(p).count("1"),
        "e_core_logical": bin(e).count("1"),
        "ram_gb": round(float((ps("(Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory") or ["0"])[0])
                        / 2**30, 1),
        "gpus": ps("Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name + ' (driver ' + "
                   "$_.DriverVersion + ')' }"),
        "os": platform.platform(),
    }


# ---------------------------------------------------------------- build
def cache_value(build, name):
    with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith(name + ":"):
                return line.split("=", 1)[1].strip()
    return ""


class Build:
    def __init__(self, build, config):
        self.dir = os.path.abspath(build)
        self.bin = os.path.join(self.dir, "bin", config)
        qt_dir = cache_value(self.dir, "Qt6_DIR")  # <kit>/lib/cmake/Qt6
        self.qt_root = os.environ.get("QT_ROOT_DIR") or os.path.normpath(os.path.join(qt_dir, "..", "..", ".."))
        self.vcpkg_bin = cache_value(self.dir, "RAY_VCPKG_BIN_DIR") or os.path.join(
            os.path.dirname(self.dir), "vcpkg_installed", "x64-windows", "bin")
        self.vcpkg_root = os.path.dirname(self.vcpkg_bin)

    def exe(self, name):
        return os.path.join(self.bin, name + ".exe")

    def env(self, extra=None):
        env = dict(os.environ)
        env["PATH"] = os.pathsep.join([os.path.join(self.qt_root, "bin"), self.vcpkg_bin, env.get("PATH", "")])
        env["RAY_BENCH_ABSOLUTE"] = "1"
        env.setdefault("RAY_TEST_SCREEN", "DISPLAY1")
        env.pop("QSG_NO_VSYNC", None)  # frames as a user sees them
        if extra:
            env.update(extra)
        return env


# ---------------------------------------------------------------- running
class Run:
    """One program run: its output, exit code, time and the load around it."""

    def __init__(self, label, command, build, extra_env=None, affinity=0, timeout=1800, cwd=None):
        self.label = label
        self.command = command
        self.load_before = cpu_load()
        previous = set_affinity(affinity) if affinity else 0
        start = time.perf_counter()
        try:
            out = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                                 env=build.env(extra_env), timeout=timeout, cwd=cwd or ROOT)
            self.output = out.stdout + "\n" + out.stderr
            self.exit = out.returncode
        except subprocess.TimeoutExpired as e:
            self.output = (e.stdout or "") + "\n" + (e.stderr or "") if isinstance(e.stdout, str) else ""
            self.exit = "timeout"
        finally:
            if affinity:
                set_affinity(previous)
        self.seconds = time.perf_counter() - start
        self.load_after = cpu_load()
        self.quiet = self.load_before <= QUIET_LIMIT and self.load_after <= QUIET_LIMIT
        print(f"  {label}: exit {self.exit}, {self.seconds:.0f} s, load {self.load_before:.0f} % before, "
              f"{self.load_after:.0f} % after{'' if self.quiet else ' (NOT QUIET)'}", flush=True)

    def flat(self):
        """The output with every run of white space made one space (Catch2 wraps WARN text at 80 columns)."""
        return re.sub(r"\s+", " ", self.output)

    def record(self):
        return {"label": self.label, "command": [shown_arg(c) for c in self.command],
                "exit": self.exit, "seconds": round(self.seconds, 1), "load_before": round(self.load_before, 1),
                "load_after": round(self.load_after, 1), "quiet": self.quiet}


def shown_arg(arg):
    """A command argument as the json records it: paths inside the checkout relative to it, other paths (the Python
    interpreter, the Qt kit) by their last component, so the committed file names no folder of this machine."""
    if arg == sys.executable:
        return "python"
    if os.path.isabs(arg):
        if os.path.normcase(arg).startswith(os.path.normcase(ROOT)):
            return os.path.relpath(arg, ROOT).replace("\\", "/")
        return os.path.basename(arg.rstrip("\\/"))
    return arg


def perf_lines(run, row):
    """The key=value pairs of every "[perf] row=<row>" line."""
    out = []
    for line in run.output.splitlines():
        m = re.search(r"\[perf\] row=(\S+) (.*)$", line)
        if m and m.group(1) == row:
            pairs = dict(re.findall(r'(\w+)=("[^"]*"|\S+)', m.group(2)))
            out.append({k: v.strip('"') for k, v in pairs.items()})
    return out


def num(s):
    try:
        return float(s)
    except (TypeError, ValueError):
        return None


def summary(values):
    values = [v for v in values if v is not None]
    if not values:
        return None
    return {"best": min(values), "median": statistics.median(values), "worst": max(values), "n": len(values)}


# ---------------------------------------------------------------- rows
# Every row of PLAN.md section 9, in its order. `targets` are Low / Medium / High; this machine is High tier, so
# `target` (the judged one) is the High value. `better` says which way is good.
ROWS = [
    ("warm-start", "Warm start to interactive start screen", "2.5 s / 1.5 s / 1.0 s", 1000.0, "ms", "lower"),
    ("cold-start", "Cold start (first launch after boot)", "3.0 s / 2.0 s / 1.5 s", 1500.0, "ms", "lower"),
    ("step-first-view", "Open 50 MB STEP to first shaded view", "40 s / 15 s / 10 s", 10000.0, "ms", "lower"),
    ("step-refine", "Background refinement of that file to the tier tolerance", "n/a / 10 s / 15 s", 15000.0, "ms",
     "lower"),
    ("step-memory", "Import peak memory, 50 MB STEP", "3 GB / 4 GB / 6 GB", 6144.0, "MB", "lower"),
    ("open-raycad", "Open a saved .raycad (typical part, CAM program)", "1.0 s / 0.7 s / 0.5 s", 500.0, "ms",
     "lower"),
    ("orbit", "Viewport, 500k triangles, orbit (95th percentile frame)", "30 / 60 / 60 FPS at 4K", 1000.0 / 60, "ms",
     "lower"),
    ("orbit-glass", "Same with glass panels on", "30 / 60 / 60 FPS", 1000.0 / 60, "ms", "lower"),
    ("idle", "Idle GPU use (frames over 5 s idle)", "0 / 0 / 0 frames/s", 0.0, "frames", "lower"),
    ("rebuild", "Incremental rebuild, 100-feature part, edit feature 50", "1.0 s / 0.7 s / 0.5 s", 500.0, "ms",
     "lower"),
    ("sketch-drag", "Sketch drag step, one coupled group of up to 200 curves", "33 / 16 / 16 ms", 16.0, "ms",
     "lower"),
    ("sketch-solve", "Sketch full solve with diagnosis, 200 curves", "2 s / 1 s / 1 s", 1000.0, "ms", "lower"),
    ("adaptive-bp2", "2D adaptive, BP2 circular pocket", "2 s / 1 s / 0.5 s", 500.0, "ms", "lower"),
    ("adaptive-islands", "2D adaptive, 90 x 60 mm pocket with two islands", "12 s / 6 s / 3 s", 3000.0, "ms",
     "lower"),
    ("backplot", "Backplot build, 1 M moves", "150 / 100 / 60 ms", 60.0, "ms", "lower"),
    ("sim", "Material-removal sim, 100k moves at tier resolution", "20 s / 15 s / 15 s on 4 threads, 10 s on 8",
     10.0, "s per 100k (8 threads)", "lower"),
    ("seek", "Timeline seek", "250 / 150 / 100 ms", 100.0, "ms", "lower"),
    ("post", "Post 1 M moves", "5 s / 3 s / 2 s", 2000.0, "ms", "lower"),
    ("cam-memory", "Memory, typical part with full CAM program", "1.5 GB / 2.5 GB / 4 GB", 4096.0, "MB", "lower"),
    ("ui-stall", "UI-thread stall", "50 / 50 / 33 ms", 33.0, "ms", "lower"),
    ("installer", "Installer size", "under 300 MB", 300.0, "MB", "lower"),
]


class Pass:
    def __init__(self, args):
        self.args = args
        self.build = Build(args.build, args.config)
        self.p_mask, self.e_mask = core_masks()
        self.rows = {}
        self.runs = []
        self.step50 = args.step50 or os.environ.get("RAY_PERF_STEP") or default_step50()

    def run(self, label, command, **kw):
        r = Run(label, command, self.build, **kw)
        self.runs.append(r)
        return r

    def bench(self, exe, spec, label, **kw):
        return self.run(label, [self.build.exe(exe), spec, "--colour-mode", "none"], **kw)

    def set_row(self, key, value, how, runs, stats=None, extra=None, proxy=None, status=None, note=None):
        row = {"value": value, "stats": stats, "how": how, "runs": [r.record() for r in runs], "extra": extra or {},
               "proxy": proxy, "note": note}
        if status is None:
            target = next(t for k, _, _, t, _, _ in ROWS if k == key)
            status = "not measured" if value is None else ("met" if value <= target else "not met")
        row["status"] = status
        row["quiet"] = all(r.quiet for r in runs) if runs else None
        row["load"] = [[round(r.load_before), round(r.load_after)] for r in runs]
        self.rows[key] = row

    def wanted(self, key):
        return not self.args.only or key in self.args.only

    def proxy_affinity(self):
        return self.e_mask if (self.e_mask and not self.args.no_proxy) else 0

    # ---- rows
    def warm_start(self):
        exe = self.build.exe("raycad")
        user = tempfile.mkdtemp(prefix="raycad-perf-start-")
        wrapper = [sys.executable, "-I", os.path.join(ROOT, "tests", "support", "run_with_driver_priority.py"), exe,
                   "--bench-start"]

        def series(affinity, tag):
            times, every, runs = [], [], []
            for i in range(12):
                r = self.run(f"warm start {tag} {i + 1}/12", wrapper, extra_env={"RAYCAD_USER_DATA_DIR": user},
                             affinity=affinity, timeout=120)
                runs.append(r)
                m = re.search(r"bench-start first_frame_ms=([\d.]+)", r.output)
                every.append(float(m.group(1)) if m else None)
                if i >= 2 and m:
                    times.append(float(m.group(1)))
            return summary(times), runs, every

        s, runs, every = series(0, "")
        proxy = None
        if self.proxy_affinity():
            ps_, pruns, _ = series(self.proxy_affinity(), "E-cores")
            runs += pruns
            proxy = ps_
        shutil.rmtree(user, ignore_errors=True)
        # Every launch in order: run right after a reboot (--only warm-start), the first is the cold start.
        self.set_row("warm-start", s and s["median"], "raycad.exe --bench-start (process creation to first frame "
                     "swapped), via tests/support/run_with_driver_priority.py; median of 10 after 2 discarded",
                     runs, stats=s, proxy=proxy, extra={"every_launch_ms": every})

    def cold_start(self):
        self.set_row("cold-start", None, "needs a reboot before each launch, which this script does not do; run "
                     "`python tools/perf_pass.py --only warm-start` first thing after a reboot and read the first of "
                     "warm-start's every_launch_ms in the json", [], status="not measured")

    def step_open(self):
        if not self.step50 or not os.path.isfile(self.step50):
            for key in ("step-first-view", "step-refine", "step-memory"):
                self.set_row(key, None, "no 50 MB STEP file (--step50)", [], status="not measured")
            return
        env = {"RAY_PERF_STEP": self.step50}
        r = self.bench("ray_bench_ui", "[open-step]", "open 50 MB STEP (window)", extra_env=env)
        lines = perf_lines(r, "open-step")
        p = lines[0] if lines else {}
        detail = None
        detail_runs = []
        if not self.args.no_profile:
            d = self.bench("ray_bench_perf", "[step-stages]", "50 MB STEP stages (headless)", extra_env=env)
            detail = {"import": perf_lines(d, "step-import"), "stages": perf_lines(d, "step-stages")}
            detail_runs = [d]
        name = os.path.basename(self.step50)
        how = (f"ray_bench_ui [open-step] on {name} ({p.get('mb', '?')} MiB, S3's synthetic F4), High preset, one "
               f"run; the stage breakdown from ray_bench_perf [step-stages] in the json")
        extra = {"file": name, "bodies_ms": num(p.get("bodies_ms")), "worst_stall_ms": num(p.get("worst_stall_ms")),
                 "breakdown": detail}
        first, refine, peak = num(p.get("first_shown_ms")), num(p.get("refine_ms")), num(p.get("peak_ws_mb"))
        self.set_row("step-first-view", first, how, [r] + detail_runs, stats=summary([first]), extra=extra)
        self.set_row("step-refine", refine, how + "; settled minus first view", [r], stats=summary([refine]))
        self.set_row("step-memory", peak, how + "; peak working set of the process", [r], stats=summary([peak]))

    def open_raycad(self):
        r = self.bench("ray_bench_ui", "[open-raycad]", "open .raycad (window)")
        h = self.bench("ray_bench_perf", "[open-headless]", "open .raycad (headless)")
        parts = perf_lines(r, "open-raycad")
        worst = max(parts, key=lambda p: num(p.get("settled_median_ms")) or 0) if parts else {}
        stats = None
        if worst:
            stats = {"best": num(worst["settled_best_ms"]), "median": num(worst["settled_median_ms"]),
                     "worst": num(worst["settled_worst_ms"]), "n": int(num(worst["n"]))}
        extra = {"parts": parts, "headless": perf_lines(h, "open-headless")}
        self.set_row("open-raycad", stats and stats["median"],
                     f"ray_bench_ui [open-raycad]: BP1, BP2, BP3 in a fresh window each, to settled (shown at the "
                     f"tier tolerance); the slowest part ({worst.get('part', '?')}); 3 runs after 1 discarded",
                     [r, h], stats=stats, extra=extra)

    def orbit(self):
        r = self.bench("ray_bench_perf", "[orbit]", "orbit 500k (offscreen, default adapter)")
        lines = perf_lines(r, "orbit")
        proxy_lines = []
        runs = [r]
        if not self.args.no_proxy:
            q = self.bench("ray_bench_perf", "[orbit]", "orbit 500k (offscreen, second adapter)",
                           extra_env={"QT_D3D_ADAPTER_INDEX": "1"})
            runs.append(q)
            proxy_lines = [p for p in perf_lines(q, "orbit") if p.get("device") not in
                           {x.get("device") for x in lines}]
        for key, glass in (("orbit", "0"), ("orbit-glass", "1")):
            sel = [p for p in lines if p.get("glass") == glass and p.get("tier") == "High"]
            p = sel[0] if sel else {}
            stats = p and {"best": num(p["frame_best_ms"]), "median": num(p["frame_median_ms"]),
                           "worst": num(p["frame_worst_ms"]), "p95": num(p["frame_p95_ms"]), "n": int(num(p["n"]))}
            proxy = [x for x in proxy_lines if x.get("glass") == glass]
            self.set_row(key, num(p.get("frame_p95_ms")),
                         f"ray_bench_perf [orbit]: offscreen viewport (no window), 3840x2160, High preset, "
                         f"{p.get('triangles', '?')} triangles, 120 frames each drawn and waited for; value is the "
                         f"95th percentile frame; {p.get('device', '?')}",
                         runs, stats=stats, extra={"all": [x for x in lines if x.get("glass") == glass]},
                         proxy=proxy or None)

    def idle(self):
        r = self.bench("ray_bench_ui", "[idle-5s]", "idle 5 s (window, glass)")
        lines = perf_lines(r, "idle")
        p = lines[0] if lines else {}
        frames = None
        if p:
            frames = max(num(p["viewport_frames"]), num(p["window_swaps"]))
        self.set_row("idle", frames, "ray_bench_ui [idle-5s]: BP1 open, glass panels on, 5 s watched: viewport frames "
                     "and window swaps (the larger)", [r], stats=summary([frames]), extra=p)

    def rebuild(self):
        def once(affinity, tag):
            r = self.bench("ray_doc_s4_tests", "[rebuild-bench]", f"rebuild bench {tag}".strip(), affinity=affinity)
            m = re.search(r"\| middle: [^|]*\| (\d+) \| ([\d. ]+) \| ([\d.]+) \|", r.output)
            if not m:
                return r, None, None
            runs = [float(x) * 1000 for x in m.group(2).split()]
            return r, summary(runs), int(m.group(1))

        r, s, rebuilt = once(0, "")
        runs, proxy = [r], None
        if self.proxy_affinity():
            q, proxy, _ = once(self.proxy_affinity(), "E-cores")
            runs.append(q)
        self.set_row("rebuild", s and s["median"], f"ray_doc_s4_tests [rebuild-bench] (ctest ray_doc_rebuild_bench): "
                     f"the middle edit (feature 50, {rebuilt} features rebuilt), 5 runs, 4 workers", runs, stats=s,
                     proxy=proxy)

    def sketch_drag(self):
        def once(affinity, tag):
            r = self.bench("ray_sketch_tests", "[bench]", f"sketch drag bench {tag}".strip(), affinity=affinity)
            rows = re.findall(r"^\| (\d+) \| (\S+) \| ([^|]+?) \| (\d+) \| ([\d.]+) \| ([\d.]+) \| ([\d.]+) \|",
                              r.output, re.M)
            medians = [float(x[4]) for x in rows]
            p95 = [float(x[5]) for x in rows]
            worst = [float(x[6]) for x in rows]
            if not rows:
                return r, None
            return r, {"best": min(medians), "median": statistics.median(medians), "worst": max(medians),
                       "n": len(rows), "worst_p95": max(p95), "worst_step": max(worst)}

        r, s = once(0, "")
        runs, proxy = [r], None
        if self.proxy_affinity():
            q, proxy = once(self.proxy_affinity(), "E-cores")
            runs.append(q)
        self.set_row("sketch-drag", s and s["worst"], "ray_sketch_tests [bench] (ctest ray_sketch_drag_bench): S7 "
                     "sketches at 50 to 200 curves, 6 drag cases, 200 steps each; value is the worst case's median "
                     "step (stats over the cases' medians)", runs, stats=s, proxy=proxy)

    def sketch_solve(self):
        def once(affinity, tag):
            r = self.bench("ray_bench_perf", "[solve-200]", f"full solve 200 curves {tag}".strip(), affinity=affinity)
            lines = perf_lines(r, "solve-200")
            if not lines:
                return r, None
            worst = max(lines, key=lambda p: num(p["median_ms"]))
            return r, {"best": num(worst["best_ms"]), "median": num(worst["median_ms"]),
                       "worst": num(worst["worst_ms"]), "n": int(num(worst["n"])), "variant": worst["variant"]}

        r, s = once(0, "")
        runs, proxy = [r], None
        if self.proxy_affinity():
            q, proxy = once(self.proxy_affinity(), "E-cores")
            runs.append(q)
        self.set_row("sketch-solve", s and s["median"], "ray_bench_perf [solve-200]: makePlaneGcsSolver()->solve() "
                     "(diagnosis included) on S7's 200-curve grid, nearly / fully constrained and redundant, 7 runs "
                     "after 1 discarded; the slowest variant", runs, stats=s, proxy=proxy)

    def adaptive(self):
        def once(affinity, tag):
            vals = {"p2": [], "p3": []}
            runs = []
            for i in range(3):
                r = self.bench("ray_cam_adaptive_tests", "Run time of PLAN.md section 9*",
                               f"adaptive engine {tag} {i + 1}/3".strip(), affinity=affinity)
                runs.append(r)
                for pid in vals:
                    m = re.search(r"\[bench\] " + pid + r" at 20% load: ([\d.]+) ms", r.output)
                    if m:
                        vals[pid].append(float(m.group(1)))
            return runs, {k: summary(v) for k, v in vals.items()}

        # On P-cores: the test keeps p3 on a core without a hyper-threading sibling when the process may use one, which
        # on a hybrid CPU is an E-core (docs/KNOWN_FLAKES.md); the row is judged on the machine's fast cores.
        runs, s = once(self.p_mask if self.e_mask else 0, "P-cores" if self.e_mask else "")
        proxy = None
        if self.proxy_affinity():
            pruns, proxy = once(self.proxy_affinity(), "E-cores")
            runs += pruns
        how = ("ray_cam_adaptive_tests \"Run time of PLAN.md section 9...\" (ctest ray_cam_adaptive_tests_wallclock), "
               "RAY_BENCH_ABSOLUTE=1, run 3 times, each the best of 3; process on the P-cores")
        for key, pid in (("adaptive-bp2", "p2"), ("adaptive-islands", "p3")):
            st = s.get(pid)
            self.set_row(key, st and st["median"], how + f"; case {pid}", runs, stats=st,
                         proxy=proxy and proxy.get(pid))

    def backplot(self):
        def once(affinity, tag):
            vals, single, runs = [], [], []
            for i in range(3):
                r = self.bench("ray_sim_tests", "1 M mixed moves build in under 150 ms",
                               f"backplot 1M {tag} {i + 1}/3".strip(), affinity=affinity)
                runs.append(r)
                # Since T-100 the application builds backplots in chunks on the job system (the same bytes): that
                # build is the row's; the one-pass buildBackplot is kept in extra.
                m = re.search(r"\(tier High\), in chunks on \d+ workers: ([\d.]+) ms", r.output)
                if m:
                    vals.append(float(m.group(1)))
                m = re.search(r"\(tier High, budget [\d.]+ ms on its reference machine\): ([\d.]+) ms", r.output)
                if m:
                    single.append(float(m.group(1)))
            return runs, summary(vals), summary(single)

        runs, s, single = once(0, "")
        proxy = None
        if self.proxy_affinity():
            pruns, proxy, _ = once(self.proxy_affinity(), "E-cores")
            runs += pruns
        self.set_row("backplot", s and s["median"], "ray_sim_tests \"1 M mixed moves build in under 150 ms\" (in ctest "
                     "ray_sim_tests_wallclock): the High tier's tolerance (0.01 mm), the chunked build the application "
                     "uses (sim::detail::buildBackplotChunked, 8 workers), run 3 times, each the best of 3; the "
                     "one-pass buildBackplot in extra", runs, stats=s, proxy=proxy, extra={"one_pass": single})

    def sim(self):
        def once(affinity, tag):
            r = self.bench("ray_sim_tests", "[bench-high]", f"stock model High {tag}".strip(), affinity=affinity)
            per = {}
            for cell, workers, p100k in re.findall(
                    r"T-070 bench: cell ([\d.]+) mm, (\d+) workers: .*?\(\d+ moves/s, ([\d.]+) s per 100k\)", r.output):
                per[int(workers)] = float(p100k)
            s = self.bench("ray_sim_tests", "Simulator benchmark: run and seek at every tier's resolution",
                           f"simulator bench {tag}".strip(), affinity=affinity)
            t072 = {}
            for name, workers, p100k, med, p95, mx, worst in re.findall(
                    r"T-072 bench (\w+): cell [\d.]+ mm, (\d+) workers, .*?\(([\d.]+) s per 100k\).*?seek random median "
                    r"([\d.]+) ms p95 ([\d.]+) ms max ([\d.]+) ms; worst case \(a whole interval\) max ([\d.]+) ms",
                    s.output):
                t072[name] = {"workers": int(workers), "s_per_100k": float(p100k), "seek_median_ms": float(med),
                              "seek_p95_ms": float(p95), "seek_max_ms": float(mx), "worst_case_max_ms": float(worst)}
            return [r, s], per, t072

        runs, per, t072 = once(0, "")
        proxy_per = proxy_t072 = None
        if self.proxy_affinity():
            pruns, proxy_per, proxy_t072 = once(self.proxy_affinity(), "E-cores")
            runs += pruns
        value8 = per.get(8)
        self.set_row("sim", value8, "ray_sim_tests [bench-high] (in ctest ray_sim_tests_wallclock): the stock model at "
                     "0.05 mm on the benchmark workload (about 112k moves), seconds per 100k moves on 4 and on 8 "
                     "workers (target 15 s on 4, 10 s on 8; the value is the 8-worker one, one run each); the full "
                     "simulator (removal and gouge test) in extra", runs,
                     stats=summary([value8]), extra={"per_100k_by_workers": per, "simulator": t072},
                     proxy=proxy_per and {"per_100k_by_workers": proxy_per, "simulator": proxy_t072})
        hi = t072.get("High", {})
        seek = max(hi.get("seek_max_ms", 0), hi.get("worst_case_max_ms", 0)) if hi else None
        self.set_row("seek", seek, "ray_sim_tests \"Simulator benchmark: run and seek at every tier's resolution\" "
                     "(ctest ray_sim_simulator_bench): High (0.05 mm, 8 workers): the slowest of the random seeks and "
                     "of the worst-case seeks (a whole interval); median and p95 of the random seeks in extra",
                     runs, stats=hi and {"best": None, "median": hi.get("seek_median_ms"), "worst": seek,
                                         "p95": hi.get("seek_p95_ms"), "n": None},
                     extra=hi, proxy=proxy_t072 and proxy_t072.get("High"))

    def post(self):
        def once(affinity, tag):
            vals, runs = [], []
            for i in range(3):
                r = self.bench("ray_post_tests", "[post][bench]", f"post 1M {tag} {i + 1}/3".strip(),
                               affinity=affinity)
                runs.append(r)
                vals += [float(x) * 1000 for x in re.findall(r"post bench run \d+: ([\d.]+) s wall", r.output)]
            return runs, summary(vals)

        runs, s = once(0, "")
        proxy = None
        if self.proxy_affinity():
            pruns, proxy = once(self.proxy_affinity(), "E-cores")
            runs += pruns
        self.set_row("post", s and s["median"], "ray_post_tests \"post 1,000,000 moves\" (ctest "
                     "ray_post_tests_wallclock): iso-test.post.js, 3 processes of 3 runs each (stats over the 9)",
                     runs, stats=s, proxy=proxy)

    def cam_memory(self):
        runs, parts = [], []
        for part in ("BP1", "BP2", "BP3"):
            r = self.bench("ray_bench_perf", f"[cam-memory-{part}]", f"CAM program memory {part}")
            runs.append(r)
            parts += perf_lines(r, "cam-memory")
        peaks = [num(p.get("peak_ws_mb")) for p in parts]
        s = summary(peaks)
        self.set_row("cam-memory", s and s["worst"], "ray_bench_perf [cam-memory-BPn]: headless app, the part opened, "
                     "rebuilt and every operation generated, one process per part; peak working set (the largest of "
                     "the three parts)", runs, stats=s, extra={"parts": parts})

    def ui_stall(self):
        # The stall cases of the window tests that load the most, plus the worst seen by the opens measured above.
        runs, stalls, cases = [], [], []
        for exe, spec in (("ray_ui_viewport_tests", "[stall]"), ("ray_ui_start_tests", "[stall]"),
                          ("ray_ui_measure_tests", "[stall]"), ("ray_ui_cam_tests", "[stall]"),
                          ("ray_ui_cam_operation_tests", "[stall]"), ("ray_ui_model_tests", "[e2e]")):
            if not os.path.isfile(self.build.exe(exe)):
                continue
            r = self.bench(exe, spec, f"stall {exe}")
            runs.append(r)
            # ui_watchdog.cpp, Gap::describe(): "stall <ms> ms in a gap of ..." (the worst stall and the longest gap)
            for m in re.finditer(r"stall ([\d.]+) ms in a gap", r.flat()):
                stalls.append(float(m.group(1)))
                cases.append(exe)
        for key in ("step-first-view",):
            st = (self.rows.get(key) or {}).get("extra", {}).get("worst_stall_ms")
            if st is not None:
                stalls.append(st)
                cases.append("ray_bench_ui [open-step]")
        for p in (self.rows.get("open-raycad") or {}).get("extra", {}).get("parts", []):
            stalls.append(num(p.get("worst_stall_ms")))
            cases.append("ray_bench_ui [open-raycad] " + p.get("part", ""))
        s = summary(stalls)
        self.set_row("ui-stall", s and s["worst"], "tests/ui/ui_watchdog.h (time the UI thread was busy or blocked in "
                     "its worst gap): the [stall] cases of the viewport, start, measure, CAM and CAM operation window "
                     "tests, the model test's by-hand part [e2e], and the opens of ray_bench_ui; the worst of all",
                     runs, stats=s,
                     extra={"by_case": list(zip(cases, stalls))})

    def installer(self):
        out = tempfile.mkdtemp(prefix="raycad-perf-stage-")
        manifest = os.path.join(out, "manifest.json")
        folder = os.path.join(out, "RayCAD")
        command = ["cmd", "/c", "call", os.path.join(ROOT, "tools", "win-env.cmd"), "&&", sys.executable,
                   os.path.join(ROOT, "packaging", "windows", "stage.py"), "--build", self.build.dir, "--qt",
                   self.build.qt_root, "--vcpkg", self.build.vcpkg_root, "--out", folder, "--zip",
                   os.path.join(out, "RayCAD.zip"), "--manifest", manifest]
        r = self.run("stage the Windows package", command)
        data = {}
        if os.path.isfile(manifest):
            with open(manifest, encoding="utf-8") as f:
                data = json.load(f)
        folder_mb = data.get("folder_bytes", 0) / 1e6 or None
        zip_mb = (data.get("zip") or {}).get("bytes", 0) / 1e6 or None
        shutil.rmtree(out, ignore_errors=True)
        self.set_row("installer", folder_mb, "packaging/windows/stage.py into a temporary folder: the staged folder "
                     "(what the installer and the zip hold) and the portable zip; the Inno Setup installer itself is "
                     "built only in CI (.github/workflows/package.yml)", [r], stats=summary([folder_mb]),
                     extra={"zip_mb": zip_mb})

    def hover(self):
        r = self.bench("ray_bench_ui", "[hover-latency]", "hover to highlight (window)")
        self.hover_lines = perf_lines(r, "hover-latency")
        self.hover_run = r

    def all(self):
        steps = [("warm-start", self.warm_start), ("cold-start", self.cold_start),
                 ("step-first-view", self.step_open), ("open-raycad", self.open_raycad), ("orbit", self.orbit),
                 ("idle", self.idle), ("rebuild", self.rebuild), ("sketch-drag", self.sketch_drag),
                 ("sketch-solve", self.sketch_solve), ("adaptive-bp2", self.adaptive), ("backplot", self.backplot),
                 ("sim", self.sim), ("post", self.post), ("cam-memory", self.cam_memory),
                 ("ui-stall", self.ui_stall), ("installer", self.installer), ("hover", self.hover)]
        self.hover_lines, self.hover_run = [], None
        for key, fn in steps:
            if self.wanted(key):
                print(f"== {key}", flush=True)
                fn()


def default_step50():
    """The S3 spike's 47 MiB synthetic STEP file, which is generated, not committed: in this checkout or, from a git
    worktree, in the main checkout."""
    candidates = [ROOT]
    try:
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True, timeout=30).stdout.strip()
        if common:
            candidates.append(os.path.dirname(common))
    except (OSError, subprocess.SubprocessError):
        pass
    for base in candidates:
        path = os.path.join(base, "spikes", "s3-step", "data", "f4_asm_24body.step")
        if os.path.isfile(path):
            return path
    return ""


# ---------------------------------------------------------------- report
def fmt(v, unit):
    if v is None:
        return "-"
    if unit == "ms" and v >= 1000:
        return f"{v / 1000:.2f} s"
    if unit == "ms":
        return f"{v:.1f} ms" if v < 100 else f"{v:.0f} ms"
    if unit == "MB":
        return f"{v / 1024:.2f} GB" if v >= 1024 else f"{v:.0f} MB"
    if unit == "frames":
        return f"{v:.0f} frames"
    return f"{v:.2f} {unit}"


def stats_text(s, unit):
    if not s:
        return "-"
    parts = []
    for k in ("best", "median", "worst"):
        parts.append(fmt(s.get(k), unit) if s.get(k) is not None else "-")
    n = s.get("n")
    return " / ".join(parts) + (f" (N={n})" if n else "")


def proxy_text(proxy, unit):
    if not proxy:
        return "-"
    if isinstance(proxy, dict) and "median" in proxy:
        return fmt(proxy["median"], unit) + " median"
    if isinstance(proxy, list):
        return "; ".join(f"{p.get('device', '?')}: p95 {float(p['frame_p95_ms']):.2f} ms" for p in proxy
                         if p.get("tier") == "High")
    if isinstance(proxy, dict) and "per_100k_by_workers" in proxy:
        per = proxy["per_100k_by_workers"]
        return ", ".join(f"{w} workers {v:.2f} s" for w, v in sorted(per.items(), key=lambda x: int(x[0])))
    if isinstance(proxy, dict) and "seek_max_ms" in proxy:
        return f"{max(proxy['seek_max_ms'], proxy['worst_case_max_ms']):.0f} ms"
    return "see json"


def table(result):
    lines = ["| Row | Target (Low / Medium / High) | Measured: best / median / worst (N) | Value judged (High) | "
             "Verdict | Load before / after (%) | E-core or 2nd-GPU proxy |",
             "|-|-|-|-|-|-|-|"]
    for key, name, targets, target, unit, _ in ROWS:
        row = result["rows"].get(key)
        if not row:
            lines.append(f"| {name} | {targets} | not run | - | - | - | - |")
            continue
        verdict = row["status"]
        if row.get("quiet") is False and verdict in ("met", "not met"):
            verdict += ", not quiet (provisional)"
        load = ", ".join(f"{a}/{b}" for a, b in row["load"][:4]) + (" ..." if len(row["load"]) > 4 else "")
        stats = stats_text(row.get("stats"), unit if not unit.startswith("s per") else "s")
        value = fmt(row["value"], unit if not unit.startswith("s per") else "s")
        lines.append(f"| {name} | {targets} | {stats} | {value} | {verdict} | {load or '-'} | "
                     f"{proxy_text(row.get('proxy'), unit)} |")
    lines.append("")
    lines.append("How each row was measured (binary, test case, workload):")
    lines.append("")
    for key, name, *_ in ROWS:
        row = result["rows"].get(key)
        if row:
            lines.append(f"- **{name}**: {row['how']}.")
    if result.get("hover"):
        lines.append("")
        lines.append("Hover pick to highlighted frame (not a section 9 row; ray_bench_ui [hover-latency], 40 hovers "
                     "alternating between two faces, from the hover event to the swap of the first frame that shows "
                     "the highlight):")
        lines.append("")
        lines.append("| Glass | Waiting loop | Refresh | API | Answer median | Shown best / median / p95 / worst | "
                     "Swaps |")
        lines.append("|-|-|-|-|-|-|-|")
        for h in result["hover"]:
            lines.append(f"| {'on' if h.get('glass') == '1' else 'off'} | {h.get('wait')} | {h.get('refresh_hz')} Hz "
                         f"| {h.get('api')} | {h.get('answered_median_ms')} ms | {h.get('shown_best_ms')} / "
                         f"{h.get('shown_median_ms')} / {h.get('shown_p95_ms')} / {h.get('shown_worst_ms')} ms | "
                         f"{h.get('swaps_median')} |")
    m = result["machine"]
    lines.append("")
    lines.append(f"Measured {result['date']} on {m.get('cpu')}, {m.get('ram_gb')} GB RAM, GPUs: "
                 f"{'; '.join(m.get('gpus') or [])}; {m.get('os')}. Commit {result.get('commit', '?')}. "
                 f"Total {result['seconds'] / 60:.1f} min.")
    return "\n".join(lines)


def write_report(result):
    text = table(result)
    if os.path.isfile(REPORT):
        with open(REPORT, encoding="utf-8") as f:
            doc = f.read()
        if TABLE_BEGIN in doc and TABLE_END in doc:
            head, rest = doc.split(TABLE_BEGIN, 1)
            _, tail = rest.split(TABLE_END, 1)
            doc = head + TABLE_BEGIN + "\n" + text + "\n" + TABLE_END + tail
        else:
            doc += "\n" + TABLE_BEGIN + "\n" + text + "\n" + TABLE_END + "\n"
    else:
        doc = "# Performance pass\n\n" + TABLE_BEGIN + "\n" + text + "\n" + TABLE_END + "\n"
    with open(REPORT, "w", encoding="utf-8", newline="\n") as f:
        f.write(doc)


def main():
    if os.name != "nt":
        print("perf_pass: Windows only for now (docs/PORTING_DEBT.md)", file=sys.stderr)
        return 2
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--build", default=os.path.join(ROOT, "build", "windows-msvc"))
    ap.add_argument("--config", default="Release")
    ap.add_argument("--step50", default="", help="the ~50 MB STEP file (default: RAY_PERF_STEP, else S3's F4)")
    ap.add_argument("--no-proxy", action="store_true", help="skip the E-core and second-adapter measurements")
    ap.add_argument("--no-profile", action="store_true", help="skip the headless stage breakdown of the STEP open")
    ap.add_argument("--only", default="", help="comma-separated step keys (warm-start, step-first-view, ...)")
    ap.add_argument("--json", default=RESULT)
    ap.add_argument("--no-report", action="store_true", help="do not touch docs/reports/performance.md")
    args = ap.parse_args()
    args.only = [s for s in args.only.split(",") if s]
    if not os.path.isfile(os.path.join(args.build, "CMakeCache.txt")):
        print(f"perf_pass: {args.build} is not a CMake build folder", file=sys.stderr)
        return 2
    t0 = time.perf_counter()
    p = Pass(args)
    print(f"perf_pass: build {p.build.bin}; STEP file: {p.step50 or 'none'}; E-cores: "
          f"{'yes' if p.e_mask else 'none'}; screen {os.environ.get('RAY_TEST_SCREEN', 'DISPLAY1')}", flush=True)
    p.all()
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True,
                            text=True).stdout.strip()
    result = {"date": datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), "commit": commit,
              "seconds": time.perf_counter() - t0, "machine": machine_info(), "quiet_limit_percent": QUIET_LIMIT,
              "rows": p.rows, "hover": p.hover_lines,
              "hover_run": p.hover_run.record() if p.hover_run else None}
    if args.only and os.path.isfile(args.json):
        # A partial pass updates the rows it measured and keeps the others.
        with open(args.json, encoding="utf-8") as f:
            old = json.load(f)
        old_rows = old.get("rows", {})
        old_rows.update(result["rows"])
        result["rows"] = old_rows
        if not result["hover"]:
            result["hover"] = old.get("hover", [])
    with open(args.json, "w", encoding="utf-8", newline="\n") as f:
        json.dump(result, f, indent=1)
        f.write("\n")
    if not args.no_report:
        write_report(result)
    print(table(result))
    missing = [k for k, *_ in ROWS if k not in result["rows"] or
               (result["rows"][k]["value"] is None and k != "cold-start")]
    print(f"perf_pass: {len(result['rows'])} rows, {result['seconds'] / 60:.1f} min; "
          f"{'unmeasured: ' + ', '.join(missing) if missing else 'every row measured'}")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
