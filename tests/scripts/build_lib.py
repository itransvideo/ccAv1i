#!/usr/bin/env python3
"""Build a static library libccav1i.a for embedding the ccAv1i encoder via ccav1i.h.

Runs the Release Xcode build (unless --no-build is passed) and archives all
encoder object files except the CLI entry point (cli.o). Pure stdlib.
"""

import argparse
import json
import subprocess
from pathlib import Path


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo", default=str(Path(__file__).resolve().parents[2]))
    ap.add_argument("--build-dir", default=None, help="Xcode build dir (default <repo>/build/xcode)")
    ap.add_argument("--out", default=None, help="output .a path (default <repo>/build/lib/libccav1i.a)")
    ap.add_argument("--no-build", action="store_true", help="skip running build_ext.py first")
    args = ap.parse_args()

    repo = Path(args.repo).resolve()
    bdir = Path(args.build_dir).resolve() if args.build_dir else (repo / "build" / "xcode").resolve()
    out_lib = Path(args.out).resolve() if args.out else (repo / "build" / "lib" / "libccav1i.a").resolve()
    out_lib.parent.mkdir(parents=True, exist_ok=True)

    if not args.no_build:
        build_cmd = ["arch", "-arm64", "/usr/bin/python3", str(repo / "tests/scripts/build_ext.py"), "--config", "Release"]
        if args.build_dir is not None:
            build_cmd += ["--build-dir", str(bdir)]
        r = subprocess.run(build_cmd, capture_output=True, text=True, timeout=600)
        try:
            js = json.loads(r.stdout.strip().splitlines()[0])
        except Exception:
            print(r.stdout)
            print(r.stderr)
            return 1
        if not js.get("ok"):
            print("Release build failed:", js.get("log"))
            return 1

    obj_dir = bdir / "obj/ccAv1i.build/Release/ccAv1i.build/Objects-normal/arm64"
    objs = sorted(o for o in obj_dir.glob("*.o") if o.name != "cli.o")
    if not objs:
        print(f"No object files found in {obj_dir}")
        return 1

    if out_lib.exists():
        out_lib.unlink()
    ar = ["ar", "rcs", str(out_lib)] + [str(o) for o in objs]
    ra = subprocess.run(ar, capture_output=True, text=True, timeout=120)
    if ra.returncode != 0:
        print("ar failed:", ra.stderr)
        return 1

    print(json.dumps({"ok": True, "lib": str(out_lib), "objects": len(objs), "size": out_lib.stat().st_size, "link_flags": "-Wl,-dead_strip -lm"}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
