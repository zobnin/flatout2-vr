#!/usr/bin/env python3
"""Run isolated AI races on Quest, or analyze an existing OpenXR trace offline."""
import argparse
from contextlib import contextmanager
import csv
import json
import math
from pathlib import Path
import re
import secrets
import signal
import subprocess
import sys
import time

PACKAGE = "io.github.flatout2.quest.racetest"
ACTIVITY = PACKAGE + "/io.github.flatout2.quest.GameActivity"
FILES = f"/sdcard/Android/data/{PACKAGE}/files"
TRACKS = (*range(1, 7), *range(10, 19), *range(22, 25), *range(28, 34), *range(40, 46))
LOG = re.compile(r"^\s*(\d+\.\d+)\s+(\d+)\s+\d+\s+\w\s+(\w+)\s*:\s*(.*)$")


def runtime_samples(log, run):
    """VrApi describes roughly the preceding second, not an individual draw."""
    samples = []
    start = None
    pid = None
    for line in log.splitlines():
        match = LOG.match(line)
        if not match:
            continue
        stamp, process, tag, message = match.groups()
        if tag == "FO2VR" and message.startswith(f"RaceTest START id={run} "):
            start, pid = float(stamp), process
        if start is None or process != pid or tag != "VrApi" or "FPS=" not in message:
            continue
        elapsed = float(stamp) - start
        if elapsed < 1:
            continue
        data = {}
        for field, name in (("FPS", "runtime_fps"), ("GPU%", "gpu_fraction"), ("App", "app_ms"),
                            ("Temp", "temp_c"), ("Stale", "stale"), ("PLS", "pls"),
                            ("LCnt", "layers"), ("TW", "timewarp_ms"), ("Fov", "fov_level")):
            value = re.search(r"(?:^|,)" + field + r"=(\d+(?:\.\d+)?)", message)
            if value:
                data[name] = float(value[1])
        clocks = re.search(r"CPU\d*/GPU=[^,]+,(\d+)/(\d+)MHz", message)
        if clocks:
            data.update(cpu_mhz=int(clocks[1]), gpu_mhz=int(clocks[2]))
        samples.append((elapsed - .5, data))
    return samples


def number(row, key):
    value = float(row[key])
    if not math.isfinite(value):
        raise ValueError(f"Invalid {key}")
    return value


def percentile(values, fraction):
    ordered = sorted(values)
    return round(ordered[math.ceil(fraction * len(ordered)) - 1], 3) if ordered else None


def analyze(path, expected=None, log="", route=None):
    with path.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) < 2:
        raise ValueError("Empty or incomplete stereo trace")
    first = rows[0]
    run = first.get("run")
    if expected and (run != expected["id"] or int(first["track"]) != expected["track"]):
        raise ValueError("Wrong run or track in CSV")
    if expected and "alpha_range" in expected and first.get("alpha_range") != str(int(expected["alpha_range"])):
        raise ValueError("Wrong shader variant or outdated raceTest APK")
    if run and (first["new"] != "1" or rows[-1]["new"] != "1"):
        raise ValueError("Capture does not start and end on a new image")
    if run and (first["cockpit"] != "1" or first["drivers"] != "8"):
        raise ValueError("Race did not start in cockpit view with eight cars")
    hz = number(first, "hz")
    mode = (first["width"], first["height"], first["hz"])
    if hz <= 0 or min(map(int, mode[:2])) <= 0:
        raise ValueError("Invalid display mode")
    prefix = "car" if run else "game"

    def position(row):
        return tuple(number(row, f"{prefix}_{axis}") for axis in "xyz")

    origin = prev = last_new = int(first["display_ns"])
    previous_frame = int(first["frame"])
    gaps = []
    anchor = point = position(first)
    if route is not None and run:
        route.append((point, 0., previous_frame, 0., 0))
    pending = 0
    moved = origin
    distance = stationary = 0.
    windows = {}
    intervals = []
    prep = []
    for row in rows[1:]:
        now = int(row["display_ns"])
        if now <= prev or row["new"] not in ("0", "1"):
            raise ValueError("Invalid submission order")
        if (row["width"], row["height"], row["hz"]) != mode:
            raise ValueError("Display mode changed during trace")
        if run and (row["run"] != run or row["track"] != first["track"] or row["drivers"] != "8"):
            raise ValueError("Run, track or eight-car field changed")
        frame = int(row["frame"])
        dt = (now - prev) * 1e-9
        if frame != previous_frame + int(row["new"]):
            if run:
                raise ValueError("Discontinuous race capture")
            # Legacy traces include stereo on either side of menus. Frame
            # numbers advance through the menu, but those rows aren't saved.
            gaps.append(dict(frame=frame, seconds=dt))
            prev = last_new = now
            previous_frame = frame
            point = position(row)
            continue
        previous_frame = frame
        # Each row is a submission. A late prediction may skip refreshes
        # even when the submitted image is fresh. Count repeats separately.
        elapsed = (prev - origin) * 1e-9
        second = int(elapsed)
        window = windows.setdefault(second, dict(second=second, seconds=0., new=0, repeats=0,
                                                   skipped=0, worst_ms=0.))
        window["seconds"] += dt
        skipped = max(0, round(dt * hz) - 1)
        window["skipped"] += skipped
        pending += skipped
        prev = now
        if row["new"] == "0":
            window["repeats"] += 1
            pending += 1
            continue
        current = position(row)
        step = math.dist(point, current)
        # Exclude teleports (car resets) from evidence of driving.
        if step <= 1 + 120 * (now - last_new) * 1e-9:
            distance += step
        point = current
        stationary = max(stationary, (now - moved) * 1e-9)
        if math.dist(anchor, point) >= 12:
            moved, anchor = now, point
        interval = (now - last_new) * 1e-6
        if route is not None and run:
            route.append((point, (now-origin)*1e-9, frame, interval, pending))
        pending = 0
        last_new = now
        intervals.append(interval)
        prep.append(number(row, "prepare_ms"))
        window["new"] += 1
        if interval > window["worst_ms"]:
            window.update(worst_ms=round(interval, 3), frame=int(row["frame"]),
                          x=round(point[0], 2), y=round(point[1], 2), z=round(point[2], 2))
        for key in ("prepare_ms", "gl_wait_ms", "ready_ms", "pickup_ms", "draws", "two_pass",
                    "shaders_ms", "textures_ms", "file_ms", "sync_ms"):
            if key in row:
                window[key] = max(window.get(key, 0), number(row, key))

    seconds = (prev - origin) / 1e9 - sum(gap["seconds"] for gap in gaps)
    if not intervals:
        raise ValueError("No new images after the first submission")
    if expected and not expected["seconds"] <= seconds <= expected["seconds"] + 2:
        raise ValueError("Incomplete race duration")
    if run and (distance < seconds * 4 or stationary > 15):
        raise ValueError(f"AI failed to drive the route ({distance:.0f} m, {stationary:.1f} s stationary)")
    samples = runtime_samples(log, run) if run else []
    windows = list(windows.values())
    for w in windows:
        w["misses"] = w["skipped"] + w["repeats"]
        w["fps"] = round(w["new"] / w["seconds"], 2)
        w["seconds"] = round(w["seconds"], 4)
        if samples:
            middle = w["second"] + .5
            when, sample = min(samples, key=lambda pair: abs(pair[0] - middle))
            if abs(when - middle) < .65:
                w.update(sample)
    misses = sum(w["misses"] for w in windows)
    summary = dict(run=run, track=int(first["track"]) if run else None, hz=hz,
                   alpha_range=first["alpha_range"] == "1" if "alpha_range" in first else None,
                   width=int(mode[0]), height=int(mode[1]), seconds=round(seconds, 3),
                   fps=round(len(intervals) / seconds, 2), new=len(intervals),
                   repeats=sum(w["repeats"] for w in windows), skipped=sum(w["skipped"] for w in windows),
                   misses=misses, excluded_gaps=gaps,
                   miss_pct=round(100 * misses / (len(intervals) + misses), 3),
                   p95_ms=percentile(intervals, .95), p99_ms=percentile(intervals, .99),
                   worst_ms=round(max(intervals), 3), prepare_p95_ms=percentile(prep, .95),
                   runtime_samples=len(samples), distance_m=round(distance, 1) if run else None,
                   max_layers=max((s["layers"] for _, s in samples if "layers" in s), default=None),
                   drops=sorted((w for w in windows if w["misses"]),
                                key=lambda w: (-w["misses"], -w["worst_ms"]))[:10])
    return summary, windows


def save_json(path, data):
    path.write_text(json.dumps(data, indent=2, allow_nan=False) + "\n")


def save_route(path, route, summary):
    # The final fresh image locates each stall, including runs of repeats.
    xs, zs = zip(*((p[0], p[2]) for p, *_ in route))
    center_x, center_z = (min(xs)+max(xs))/2, (min(zs)+max(zs))/2
    scale = min(710 / max(1., max(xs)-min(xs)), 420 / max(1., max(zs)-min(zs)))
    line, markers = [], []
    previous = None
    for (x, y, z), seconds, frame, ms, misses in route:
        u, v = 400 + (x-center_x)*scale, 320 - (z-center_z)*scale
        move = previous is None or math.dist(previous, (x, z)) > 15
        line.append(f'{"M" if move else "L"}{u:.1f} {v:.1f}')
        previous = x, z
        if not seconds or misses:
            title = (f"{seconds:.2f} s · frame {frame} · {ms:.2f} ms · {misses} missed · "
                     f"X {x:.1f}, Y {y:.1f}, Z {z:.1f}") if misses else "Start"
            color = "#ff8652" if misses else "#48d7c7"
            markers.append(f'<circle cx="{u:.1f}" cy="{v:.1f}" r="{min(12, 6+misses)}" fill="{color}" '
                           f'stroke="#101e2b" stroke-width="1.6"><title>{title}</title></circle>')
    path.write_text(f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 800 600">
<rect width="800" height="600" fill="#101e2b" rx="16"/>
<g font-family="sans-serif" fill="#f8fafc" font-size="16">
<text x="32" y="46" font-size="24" font-weight="bold">Track {summary['track']}</text>
<text x="768" y="46" font-size="21" text-anchor="end">{summary['fps']:.2f} FPS</text>
<text x="32" y="75">{summary['hz']:g} Hz · {summary['width']} × {summary['height']} per eye · {summary['seconds']:g} s · {summary['distance_m']/1000:.2f} km</text>
<path d="M32 91 H768 M32 548 H768" stroke="#465c6e"/>
<path d="{" ".join(line)}" fill="none" stroke-width="4" stroke-linecap="round" stroke-linejoin="round" stroke="#84a9c4"/>
{"".join(markers)}
<text x="32" y="580" fill="#48d7c7">Start</text>
<text x="115" y="580" fill="#ff8652">Missed refresh</text>
<text x="768" y="580" text-anchor="end">{summary['misses']} missed · worst interval {summary['worst_ms']:g} ms</text>
</g></svg>""", encoding="utf-8")


def report(path, out, expected=None):
    log = path.with_name("logcat.txt")
    route = []
    summary, windows = analyze(path, expected, log.read_text(errors="replace") if log.exists() else "", route)
    if route:
        save_route(out / "route.svg", route, summary)
    save_json(out / "summary.json", summary)
    with (out / "windows.csv").open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(dict.fromkeys(k for w in windows for k in w)))
        writer.writeheader()
        writer.writerows(windows)
    print(f"{path}: {summary['fps']} FPS, {summary['misses']} misses ({summary['miss_pct']}%), "
          f"p99 {summary['p99_ms']} ms, worst {summary['worst_ms']} ms", flush=True)
    if summary["drops"]:
        drop = summary["drops"][0]
        print(f"  Worst window at {drop['second']} s: {drop['fps']} FPS, "
              f"{drop['repeats']} repeats, {drop['skipped']} skipped refreshes", flush=True)
    if (summary["max_layers"] or 0) > 2:
        print("  Extra compositor layers detected. Check for system panels before comparing runs.", flush=True)
    return summary


class Device:
    def __init__(self, serial):
        self.adb = ["adb", "-s", serial]

    def call(self, *args, timeout=20):
        result = subprocess.run([*self.adb, *args], timeout=timeout, text=True, capture_output=True)
        if result.returncode:
            raise RuntimeError((result.stderr or result.stdout or f"{args} failed").strip())
        return result.stdout.strip()

    def pid(self):
        return self.call("shell", f"pidof {PACKAGE} || true")

    @contextmanager
    def off_head(self, enabled):
        def proximity():
            state = self.call("shell", "dumpsys", "vrpowermanager")
            match = re.search(r"Virtual proximity state: (\w+)", state)
            return match[1] if match else None

        def broadcast(action):
            self.call("shell", "am", "broadcast", "-a", "com.oculus.vrpowermanager." + action)

        initial = proximity() if enabled else None
        if not enabled or initial == "CLOSE":
            yield
            return
        if initial != "DISABLED":
            raise RuntimeError("Cannot safely restore the current virtual proximity state")
        try:
            broadcast("prox_close")
            # Let the system home and tracking finish their own resume
            # before starting an immersive activity on a sleeping headset.
            time.sleep(5)
            if proximity() != "CLOSE":
                raise RuntimeError("Off-head mode unavailable")
            yield
        finally:
            try:
                broadcast("prox_far")
            finally:
                broadcast("automation_disable")
            if proximity() != "DISABLED":
                raise RuntimeError("Check virtual proximity state after automation_disable")

    def capture(self, folder, track, seconds, alpha_range=True):
        if self.pid():
            raise RuntimeError("Race test process is already running")
        run = secrets.token_hex(8)
        request = dict(id=run, track=track, seconds=seconds, alpha_range=alpha_range)
        save_json(folder / "run.json", request)
        config = folder / "race-test.request"
        command = f"{run} {track} {seconds}" + (" alpha-range" if alpha_range else "")
        config.write_text(command + "\n")
        remote = FILES + "/race-test.request"
        self.call("push", str(config), remote)
        try:
            self.launch(folder, run, seconds)
        except BaseException:
            # A blocked launch can leave a one-shot request behind. Remove
            # it only if it still belongs to this attempt.
            try:
                self.call("shell", f'if [ "$(cat {remote} 2>/dev/null)" = "{command}" ]; '
                                    f'then rm {remote}; fi')
            except (OSError, RuntimeError, subprocess.SubprocessError) as cleanup:
                print(f"Could not check pending request: {cleanup}", file=sys.stderr)
            raise
        path = folder / "vr-frames.csv"
        self.call("pull", FILES + "/vr-frames.csv", str(path), timeout=60)
        summary = report(path, folder, request)
        # android_main tears down the guest and exits its own process. Never
        # use force-stop to advance to the next scene.
        deadline = time.monotonic() + 20
        while self.pid():
            if time.monotonic() > deadline:
                raise RuntimeError("Race test did not exit after saving")
            time.sleep(.5)
        return summary

    def launch(self, folder, run, seconds):
        log = folder / "logcat.txt"
        # Never clear the system log. Match this request in the stream.
        with log.open("wb") as output:
            logger = subprocess.Popen([*self.adb, "logcat", "-v", "epoch", "-T", "100",
                                       "-s", "FO2VR:I", "VrApi:I", "AndroidRuntime:E"],
                                      stdout=output, stderr=subprocess.STDOUT)
            try:
                self.call("shell", "am", "start", "-W", "-n", ACTIVITY, timeout=45)
                with log.open(errors="replace") as reader:
                    self.wait_for_trace(reader, logger, run, seconds)
            finally:
                logger.terminate()
                logger.wait(timeout=5)

    def wait_for_trace(self, reader, logger, run, seconds):
        last_message = time.monotonic()
        deadline = last_message + 120 + seconds
        pid = None
        while time.monotonic() < deadline:
            for line in reader:
                match = LOG.match(line)
                if not match or match[3] != "FO2VR":
                    continue
                message = match[4]
                if message.startswith(f"RaceTest REQUEST id={run} "):
                    pid = match[2]
                if pid != match[2]:
                    continue
                last_message = time.monotonic()
                if message == f"RaceTest DONE id={run}":
                    return
                if message.startswith(("RaceTest ABORT", "Shutdown:", "Game stopped.")):
                    raise RuntimeError(message)
            if logger.poll() is not None:
                raise RuntimeError("Logcat stopped during capture")
            # Avoid spawning shell processes during a healthy measurement.
            if time.monotonic() - last_message > 15:
                if not pid or self.pid() != pid:
                    raise RuntimeError("No active race test for this request. Check logcat.txt")
                last_message = time.monotonic()
            time.sleep(1)
        raise TimeoutError(f"No completed race for {run}. Check {reader.name}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--serial", help="ADB serial with the raceTest APK and game files installed")
    source.add_argument("--analyze", type=Path, help="CSV or directory of captures. Never uses ADB")
    parser.add_argument("--tracks", type=int, nargs="+", choices=TRACKS, default=[28, 1, 10],
                        metavar="LEVEL", help="Levels.bed IDs, default 28 1 10")
    parser.add_argument("--seconds", type=int, default=105, help="10–175 per race, default 105")
    parser.add_argument("--repeat", type=int, default=1, help="Number of passes over the list")
    parser.add_argument("--off-head", action="store_true",
                        help="Temporarily simulate a worn Quest and restore proximity on exit")
    parser.add_argument("--alpha-range", action=argparse.BooleanOptionalAction, default=True,
                        help="Use the game's precomputed alpha thresholds (default). "
                             "Use --no-alpha-range to benchmark the original shader")
    parser.add_argument("--output", type=Path, help="New directory for logs, traces and reports")
    parser.add_argument("--max-miss-pct", type=float, help="Fail if any capture exceeds this percentage")
    args = parser.parse_args(argv)
    if not 10 <= args.seconds <= 175 or args.repeat < 1:
        parser.error("Use 10–175 seconds and a positive repeat count")
    if args.max_miss_pct is not None and not 0 <= args.max_miss_pct <= 100:
        parser.error("--max-miss-pct must be from 0 to 100")
    out = args.output or Path("work/races") / time.strftime("%Y%m%d-%H%M%S")
    out.mkdir(parents=True, exist_ok=False)
    results = []
    if args.analyze:
        paths = ([args.analyze] if args.analyze.is_file() else sorted(args.analyze.rglob("vr-frames.csv")))
        if not paths:
            raise ValueError(f"No vr-frames.csv under {args.analyze}")
        for i, path in enumerate(paths, 1):
            folder = out / f"{i:03d}-{path.stem}"
            folder.mkdir()
            meta = path.with_name("run.json")
            results.append(report(path, folder, json.loads(meta.read_text()) if meta.exists() else None))
        save_json(out / "summary.json", results)
    else:
        device = Device(args.serial)
        with device.off_head(args.off_head):
            for track in args.tracks * args.repeat:
                folder = out / f"{len(results)+1:03d}-track-{track}"
                folder.mkdir()
                print(f"Recording track {track} in {folder}", flush=True)
                results.append(device.capture(folder, track, args.seconds, args.alpha_range))
                save_json(out / "summary.json", results)
    print(f"Reports in {out}")
    return int(args.max_miss_pct is not None and any(s["miss_pct"] > args.max_miss_pct for s in results))


if __name__ == "__main__":
    # Run the logger and headset cleanup blocks on a host timeout as well.
    signal.signal(signal.SIGTERM, lambda signum, frame: sys.exit(128 + signum))
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as exc:
        sys.exit(f"Race test failed: {exc}")
