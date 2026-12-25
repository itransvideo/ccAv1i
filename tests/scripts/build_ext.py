#!/usr/bin/env python3
"""Incremental external Xcode build for ccAv1i on develop (zero writes inside repo).

Uses -scheme ccAv1i with -derivedDataPath, SYMROOT, OBJROOT, DSTROOT outside repo.
Prints JSON with binary path; exits non-zero on build failure.
"""

import argparse
import json
import subprocess
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--repo", default=str(Path(__file__).resolve().parents[2]))
    ap.add_argument("--build-dir", default="/Users/wangkai/Documents/work/Project_ccAv1/ref_upstream/iter_build")
    args = ap.parse_args()

    bdir = Path(args.build_dir).resolve()
    bdir.mkdir(parents=True, exist_ok=True)
    cmd = [
        "xcodebuild",
        "-project", str(Path(args.repo).resolve() / "ccAv1i.xcodeproj"),
        "-scheme", "ccAv1i",
        "-configuration", args.config,
        "-derivedDataPath", str(bdir / "dd"),
        f"SYMROOT={bdir / 'sym'}",
        f"OBJROOT={bdir / 'obj'}",
        f"DSTROOT={bdir / 'dst'}",
        "build",
    ]
    r = subprocess.run(cmd, cwd=str(bdir), capture_output=True, text=True, timeout=600)
    out_log = bdir / "last_xcodebuild.log"
    out_log.write_text((r.stdout or "") + "\n" + (r.stderr or ""), encoding="utf-8")
    binary = bdir / "sym" / args.config / "ccAv1i"
    ok = r.returncode == 0 and binary.is_file()
    res = {"ok": ok, "rc": r.returncode, "binary": str(binary) if binary.is_file() else None,
           "log": str(out_log)}
    print(json.dumps(res))
    if not ok:
        tail = ((r.stdout or "") + (r.stderr or "")).splitlines()[-20:]
        for line in tail:
            print(line)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
