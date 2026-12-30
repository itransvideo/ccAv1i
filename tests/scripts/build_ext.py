#!/usr/bin/env python3
"""Xcode Release/Debug build wrapper for ccAv1i (standalone repository build).

Default output directory is <repo>/build/xcode (ignored by git); pass --build-dir
to place build products anywhere else. Passes SYMROOT / OBJROOT / DSTROOT /
-derivedDataPath explicitly, disables automatic Swift package resolution, and
enforces that the returned binary is fresh relative to source files. On failure
returns no binary path and exits 1, so callers never run a stale artifact.
"""

import argparse
import json
import subprocess
import time
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--repo", default=str(Path(__file__).resolve().parents[2]))
    ap.add_argument("--build-dir", default=None, help="build output dir (default: <repo>/build/xcode)")
    ap.add_argument("--archs", default="arm64", help="explicit ARCHS (default arm64 native)")
    args = ap.parse_args()

    repo = Path(args.repo).resolve()
    bdir = Path(args.build_dir).resolve() if args.build_dir else (repo / "build" / "xcode").resolve()
    if bdir == repo:
        raise SystemExit(f"build-dir cannot be the repo root itself: {bdir}")
    bdir.mkdir(parents=True, exist_ok=True)

    t0 = time.time()
    xcb = ["xcodebuild"]
    try:
        if subprocess.check_output(["sysctl", "-n", "hw.optional.arm64"], stderr=subprocess.DEVNULL).strip() == b"1":
            xcb = ["arch", "-arm64", "xcodebuild"]
    except Exception:
        pass
    cmd = xcb + [
        "-project", str(repo / "ccAv1i.xcodeproj"),
        "-scheme", "ccAv1i",
        "-disableAutomaticPackageResolution",
        "-configuration", args.config,
        "-derivedDataPath", str(bdir / "dd"),
        f"SYMROOT={bdir / 'sym'}",
        f"OBJROOT={bdir / 'obj'}",
        f"DSTROOT={bdir / 'dst'}",
        f"ARCHS={args.archs}",
        "CLANG_ENABLE_MODULES=NO",
        "build",
    ]
    r = subprocess.run(cmd, cwd=str(bdir), capture_output=True, text=True, timeout=600)
    out_log = bdir / "last_xcodebuild.log"
    out_log.write_text((r.stdout or "") + "\n" + (r.stderr or ""), encoding="utf-8")

    src_roots = ["ccAv1", "av1", "common", "aom", "aom_dsp", "aom_mem", "aom_ports", "aom_scale", "aom_util"]
    src_files = []
    for d in src_roots:
        sd = repo / d
        if sd.is_dir():
            src_files.extend(p for p in sd.rglob("*") if p.is_file() and p.suffix in (".c", ".h"))
    src_files.extend(p for p in repo.glob("*.c"))
    max_src_mtime = max((p.stat().st_mtime for p in src_files), default=0.0)

    expected = bdir / "sym" / args.config / "ccAv1i"
    alt = bdir / "dd" / "Build" / "Products" / args.config / "ccAv1i"
    chosen = None
    chosen_mtime = None
    for cand in (expected, alt):
        if cand.is_file():
            m = cand.stat().st_mtime
            if m >= max_src_mtime - 2.0:
                chosen = cand
                chosen_mtime = m
                break

    ok = (r.returncode == 0 and chosen is not None)
    res = {
        "ok": ok, "rc": r.returncode,
        "binary": str(chosen) if chosen else None,
        "expected_path": str(expected),
        "mtime": chosen_mtime,
        "source_max_mtime": max_src_mtime,
        "start_time": t0,
        "log": str(out_log),
    }
    print(json.dumps(res))
    if not ok:
        lines = ((r.stdout or "") + "\n" + (r.stderr or "")).splitlines()
        errs = [l for l in lines if "error:" in l]
        for line in (errs[-15:] or lines[-15:]):
            print(line)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
