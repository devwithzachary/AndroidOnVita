#!/usr/bin/env python3
"""Automated ADB performance benchmark and bug-scanning harness for AndroidOnVita."""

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
MANIFEST_PATH = ROOT_DIR / "output" / "test-apps" / "manifest.json"
BENCH_ROOT = ROOT_DIR / "output" / "benchmarks"

BUILTIN_APPS = [
    {"id": "fdroid", "name": "F-Droid", "package": "org.fdroid.fdroid", "launch_activity": ""},
    {"id": "settings", "name": "Settings", "package": "com.android.settings", "launch_activity": ""},
]

LOGCAT_BUG_PATTERNS = {
    "fatal_exception": re.compile(r"FATAL EXCEPTION", re.IGNORECASE),
    "anr": re.compile(r"ANR in\s+", re.IGNORECASE),
    "native_crash": re.compile(r"Fatal signal\s+\d+|SIGSEGV|SIGABRT|SIGSYS|SIGBUS"),
    "graphics_error": re.compile(
        r"(libEGL_vita|hwcomposer|gralloc|GL_OUT_OF_MEMORY|EGL_BAD_).*(error|fail|ERR|WRN)",
        re.IGNORECASE,
    ),
    "media_error": re.compile(
        r"(ACodec|OMX|audio_hw_vita|MediaPlayer).*(error|fail|Unable to instantiate|err 0x)",
        re.IGNORECASE,
    ),
}

DMESG_BUG_PATTERNS = [
    ("bug", re.compile(r"\bBUG:", re.IGNORECASE)),
    ("warning", re.compile(r"\bWARNING:\s+CPU:", re.IGNORECASE)),
    ("oops", re.compile(r"\bOops\b")),
    ("oom", re.compile(r"Out of memory", re.IGNORECASE)),
    ("io_error", re.compile(r"I/O error", re.IGNORECASE)),
    ("mmc_error", re.compile(r"mmc\d+.*error", re.IGNORECASE)),
    ("mwifiex_error", re.compile(r"mwifiex.*(error|fail|timeout)", re.IGNORECASE)),
    ("vita_drm_error", re.compile(r"vita[-_]drm.*(error|fail|timeout)", re.IGNORECASE)),
]


def find_adb() -> str:
    host_adb = ROOT_DIR / "sources" / "lineage" / "out" / "host" / "linux-x86" / "bin" / "adb"
    if host_adb.is_file() and os.access(host_adb, os.X_OK):
        return str(host_adb)
    found = shutil.which("adb")
    if found:
        return found
    raise RuntimeError("adb not found (checked lineage host bin and PATH)")


class AdbClient:
    def __init__(self, adb_bin: str, serial: str):
        self.adb = adb_bin
        self.serial = serial

    def reconnect(self) -> None:
        if ":" in self.serial:
            try:
                subprocess.run(
                    [self.adb, "connect", self.serial],
                    capture_output=True,
                    text=True,
                    timeout=15,
                    check=False,
                )
            except subprocess.TimeoutExpired:
                pass
            time.sleep(1.0)

    def cmd(self, *args: str, timeout: int = 30) -> subprocess.CompletedProcess:
        return subprocess.run(
            [self.adb, "-s", self.serial, *args],
            capture_output=True,
            text=True,
            timeout=timeout,
            check=False,
        )

    def safe_shell(self, command: str, timeout: int = 30) -> str:
        try:
            return self.shell(command, timeout=timeout)
        except subprocess.TimeoutExpired:
            return ""

    def shell(self, command: str, timeout: int = 30) -> str:
        proc = self.cmd("shell", command, timeout=timeout)
        return (proc.stdout or "").replace("\r\n", "\n").strip()

    def shell_bytes(self, command: str, timeout: int = 30) -> bytes:
        proc = subprocess.run(
            [self.adb, "-s", self.serial, "exec-out", command],
            capture_output=True,
            timeout=timeout,
            check=False,
        )
        return proc.stdout or b""


def connect_adb(adb_bin: str, target: str | None) -> AdbClient:
    if target:
        if ":" not in target:
            target = f"{target}:5555"
        print(f"Connecting to {target}...")
        subprocess.run([adb_bin, "connect", target], check=False)
        serial = target
    else:
        proc = subprocess.run([adb_bin, "devices"], capture_output=True, text=True, check=False)
        devices = []
        for line in proc.stdout.splitlines()[1:]:
            parts = line.split()
            if len(parts) >= 2 and parts[1] == "device":
                devices.append(parts[0])
        if not devices:
            raise RuntimeError("No ADB device connected. Pass the Vita IP (e.g. 192.168.0.123).")
        if len(devices) > 1:
            raise RuntimeError(f"Multiple ADB devices connected ({devices}). Specify one IP/serial.")
        serial = devices[0]

    client = AdbClient(adb_bin, serial)
    client.cmd("wait-for-device", timeout=30)
    return client


def parse_gfxinfo(text: str) -> dict:
    res = {
        "total_frames": None,
        "janky_frames": None,
        "janky_pct": None,
        "p50_ms": None,
        "p90_ms": None,
        "p95_ms": None,
        "p99_ms": None,
    }
    m = re.search(r"Total frames rendered:\s*(\d+)", text)
    if m:
        res["total_frames"] = int(m.group(1))
    m = re.search(r"Janky frames:\s*(\d+)\s*\(([\d.]+)%\)", text)
    if m:
        res["janky_frames"] = int(m.group(1))
        res["janky_pct"] = float(m.group(2))
    for pct, key in ((50, "p50_ms"), (90, "p90_ms"), (95, "p95_ms"), (99, "p99_ms")):
        m = re.search(rf"{pct}th percentile:\s*(\d+)ms", text)
        if m:
            res[key] = int(m.group(1))
    return res


def parse_meminfo_pss(text: str) -> int | None:
    m = re.search(r"TOTAL PSS:\s*(\d+)", text)
    if m:
        return int(m.group(1))
    m = re.search(r"^\s*TOTAL\s+(\d+)", text, re.MULTILINE)
    if m:
        return int(m.group(1))
    return None


def read_cpu_stat(client: AdbClient) -> tuple[int, int] | None:
    out = client.shell("head -n 1 /proc/stat")
    parts = out.split()
    if len(parts) < 5 or parts[0] != "cpu":
        return None
    nums = [int(x) for x in parts[1:]]
    idle = nums[3] + (nums[4] if len(nums) > 4 else 0)
    total = sum(nums)
    return idle, total


def collect_telemetry(client: AdbClient) -> dict:
    info = {}
    info["kernel"] = client.shell("uname -a")
    info["android_fingerprint"] = client.shell("getprop ro.build.fingerprint")
    info["android_version"] = client.shell("getprop ro.build.version.release")
    info["android_sdk"] = client.shell("getprop ro.build.version.sdk")
    info["abi"] = client.shell("getprop ro.product.cpu.abi")
    info["low_ram"] = client.shell("getprop ro.config.low_ram")
    info["display_size"] = client.shell("wm size")
    info["display_density"] = client.shell("wm density")

    info["cpufreq"] = {
        "governor": client.shell("cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null"),
        "cur_freq_khz": client.shell("cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null"),
        "max_freq_khz": client.shell("cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq 2>/dev/null"),
        "avail_freqs_khz": client.shell("cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_available_frequencies 2>/dev/null"),
    }

    meminfo = client.shell("cat /proc/meminfo")
    mem_map = {}
    for line in meminfo.splitlines():
        m = re.match(r"^(\w+):\s*(\d+)", line)
        if m and m.group(1) in ("MemTotal", "MemFree", "MemAvailable", "SwapTotal", "SwapFree", "Cached"):
            mem_map[m.group(1)] = int(m.group(2))
    info["memory_kb"] = mem_map
    info["zram_mm_stat"] = client.shell("cat /sys/block/zram0/mm_stat 2>/dev/null")

    info["battery"] = {
        "capacity_pct": client.shell("cat /sys/class/power_supply/vita-battery/capacity 2>/dev/null"),
        "voltage_uv": client.shell("cat /sys/class/power_supply/vita-battery/voltage_now 2>/dev/null"),
        "temp_tenths_c": client.shell("cat /sys/class/power_supply/vita-battery/temp 2>/dev/null"),
        "status": client.shell("cat /sys/class/power_supply/vita-battery/status 2>/dev/null"),
    }
    info["read_ahead_kb"] = client.shell(
        "for f in /sys/block/mmcblk*/queue/read_ahead_kb; do [ -f \"$f\" ] && echo \"$f=$(cat $f)\"; done"
    )
    info["gpu_dmesg"] = client.shell(
        "dmesg | grep -E 'vita[-_]drm|SGX543|PTLA_BLIT|zero-copy|gpu.*clock|XBAR' | tail -n 10"
    )
    return info


def run_microbenchmarks(client: AdbClient) -> dict:
    res = {}

    # Idle CPU% over 2 seconds
    s1 = read_cpu_stat(client)
    time.sleep(2.0)
    s2 = read_cpu_stat(client)
    if s1 and s2 and s2[1] > s1[1]:
        d_idle = s2[0] - s1[0]
        d_total = s2[1] - s1[1]
        res["idle_cpu_busy_pct"] = round(100.0 * (1.0 - (d_idle / d_total)), 2)
    else:
        res["idle_cpu_busy_pct"] = None

    # CPU SHA-256 throughput (32 MB)
    t0 = time.monotonic()
    client.shell("dd if=/dev/zero bs=1M count=32 2>/dev/null | sha256sum", timeout=90)
    dt = time.monotonic() - t0
    res["cpu_sha256_mb_s"] = round(32.0 / dt, 2) if dt > 0 else None

    # Storage sequential write (32 MB, fsync)
    tmp_file = "/data/local/tmp/aov_bench.bin"
    t0 = time.monotonic()
    client.shell(f"dd if=/dev/zero of={tmp_file} bs=1M count=32 conv=fsync 2>&1", timeout=120)
    dt = time.monotonic() - t0
    res["storage_write_mb_s"] = round(32.0 / dt, 2) if dt > 0 else None

    # Storage sequential read (32 MB)
    t0 = time.monotonic()
    client.shell(f"dd if={tmp_file} of=/dev/null bs=1M count=32 2>&1", timeout=90)
    dt = time.monotonic() - t0
    res["storage_read_mb_s"] = round(32.0 / dt, 2) if dt > 0 else None
    client.shell(f"rm -f {tmp_file}")

    # SquashFS /system read throughput
    t0 = time.monotonic()
    bytes_out = client.shell("tar cf - /system/framework 2>/dev/null | wc -c", timeout=90)
    dt = time.monotonic() - t0
    m = re.search(r"(\d+)", bytes_out)
    if m and dt > 0:
        mb = int(m.group(1)) / (1024 * 1024)
        res["system_squashfs_read_mb_s"] = round(mb / dt, 2)
    else:
        res["system_squashfs_read_mb_s"] = None

    return res


def detect_launcher_pkg(client: AdbClient) -> str:
    out = client.shell("cmd package resolve-activity --brief -c android.intent.category.HOME -a android.intent.action.MAIN")
    for line in out.splitlines():
        if "/" in line and not line.startswith("priority"):
            return line.split("/")[0].strip()
    return "com.android.launcher3"


def bench_system_ui(client: AdbClient, launcher_pkg: str) -> dict:
    client.shell("input keyevent KEYCODE_WAKEUP")
    client.shell("input keyevent KEYCODE_HOME")
    time.sleep(1.0)

    client.shell("dumpsys gfxinfo com.android.systemui reset")
    client.shell(f"dumpsys gfxinfo {launcher_pkg} reset")

    # Shade pull down/up and launcher page swipe
    client.shell("input swipe 480 10 480 420 260")
    time.sleep(0.8)
    client.shell("input swipe 480 420 480 10 260")
    time.sleep(0.8)
    client.shell("input swipe 760 280 200 280 260")
    time.sleep(0.6)
    client.shell("input swipe 200 280 760 280 260")
    time.sleep(0.8)

    sysui_gfx = parse_gfxinfo(client.shell("dumpsys gfxinfo com.android.systemui"))
    sysui_gfx["pss_kb"] = parse_meminfo_pss(client.shell("dumpsys meminfo com.android.systemui"))
    launcher_gfx = parse_gfxinfo(client.shell(f"dumpsys gfxinfo {launcher_pkg}"))
    launcher_gfx["pss_kb"] = parse_meminfo_pss(client.shell(f"dumpsys meminfo {launcher_pkg}"))
    return {
        "systemui": sysui_gfx,
        "launcher_pkg": launcher_pkg,
        "launcher": launcher_gfx,
    }


def scan_logcat_bugs(log_text: str) -> dict:
    counts = {}
    samples = {}
    for key, pat in LOGCAT_BUG_PATTERNS.items():
        hits = [line.strip() for line in log_text.splitlines() if pat.search(line)]
        counts[key] = len(hits)
        if hits:
            samples[key] = hits[:3]
    avc_hits = len(re.findall(r"avc:\s*denied", log_text))
    counts["avc_denied"] = avc_hits
    return {"counts": counts, "samples": samples}


def bench_app(client: AdbClient, app: dict, out_dir: Path, take_screenshots: bool) -> dict:
    pkg = app["package"]
    act = app.get("launch_activity", "")
    print(f"  [APP] {app['name']} ({pkg})...")

    client.safe_shell(f"am force-stop {pkg}", timeout=15)
    try:
        client.cmd("logcat", "-c", timeout=15)
    except subprocess.TimeoutExpired:
        pass
    client.safe_shell(f"dumpsys gfxinfo {pkg} reset", timeout=15)
    time.sleep(0.4)

    launch_timed_out = False
    start_out = ""
    try:
        if act:
            comp = act if "/" in act else f"{pkg}/{act}"
            start_out = client.shell(f"am start -W -n {comp}", timeout=45)
        else:
            start_out = client.shell(f"monkey -p {pkg} -c android.intent.category.LAUNCHER 1", timeout=45)
    except subprocess.TimeoutExpired:
        launch_timed_out = True
        print(f"    [WARN] Launch timed out for {pkg}; attempting reconnect and collecting logs...")
        client.reconnect()

    total_time = None
    wait_time = None
    m = re.search(r"TotalTime:\s*(\d+)", start_out)
    if m:
        total_time = int(m.group(1))
    m = re.search(r"WaitTime:\s*(\d+)", start_out)
    if m:
        wait_time = int(m.group(1))

    time.sleep(3.5)
    # Basic interaction sweep
    client.safe_shell("input swipe 480 420 480 140 250", timeout=15)
    time.sleep(0.5)
    client.safe_shell("input swipe 480 140 480 420 250", timeout=15)
    time.sleep(0.5)
    client.safe_shell("input keyevent KEYCODE_DPAD_DOWN", timeout=15)
    time.sleep(1.0)

    pid = client.safe_shell(f"pidof {pkg}", timeout=15)
    alive = bool(pid.strip())

    gfx = parse_gfxinfo(client.safe_shell(f"dumpsys gfxinfo {pkg}", timeout=20))
    pss_kb = parse_meminfo_pss(client.safe_shell(f"dumpsys meminfo {pkg}", timeout=20))

    if take_screenshots:
        shot_dir = out_dir / "screenshots"
        shot_dir.mkdir(exist_ok=True)
        try:
            png = client.shell_bytes("screencap -p", timeout=20)
            if png.startswith(b"\x89PNG"):
                (shot_dir / f"{app['id']}.png").write_bytes(png)
        except subprocess.TimeoutExpired:
            print(f"    [WARN] screencap timed out for {pkg}")

    log_text = ""
    try:
        log_proc = client.cmd("logcat", "-d", "-v", "time", timeout=30)
        log_text = (log_proc.stdout or "").replace("\r\n", "\n")
    except subprocess.TimeoutExpired:
        print(f"    [WARN] logcat dump timed out for {pkg}")
    logs_dir = out_dir / "logs"
    logs_dir.mkdir(exist_ok=True)
    (logs_dir / f"{pkg}.log").write_text(log_text, encoding="utf-8", errors="replace")

    bugs = scan_logcat_bugs(log_text)

    client.safe_shell("input keyevent KEYCODE_HOME", timeout=15)
    client.safe_shell(f"am force-stop {pkg}", timeout=15)
    time.sleep(0.4)

    return {
        "id": app["id"],
        "name": app["name"],
        "package": pkg,
        "alive_after_test": alive,
        "launch_total_ms": total_time,
        "launch_wait_ms": wait_time,
        "launch_timed_out": launch_timed_out,
        "pss_kb": pss_kb,
        "gfx": gfx,
        "bugs": bugs,
    }


def scan_dmesg(client: AdbClient, out_dir: Path) -> dict:
    dmesg_text = client.shell("dmesg", timeout=30)
    (out_dir / "dmesg.log").write_text(dmesg_text, encoding="utf-8", errors="replace")
    findings = {}
    for key, pat in DMESG_BUG_PATTERNS:
        hits = [line.strip() for line in dmesg_text.splitlines() if pat.search(line)]
        if hits:
            findings[key] = {"count": len(hits), "samples": hits[:5]}
    return findings


def fmt_val(val, suffix: str = "") -> str:
    if val is None or val == "":
        return "n/a"
    return f"{val}{suffix}"


def write_comparison(lines: list[str], curr: dict, prev: dict) -> None:
    lines.append("")
    lines.append("## Comparison vs Baseline")
    lines.append("")
    lines.append("| Metric | Baseline | Current | Delta |")
    lines.append("| :--- | :--- | :--- | :--- |")

    def row(label: str, old_v, new_v, unit: str = "", lower_is_better: bool = False):
        if old_v is None or new_v is None:
            return
        delta = new_v - old_v
        sign = "+" if delta > 0 else ""
        note = ""
        if delta != 0:
            good = (delta < 0) if lower_is_better else (delta > 0)
            note = " (better)" if good else " (worse)"
        lines.append(f"| {label} | {old_v}{unit} | {new_v}{unit} | {sign}{delta:.2f}{unit}{note} |")

    cm = curr.get("microbenchmarks", {})
    pm = prev.get("microbenchmarks", {})
    row("CPU SHA-256", pm.get("cpu_sha256_mb_s"), cm.get("cpu_sha256_mb_s"), " MB/s")
    row("Storage Write", pm.get("storage_write_mb_s"), cm.get("storage_write_mb_s"), " MB/s")
    row("Storage Read", pm.get("storage_read_mb_s"), cm.get("storage_read_mb_s"), " MB/s")
    row("SquashFS Read", pm.get("system_squashfs_read_mb_s"), cm.get("system_squashfs_read_mb_s"), " MB/s")

    cui = curr.get("system_ui", {})
    pui = prev.get("system_ui", {})
    row("SystemUI p50", pui.get("systemui", {}).get("p50_ms"), cui.get("systemui", {}).get("p50_ms"), " ms", True)
    row("SystemUI p90", pui.get("systemui", {}).get("p90_ms"), cui.get("systemui", {}).get("p90_ms"), " ms", True)
    row("Launcher p50", pui.get("launcher", {}).get("p50_ms"), cui.get("launcher", {}).get("p50_ms"), " ms", True)
    row("Launcher p90", pui.get("launcher", {}).get("p90_ms"), cui.get("launcher", {}).get("p90_ms"), " ms", True)

    prev_apps = {a["package"]: a for a in prev.get("apps", [])}
    for app in curr.get("apps", []):
        old = prev_apps.get(app["package"])
        if old:
            row(f"{app['name']} Launch", old.get("launch_total_ms"), app.get("launch_total_ms"), " ms", True)
            row(f"{app['name']} p50", old.get("gfx", {}).get("p50_ms"), app.get("gfx", {}).get("p50_ms"), " ms", True)


def write_report(metrics: dict, out_dir: Path, compare_path: str | None) -> Path:
    t = metrics["telemetry"]
    mb = metrics["microbenchmarks"]
    ui = metrics["system_ui"]
    mem = t.get("memory_kb", {})
    batt = t.get("battery", {})

    lines = [
        "# AndroidOnVita Automated Benchmark Report",
        "",
        f"- **Timestamp:** `{metrics['timestamp']}`",
        f"- **Device:** `{metrics['serial']}` (`{t.get('abi', '')}`, SDK `{t.get('android_sdk', '')}`)",
        f"- **Kernel:** `{t.get('kernel', '')}`",
        f"- **CPUFreq:** `{t['cpufreq'].get('governor', '')}` | cur `{t['cpufreq'].get('cur_freq_khz', '')}` kHz | max `{t['cpufreq'].get('max_freq_khz', '')}` kHz",
        f"- **Memory:** MemTotal `{mem.get('MemTotal', 'n/a')} KB`, MemAvailable `{mem.get('MemAvailable', 'n/a')} KB`, SwapTotal `{mem.get('SwapTotal', 'n/a')} KB`, SwapFree `{mem.get('SwapFree', 'n/a')} KB`",
        f"- **Battery:** `{batt.get('capacity_pct', 'n/a')}%`, `{batt.get('voltage_uv', 'n/a')} uV`, temp `{batt.get('temp_tenths_c', 'n/a')}`, `{batt.get('status', 'n/a')}`",
        "",
        "## Microbenchmarks",
        "",
        "| Benchmark | Result |",
        "| :--- | :--- |",
        f"| Idle CPU Busy | {fmt_val(mb.get('idle_cpu_busy_pct'), '%')} |",
        f"| CPU SHA-256 (32 MB) | {fmt_val(mb.get('cpu_sha256_mb_s'), ' MB/s')} |",
        f"| Storage Write (32 MB fsync) | {fmt_val(mb.get('storage_write_mb_s'), ' MB/s')} |",
        f"| Storage Read (32 MB) | {fmt_val(mb.get('storage_read_mb_s'), ' MB/s')} |",
        f"| `/system` SquashFS Read | {fmt_val(mb.get('system_squashfs_read_mb_s'), ' MB/s')} |",
        "",
        "## SystemUI & Launcher Frame Times",
        "",
        "| Component | Frames | Jank | p50 | p90 | p95 | p99 | PSS (KB) |",
        "| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |",
    ]

    for label, d in (("SystemUI", ui["systemui"]), (ui["launcher_pkg"], ui["launcher"])):
        lines.append(
            f"| {label} | {fmt_val(d.get('total_frames'))} | {fmt_val(d.get('janky_pct'), '%')} | "
            f"{fmt_val(d.get('p50_ms'), ' ms')} | {fmt_val(d.get('p90_ms'), ' ms')} | "
            f"{fmt_val(d.get('p95_ms'), ' ms')} | {fmt_val(d.get('p99_ms'), ' ms')} | "
            f"{fmt_val(d.get('pss_kb'))} |"
        )

    if metrics["apps"]:
        lines.extend([
            "",
            "## App Launch, Frame Times & Bug Scan",
            "",
            "| App | Alive | Launch (Total) | p50 | p90 | Jank | PSS (KB) | Bugs (Fatal/ANR/Native/GFX/Media/AVC) |",
            "| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |",
        ])
        for a in metrics["apps"]:
            g = a["gfx"]
            c = a["bugs"]["counts"]
            bug_str = (
                f"{c['fatal_exception']}/{c['anr']}/{c['native_crash']}/"
                f"{c['graphics_error']}/{c['media_error']}/{c['avc_denied']}"
            )
            launch_str = (
                "TIMEOUT"
                if a.get("launch_timed_out") and a.get("launch_total_ms") is None
                else fmt_val(a.get("launch_total_ms"), " ms")
            )
            lines.append(
                f"| {a['name']} | {'yes' if a['alive_after_test'] else 'NO'} | "
                f"{launch_str} | {fmt_val(g.get('p50_ms'), ' ms')} | "
                f"{fmt_val(g.get('p90_ms'), ' ms')} | {fmt_val(g.get('janky_pct'), '%')} | "
                f"{fmt_val(a.get('pss_kb'))} | {bug_str} |"
            )

    if metrics["dmesg_findings"]:
        lines.extend(["", "## Kernel (`dmesg`) Findings", ""])
        for key, data in metrics["dmesg_findings"].items():
            lines.append(f"- **{key}** ({data['count']}): `{data['samples'][0]}`")
    else:
        lines.extend(["", "## Kernel (`dmesg`) Findings", "", "- No matching kernel error patterns detected."])

    if compare_path:
        prev = json.loads(Path(compare_path).read_text(encoding="utf-8"))
        write_comparison(lines, metrics, prev)

    report_path = out_dir / "report.md"
    report_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return report_path


def main() -> int:
    parser = argparse.ArgumentParser(description="Run AndroidOnVita automated benchmarks and bug scan.")
    parser.add_argument("target", nargs="?", help="Optional Vita IP[:port] (defaults to single connected ADB device).")
    parser.add_argument("--screenshots", action="store_true", help="Capture screencap PNG per app.")
    parser.add_argument("--skip-apps", action="store_true", help="Skip Phase 4 app launch/bug loop.")
    parser.add_argument("--compare", help="Compare against a previous metrics.json file.")
    parser.add_argument("--tag", default="", help="Optional label appended to output directory name.")
    args = parser.parse_args()

    adb_bin = find_adb()
    client = connect_adb(adb_bin, args.target)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    dir_name = f"{stamp}_{args.tag}" if args.tag else stamp
    out_dir = BENCH_ROOT / dir_name
    out_dir.mkdir(parents=True, exist_ok=True)

    print(f"=== AndroidOnVita Benchmark Run: {out_dir} ===")
    client.shell("svc power stayon true; input keyevent KEYCODE_WAKEUP")
    try:
        print("Phase 1: Collecting system telemetry...")
        telemetry = collect_telemetry(client)

        print("Phase 2: Running CPU and storage microbenchmarks...")
        microbenchmarks = run_microbenchmarks(client)

        print("Phase 3: Benchmarking SystemUI and Launcher...")
        launcher_pkg = detect_launcher_pkg(client)
        system_ui = bench_system_ui(client, launcher_pkg)

        app_results = []
        if not args.skip_apps:
            print("Phase 4: Running automated app launch and bug scan...")
            installed_raw = client.shell("pm list packages")
            installed = {line.replace("package:", "").strip() for line in installed_raw.splitlines() if line.strip()}

            candidates = list(BUILTIN_APPS)
            if MANIFEST_PATH.is_file():
                manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
                candidates.extend(manifest.get("apps", []))

            for app in candidates:
                if app["package"] in installed:
                    try:
                        app_results.append(bench_app(client, app, out_dir, args.screenshots))
                    except Exception as exc:
                        print(f"  [ERROR] {app['name']} ({app['package']}): {exc}")
                        app_results.append({
                            "id": app["id"],
                            "name": app["name"],
                            "package": app["package"],
                            "alive_after_test": False,
                            "launch_total_ms": None,
                            "launch_wait_ms": None,
                            "launch_timed_out": True,
                            "pss_kb": None,
                            "gfx": {},
                            "bugs": scan_logcat_bugs(""),
                            "error": str(exc),
                        })
                else:
                    print(f"  [SKIP] {app['name']} ({app['package']}) not installed")

        print("Phase 5: Scanning dmesg and writing report...")
        try:
            dmesg_findings = scan_dmesg(client, out_dir)
        except Exception as exc:
            print(f"  [WARN] dmesg scan failed: {exc}")
            dmesg_findings = {}
    finally:
        try:
            client.safe_shell("svc power stayon false", timeout=10)
        except Exception:
            pass

    metrics = {
        "timestamp": stamp,
        "serial": client.serial,
        "telemetry": telemetry,
        "microbenchmarks": microbenchmarks,
        "system_ui": system_ui,
        "apps": app_results,
        "dmesg_findings": dmesg_findings,
    }

    metrics_path = out_dir / "metrics.json"
    metrics_path.write_text(json.dumps(metrics, indent=2) + "\n", encoding="utf-8")
    report_path = write_report(metrics, out_dir, args.compare)

    print("")
    print(f"=== Benchmark Complete ===")
    print(f"  Metrics: {metrics_path}")
    print(f"  Report:  {report_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
