#!/usr/bin/env python3
"""Compression-first incremental evaluator on CQ mode (stdlib + tools.lock.json).

- Caches self-baseline (previous binary) and pristine reference aomenc results by
  binary SHA256 + parameter key in an external cache dir (outside repo).
- For candidate binary: runs CQ clips at multiple QP points (parallel processes),
  verifies encoder exit, exact IVF frame count, decodes with ref_aomdec AND dav1d,
  checks encoder self-recon == decoded YUV, computes ffmpeg PSNR and payload kbps.
- Computes per-clip BD-PSNR / BD-RATE vs self-baseline (unmodified before-step encoder)
  and vs clean reference aomenc anchor.
"""

import argparse
import concurrent.futures
import hashlib
import json
import math
import os
import signal
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parents[1]
sys.path.insert(0, str(SCRIPT_DIR))

import bd_metric  # noqa: E402
from media_io import compare_files, format_rc, parse_ivf, yuv_frame_bytes, yuv_frame_count  # noqa: E402

from tool_env import default_encoder_path, resolve_tools  # noqa: E402

DEFAULT_CACHE_DIR = REPO / "build" / "compression_cache"
DEFAULT_SELF_BASELINE = None
STREAMS_DIR = REPO / "streams"


_CLIP_SPECS = [
    ("tacomanarrows_640", "tacomanarrows_640_480_30.yuv", 640, 480),
    ("kirland_640", "kirland_640_480_30.yuv", 640, 480),
    ("thaloundeskmtg_640", "thaloundeskmtg_640_480_30.yuv", 640, 480),
    ("input", "input.yuv", 384, 256),
    ("BasketballPass1", "BasketballPass1.yuv", 384, 256),
]


def candidate_streams_dirs(streams_dir=None):
    if streams_dir:
        return [Path(streams_dir)]
    env_dir = os.environ.get("CCAV1_STREAMS_DIR")
    if env_dir:
        return [Path(env_dir)]
    return [STREAMS_DIR, REPO.parent.parent / "streams"]


def load_real_clips(streams_dir=None):
    dirs = candidate_streams_dirs(streams_dir)
    out = []
    for label, fname, w, h in _CLIP_SPECS:
        chosen = next((str(d / fname) for d in dirs if (d / fname).is_file()), None)
        out.append({"label": label, "path": chosen or str(dirs[0] / fname), "width": w, "height": h, "fps": 30})
    return out


DEFAULT_REAL_CLIPS = load_real_clips()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def run_cmd(cmd, cwd, timeout, stdout_path, stderr_path):
    t0 = time.monotonic()
    with open(stdout_path, "wb") as of, open(stderr_path, "wb") as ef:
        try:
            p = subprocess.Popen([str(x) for x in cmd], cwd=str(cwd), stdin=subprocess.DEVNULL,
                                 stdout=of, stderr=ef, start_new_session=True)
        except Exception as e:
            return {"ok": False, "rc": 127, "rc_str": "spawn fail", "wall_s": time.monotonic() - t0, "error": str(e)}
        try:
            rc = p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(p.pid, signal.SIGKILL)
            except Exception:
                p.kill()
            p.wait()
            rc = -9
    st = Path(stdout_path).read_text(encoding="utf-8", errors="replace")
    se = Path(stderr_path).read_text(encoding="utf-8", errors="replace")
    return {"ok": rc == 0, "rc": rc, "rc_str": format_rc(rc), "wall_s": time.monotonic() - t0,
            "stdout_tail": st[-8192:], "stderr_tail": se[-8192:]}


def ffmpeg_psnr(ffmpeg, dec_yuv, src_yuv, w, h, frames, fps, log_path, timeout=120):
    fps_s = ("%.6f" % fps).rstrip("0").rstrip(".")
    cmd = [
        ffmpeg, "-y", "-hide_banner",
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-r", fps_s, "-i", str(dec_yuv),
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-r", fps_s, "-i", str(src_yuv),
        "-lavfi", "psnr", "-frames:v", str(frames), "-an", "-f", "null", "-",
    ]
    r = run_cmd(cmd, log_path.parent, timeout, log_path.parent / (log_path.name + ".stdout"), log_path)
    if not r["ok"]:
        return {"ok": False, "error": "psnr rc " + str(r["rc"])}
    text = log_path.read_text(encoding="utf-8", errors="replace")
    lines = [l for l in text.splitlines() if "PSNR" in l and "average:" in l]
    if not lines:
        return {"ok": False, "error": "psnr line missing"}
    vals = {}
    for tok in lines[-1].split():
        if ":" in tok:
            k, v = tok.split(":", 1)
            if k in ("y", "u", "v", "average"):
                try:
                    vals[k] = float(v)
                except ValueError:
                    pass
    return {"ok": "average" in vals, "psnr": vals}


def run_decode(dec_kind, tools, ivf, out_yuv, cwd, timeout):
    if dec_kind == "ref_aomdec":
        cmd = [tools["ref_aomdec"], "--rawvideo", "--i420", "-t", "1", "-o", out_yuv, ivf]
    elif dec_kind == "dav1d":
        cmd = [tools["dav1d"], "--demuxer", "ivf", "--muxer", "yuv", "--threads", "1", "-q", "-i", ivf, "-o", out_yuv]
    elif dec_kind == "ffmpeg_libaom":
        cmd = [tools["ffmpeg"], "-y", "-v", "error", "-xerror", "-c:v", "libaom-av1", "-i", ivf, "-an",
               "-f", "rawvideo", "-pix_fmt", "yuv420p", out_yuv]
    else:
        raise ValueError(dec_kind)
    r = run_cmd(cmd, cwd, timeout, cwd / (out_yuv.stem + ".stdout.log"), cwd / (out_yuv.stem + ".stderr.log"))
    return r, out_yuv


def eval_point(task):
    role = task["role"]
    binary = task["binary"]
    clip = task["clip"]
    w, h = clip["width"], clip["height"]
    frames = task["frames"]
    cq = task["cq"]
    work_root = Path(task["work_root"])
    point_dir = Path(tempfile.mkdtemp(prefix=f"{role}_{clip['label']}_cq{cq}_", dir=str(work_root)))
    ivf = point_dir / "out.ivf"

    timeout = float(task.get("timeout", 180.0))
    if role == "ref":
        tools = task["tools"]
        cmd = [
            tools["ref_aomenc"], f"--width={w}", f"--height={h}",
            f"--fps={int(round(clip.get('fps', 30)))}/1", f"--limit={frames}",
            "--kf-min-dist=100", "--kf-max-dist=100", "--end-usage=q", f"--cq-level={cq}",
            "--passes=1", "--lag-in-frames=0", "--threads=1", "--cpu-used=8", "--rt", "-q",
            "-o", str(ivf), clip["path"],
        ]
        er = run_cmd(cmd, point_dir, timeout, point_dir / "enc_stdout.log", point_dir / "enc_stderr.log")
        enc_wall = er["wall_s"]
    else:
        cmd = [
            binary, f"--width={w}", f"--height={h}", f"--cq-level={cq}",
            f"--limit={frames}", f"--recon={point_dir / 'ccav1_rec.yuv'}",
            "-o", str(ivf), clip["path"],
        ]
        er = run_cmd(cmd, point_dir, timeout, point_dir / "enc_stdout.log", point_dir / "enc_stderr.log")
        enc_wall = er["wall_s"]

    base = {"role": role, "clip": clip["label"], "cq_level": cq, "status": "OK", "point_dir": str(point_dir)}
    ivf_info = parse_ivf(ivf)
    base["ivf_frames"] = ivf_info["parsed_frame_count"] if ivf_info["valid"] else 0
    base["ivf_fps"] = ivf_info["fps"] if ivf_info["valid"] else float(clip.get("fps", 30))

    if not er["ok"] or not ivf_info["valid"] or base["ivf_frames"] != frames:
        base["status"] = "FAIL"
        base["error"] = f"encode fail rc={er['rc_str']} ivf_frames={base['ivf_frames']} expected={frames} stderr={(er.get('stderr_tail') or '')[-200:]}"
        return base

    stream_fps = ivf_info["fps"] or float(clip.get("fps", 30))
    base["payload_kbps"] = round(ivf_info["payload_bytes"] * 8.0 * stream_fps / frames / 1000.0, 4)
    base["ivf_bytes"] = ivf_info["file_size"]
    base["payload_bytes"] = ivf_info["payload_bytes"]
    base["encode_fps"] = round(frames / enc_wall, 3) if enc_wall > 0 else 0.0

    tools = task["tools"]
    ra, dec_a = run_decode("ref_aomdec", tools, ivf, point_dir / "dec_aomdec.yuv", point_dir, timeout)
    dframes, drem = yuv_frame_count(dec_a, w, h)
    if not ra["ok"] or dframes != frames or drem != 0:
        base["status"] = "FAIL"
        base["error"] = f"aomdec failed rc={ra['rc_str']} decoded {dframes} frames (rem {drem}) != {frames} stderr={(ra.get('stderr_tail') or '')[-120:]}"
        return base

    if role != "ref":
        rd, dec_d = run_decode("dav1d", tools, ivf, point_dir / "dec_dav1d.yuv", point_dir, timeout)
        dframes_d, drem_d = yuv_frame_count(dec_d, w, h)
        recon = point_dir / "ccav1_rec.yuv"
        base["dav1d_ok"] = bool(rd["ok"] and dframes_d == frames and drem_d == 0 and not any(
            p in (rd["stderr_tail"] or "").lower() for p in ("failed to decode", "corrupt")))
        base["recon_eq_aomdec"] = compare_files(recon, dec_a)[0]
        base["recon_eq_dav1d"] = compare_files(recon, dec_d)[0] if base["dav1d_ok"] else False
        if not base["dav1d_ok"] or not base["recon_eq_aomdec"] or not base["recon_eq_dav1d"]:
            base["status"] = "FAIL"
            base["error"] = (f"inconsistency: dav1d_ok={base['dav1d_ok']} (frames {dframes_d}/{frames}, "
                             f"log {(rd.get('stderr_tail') or '')[-120:]!r}), recon_eq_aomdec={base['recon_eq_aomdec']}, recon_eq_dav1d={base['recon_eq_dav1d']}")
            return base

    p = ffmpeg_psnr(tools["ffmpeg"], dec_a, Path(clip["path"]), w, h, frames, stream_fps, point_dir / "psnr.log", timeout)
    if not p["ok"]:
        base["status"] = "FAIL"
        base["error"] = p.get("error", "psnr error")
        return base
    base["psnr_y"] = p["psnr"].get("y")
    base["psnr_u"] = p["psnr"].get("u")
    base["psnr_v"] = p["psnr"].get("v")
    base["psnr_avg"] = p["psnr"].get("average")
    cleanup_names = ["dec_aomdec.yuv", "enc_debug.txt"]
    if role != "ref":
        cleanup_names += ["dec_dav1d.yuv", "ccav1_rec.yuv"]
    for name in cleanup_names:
        try:
            (point_dir / name).unlink(missing_ok=True)
        except OSError:
            pass
    return base


def get_or_compute_suite(role, binary, clips, frames, cqs, tools, cache_dir, workers, timeout, refresh=False):
    key_obj = {
        "role": role, "binary_sha256": sha256_file(binary), "frames": frames, "cqs": cqs,
        "clips": [(c["label"], sha256_file(Path(c["path"])), c["width"], c["height"]) for c in clips],
        "ref_aomenc_sha": tools.get("ref_aomenc") and sha256_file(Path(tools["ref_aomenc"])),
        "version": 2,
    }
    key_hash = hashlib.sha256(json.dumps(key_obj, sort_keys=True).encode()).hexdigest()[:24]
    cache_file = cache_dir / f"suite_{key_hash}.json"
    if cache_file.is_file() and not refresh:
        return json.loads(cache_file.read_text(encoding="utf-8")), True

    work_root = Path(tempfile.mkdtemp(prefix=f"eval_{role}_", dir=str(cache_dir)))
    tasks = [
        {"role": role, "binary": binary, "clip": c, "frames": frames, "cq": cq,
         "tools": tools, "work_root": str(work_root), "timeout": timeout}
        for c in clips for cq in cqs
    ]
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
        results = list(ex.map(eval_point, tasks))

    grouped = {}
    for r in results:
        grouped.setdefault(r["clip"], []).append(r)
    for k in grouped:
        grouped[k].sort(key=lambda x: x["cq_level"])
    out = {"key": key_hash, "results_by_clip": grouped}
    if all(r["status"] == "OK" for r in results):
        cache_file.write_text(json.dumps(out, indent=2, ensure_ascii=False), encoding="utf-8")
    return out, False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--label", default="candidate")
    ap.add_argument("--encoder", default=str(default_encoder_path(REPO)), help="candidate binary")
    ap.add_argument("--self-baseline", default=DEFAULT_SELF_BASELINE, help="optional pre-change binary for self delta")
    ap.add_argument("--streams-dir", default=None, help="directory containing the benchmark YUV clips (or CCAV1_STREAMS_DIR)")
    ap.add_argument("--ref-aomenc", "--aomenc", dest="aomenc", default=None, help="reference aomenc binary")
    ap.add_argument("--aomdec", default=None, help="aomdec binary")
    ap.add_argument("--dav1d", default=None, help="dav1d binary")
    ap.add_argument("--ffmpeg", default=None, help="ffmpeg binary")
    ap.add_argument("--frames", type=int, default=30)
    ap.add_argument("--cq-list", default="10,25,40,55")
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--timeout", type=float, default=180.0)
    ap.add_argument("--cache-dir", default=str(DEFAULT_CACHE_DIR))
    ap.add_argument("--out-json", default=None)
    args = ap.parse_args()

    cache_dir = Path(args.cache_dir)
    cache_dir.mkdir(parents=True, exist_ok=True)
    tools = resolve_tools(["aomenc", "aomdec", "dav1d", "ffmpeg"], args)
    if not Path(args.encoder).is_file():
        raise SystemExit(f"Encoder binary not found: {args.encoder} (build with tests/scripts/build_ext.py first)")

    clips = [dict(c) for c in load_real_clips(args.streams_dir) if Path(c["path"]).is_file()]
    if not clips:
        raise SystemExit("No benchmark YUV clips found. Pass --streams-dir DIR with the expected clips or set CCAV1_STREAMS_DIR.")

    frames = args.frames
    cqs = [int(x) for x in args.cq_list.split(",") if x.strip()]


    if args.self_baseline:
        self_suite, self_cached = get_or_compute_suite("self", args.self_baseline, clips, frames, cqs, tools, cache_dir, args.workers, args.timeout)
    else:
        self_suite, self_cached = {"results_by_clip": {}}, False
    ref_suite, ref_cached = get_or_compute_suite("ref", tools["ref_aomenc"], clips, frames, cqs, tools, cache_dir, args.workers, args.timeout)
    cand_suite, _ = get_or_compute_suite("cand_" + args.label, args.encoder, clips, frames, cqs, tools, cache_dir, args.workers, args.timeout, refresh=True)

    per_clip = []
    cand_fails = []
    for c in clips:
        lbl = c["label"]
        cps = cand_suite["results_by_clip"][lbl]
        sps = self_suite["results_by_clip"].get(lbl, [])
        rps = ref_suite["results_by_clip"][lbl]
        for p in cps:
            if p["status"] != "OK":
                cand_fails.append({"clip": lbl, "cq": p["cq_level"], "error": p.get("error")})

        entry = {"clip": lbl, "cand_mean_fps": round(sum(p.get("encode_fps", 0) for p in cps) / max(1, len(cps)), 3)}
        if not any(p["status"] != "OK" for p in cps):
            cr = [p["payload_kbps"] for p in cps]
            cp = [p["psnr_avg"] for p in cps]
            sr = [p["payload_kbps"] for p in sps if p["status"] == "OK"]
            sp = [p["psnr_avg"] for p in sps if p["status"] == "OK"]
            rr = [p["payload_kbps"] for p in rps if p["status"] == "OK"]
            rp = [p["psnr_avg"] for p in rps if p["status"] == "OK"]
            if sr and sp:
                try:
                    entry["vs_self_bd_psnr"] = bd_metric.bd_psnr(sr, sp, cr, cp, method="pchip")
                    entry["vs_self_bd_rate"] = bd_metric.bd_rate(sr, sp, cr, cp, method="pchip")
                except bd_metric.BDError as e:
                    entry["vs_self_bd_error"] = str(e)
            if rr and rp:
                try:
                    entry["vs_ref_bd_psnr"] = bd_metric.bd_psnr(rr, rp, cr, cp, method="pchip")
                    entry["vs_ref_bd_rate"] = bd_metric.bd_rate(rr, rp, cr, cp, method="pchip")
                except bd_metric.BDError as e:
                    entry["vs_ref_bd_error"] = str(e)
            entry["cand_points"] = [{"cq": p["cq_level"], "kbps": p["payload_kbps"], "psnr": p["psnr_avg"], "fps": p["encode_fps"]} for p in cps]
            entry["self_points"] = [{"cq": p["cq_level"], "kbps": p.get("payload_kbps"), "psnr": p.get("psnr_avg")} for p in sps]
        per_clip.append(entry)

    def mean_of(key):
        vals = [x[key] for x in per_clip if key in x]
        return round(sum(vals) / len(vals), 4) if vals else None

    summary = {
        "label": args.label,
        "timestamp": datetime.now(timezone.utc).isoformat(),
        "encoder": str(args.encoder),
        "encoder_sha256": sha256_file(args.encoder),
        "self_baseline": str(args.self_baseline) if args.self_baseline else None,
        "self_cached": self_cached,
        "ref_cached": ref_cached,
        "frames_per_point": frames,
        "cq_list": cqs,
        "all_candidate_points_ok": not cand_fails,
        "candidate_failures": cand_fails,
        "mean_vs_self_bd_psnr": mean_of("vs_self_bd_psnr"),
        "mean_vs_self_bd_rate": mean_of("vs_self_bd_rate"),
        "mean_vs_ref_bd_psnr": mean_of("vs_ref_bd_psnr"),
        "mean_vs_ref_bd_rate": mean_of("vs_ref_bd_rate"),
        "per_clip": per_clip,
    }

    if args.out_json:
        Path(args.out_json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out_json).write_text(json.dumps(summary, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    print(f"=== Compression Eval [{args.label}] ===")
    print(f"candidate_all_ok={summary['all_candidate_points_ok']}  cached(self,ref)=({self_cached},{ref_cached})")
    if cand_fails:
        print(f"FAIL count: {len(cand_fails)}; first: {cand_fails[0]}")
    print(f"vs SELF (pre-change binary): BD-PSNR {summary['mean_vs_self_bd_psnr']} dB, BD-RATE {summary['mean_vs_self_bd_rate']}% (negative BD-RATE = fewer bits!)")
    print(f"vs REF  (clean aomenc):       BD-PSNR {summary['mean_vs_ref_bd_psnr']} dB, BD-RATE {summary['mean_vs_ref_bd_rate']}%")
    for x in per_clip:
        print(f"  {x['clip']}: self dPSNR={x.get('vs_self_bd_psnr')} dBR={x.get('vs_self_bd_rate')} | ref dBR={x.get('vs_ref_bd_rate')} ({x.get('vs_self_bd_error', '')} {x.get('vs_ref_bd_error', '')})")
    return 0 if summary["all_candidate_points_ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
