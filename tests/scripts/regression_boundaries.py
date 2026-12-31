#!/usr/bin/env python3
"""Boundary and CLI regression gate for ccAv1i (non-64-aligned sizes, CLI params, CBR/CQ bounds, help/version).

Runs in an auto-cleaned temporary directory and generates its own synthetic YUV inputs.
Requires a built Release encoder (default <repo>/build/xcode/sym/Release/ccAv1i) plus
aomdec and dav1d decoders (resolved from CLI flags, environment, or PATH). Passes --recon so recon byte-exactness is checked on every valid point.
"""

import argparse
import concurrent.futures
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parents[1]
sys.path.insert(0, str(REPO / "tests" / "bench"))

from compression_eval import run_decode  # noqa: E402
from media_io import parse_ivf, yuv_frame_count  # noqa: E402
from tool_env import default_encoder_path, resolve_tools  # noqa: E402


def make_source(path: Path, w: int, h: int, frames: int) -> None:
    fb = w * h * 3 // 2
    cw, ch = w // 2, h // 2
    with open(path, "wb") as f:
        for n in range(frames):
            buf = bytearray(fb)
            for y in range(h):
                buf[y * w:(y + 1) * w] = bytes(((y * 3 + (x % 32) + n * 5) & 255) for x in range(w))
            for y in range(ch):
                off_u = w * h + y * cw
                buf[off_u:off_u + cw] = bytes((100 + ((x + n * 2) % 40)) & 255 for x in range(cw))
                off_v = w * h + cw * ch + y * cw
                buf[off_v:off_v + cw] = bytes((140 + ((x - n * 2) % 40)) & 255 for x in range(cw))
            f.write(buf)


def run_encode(binary: Path, cwd: Path, width: int, height: int, opts, tail, timeout=180):
    ivf = cwd / "out.ivf"
    cmd = [str(binary), f"--width={width}", f"--height={height}"] + opts + ["-o", str(ivf)] + tail
    r = subprocess.run(cmd, cwd=str(cwd), capture_output=True, text=True, timeout=timeout)
    return r, ivf


def check_valid_point(binary, tools, case_dir, src, w, h, opts, frames, extra_tail=None, timeout=180):
    case_dir.mkdir(parents=True, exist_ok=True)
    rec = case_dir / "recon.yuv"
    tail = (extra_tail if extra_tail is not None else [str(src)])
    ivf = case_dir / "out.ivf"
    cmd = [str(binary), f"--width={w}", f"--height={h}"] + opts + [f"--recon={rec}", "-o", str(ivf)] + tail
    r = subprocess.run(cmd, cwd=str(case_dir), capture_output=True, text=True, timeout=timeout)
    info = parse_ivf(ivf) if ivf.exists() else {"parsed_frame_count": 0, "valid": False}
    errors = []
    if r.returncode != 0:
        errors.append(f"enc rc={r.returncode} stderr={r.stderr[-200:]}")
    if info.get("parsed_frame_count") != frames or not info.get("valid"):
        errors.append(f"ivf frames={info.get('parsed_frame_count')} expected={frames}")
    if not errors:
        dec_bytes = {}
        for kind in ("ref_aomdec", "dav1d"):
            out = case_dir / f"{kind}.yuv"
            dr, _ = run_decode(kind, tools, ivf, out, case_dir, timeout)
            cnt, rem = yuv_frame_count(out, w, h)
            if not dr.get("ok") or cnt != frames or rem != 0:
                errors.append(f"{kind} decode fail frames={cnt} rem={rem} err={(dr.get('stderr_tail') or '')[-120:]}")
            dec_bytes[kind] = out.read_bytes() if out.exists() else b""
        rb = rec.read_bytes() if rec.exists() else b""
        if dec_bytes.get("ref_aomdec") and rb != dec_bytes["ref_aomdec"]:
            errors.append("recon != ref_aomdec output")
        if dec_bytes.get("ref_aomdec") and dec_bytes.get("dav1d") and dec_bytes["ref_aomdec"] != dec_bytes["dav1d"]:
            errors.append("ref_aomdec != dav1d output")
    return errors


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--encoder", default=str(default_encoder_path(REPO)))
    ap.add_argument("--aomdec", default=None, help="aomdec binary path")
    ap.add_argument("--dav1d", default=None, help="dav1d binary path")
    ap.add_argument("--workers", type=int, default=1)
    args = ap.parse_args()

    binary = Path(args.encoder)
    if not binary.is_file():
        raise SystemExit(f"Encoder binary not found: {binary} (build with tests/scripts/build_ext.py first)")
    tools = resolve_tools(["aomdec", "dav1d"], args)

    failures = []
    passes = 0
    tmp_root = Path(tempfile.mkdtemp(prefix="ccav1i_reg_"))

    try:
        # 1. Parallel valid encode/decode/recon consistency matrix
        matrix = [
            ("std_384x256", 384, 256, 12, 35),
            ("cif_352x288", 352, 288, 12, 35),
            ("qcif_176x144", 176, 144, 12, 35),
            ("non64_360x232", 360, 232, 10, 35),
            ("non64_640x360", 640, 360, 6, 45),
            ("hd_1280x720", 1280, 720, 4, 40),
            ("fhd_1920x1080", 1920, 1080, 3, 40),
            ("cif_lowq", 352, 288, 12, 20),
            ("qcif_highq", 176, 144, 12, 55),
            ("single_sb_64x64", 64, 64, 12, 35),
            ("sb_w_128x64", 128, 64, 12, 35),
            ("sb_h_64x128", 64, 128, 12, 35),
            ("sb_edge_192x64", 192, 64, 8, 35),
            ("sb_edge_64x72", 64, 72, 8, 35),
            ("sb_edge_80x64", 80, 64, 8, 35),
        ]

        def job(item):
            name, w, h, fr, cq = item
            src = tmp_root / f"{name}.yuv"
            make_source(src, w, h, fr)
            errs = check_valid_point(binary, tools, tmp_root / name, src, w, h, [f"--cq-level={cq}", f"--limit={fr}"], fr, timeout=240)
            return name, errs

        with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
            for name, errs in ex.map(job, matrix):
                if errs:
                    failures.append((name, errs))
                    print(f"FAIL {name}: {errs}", flush=True)
                else:
                    passes += 1
                    print(f"PASS {name}", flush=True)

        # 2. Multi-keyframe with configurable kf interval on small frames
        d = tmp_root / "kf_interval"
        d.mkdir()
        src = d / "src.yuv"
        make_source(src, 128, 96, 50)
        errs = check_valid_point(binary, tools, d, src, 128, 96, ["--cq-level=35", "--kf-interval=15"], 50)
        if errs:
            failures.append(("kf_interval", errs))
            print(f"FAIL kf_interval: {errs}", flush=True)
        else:
            passes += 1
            print("PASS kf_interval (50 frames, kf every 15, 4 keyframes)", flush=True)

        # 3. CQ=0 valid non-lossless encode
        d0 = tmp_root / "cq0"
        d0.mkdir()
        src0 = tmp_root / "std_384x256.yuv"
        errs0 = check_valid_point(binary, tools, d0, src0, 384, 256, ["--cq-level=0", "--limit=8"], 8)
        if errs0:
            failures.append(("cq0", errs0))
            print(f"FAIL cq0: {errs0}", flush=True)
        else:
            passes += 1
            print("PASS cq0 (valid non-lossless, byte-exact recon)", flush=True)

        # 3b. CBR positive point: target-bitrate without cq-level encodes/decodes cleanly
        dcbr = tmp_root / "cbr_pos"
        dcbr.mkdir()
        errs_cbr = check_valid_point(binary, tools, dcbr, src0, 384, 256, ["--target-bitrate=800", "--limit=12", "--fps=30"], 12)
        if errs_cbr:
            failures.append(("cbr_pos", errs_cbr))
            print(f"FAIL cbr_pos: {errs_cbr}", flush=True)
        else:
            passes += 1
            print("PASS cbr_pos (CBR 800kbps, 12 frames, byte-exact recon)", flush=True)

        # 4. Negative parameter / invalid CBR cases must exit 1 without leaving an IVF file
        neg_cases = [
            ("cq_neg", ["--cq-level=-1", "--limit=3"], 384, 256, src0),
            ("cq_64", ["--cq-level=64", "--limit=3"], 384, 256, src0),
            ("cbr_zero_bitrate", ["--target-bitrate=0", "--limit=3"], 384, 256, src0),
            ("cbr_cq_conflict", ["--target-bitrate=500", "--cq-level=35", "--limit=3"], 384, 256, src0),
            ("dim_non_mult8", ["--width=360", "--height=236", "--cq-level=35", "--limit=3"], 360, 236, src0),
            ("limit_negative", ["--cq-level=35", "--limit=-1"], 384, 256, src0),
            ("width_non_numeric", ["--width=abc", "--height=256", "--cq-level=35", "--limit=3"], 384, 256, src0),
        ]
        for name, opts, w, h, inp in neg_cases:
            dneg = tmp_root / name
            dneg.mkdir()
            r, ivf = run_encode(binary, dneg, w, h, opts, [str(inp)])
            if r.returncode == 0 or ivf.exists():
                failures.append((name, [f"expected clean failure rc!=0 and no IVF, got rc={r.returncode} ivf={ivf.exists()}"]))
                print(f"FAIL {name}: rc={r.returncode} ivf_exists={ivf.exists()}", flush=True)
            else:
                passes += 1
                print(f"PASS {name} (clean rc={r.returncode}, no leftover IVF)", flush=True)

        # 5. CLI ergonomics: input in middle, default --limit encodes all frames, fps header, no stray files
        dcli = tmp_root / "cli"
        dcli.mkdir()
        src_cli = dcli / "in.yuv"
        make_source(src_cli, 64, 64, 15)
        out_cli = dcli / "out.ivf"
        r = subprocess.run([str(binary), "--width=64", str(src_cli), "--height=64", "--fps=15", "--cq-level=35", "-o", str(out_cli)],
                           cwd=str(dcli), capture_output=True, text=True, timeout=120)
        info = parse_ivf(out_cli) if out_cli.exists() else {"parsed_frame_count": 0}
        rate, scale = struct.unpack("<II", out_cli.read_bytes()[:32][16:24]) if out_cli.exists() else (0, 0)
        files = sorted(p.name for p in dcli.iterdir())
        ok_cli = (r.returncode == 0 and info.get("parsed_frame_count") == 15 and (rate, scale) == (15, 1)
                  and files == ["in.yuv", "out.ivf"] and r.stdout == "")
        if ok_cli:
            passes += 1
            print("PASS cli input-middle/default-limit/fps/clean-cwd", flush=True)
        else:
            failures.append(("cli", [f"rc={r.returncode} frames={info.get('parsed_frame_count')} fps={rate}/{scale} files={files}"]))
            print(f"FAIL cli: rc={r.returncode} frames={info.get('parsed_frame_count')} fps={rate}/{scale} files={files}", flush=True)
        # 6. --help and --version work from any cwd and create no files
        for flag, tag, needle in (("--help", "help_cli", "--preset"), ("--version", "version_cli", "ccAv1i 1.1.0")):
            dflag = tmp_root / tag
            dflag.mkdir()
            rflag = subprocess.run([str(binary), flag], cwd=str(dflag), capture_output=True, text=True, timeout=30)
            leftover = sorted(p.name for p in dflag.iterdir())
            ok_flag = (rflag.returncode == 0 and needle in rflag.stdout and leftover == [])
            if ok_flag:
                passes += 1
                print(f"PASS {tag} (rc=0, expected text, no files created)", flush=True)
            else:
                failures.append((tag, [f"rc={rflag.returncode} leftover={leftover}"]))
                print(f"FAIL {tag}: rc={rflag.returncode} leftover={leftover}", flush=True)
    finally:
        import shutil
        shutil.rmtree(tmp_root, ignore_errors=True)

    print(f"\nBoundary regression summary: {passes} passed, {len(failures)} failed", flush=True)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
