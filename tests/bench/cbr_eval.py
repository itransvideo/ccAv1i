#!/usr/bin/env python3
"""CBR (--target-bitrate without --cq-level) acceptance evaluator (stdlib only).

For each clip and target bitrate:
- runs single-pass CBR encode with explicit --target-bitrate and --limit;
- verifies IVF header/frame count and that ref_aomdec and dav1d both decode every frame;
- verifies ref_aomdec, dav1d and encoder self-recon YUV are byte-identical;
- computes ffmpeg per-frame PSNR (average/min/max/std/max frame-to-frame step);
- checks container payload bitrate error within --max-err-pct.

Uses TemporaryDirectory outside the repo and cleans up all intermediate YUVs.
"""

import argparse
import concurrent.futures
import json
import statistics
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parents[1]
WORKSPACE = REPO.parent
sys.path.insert(0, str(SCRIPT_DIR))

from media_io import yuv_frame_bytes, yuv_frame_count  # noqa: E402
from compression_eval import run_decode, load_real_clips  # noqa: E402
from tool_env import default_encoder_path, resolve_tools  # noqa: E402

DEFAULT_ENCODER = default_encoder_path(REPO)
DEFAULT_TARGETS = [300, 800, 1500]


def _make_spectral_tile(size: int, modes: int, kmin: int, kmax: int, alpha: float, std_target: float, seed: int):
    import math
    import random
    rng = random.Random(seed)
    waves = []
    while len(waves) < modes:
        kx, ky = rng.randint(-kmax, kmax), rng.randint(-kmax, kmax)
        k2 = kx * kx + ky * ky
        if k2 < kmin * kmin or k2 > kmax * kmax:
            continue
        waves.append((kx, ky, (k2 ** (-alpha / 2.0)) * rng.uniform(0.5, 1.5), rng.uniform(0, 2 * math.pi)))
    scale = std_target / math.sqrt(sum(w[2] ** 2 * 0.5 for w in waves))
    tile = []
    for y in range(size):
        row = []
        for x in range(size):
            v = sum(a * math.cos(2 * math.pi * (kx * x + ky * y) / size + ph) for kx, ky, a, ph in waves)
            row.append(v * scale)
        tile.append(row)
    return tile


def write_natural_synthetic_clip(path: Path, w: int, h: int, frames: int, seed: int) -> None:
    """Deterministic tileable 1/f-spectrum texture with translational motion for CBR fallback."""
    cw, ch = w // 2, h // 2
    tile_y = _make_spectral_tile(256, 22, 1, 42, 1.5, 36.0, seed)
    tile_c = _make_spectral_tile(128, 12, 1, 16, 1.5, 11.0, seed + 100)
    with open(path, "wb") as f:
        for n in range(frames):
            dx, dy = (n * 2) % 256, n % 256
            for y in range(h):
                r0 = tile_y[(y + dy) % 256]
                f.write(bytes(max(16, min(235, int(128 + r0[(x + dx) % 256]))) for x in range(w)))
            for _ in range(2):
                for y in range(ch):
                    r0 = tile_c[(y + n) % 128]
                    f.write(bytes(max(16, min(240, int(128 + r0[(x + 2 * n) % 128]))) for x in range(cw)))


def ivf_frame_sizes(path: Path):
    b = Path(path).read_bytes()
    i = 32
    sizes = []
    while i + 12 <= len(b):
        sz = struct.unpack("<I", b[i:i + 4])[0]
        i += 12
        if sz <= 0 or i + sz > len(b):
            return sizes, False
        sizes.append(sz)
        i += sz
    return sizes, (i == len(b) and len(sizes) > 0)


def per_frame_psnr(ffmpeg: str, dec_yuv: Path, src_yuv: Path, w: int, h: int, frames: int, fps_val: float, cwd: Path):
    st = cwd / "psnr_stats.txt"
    fps_str = f"{fps_val:.6f}".rstrip("0").rstrip(".")
    cmd = [
        ffmpeg, "-y", "-hide_banner",
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-r", fps_str, "-i", str(dec_yuv),
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-r", fps_str, "-i", str(src_yuv),
        "-lavfi", f"psnr=stats_file={st}", "-frames:v", str(frames), "-an", "-f", "null", "-",
    ]
    r = subprocess.run(cmd, cwd=str(cwd), capture_output=True, text=True, timeout=120)
    vals = []
    if st.is_file():
        for line in st.read_text(encoding="utf-8", errors="replace").splitlines():
            for tok in line.split():
                if tok.startswith("psnr_avg:"):
                    v = tok.split(":", 1)[1]
                    if v != "inf":
                        vals.append(float(v))
    if r.returncode != 0 or len(vals) != frames:
        return {"ok": False, "count": len(vals), "rc": r.returncode}
    return {
        "ok": True, "count": len(vals),
        "avg": round(statistics.mean(vals), 3),
        "min": round(min(vals), 3), "max": round(max(vals), 3),
        "std": round(statistics.pstdev(vals), 3) if len(vals) > 1 else 0.0,
        "max_step": round(max((abs(vals[i] - vals[i - 1]) for i in range(1, len(vals))), default=0.0), 3),
    }


def eval_cbr_point(task):
    binary = task["encoder"]
    clip = task["clip"]
    target = task["target"]
    frames = task["frames"]
    fps_str = task["fps"]
    kf_interval = task["kf_interval"]
    max_err = task["max_err_pct"]
    max_step_limit = task["max_psnr_step"]
    tools = task["tools"]
    w, h = clip["width"], clip["height"]
    src_yuv = Path(clip["path"])
    avail, _ = yuv_frame_count(src_yuv, w, h)
    exp_frames = min(frames, avail)
    fps_parts = fps_str.split("/")
    fps_val = float(fps_parts[0]) / float(fps_parts[1]) if len(fps_parts) == 2 else float(fps_str)

    with tempfile.TemporaryDirectory(prefix=f"cbr_eval_{clip['label']}_{target}_", dir=task["tmp_root"]) as td:
        cwd = Path(td)
        ivf = cwd / "out.ivf"
        rec = cwd / "recon.yuv"
        cmd = [
            binary, str(src_yuv), f"--width={w}", f"--height={h}",
            f"--target-bitrate={target}", f"--limit={exp_frames}", f"--fps={fps_str}",
            f"--recon={rec}", "-o", str(ivf),
        ]
        if kf_interval:
            cmd.append(f"--kf-interval={kf_interval}")
        r = subprocess.run(cmd, cwd=str(cwd), capture_output=True, text=True, timeout=task["timeout"])
        errs = []
        if r.returncode != 0:
            errs.append(f"encode rc={r.returncode} err={r.stderr[-200:]}")
        sizes, tail_ok = ivf_frame_sizes(ivf) if ivf.is_file() else ([], False)
        if not tail_ok or len(sizes) != exp_frames:
            errs.append(f"ivf sizes={len(sizes)} expected={exp_frames} tail_ok={tail_ok}")

        dec_a = cwd / "aomdec.yuv"
        dec_d = cwd / "dav1d.yuv"
        ra, _ = run_decode("ref_aomdec", tools, ivf, dec_a, cwd, task["timeout"]) if ivf.is_file() else ({"rc": 127}, None)
        rd, _ = run_decode("dav1d", tools, ivf, dec_d, cwd, task["timeout"]) if ivf.is_file() else ({"rc": 127}, None)
        cnt_a, rem_a = yuv_frame_count(dec_a, w, h)
        cnt_d, rem_d = yuv_frame_count(dec_d, w, h)
        eq_ad = dec_a.is_file() and dec_d.is_file() and dec_a.read_bytes() == dec_d.read_bytes()
        eq_rec = dec_a.is_file() and rec.is_file() and dec_a.read_bytes() == rec.read_bytes()
        if ra.get("rc") != 0 or cnt_a != exp_frames or rem_a != 0:
            errs.append(f"ref_aomdec rc={ra.get('rc')} frames={cnt_a} rem={rem_a}")
        if rd.get("rc") != 0 or cnt_d != exp_frames or rem_d != 0:
            errs.append(f"dav1d rc={rd.get('rc')} frames={cnt_d} rem={rem_d}")
        if not eq_ad or not eq_rec:
            errs.append(f"recon equality fail (aom==dav1d:{eq_ad}, aom==rec:{eq_rec})")

        kbps = (sum(sizes) * 8.0 * fps_val / len(sizes) / 1000.0) if sizes else 0.0
        err_pct = (kbps / target - 1.0) * 100.0 if target > 0 else 0.0
        if abs(err_pct) > max_err:
            errs.append(f"bitrate err {err_pct:+.2f}% exceeds +/-{max_err}%")

        p = per_frame_psnr(tools["ffmpeg"], dec_a, src_yuv, w, h, exp_frames, fps_val, cwd) if cnt_a == exp_frames else {"ok": False}
        if not p.get("ok"):
            errs.append(f"psnr fail {p}")
        elif p["max_step"] > max_step_limit:
            errs.append(f"psnr max_step {p['max_step']} > {max_step_limit}")

        return {
            "clip": clip["label"], "width": w, "height": h, "target_kbps": target,
            "actual_kbps": round(kbps, 2), "bitrate_err_pct": round(err_pct, 3),
            "frames": exp_frames, "dec_ok": ra.get("rc") == 0 and rd.get("rc") == 0,
            "recon_exact": bool(eq_ad and eq_rec), "psnr": p, "errors": errs,
            "pass": not errs,
        }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--encoder", default=str(DEFAULT_ENCODER))
    ap.add_argument("--aomdec", default=None, help="aomdec binary path")
    ap.add_argument("--dav1d", default=None, help="dav1d binary path")
    ap.add_argument("--ffmpeg", default=None, help="ffmpeg binary path")
    ap.add_argument("--streams-dir", default=None, help="optional directory with standard benchmark YUV clips")
    ap.add_argument("--frames", type=int, default=30)
    ap.add_argument("--targets", default=",".join(str(t) for t in DEFAULT_TARGETS))
    ap.add_argument("--fps", default="30", help="fps passed to encoder, integer, ratio or decimal")
    ap.add_argument("--kf-interval", type=int, default=None)
    ap.add_argument("--max-err-pct", type=float, default=10.0)
    ap.add_argument("--max-psnr-step", type=float, default=15.0)
    ap.add_argument("--workers", type=int, default=1, help="parallel encode processes (keep <=2)")
    ap.add_argument("--timeout", type=float, default=180.0)
    ap.add_argument("--out-json", default=None)
    args = ap.parse_args()

    tools = resolve_tools(["aomdec", "dav1d", "ffmpeg"], args)
    binary_path = Path(args.encoder).resolve()
    if not binary_path.is_file():
        raise SystemExit(f"Encoder binary not found: {binary_path} (build with tests/scripts/build_ext.py first)")

    targets = [int(x) for x in args.targets.split(",") if x.strip()]
    with tempfile.TemporaryDirectory(prefix="cbr_eval_root_") as root_td:
        clips = [dict(c) for c in load_real_clips(args.streams_dir) if Path(c["path"]).is_file()]
        if not clips:
            print("Standard benchmark YUV clips not found; using deterministic synthetic clips for CBR fallback.", flush=True)
            from compression_eval import _CLIP_SPECS
            for idx, (label, _fname, w, h) in enumerate(_CLIP_SPECS):
                sp = Path(root_td) / f"synth_{label}.yuv"
                write_natural_synthetic_clip(sp, w, h, args.frames, 11 + idx)
                clips.append({"label": label, "path": str(sp), "width": w, "height": h, "fps": 30})

        tasks = []
        for c in clips:
            for t in targets:
                tasks.append({
                    "encoder": str(binary_path), "clip": c, "target": t,
                    "frames": args.frames, "fps": args.fps, "kf_interval": args.kf_interval,
                    "max_err_pct": args.max_err_pct, "max_psnr_step": args.max_psnr_step,
                    "tools": tools, "timeout": args.timeout, "tmp_root": root_td,
                })
        workers = max(1, min(2, args.workers))
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
            results = list(ex.map(eval_cbr_point, tasks))

    for r in results:
        status = "PASS" if r["pass"] else "FAIL"
        p = r["psnr"]
        ps = f"psnr_avg={p.get('avg')}" if p.get("ok") else "psnr=FAIL"
        print(f"{status} {r['clip']:14s} T={r['target_kbps']:4d} act={r['actual_kbps']:7.1f}kbps err={r['bitrate_err_pct']:+6.2f}% {ps} {r['errors']}", flush=True)
    npass = sum(1 for r in results if r["pass"])
    mean_abs_err = statistics.mean(abs(r["bitrate_err_pct"]) for r in results) if results else 0.0
    max_abs_err = max((abs(r["bitrate_err_pct"]) for r in results), default=0.0)
    summary = {
        "encoder": args.encoder, "fps": args.fps, "kf_interval": args.kf_interval,
        "frames": args.frames, "targets_kbps": targets, "total": len(results), "passed": npass,
        "mean_abs_err_pct": round(mean_abs_err, 3), "max_abs_err_pct": round(max_abs_err, 3),
        "all_ok": npass == len(results), "results": results,
    }
    print(f"\nCBR eval summary: {npass}/{len(results)} pass, mean|err|={mean_abs_err:.2f}%, max|err|={max_abs_err:.2f}%", flush=True)
    if args.out_json:
        Path(args.out_json).write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
    return 0 if summary["all_ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
