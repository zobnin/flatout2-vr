"""Offline tests for the Quest race runner and trace analysis."""
import csv
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import race

RUN = "0123456789abcdef"
REQUEST = dict(id=RUN, track=28, seconds=10)
START = f"100.000 42 24 I FO2VR   : RaceTest START id={RUN} track=28 drivers=8"
DONE = f"110.000 42 24 I FO2VR   : RaceTest DONE id={RUN}"
LOG = f"""99.000 42 24 I FO2VR   : RaceTest REQUEST id={RUN} track=28 seconds=10
{START}
101.010 43 24 I VrApi   : FPS=67/100
101.020 42 24 I VrApi   : FPS=97/100,CPU4/GPU=4-8/3-7,2054/690MHz,App=11.49ms,LCnt=1(DR73,LM0),GPU%=0.93
{DONE}
"""


class RaceTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.csv = self.root / "vr-frames.csv"
        self.rows = []
        frame = 0
        for i in range(1001):
            if i in (25, 26):
                continue
            fresh = int(i != 100)
            frame += fresh
            self.rows.append(dict(display_ns=(1+i)*10000000, frame=frame, hz=100, width=2064, height=2208,
                                  new=fresh, run=RUN, track=28, drivers=8, cockpit=1, alpha_range=0,
                                  car_x=frame/5, car_y=1, car_z=2, prepare_ms=5,
                                  draws=1800 if i == 27 else 1100, shaders_ms=2 if i == 27 else 0))

    def write(self):
        with self.csv.open("w", newline="") as out:
            writer = csv.DictWriter(out, fieldnames=self.rows[0])
            writer.writeheader()
            writer.writerows(self.rows)

    def test_missing_refreshes_and_repeated_images(self):
        self.write()
        summary, windows = race.analyze(self.csv, REQUEST, LOG)
        self.assertEqual((summary["new"], summary["fps"], summary["miss_pct"]), (997, 99.7, .3))
        self.assertEqual((summary["skipped"], summary["repeats"]), (2, 1))
        self.assertEqual((summary["worst_ms"], summary["p99_ms"]), (30, 10))
        self.assertEqual(len(windows), 10)
        worst = summary["drops"][0]
        self.assertEqual((worst["second"], worst["frame"], worst["x"]), (0, 26, 5.2))
        self.assertEqual((worst["draws"], worst["shaders_ms"]), (1800, 2))
        self.assertEqual((worst["runtime_fps"], worst["gpu_mhz"], worst["gpu_fraction"]), (97, 690, .93))
        self.assertEqual(summary["runtime_samples"], 1)
        self.assertEqual(summary["max_layers"], 1)
        self.assertFalse(summary["alpha_range"])

    def test_invalid_recordings(self):
        for index, key, wrong in [(0, "track", 1), (0, "cockpit", 0), (70, "drivers", 7),
                                  (70, "run", "other"), (70, "frame", 99), (70, "hz", 72),
                                  (70, "car_x", "nan"), (-1, "new", 0)]:
            with self.subTest(key=key):
                old = self.rows[index][key]
                self.rows[index][key] = wrong
                self.write()
                with self.assertRaises(ValueError):
                    race.analyze(self.csv, REQUEST)
                self.rows[index][key] = old
        self.write()
        for mismatch in [dict(id="other"), dict(seconds=20), dict(alpha_range=True)]:
            with self.assertRaises(ValueError):
                race.analyze(self.csv, {**REQUEST, **mismatch})
        for row in self.rows:
            row["car_x"] = 500 if row["frame"] > 300 else 0
        self.write()
        with self.assertRaisesRegex(ValueError, "failed to drive"):
            race.analyze(self.csv, REQUEST)

    def test_legacy_menu_gap(self):
        for row in self.rows:
            del row["run"]
            for axis in "xyz":
                row["game_" + axis] = row.pop("car_" + axis)
        del self.rows[180:280]
        self.write()
        summary, _ = race.analyze(self.csv)
        self.assertEqual(len(summary["excluded_gaps"]), 1)
        self.assertEqual(summary["misses"], 3)
        self.assertEqual(summary["worst_ms"], 30)

    def test_offline_threshold(self):
        self.write()
        race.save_json(self.root / "run.json", REQUEST)
        out = self.root / "reports"
        with patch.object(race, "Device", side_effect=AssertionError("unexpected device access")):
            self.assertEqual(race.main(["--analyze", str(self.root), "--output", str(out),
                                        "--max-miss-pct", "0.1"]), 1)
        self.assertEqual(json.loads((out / "summary.json").read_text())[0]["track"], 28)
        self.assertTrue((out / "001-vr-frames" / "windows.csv").is_file())
        route = ET.parse(out / "001-vr-frames" / "route.svg")
        titles = [node.text for node in route.findall(".//{*}title")]
        self.assertEqual(len(titles), 3)
        self.assertIn("2 missed", titles[1])
        self.assertIn("1 missed", titles[2])

    def test_only_accept_done_from_requested_process(self):
        device = race.Device("fake")
        device.wait_for_trace(io.StringIO(LOG), Mock(), RUN, 10)
        wrong = LOG.replace(DONE, DONE.replace(" 42 ", " 43 ") + "\n" + DONE.replace("DONE", "ABORT"))
        with self.assertRaisesRegex(RuntimeError, "ABORT"):
            device.wait_for_trace(io.StringIO(wrong), Mock(), RUN, 10)

    @patch("race.secrets.token_hex", return_value=RUN)
    def test_blocked_launch_cleans_up_only_its_request(self, token):
        device = race.Device("fake")
        device.call = Mock(return_value="")
        device.launch = Mock(side_effect=TimeoutError("launch timed out"))
        with self.assertRaises(TimeoutError):
            device.capture(self.root, 28, 10)
        command = f"{RUN} 28 10 alpha-range"
        self.assertEqual((self.root / "race-test.request").read_text(), command + "\n")
        cleanup = device.call.call_args[0][1]
        self.assertIn(command, cleanup)
        self.assertIn("rm " + race.FILES + "/race-test.request", cleanup)

    def test_shader_selection_for_races(self):
        for option, enabled in [(None, True), ("--alpha-range", True), ("--no-alpha-range", False)]:
            with self.subTest(option=option), patch("race.Device") as device:
                out = self.root / (option or "default")
                device.return_value.capture.return_value = dict(alpha_range=enabled)
                args = ["--serial", "fake", "--tracks", "28", "--output", str(out)]
                self.assertEqual(race.main(args + ([option] if option else [])), 0)
                device.return_value.capture.assert_called_once_with(out / "001-track-28", 28, 105, enabled)

    @patch("race.time.sleep")
    def test_restore_proximity_on_interruption(self, sleep):
        device = race.Device("fake")
        disabled = "Virtual proximity state: DISABLED"
        close = "Virtual proximity state: CLOSE"
        device.call = Mock(side_effect=[disabled, "", close, "", "", disabled])
        with self.assertRaises(KeyboardInterrupt), device.off_head(True):
            raise KeyboardInterrupt()
        actions = [args[0][-1].split(".")[-1] for args in device.call.call_args_list if "broadcast" in args[0]]
        self.assertEqual(actions, ["prox_close", "prox_far", "automation_disable"])
        device.call = Mock(return_value=close)
        with device.off_head(True):
            pass
        device.call.assert_called_once_with("shell", "dumpsys", "vrpowermanager")


if __name__ == "__main__":
    unittest.main()
