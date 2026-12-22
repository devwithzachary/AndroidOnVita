#!/usr/bin/env python3
"""Download and verify the 10-app Android 8.1 (API 27, armeabi-v7a) test pack."""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import zipfile
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT_DIR / "output" / "test-apps"
MANIFEST_PATH = OUT_DIR / "manifest.json"
MAX_SDK = 27
USER_AGENT = "AndroidOnVita-TestPack/1.0 (+https://github.com/devwithzachary/AndroidOnVita)"

APPS = [
    {
        "id": "freebloks3d",
        "name": "Freebloks 3D",
        "category": "3d_gpu",
        "notes": "SGX543 GLES 2.0 3D rendering, lighting, depth buffer, touch camera",
        "sources": [
            {"type": "fdroid", "package": "de.saschahlusiak.freebloks"},
        ],
    },
    {
        "id": "shattered_pixel_dungeon",
        "name": "Shattered Pixel Dungeon",
        "category": "2d_gpu",
        "notes": "GLES 2.0 2D sprites/tilemaps, alpha blend, audio, touch",
        "sources": [
            {"type": "github", "repo": "00-Evan/shattered-pixel-dungeon", "pattern": r".*\.apk$"},
            {"type": "fdroid", "package": "com.shatteredpixel.shatteredpixeldungeon"},
        ],
    },
    {
        "id": "retroarch",
        "name": "RetroArch 32-bit",
        "category": "gamepad_emulation",
        "notes": "D-Pad/face/dual-stick gamepad, 60 FPS frame pacing, audio latency, SD I/O",
        "sources": [
            {"type": "libretro"},
        ],
    },
    {
        "id": "vlc",
        "name": "VLC for Android",
        "category": "local_media",
        "notes": "WM1803E speakers + 3.5mm jack + HDMI audio, Volume keys, local media & OMX",
        "sources": [
            {"type": "fdroid", "package": "org.videolan.vlc"},
            {"type": "videolan"},
        ],
    },
    {
        "id": "newpipe",
        "name": "NewPipe",
        "category": "streaming_media",
        "notes": "Wi-Fi streaming, HTTPS/TLS, online video/audio decode, background playback",
        "sources": [
            {"type": "github", "repo": "TeamNewPipe/NewPipe", "pattern": r"NewPipe.*\.apk$"},
            {"type": "fdroid", "package": "org.schabi.newpipe"},
        ],
    },
    {
        "id": "moonlight",
        "name": "Moonlight",
        "category": "wifi_streaming",
        "notes": "Low-latency UDP Wi-Fi streaming, dual-stick/trigger gamepad mapping",
        "sources": [
            {"type": "github", "repo": "moonlight-stream/moonlight-android", "pattern": r"app-nonRoot-release\.apk$|.*\.apk$"},
            {"type": "fdroid", "package": "com.limelight"},
        ],
    },
    {
        "id": "browser",
        "name": "Fennec F-Droid",
        "category": "web_browser",
        "notes": "JS/DOM CPU load, 512 MB RAM + zRAM/MGLRU, HWUI scrolling, modern TLS",
        "sources": [
            {"type": "fdroid", "package": "org.mozilla.fennec_fdroid"},
            {"type": "fdroid", "package": "de.baumann.browser"},
            {"type": "fdroid", "package": "acr.browser.lightning"},
        ],
    },
    {
        "id": "termux",
        "name": "Termux",
        "category": "cli_bench",
        "notes": "Raw CPU/RAM/SD/Wi-Fi benchmarks via sysbench, fio, iperf3, dd",
        "sources": [
            {"type": "github", "repo": "termux/termux-app", "pattern": r"termux-app_.*armeabi-v7a\.apk$"},
            {"type": "fdroid", "package": "com.termux"},
        ],
    },
    {
        "id": "cpuinfo",
        "name": "CPU Info",
        "category": "hw_telemetry",
        "notes": "CPUFreq clocks, per-core load, Syscon battery/thermal, GLES 2.0 info, sensors",
        "sources": [
            {"type": "fdroid", "package": "com.kgurgul.cpuinfo"},
            {"type": "github", "repo": "kamgurgul/cpu-info", "pattern": r".*\.apk$"},
        ],
    },
    {
        "id": "multitouch",
        "name": "Key Mapper (Input Tester)",
        "category": "input_buttons",
        "notes": "Physical button/keycode testing (D-Pad, face, L/R, PS, Volume +/-) and input diagnostics",
        "sources": [
            {"type": "fdroid", "package": "io.github.sds100.keymapper"},
            {"type": "github", "repo": "keymapperorg/KeyMapper", "pattern": r".*\.apk$"},
        ],
    },
]


def find_aapt() -> str:
    host_aapt = ROOT_DIR / "sources" / "lineage" / "out" / "host" / "linux-x86" / "bin" / "aapt"
    if host_aapt.is_file() and os.access(host_aapt, os.X_OK):
        return str(host_aapt)
    found = shutil.which("aapt")
    if found:
        return found
    raise RuntimeError("aapt not found (checked lineage host bin and PATH)")


def http_get(url: str, timeout: int = 30) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def http_get_json(url: str, timeout: int = 30):
    return json.loads(http_get(url, timeout=timeout).decode("utf-8"))


def download_file(url: str, dst: Path, timeout: int = 120) -> None:
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=timeout) as resp, open(dst, "wb") as fh:
        while True:
            chunk = resp.read(1024 * 256)
            if not chunk:
                break
            fh.write(chunk)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        while True:
            chunk = fh.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def inspect_apk(apk_path: Path, aapt_bin: str) -> dict:
    if not zipfile.is_zipfile(apk_path):
        raise ValueError("not a valid zip/apk archive")

    with zipfile.ZipFile(apk_path, "r") as zf:
        zip_abis = set()
        for name in zf.namelist():
            if name.startswith("lib/"):
                parts = name.split("/")
                if len(parts) >= 3 and parts[1]:
                    zip_abis.add(parts[1])

    proc = subprocess.run(
        [aapt_bin, "dump", "badging", str(apk_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise ValueError(f"aapt failed: {proc.stderr.strip() or proc.stdout.strip()}")

    out = proc.stdout
    pkg_m = re.search(r"package:\s+name='([^']+)'\s+versionCode='([^']*)'\s+versionName='([^']*)'", out)
    if not pkg_m:
        raise ValueError("could not parse package metadata from aapt output")
    package_name = pkg_m.group(1)
    version_code = pkg_m.group(2)
    version_name = pkg_m.group(3)

    label_m = re.search(r"application-label:'([^']+)'", out)
    label = label_m.group(1) if label_m else package_name

    sdk_m = re.search(r"sdkVersion:'(\d+)'", out)
    min_sdk = int(sdk_m.group(1)) if sdk_m else 1

    act_m = re.search(r"launchable-activity:\s+name='([^']+)'", out)
    launch_activity = act_m.group(1) if act_m else ""

    native_m = re.search(r"native-code:\s*(.+)", out)
    aapt_abis = set(re.findall(r"'([^']+)'", native_m.group(1))) if native_m else set()
    abis = sorted(aapt_abis | zip_abis)

    return {
        "package": package_name,
        "label": label,
        "version_name": version_name,
        "version_code": version_code,
        "min_sdk": min_sdk,
        "launch_activity": launch_activity,
        "abis": abis,
    }


def is_compatible(meta: dict) -> tuple[bool, str]:
    if meta["min_sdk"] > MAX_SDK:
        return False, f"minSdk {meta['min_sdk']} > {MAX_SDK}"
    abis = meta["abis"]
    if abis and "armeabi-v7a" not in abis:
        return False, f"incompatible ABIs {abis} (no armeabi-v7a)"
    return True, "ok"


def candidate_urls_fdroid(package: str) -> list[str]:
    api_url = f"https://f-droid.org/api/v1/packages/{package}"
    data = http_get_json(api_url)
    pkgs = data.get("packages", [])
    pkgs.sort(key=lambda p: p.get("versionCode", 0), reverse=True)
    urls = []
    for p in pkgs[:18]:
        vc = p.get("versionCode")
        if vc is not None:
            urls.append(f"https://f-droid.org/repo/{package}_{vc}.apk")
    return urls


def candidate_urls_github(repo: str, pattern: str) -> list[str]:
    api_url = f"https://api.github.com/repos/{repo}/releases?per_page=10"
    releases = http_get_json(api_url)
    regex = re.compile(pattern, re.IGNORECASE)
    urls = []
    for rel in releases:
        if rel.get("draft") or rel.get("prerelease"):
            continue
        assets = rel.get("assets", [])
        # Prefer explicit armeabi-v7a / nonRoot / release assets first
        matched = [a for a in assets if regex.search(a.get("name", "")) and a.get("name", "").endswith(".apk")]
        matched.sort(key=lambda a: (
            0 if "armeabi-v7a" in a["name"].lower() else (1 if "universal" in a["name"].lower() else 2),
            0 if "nonroot" in a["name"].lower() else 1,
            a["name"].lower(),
        ))
        for a in matched:
            name_low = a["name"].lower()
            if any(bad in name_low for bad in ("arm64-v8a", "x86_64", "x86.apk", "x86_")):
                if "armeabi-v7a" not in name_low and "universal" not in name_low:
                    continue
            urls.append(a["browser_download_url"])
    return urls[:10]


def candidate_urls_libretro() -> list[str]:
    urls = []
    try:
        html = http_get("https://buildbot.libretro.com/stable/").decode("utf-8", errors="ignore")
        versions = sorted(
            set(re.findall(r'href="(\d+\.\d+\.\d+)/"', html)),
            key=lambda v: tuple(int(x) for x in v.split(".")),
            reverse=True,
        )
        for v in versions[:5]:
            urls.append(f"https://buildbot.libretro.com/stable/{v}/android/RetroArch_ra32.apk")
    except Exception:
        pass
    for fallback in ("1.20.0", "1.19.1", "1.19.0"):
        u = f"https://buildbot.libretro.com/stable/{fallback}/android/RetroArch_ra32.apk"
        if u not in urls:
            urls.append(u)
    return urls


def candidate_urls_videolan() -> list[str]:
    urls = []
    try:
        html = http_get("https://get.videolan.org/vlc-android/").decode("utf-8", errors="ignore")
        versions = sorted(
            set(re.findall(r'href="(\d+\.\d+\.\d+)/"', html)),
            key=lambda v: tuple(int(x) for x in v.split(".")),
            reverse=True,
        )
        for v in versions[:5]:
            urls.append(f"https://get.videolan.org/vlc-android/{v}/VLC-Android-{v}-armeabi-v7a.apk")
    except Exception:
        pass
    for fallback in ("3.6.3", "3.6.0", "3.5.7"):
        u = f"https://get.videolan.org/vlc-android/{fallback}/VLC-Android-{fallback}-armeabi-v7a.apk"
        if u not in urls:
            urls.append(u)
    return urls


def get_source_candidates(src: dict) -> list[str]:
    stype = src["type"]
    if stype == "fdroid":
        return candidate_urls_fdroid(src["package"])
    if stype == "github":
        return candidate_urls_github(src["repo"], src["pattern"])
    if stype == "libretro":
        return candidate_urls_libretro()
    if stype == "videolan":
        return candidate_urls_videolan()
    raise ValueError(f"unknown source type: {stype}")


def fetch_app(app: dict, aapt_bin: str, force: bool, existing_entry: dict | None) -> dict:
    app_id = app["id"]
    apk_filename = f"{app_id}.apk"
    apk_path = OUT_DIR / apk_filename

    if not force and apk_path.is_file() and existing_entry:
        try:
            meta = inspect_apk(apk_path, aapt_bin)
            ok, _ = is_compatible(meta)
            if ok:
                print(f"[SKIP] {app['name']}: already verified ({meta['version_name']}, minSdk={meta['min_sdk']})")
                existing_entry["size_bytes"] = apk_path.stat().st_size
                existing_entry["sha256"] = sha256_file(apk_path)
                return existing_entry
        except Exception:
            pass

    print(f"[FETCH] {app['name']} ({app['category']})...")
    errors = []
    for src in app["sources"]:
        try:
            urls = get_source_candidates(src)
        except Exception as exc:
            errors.append(f"{src['type']}: {exc}")
            continue

        for url in urls:
            with tempfile.NamedTemporaryFile(dir=OUT_DIR, prefix=f".{app_id}_", suffix=".apk", delete=False) as tmp:
                tmp_path = Path(tmp.name)
            try:
                print(f"  trying {url}")
                download_file(url, tmp_path)
                meta = inspect_apk(tmp_path, aapt_bin)
                ok, reason = is_compatible(meta)
                if not ok:
                    print(f"  rejected: {reason}")
                    tmp_path.unlink(missing_ok=True)
                    errors.append(f"{url}: {reason}")
                    continue

                tmp_path.replace(apk_path)
                entry = {
                    "id": app_id,
                    "name": app["name"],
                    "category": app["category"],
                    "notes": app["notes"],
                    "apk_file": apk_filename,
                    "package": meta["package"],
                    "launch_activity": meta["launch_activity"],
                    "version_name": meta["version_name"],
                    "version_code": meta["version_code"],
                    "min_sdk": meta["min_sdk"],
                    "abis": meta["abis"] if meta["abis"] else ["universal"],
                    "size_bytes": apk_path.stat().st_size,
                    "sha256": sha256_file(apk_path),
                    "source_url": url,
                }
                mb = entry["size_bytes"] / (1024 * 1024)
                print(
                    f"[OK] {app['name']} -> {meta['package']} v{meta['version_name']} "
                    f"(minSdk={meta['min_sdk']}, abis={','.join(entry['abis'])}, {mb:.1f} MB)"
                )
                return entry
            except (urllib.error.URLError, urllib.error.HTTPError, ValueError, OSError) as exc:
                tmp_path.unlink(missing_ok=True)
                print(f"  error: {exc}")
                errors.append(f"{url}: {exc}")

    raise RuntimeError(f"failed to fetch compatible APK for {app['name']}: {errors[-3:]}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Download and verify AndroidOnVita 10-app test pack.")
    parser.add_argument("--force", action="store_true", help="Re-download all APKs even if already verified.")
    parser.add_argument("--only", action="append", help="Only fetch app(s) matching the given id(s).")
    args = parser.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    aapt_bin = find_aapt()
    print(f"Using aapt: {aapt_bin}")

    existing_map = {}
    if MANIFEST_PATH.is_file():
        try:
            old = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
            for item in old.get("apps", []):
                existing_map[item["id"]] = item
        except Exception:
            pass

    selected_ids = set(args.only) if args.only else None
    results = []
    failed = []

    for app in APPS:
        if selected_ids and app["id"] not in selected_ids:
            if app["id"] in existing_map:
                results.append(existing_map[app["id"]])
            continue
        try:
            entry = fetch_app(app, aapt_bin, args.force, existing_map.get(app["id"]))
            results.append(entry)
        except Exception as exc:
            print(f"[FAIL] {exc}", file=sys.stderr)
            failed.append(app["id"])

    manifest = {
        "max_sdk": MAX_SDK,
        "required_abi": "armeabi-v7a",
        "apps": results,
    }
    MANIFEST_PATH.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    print("")
    print(f"=== Test App Pack Summary: {len(results)}/{len(APPS) if not selected_ids else len(selected_ids)} ready ===")
    total_bytes = sum(a["size_bytes"] for a in results)
    for a in results:
        print(
            f"  - {a['id']:24s} {a['package']:38s} v{a['version_name']:<12s} "
            f"sdk>={a['min_sdk']:<2d} {','.join(a['abis']):<20s} {a['size_bytes'] / (1024 * 1024):5.1f} MB"
        )
    print(f"Total size: {total_bytes / (1024 * 1024):.1f} MB")
    print(f"Manifest: {MANIFEST_PATH}")

    if failed:
        print(f"Failed apps: {', '.join(failed)}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
