#!/usr/bin/env python3
"""Automated ADB runner for the VitaBench reference app."""

import argparse
import datetime
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
DEFAULT_APK = ROOT_DIR / "output" / "VitaBench.apk"
PKG = "org.androidonvita.bench"
ACTIVITY = f"{PKG}/.BenchActivity"
REMOTE_JSON = "/sdcard/Android/data/org.androidonvita.bench/files/vitabench_result.json"
REMOTE_CUSTOM_VIDEO = "/data/local/tmp/vitabench_custom.mp4"


def find_adb() -> str:
    local_adb = ROOT_DIR / "sources" / "lineage" / "out" / "host" / "linux-x86" / "bin" / "adb"
    if local_adb.is_file() and os.access(local_adb, os.X_OK):
        return str(local_adb)
    which = shutil.which("adb")
    if which:
        return which
    raise RuntimeError("adb binary not found (build Android first or install platform-tools)")


def run_adb(adb_bin: str, serial: str | None, *args: str, timeout: int = 30) -> subprocess.CompletedProcess:
    cmd = [adb_bin]
    if serial:
        cmd.extend(["-s", serial])
    cmd.extend(args)
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=timeout, check=False)


def resolve_serial(adb_bin: str, target: str | None) -> str:
    dev_proc = subprocess.run([adb_bin, "devices"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=15, check=False)
    connected = [ln.strip().split("\t")[0] for ln in dev_proc.stdout.splitlines()[1:] if ln.strip() and "\tdevice" in ln]
    if target:
        if target in connected:
            return target
        ep = target if ":" in target else f"{target}:5555"
        print(f"Connecting to {ep}...")
        proc = subprocess.run([adb_bin, "connect", ep], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=20, check=False)
        msg = (proc.stdout + proc.stderr).strip()
        print(msg)
        low = msg.lower()
        if any(err in low for err in ("unable to connect", "failed to connect", "cannot connect")):
            raise RuntimeError(f"ADB device {ep} is unreachable: {msg}")
        state = subprocess.run([adb_bin, "-s", ep, "get-state"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=10, check=False)
        if state.returncode != 0 or state.stdout.strip() != "device":
            raise RuntimeError(f"ADB device {ep} is not ready (state: {(state.stdout + state.stderr).strip()})")
        return ep
    if len(connected) == 1:
        return connected[0]
    raise RuntimeError("Pass a Vita IP[:port], USB serial, or connect a single ADB device")


def capture_screenshot(adb_bin: str, serial: str, out_path: Path) -> None:
    cmd = [adb_bin, "-s", serial, "exec-out", "screencap", "-p"]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=20, check=False)
    if proc.returncode == 0 and proc.stdout.startswith(b"\x89PNG"):
        out_path.write_bytes(proc.stdout)


def write_report(data: dict, out_dir: Path, compare_path: str | None) -> Path:
    report_path = out_dir / "report.md"
    tel = data.get("telemetry", {})
    gl = data.get("gl_info", {})
    sm = data.get("summary", {})
    tests = data.get("tests", [])

    lines = [
        "# VitaBench Reference Report",
        "",
        f"- **Timestamp:** `{data.get('timestamp', '')}`",
        f"- **Model:** `{tel.get('model', '')}` (SDK `{data.get('device', {}).get('sdk', '')}`)",
        f"- **CPU:** `{tel.get('cpu_cores', '')}` cores, gov `{tel.get('cpu_governor', '')}`, cur `{tel.get('cpu_cur_khz', '')}` kHz, max `{tel.get('cpu_max_khz', '')}` kHz",
        f"- **Memory:** MemTotal `{tel.get('mem_total_kb', '')}` KB, MemAvailable `{tel.get('mem_avail_kb', '')}` KB",
        f"- **Battery:** `{tel.get('battery_pct', '')}%` ({tel.get('battery_status', '')})",
        f"- **GL:** `{gl.get('vendor', '')}` / `{gl.get('renderer', '')}` / `{gl.get('version', '')}`",
        f"- **Summary:** PASS=`{sm.get('pass', 0)}` FAIL=`{sm.get('fail', 0)}` WARN=`{sm.get('warn', 0)}` SKIP=`{sm.get('skip', 0)}`",
        "",
        "## Test Results",
        "",
        "| Test ID | Suite | Status | Frames | FPS | p50 (ms) | p95 (ms) | Jank % | Details |",
        "| :--- | :--- | :--- | ---: | ---: | ---: | ---: | ---: | :--- |",
    ]
    for t in tests:
        fps = f"{t['fps']:.1f}" if t.get("frames", 0) > 0 else "n/a"
        p50 = f"{t['p50_ms']:.1f}" if t.get("frames", 0) > 0 else "n/a"
        p95 = f"{t['p95_ms']:.1f}" if t.get("frames", 0) > 0 else "n/a"
        jank = f"{t['jank_pct']:.1f}" if t.get("frames", 0) > 0 else "n/a"
        det = str(t.get("details", "")).replace("|", "/")
        lines.append(
            f"| `{t['id']}` | {t['suite']} | **{t['status']}** | {t.get('frames', 0)} | {fps} | {p50} | {p95} | {jank} | {det} |"
        )

    if compare_path and Path(compare_path).is_file():
        prev = json.loads(Path(compare_path).read_text(encoding="utf-8"))
        prev_map = {t["id"]: t for t in prev.get("tests", [])}
        lines.extend([
            "",
            f"## Comparison vs `{compare_path}`",
            "",
            "| Test ID | Prev Status | New Status | Prev FPS | New FPS | Delta FPS |",
            "| :--- | :--- | :--- | ---: | ---: | ---: |",
        ])
        for t in tests:
            pt = prev_map.get(t["id"])
            if not pt:
                continue
            pf = pt.get("fps", 0.0)
            nf = t.get("fps", 0.0)
            if t.get("frames", 0) > 0 and pt.get("frames", 0) > 0:
                delta = f"{nf - pf:+.1f}"
                pfs = f"{pf:.1f}"
                nfs = f"{nf:.1f}"
            else:
                delta = "n/a"
                pfs = "n/a"
                nfs = "n/a"
            lines.append(
                f"| `{t['id']}` | {pt['status']} | {t['status']} | {pfs} | {nfs} | {delta} |"
            )

    report_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return report_path


def main() -> int:
    parser = argparse.ArgumentParser(description="Run VitaBench reference test & benchmark suite over ADB.")
    parser.add_argument("target", nargs="?", help="Optional Vita IP[:port].")
    parser.add_argument("--suite", default="all", choices=["all", "2d", "3d", "video", "sys"], help="Suite to run.")
    parser.add_argument("--test", default="", help="Optional single test ID.")
    parser.add_argument("--screenshots", action="store_true", help="Capture PNG per scene.")
    parser.add_argument("--video", default="", help="Optional local MP4 path to push for video tests.")
    parser.add_argument("--compare", default="", help="Previous vitabench_result.json to diff against.")
    parser.add_argument("--tag", default="", help="Optional output folder label.")
    parser.add_argument("--no-install", action="store_true", help="Skip installing output/VitaBench.apk.")
    parser.add_argument("--gl-dump", action="store_true", help="Enable debug.vita.gl.dump for VitaBench.")
    args = parser.parse_args()

    adb_bin = find_adb()
    serial = resolve_serial(adb_bin, args.target)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    label = f"{stamp}_{args.tag}" if args.tag else stamp
    out_dir = ROOT_DIR / "output" / "vitabench" / label
    shots_dir = out_dir / "screenshots"
    out_dir.mkdir(parents=True, exist_ok=True)
    if args.screenshots:
        shots_dir.mkdir(parents=True, exist_ok=True)

    if not args.no_install:
        if not DEFAULT_APK.is_file():
            raise RuntimeError(f"Missing {DEFAULT_APK}. Run ./build.sh bench-app first.")
        print(f"Installing {DEFAULT_APK}...")
        inst = run_adb(adb_bin, serial, "install", "-r", str(DEFAULT_APK), timeout=120)
        if inst.returncode != 0 or "Success" not in (inst.stdout + inst.stderr):
            print(inst.stdout + inst.stderr, file=sys.stderr)
            return 1
        run_adb(adb_bin, serial, "shell", "pm", "grant", PKG, "android.permission.WRITE_EXTERNAL_STORAGE")

    remote_video = ""
    if args.video:
        vp = Path(args.video)
        if not vp.is_file():
            raise RuntimeError(f"Video file not found: {vp}")
        print(f"Pushing {vp} -> {REMOTE_CUSTOM_VIDEO}...")
        push = run_adb(adb_bin, serial, "push", str(vp), REMOTE_CUSTOM_VIDEO, timeout=120)
        if push.returncode != 0:
            print(push.stdout + push.stderr, file=sys.stderr)
            return 1
        remote_video = REMOTE_CUSTOM_VIDEO

    run_adb(adb_bin, serial, "shell", "rm", "-f", REMOTE_JSON)
    run_adb(adb_bin, serial, "logcat", "-c")
    if args.gl_dump:
        run_adb(adb_bin, serial, "shell", "setprop", "debug.vita.gl.dump", PKG)

    pause_ms = 1200 if args.screenshots else 0
    start_cmd = [
        "shell", "am", "start", "-W", "-n", ACTIVITY,
        "--ez", "auto_run", "true",
        "--es", "suite", args.suite,
        "--el", "pause_ms", str(pause_ms),
        "--es", "out_json", REMOTE_JSON,
    ]
    if args.test:
        start_cmd.extend(["--es", "test", args.test])
    if remote_video:
        start_cmd.extend(["--es", "video_path", remote_video])

    print(f"=== Running VitaBench ({out_dir}) ===")
    run_adb(adb_bin, serial, *start_cmd, timeout=30)

    log_proc = subprocess.Popen(
        [adb_bin, "-s", serial, "logcat", "-v", "time", "-s", "VitaBench:I"],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
    )

    done = False
    deadline = time.time() + 180.0
    ready_re = re.compile(r"VITABENCH_SCENE_READY\s+(\S+)")
    done_re = re.compile(r"VITABENCH_SCENE_DONE\s+(\S+)\s+(\S+)\s+(.*)")
    all_done_re = re.compile(r"VITABENCH_ALL_DONE\s+(\S+)")

    try:
        while time.time() < deadline:
            line = log_proc.stdout.readline() if log_proc.stdout else ""
            if not line:
                time.sleep(0.1)
                continue
            m_ready = ready_re.search(line)
            if m_ready and args.screenshots:
                scene_id = m_ready.group(1)
                shot = shots_dir / f"{scene_id}.png"
                capture_screenshot(adb_bin, serial, shot)
            m_done = done_re.search(line)
            if m_done:
                print(f"  {m_done.group(3)}")
            if all_done_re.search(line):
                done = True
                break
    finally:
        log_proc.terminate()
        try:
            log_proc.wait(timeout=5)
        except Exception:
            log_proc.kill()

    full_log = run_adb(adb_bin, serial, "logcat", "-d", "-v", "threadtime", timeout=30)
    (out_dir / "logcat.log").write_text(full_log.stdout, encoding="utf-8")

    if args.gl_dump:
        gd = run_adb(adb_bin, serial, "logcat", "-d", "-s", "vita_gl_dump", timeout=30)
        (out_dir / "gl_dump.log").write_text(gd.stdout, encoding="utf-8")
        run_adb(adb_bin, serial, "shell", "setprop", "debug.vita.gl.dump", "")

    if not done:
        print("ERROR: Timed out waiting for VITABENCH_ALL_DONE", file=sys.stderr)
        return 2

    json_local = out_dir / "vitabench_result.json"
    pull = run_adb(adb_bin, serial, "pull", REMOTE_JSON, str(json_local), timeout=30)
    if pull.returncode != 0 or not json_local.is_file():
        print("ERROR: Failed to pull vitabench_result.json", file=sys.stderr)
        return 2

    data = json.loads(json_local.read_text(encoding="utf-8"))
    report = write_report(data, out_dir, args.compare or None)
    print(f"Report written: {report}")
    return 1 if data.get("summary", {}).get("fail", 0) > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
