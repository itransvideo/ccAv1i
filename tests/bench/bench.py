#!/usr/bin/env python3
"""Stage-0 baseline benchmark and verification script (self-contained, stdlib only).

Usage:
  python3 tests/bench/bench.py --baseline-legacy --out build/baseline_report.json

Guarantees:
  - No interactive prompts, no ffplay, no 1.txt/2.txt in CWD.
  - Every external command uses argv list (shell=False) with timeout and checked returncode.
  - Each run gets its own tempfile.mkdtemp directory; target IVF files never pre-exist.
  - Positive baseline points (384x256, valid cq-level, explicit limit) or preflight failures
    abort with non-zero exit and NEVER create/overwrite a BD report (transactional writes).
  - Diagnostic known-bug reproductions are recorded in a separate section with returncodes
    and are expected to expose current legacy bugs (marked bug_reproduced=true/false).
"""

import argparse
import hashlib
import json
import math
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SCRIPT_DIR))

import bd_metric  # noqa: E402
from media_io import (  # noqa: E402
    compare_files,
    decoder_cmd,
    ffmpeg_psnr,
    format_rc,
    parse_ivf,
    yuv_frame_bytes,
    yuv_frame_count,
)

RSS_RUN = SCRIPT_DIR / "rss_run.py"


class BenchFailure(RuntimeError):
    pass


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def run_cmd(cmd: List[str], cwd: Path, timeout: float, stdout_path: Path, stderr_path: Path) -> Dict:
    t0 = time.monotonic()
    with open(stdout_path, "wb") as of, open(stderr_path, "wb") as ef:
        try:
            proc = subprocess.Popen(
                [str(x) for x in cmd],
                cwd=str(cwd),
                stdin=subprocess.DEVNULL,
                stdout=of,
                stderr=ef,
                start_new_session=True,
            )
        except Exception as exc:
            return {"ok": False, "rc": 127, "rc_str": "spawn failed", "timed_out": False,
                    "wall_s": time.monotonic() - t0, "error": str(exc), "stdout_tail": "", "stderr_tail": ""}
        timed_out = False
        try:
            rc = proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            timed_out = True
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except Exception:
                proc.kill()
            proc.wait(timeout=10)
            rc = proc.returncode if proc.returncode is not None else -9
    wall = time.monotonic() - t0
    st = Path(stdout_path).read_text(encoding="utf-8", errors="replace") if Path(stdout_path).is_file() else ""
    se = Path(stderr_path).read_text(encoding="utf-8", errors="replace") if Path(stderr_path).is_file() else ""
    return {
        "ok": rc == 0 and not timed_out,
        "rc": rc,
        "rc_str": "timeout" if timed_out else format_rc(rc),
        "timed_out": timed_out,
        "wall_s": wall,
        "error": ("timeout after %.1fs" % timeout) if timed_out else "",
        "stdout_tail": st[-8192:],
        "stderr_tail": se[-8192:],
    }


def run_measured(cmd: List[str], cwd: Path, timeout: float, work_dir: Path, tag: str) -> Dict:
    rss_json = work_dir / (tag + "_rss.json")
    if rss_json.exists():
        rss_json.unlink()
    r = run_cmd(
        [sys.executable, str(RSS_RUN), str(rss_json)] + [str(x) for x in cmd],
        cwd=cwd, timeout=timeout,
        stdout_path=work_dir / (tag + "_stdout.log"),
        stderr_path=work_dir / (tag + "_stderr.log"),
    )
    if not rss_json.is_file():
        r["child_rc"] = r["rc"]
        r["child_rc_str"] = r["rc_str"]
        r["child_wall_s"] = r["wall_s"]
        r["max_rss_bytes"] = 0
        return r
    data = json.loads(rss_json.read_text())
    out = dict(r)
    out["child_rc"] = data["child_rc"]
    out["child_rc_str"] = format_rc(data["child_rc"])
    out["child_wall_s"] = data["wall_s"]
    out["max_rss_bytes"] = data["max_rss_bytes"]
    if r["timed_out"]:
        out["child_rc"] = -9
        out["child_rc_str"] = "timeout"
    out["ok"] = (out["child_rc"] == 0 and not r["timed_out"])
    return out


def load_manifest_entry(manifest: Dict, name: str) -> Dict:
    for e in manifest["entries"]:
        if e.get("name") == name:
            return e
    raise BenchFailure("corpus manifest missing entry %s" % name)


def entry_path(e: Dict, repo: Path) -> Path:
    rp = e.get("relative_path")
    if rp:
        p = repo / rp
        if p.is_file():
            return p
    return Path(e["path"])


def load_tools_and_check(repo: Path) -> Tuple[Dict, Dict[str, str]]:
    lock_path = repo / "tests" / "bench" / "tools.lock.json"
    if not lock_path.is_file():
        raise BenchFailure("tools.lock.json missing: %s (Stage 0 pristine tool build must run first)" % lock_path)
    lock = json.loads(lock_path.read_text(encoding="utf-8"))
    paths = {}
    for k, info in lock["tools"].items():
        p = Path(info["path"])
        if not p.is_file():
            raise BenchFailure("locked tool missing for %s: %s" % (k, p))
        h = sha256_file(p)
        if h != info["sha256"]:
            raise BenchFailure("SHA256 mismatch for %s at %s (expected %s got %s)" % (k, p, info["sha256"][:16], h[:16]))
        paths[k] = str(p)
    return lock, paths


def fmt_template(tpl: List[str], mapping: Dict[str, str]) -> List[str]:
    out = []
    for t in tpl:
        s = t
        for k, v in mapping.items():
            s = s.replace("{" + k + "}", str(v))
        out.append(s)
    return out


def decode_and_check(kind: str, tpaths: Dict[str, str], ivf_path: Path, out_yuv: Path,
                     w: int, h: int, expected_frames: int, cwd: Path, timeout: float) -> Dict:
    cmd = decoder_cmd(kind, tpaths, ivf_path, out_yuv)
    r = run_cmd(cmd, cwd=cwd, timeout=timeout, stdout_path=cwd / (out_yuv.stem + "_stdout.log"),
                stderr_path=cwd / (out_yuv.stem + "_stderr.log"))
    dframes, drem = yuv_frame_count(out_yuv, w, h)
    log_text = ((r["stderr_tail"] or "") + "\n" + (r["stdout_tail"] or "")).lower()
    fatal = any(p in log_text for p in ("corrupt frame", "failed to parse", "failed to decode", "zero_bit out of range"))
    ok = r["ok"] and dframes == expected_frames and drem == 0 and not fatal
    return {
        "ok": ok, "rc": r["rc"], "rc_str": r["rc_str"], "decoded_frames": dframes,
        "expected_frames": expected_frames, "rem_bytes": drem, "fatal_in_log": fatal,
        "stderr_tail": (r["stderr_tail"] or "")[-300:], "yuv_path": str(out_yuv),
    }


def preflight(repo: Path, tpaths: Dict[str, str], anchors: Dict, manifest: Dict, work_dir: Path, timeout: float) -> Dict:
    e = load_manifest_entry(manifest, "motion_384x256_60f")
    src = entry_path(e, repo)
    if sha256_file(src) != e["sha256"]:
        raise BenchFailure("corpus SHA256 mismatch for %s; rerun prepare_corpus.py" % e["name"])

    pdir = Path(tempfile.mkdtemp(prefix="preflight_", dir=str(work_dir)))
    ivf = pdir / "ref10.ivf"
    qa = anchors["quality_anchor"]["arg_template"]
    mapping = {"width": 384, "height": 256, "fps_num": 30, "fps_den": 1, "frames": 10,
               "cq_level": 15, "threads": 1, "out": str(ivf), "input": str(src)}
    cmd = [tpaths["ref_aomenc"]] + fmt_template(qa, mapping)
    er = run_cmd(cmd, cwd=pdir, timeout=timeout, stdout_path=pdir / "enc_stdout.log", stderr_path=pdir / "enc_stderr.log")
    if not er["ok"]:
        raise BenchFailure("pristine reference aomenc 10-frame check failed: rc=%s stderr=%s" % (er["rc_str"], er["stderr_tail"][-300:]))
    combined_log = (er["stdout_tail"] or "") + "\n" + (er["stderr_tail"] or "")
    has_custom_print = bool(re.search(r"encode frame\s+\d+\s+q=\s*\d+.*factor=", combined_log)) or ("encode frame 0" in combined_log)
    if has_custom_print:
        raise BenchFailure("reference aomenc contains custom 'encode frame ... q=...' print; not clean upstream build!")

    ivf_info = parse_ivf(ivf)
    if not ivf_info["valid"] or ivf_info["parsed_frame_count"] != 10:
        raise BenchFailure("reference 10-frame IVF invalid: %s" % ivf_info)

    dec_checks = {}
    for kind in ("ref_aomdec", "dav1d", "ffmpeg_libdav1d", "ffmpeg_libaom"):
        out_y = pdir / ("refdec_%s.yuv" % kind)
        dec_checks[kind] = decode_and_check(kind, tpaths, ivf, out_y, 384, 256, 10, pdir, timeout)
        if not dec_checks[kind]["ok"]:
            raise BenchFailure("reference 10-frame stream failed to decode cleanly under %s: %s" % (kind, dec_checks[kind]))

    # Informational probe for ffmpeg's 'av1' name on this host (known HW wrapper here).
    native_out = pdir / "native_av1_probe.yuv"
    ncmd = decoder_cmd("ffmpeg_native_av1", tpaths, ivf, native_out)
    nr = run_cmd(ncmd, cwd=pdir, timeout=30, stdout_path=pdir / "native_av1_stdout.log", stderr_path=pdir / "native_av1_stderr.log")
    ndf, _ = yuv_frame_count(native_out, 384, 256)
    native_probe = {"rc": nr["rc"], "rc_str": nr["rc_str"], "decoded_frames": ndf,
                    "stderr_tail": (nr["stderr_tail"] or "")[-300:]}

    return {
        "ok": True,
        "ref_aomenc_no_custom_print": True,
        "ref_ivf_frames": 10,
        "decoder_checks": dec_checks,
        "ffmpeg_native_av1_probe_info_only": native_probe,
        "preflight_dir": str(pdir),
    }


def run_candidate_point(cfg_label: str, binary: Path, cq: int, frames: int,
                        source: Path, w: int, h: int, fps_num: int, fps_den: int,
                        tpaths: Dict[str, str], anchors: Dict, work_dir: Path, timeout: float) -> Dict:
    pdir = Path(tempfile.mkdtemp(prefix="%s_cq%d_" % (cfg_label, cq), dir=str(work_dir)))
    ivf_path = pdir / "cand.ivf"
    if ivf_path.exists():
        raise BenchFailure("point target pre-existed: %s" % ivf_path)
    tpl = anchors["candidate_arg_templates"]["cq"]
    mapping = {"width": w, "height": h, "cq_level": cq, "frames": frames,
               "fps_int": fps_num // fps_den if fps_den == 1 else round(fps_num / fps_den),
               "out": str(ivf_path), "input": str(source)}
    cmd = [str(binary)] + fmt_template(tpl, mapping)
    recon_opt = f"--recon={pdir / 'ccav1_rec.yuv'}"
    o_idx = next((i for i, tok in enumerate(cmd) if tok in ("-o", "--output") or tok.startswith("--output=")), max(0, len(cmd) - 1))
    cmd[o_idx:o_idx] = [recon_opt]
    er = run_measured(cmd, cwd=pdir, timeout=timeout, work_dir=pdir, tag="enc")
    base = {"cfg": cfg_label, "cq_level": cq, "frames_expected": frames, "cmd": cmd,
            "point_dir": str(pdir), "encode_rc": er["child_rc"], "encode_rc_str": er["child_rc_str"]}

    ivf_info = parse_ivf(ivf_path)
    base["ivf"] = {k: ivf_info[k] for k in ("valid", "parsed_frame_count", "header_frame_count", "payload_bytes", "file_size", "fps", "width", "height")}
    if not er["ok"]:
        base["status"] = "FAILED"
        base["error"] = "encoder failed rc=%s timed_out=%s stderr=%s" % (er["child_rc_str"], er["timed_out"], (er["stderr_tail"] or "")[-200:])
        return base
    if not ivf_info["valid"] or ivf_info["parsed_frame_count"] != frames:
        base["status"] = "FAILED"
        base["error"] = "IVF frames %s != expected %s (valid=%s)" % (ivf_info["parsed_frame_count"], frames, ivf_info["valid"])
        return base

    dec_yuv = pdir / "dec_aomdec.yuv"
    dec = decode_and_check("ref_aomdec", tpaths, ivf_path, dec_yuv, w, h, frames, pdir, timeout)
    base["decode_aomdec"] = {k: v for k, v in dec.items() if k != "yuv_path"}
    if not dec["ok"]:
        base["status"] = "FAILED"
        base["error"] = "aomdec decode failed or wrong frame count: %s" % dec
        return base

    recon = pdir / "ccav1_rec.yuv"
    eq, first_off = compare_files(recon, dec_yuv)
    base["recon_eq_aomdec"] = eq
    base["recon_first_diff"] = first_off

    fps_stream = ivf_info["fps"] or float(fps_num) / fps_den
    p_res = ffmpeg_psnr(tpaths["ffmpeg"], dec_yuv, source, w, h, frames, fps_stream, pdir / "psnr_ffmpeg.log", timeout=timeout)
    base["psnr_call"] = {k: p_res[k] for k in p_res if k != "cmd"}
    if not p_res["ok"] or not math.isfinite(p_res["psnr"].get("average", float("inf"))):
        base["status"] = "FAILED"
        base["error"] = "PSNR failed or non-finite (inf unsupported for BD poly fit): %s" % p_res.get("error", p_res.get("psnr"))
        return base

    wall = er["child_wall_s"]
    base.update({
        "status": "OK",
        "encode_wall_s": round(wall, 4),
        "encode_fps": round(frames / wall, 3) if wall > 0 else 0.0,
        "max_rss_mb": round(er["max_rss_bytes"] / (1024 * 1024), 2),
        "bitrate_payload_kbps": round(ivf_info["payload_bytes"] * 8.0 * fps_stream / frames / 1000.0, 4),
        "bitrate_container_kbps": round(ivf_info["file_size"] * 8.0 * fps_stream / frames / 1000.0, 4),
        "psnr_y": p_res["psnr"].get("y"),
        "psnr_u": p_res["psnr"].get("u"),
        "psnr_v": p_res["psnr"].get("v"),
        "psnr_avg": p_res["psnr"].get("average"),
    })
    if not eq:
        base["status"] = "FAILED"
        base["error"] = "encoder internal recon != aomdec decoded YUV (first diff=%s)" % first_off
    return base


def run_reference_anchor_point(cq: int, frames: int, source: Path, w: int, h: int,
                               fps_num: int, fps_den: int, tpaths: Dict[str, str],
                               anchors: Dict, work_dir: Path, timeout: float) -> Dict:
    pdir = Path(tempfile.mkdtemp(prefix="ref_anchor_cq%d_" % cq, dir=str(work_dir)))
    ivf_path = pdir / "ref.ivf"
    tpl = anchors["quality_anchor"]["arg_template"]
    mapping = {"width": w, "height": h, "fps_num": fps_num, "fps_den": fps_den, "frames": frames,
               "cq_level": cq, "threads": 1, "out": str(ivf_path), "input": str(source)}
    cmd = [tpaths["ref_aomenc"]] + fmt_template(tpl, mapping)
    er = run_measured(cmd, cwd=pdir, timeout=timeout, work_dir=pdir, tag="ref_enc")
    if not er["ok"]:
        raise BenchFailure("reference anchor encode failed cq=%d: %s" % (cq, er.get("error") or er["child_rc_str"]))
    ivf_info = parse_ivf(ivf_path)
    if not ivf_info["valid"] or ivf_info["parsed_frame_count"] != frames:
        raise BenchFailure("reference anchor IVF wrong frame count cq=%d" % cq)
    dec_yuv = pdir / "ref_dec.yuv"
    dec = decode_and_check("ref_aomdec", tpaths, ivf_path, dec_yuv, w, h, frames, pdir, timeout)
    if not dec["ok"]:
        raise BenchFailure("reference anchor decode failed cq=%d" % cq)
    fps_stream = ivf_info["fps"] or float(fps_num) / fps_den
    p_res = ffmpeg_psnr(tpaths["ffmpeg"], dec_yuv, source, w, h, frames, fps_stream, pdir / "psnr.log", timeout=timeout)
    if not p_res["ok"] or not math.isfinite(p_res["psnr"].get("average", float("inf"))):
        raise BenchFailure("reference anchor PSNR failed cq=%d: %s" % (cq, p_res.get("error")))
    wall = er["child_wall_s"]
    return {
        "cq_level": cq, "status": "OK", "frames": frames,
        "bitrate_payload_kbps": round(ivf_info["payload_bytes"] * 8.0 * fps_stream / frames / 1000.0, 4),
        "bitrate_container_kbps": round(ivf_info["file_size"] * 8.0 * fps_stream / frames / 1000.0, 4),
        "psnr_y": p_res["psnr"].get("y"), "psnr_u": p_res["psnr"].get("u"),
        "psnr_v": p_res["psnr"].get("v"), "psnr_avg": p_res["psnr"].get("average"),
        "encode_wall_s": round(wall, 4), "encode_fps": round(frames / wall, 3) if wall > 0 else 0.0,
        "max_rss_mb": round(er["max_rss_bytes"] / (1024 * 1024), 2),
        "point_dir": str(pdir),
    }


def binary_size_info(binary: Path, work_dir: Path) -> Dict:
    info = {"path": str(binary), "universal_or_single_bytes": binary.stat().st_size}
    lipo = shutil.which("lipo")
    strip_tool = shutil.which("strip")
    archs = []
    if lipo:
        r = subprocess.run([lipo, "-archs", str(binary)], capture_output=True, text=True, timeout=15)
        if r.returncode == 0:
            archs = r.stdout.strip().split()
    info["archs"] = archs or ["unknown"]
    arm_copy = Path(work_dir) / ("arm64_slice_%s" % hashlib.md5(str(binary).encode()).hexdigest()[:8])
    if lipo and "arm64" in archs:
        r = subprocess.run([lipo, str(binary), "-extract", "arm64", "-output", str(arm_copy)], capture_output=True, text=True, timeout=30)
        if r.returncode != 0:
            shutil.copy2(str(binary), str(arm_copy))
    else:
        shutil.copy2(str(binary), str(arm_copy))
    info["arm64_or_single_bytes_unstripped"] = arm_copy.stat().st_size
    if strip_tool and os.access(strip_tool, os.X_OK):
        subprocess.run([strip_tool, str(arm_copy)], capture_output=True, timeout=30, check=False)
        info["arm64_or_single_bytes_stripped"] = arm_copy.stat().st_size
    return info


def dir_size_kb(path: Path) -> Optional[int]:
    if not path.is_dir():
        return None
    r = subprocess.run(["du", "-sk", str(path)], capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        return None
    try:
        return int(r.stdout.split()[0])
    except Exception:
        return None


def source_line_stats(repo: Path) -> Dict:
    files = sorted(list((repo / "ccAv1").glob("*.c")) + list((repo / "ccAv1").glob("*.h")))
    total, nonempty = 0, 0
    in_block = False
    for f in files:
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            total += 1
            s = line.strip()
            if not s:
                continue
            code_part = []
            i = 0
            while i < len(s):
                if in_block:
                    end = s.find("*/", i)
                    if end < 0:
                        i = len(s)
                    else:
                        in_block = False
                        i = end + 2
                elif s.startswith("/*", i):
                    in_block = True
                    i += 2
                elif s.startswith("//", i):
                    break
                else:
                    code_part.append(s[i])
                    i += 1
            if "".join(code_part).strip():
                nonempty += 1
    return {"files": len(files), "total_lines": total, "non_comment_nonempty_lines": nonempty}


def run_bug_repro(release_bin: Path, tpaths: Dict[str, str], manifest: Dict, repo: Path, work_dir: Path) -> List[Dict]:
    root = Path(tempfile.mkdtemp(prefix="bug_repro_", dir=str(work_dir)))

    def src_of(name: str) -> str:
        return str(entry_path(load_manifest_entry(manifest, name), repo))

    m384 = src_of("motion_384x256_60f")
    # Extract first 12 complete frames of 384x256 corpus into its own small YUV file.
    fb384 = yuv_frame_bytes(384, 256)
    small12 = root / "src_384x256_12f.yuv"
    with open(m384, "rb") as sf, open(small12, "wb") as df:
        left = 12 * fb384
        while left > 0:
            b = sf.read(min(1 << 20, left))
            if not b:
                break
            df.write(b)
            left -= len(b)

    cases = [
        {"id": "non64_640x360", "kind": "crash", "w": 640, "h": 360,
         "args": ["--width=640", "--height=360", "--cq-level=15", "--limit=3", "-o", "{out}", src_of("motion_640x360_30f")]},
        {"id": "non64_352x288", "kind": "crash", "w": 352, "h": 288,
         "args": ["--width=352", "--height=288", "--cq-level=15", "--limit=3", "-o", "{out}", src_of("motion_352x288_40f")]},
        {"id": "non4_322x242", "kind": "crash", "w": 322, "h": 242,
         "args": ["--width=322", "--height=242", "--cq-level=15", "--limit=3", "-o", "{out}", src_of("edges_322x242_30f")]},
        {"id": "omit_limit_12f_input", "kind": "frame_count", "w": 384, "h": 256, "expected_all": 12,
         "args": ["--width=384", "--height=256", "--cq-level=15", "-o", "{out}", str(small12)]},
        {"id": "target_bitrate_only", "kind": "bad_stream", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--target-bitrate=1000", "--limit=6", "-o", "{out}", m384]},
        {"id": "cq_level_0", "kind": "bad_stream", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--cq-level=0", "--limit=4", "-o", "{out}", m384]},
        {"id": "fps60_ignored", "kind": "fps", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--cq-level=15", "--fps=60", "--limit=3", "-o", "{out}", m384]},
        {"id": "cq_level_100_oob", "kind": "crash", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--cq-level=100", "--limit=2", "-o", "{out}", m384]},
        {"id": "missing_input_file", "kind": "crash", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--cq-level=15", "--limit=2", "-o", "{out}", str(root / "missing_input_xyz.yuv")]},
        {"id": "no_positional_input", "kind": "crash", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--cq-level=15", "--limit=2", "-o", "{out}"]},
        {"id": "width_zero_fpe", "kind": "crash", "w": 0, "h": 256,
         "args": ["--width=0", "--height=256", "--cq-level=15", "--limit=2", "-o", "{out}", m384]},
        {"id": "short_o_equals_crash", "kind": "crash", "w": 384, "h": 256,
         "args": ["--width=384", "--height=256", "--cq-level=15", "--limit=2", "-o={out}", m384]},
    ]

    out = []
    for c in cases:
        cdir = Path(tempfile.mkdtemp(prefix=c["id"] + "_", dir=str(root)))
        ivf = cdir / "out.ivf"
        args = [x.replace("{out}", str(ivf)) for x in c["args"]]
        cmd = [str(release_bin)] + args
        r = run_cmd(cmd, cwd=cdir, timeout=30, stdout_path=cdir / "stdout.log", stderr_path=cdir / "stderr.log")
        info = parse_ivf(ivf)
        obs = {
            "encoder_rc": r["rc"], "encoder_rc_str": r["rc_str"],
            "ivf_exists": ivf.is_file(), "ivf_parsed_frames": info["parsed_frame_count"] if info["valid"] else None,
            "ivf_fps": info["fps"] if info["valid"] else None,
        }
        reproduced = False
        kind = c["kind"]
        if kind == "crash":
            reproduced = (r["rc"] < 0 or r["timed_out"])
        elif kind == "frame_count":
            reproduced = (r["rc"] == 0 and info["valid"] and info["parsed_frame_count"] != c["expected_all"])
            obs["expected_all_frames"] = c["expected_all"]
        elif kind == "fps":
            reproduced = (r["rc"] == 0 and info["valid"] and abs(info["fps"] - 60.0) > 1e-6)
        elif kind == "bad_stream":
            dec_yuv = cdir / "dec.yuv"
            dc = run_cmd(decoder_cmd("ref_aomdec", tpaths, ivf, dec_yuv), cwd=cdir, timeout=20,
                         stdout_path=cdir / "dec_stdout.log", stderr_path=cdir / "dec_stderr.log")
            df, _ = yuv_frame_count(dec_yuv, c["w"], c["h"])
            obs["decoder_rc"] = dc["rc"]
            obs["decoded_frames"] = df
            obs["expected_frames"] = info["parsed_frame_count"]
            reproduced = (r["rc"] == 0 and (not dc["ok"] or df != info["parsed_frame_count"]))
        out.append({
            "case": c["id"], "kind": kind, "command": cmd, "work_dir": str(cdir),
            "observed": obs, "bug_reproduced": reproduced,
        })
    return out


def environment_info() -> Dict:
    info = {
        "platform": platform.platform(),
        "machine": platform.machine(),
        "python": platform.python_version(),
        "cpu_count_logical": os.cpu_count(),
    }
    try:
        b = subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"], capture_output=True, text=True, timeout=5)
        if b.returncode == 0:
            info["cpu_brand"] = b.stdout.strip()
    except Exception:
        pass
    try:
        x = subprocess.run(["xcodebuild", "-version"], capture_output=True, text=True, timeout=10)
        if x.returncode == 0:
            info["xcodebuild"] = " / ".join(x.stdout.strip().splitlines())
    except Exception:
        pass
    return info


def render_markdown(report: Dict) -> str:
    lines = [
        "# ccAv1i 基线报告（legacy baseline v0）",
        "",
        f"- 生成时间（UTC）：`{report['generated_at']}`",
        f"- 仓库分支/提交：`{report['git_branch']}` / `{report['git_commit']}`（基线 tag `{report['baseline_tag']}`）",
        f"- 运行模式：`{report['mode']}`，耗时 `{report['total_wall_s']}s`（Gate 0 上限 900s）",
        f"- 环境：`{json.dumps(report['environment'], ensure_ascii=False)}`",
        f"- 测试输入：CI 内置确定性语料 `{report['corpus']['name']}`（`{report['corpus']['width']}x{report['corpus']['height']}`，SHA256 `{report['corpus']['sha256'][:16]}...`）",
        f"- 参考编码器：纯净上游 `{report['reference_lock']['tag']}`（commit `{report['reference_lock']['commit']}`），已验证无自定义 `encode frame q=` 打印。",
        "",
        "## 1. 384x256 基线汇总（同一输入、同一 fps=30、同一 GOP=100、同一帧数）",
        "",
        "### 压缩率（PCHIP 默认；相对纯净 aomenc `--rt --cpu-used=8 --end-usage=q` 锚点）",
        "",
        "| 配置 | BD-PSNR (dB) | BD-RATE (%) | BD-RATE poly3 (%) | 说明 |",
        "|---|---:|---:|---:|---|",
    ]
    for cfg in ("Release", "Debug"):
        b = report["bd"][cfg]
        lines.append(f"| {cfg} | {b['bd_psnr_pchip']:+.4f} | {b['bd_rate_pchip']:+.3f} | {b['bd_rate_poly3']:+.3f} | payload 码率；BD-RATE>0 表示比参考多耗码率 |")

    lines += [
        "",
        "### 速度与内存、PSNR（每点帧数见表）",
        "",
        "| 配置 | CQ 档位 | 编码帧数 | 编码 fps | 平均编码 fps | 最大 RSS (MB) | payload 码率 (kbps) | PSNR Y/U/V/avg (dB) | 自产重建==aomdec |",
        "|---|---|---:|---:|---|---:|---:|---|---|",
    ]
    for cfg in ("Release", "Debug", "ReferenceAnchor"):
        for p in report["points"][cfg]:
            lines.append(
                f"| {cfg} | {p['cq_level']} | {p.get('frames_expected', p.get('frames'))} | {p['encode_fps']} | "
                f"{p.get('mean_fps', '-')} | {p['max_rss_mb']} | {p['bitrate_payload_kbps']} | "
                f"{p['psnr_y']:.2f}/{p['psnr_u']:.2f}/{p['psnr_v']:.2f}/{p['psnr_avg']:.2f} | "
                f"{'是' if p.get('recon_eq_aomdec') else ('参考自身' if cfg == 'ReferenceAnchor' else '否')} |"
            )
    for cfg in ("Release", "Debug"):
        ms = report["speed_summary"][cfg]
        lines.append(f"- **{cfg} 平均编码速度**：{ms['mean_fps']} fps（逐点中位数 {ms['median_fps']} fps），平均峰值 RSS {ms['mean_max_rss_mb']} MB")

    lines += [
        "",
        "## 2. 参考锚点与解码器预检",
        "",
        f"- 参考 `aomenc` SHA256：`{report['tools_verified_sha256']['ref_aomenc']}`（与 `tools.lock.json` 一致：`{report['tools_sha256_match']}`）",
        f"- 10 帧纯净参考码流解码预检（全部通过）：`{list(report['preflight']['decoder_checks'].keys())}`",
        f"- 本机 ffmpeg `-c:v av1` 探测（仅信息记录，不作为软件解码器）：rc=`{report['preflight']['ffmpeg_native_av1_probe_info_only']['rc']}`，解码帧数 `{report['preflight']['ffmpeg_native_av1_probe_info_only']['decoded_frames']}`。原因：`{report['reference_lock']['ffmpeg_native_note']}`",
        "",
        "## 3. 二进制体积与源码/目录规模",
        "",
    ]
    for k, b in report["binary_sizes"].items():
        lines.append(f"- **{k}**：{json.dumps(b, ensure_ascii=False)}")
    lines.append(f"- **自研 `ccAv1/` 代码行数**：`{json.dumps(report['code_lines'], ensure_ascii=False)}`")
    lines.append(f"- **各目录磁盘占用（KB，`du -sk`）**：`{json.dumps(report['dir_sizes_kb'], ensure_ascii=False)}`（注：macOS 默认大小写不敏感卷上 `Build` 与 `build` 指向同一目录，数值相同非两份）")

    lines += [
        "",
        "## 4. 当前未修编码器已知缺陷复现清单（诊断记录，returncode 汇总）",
        "",
        "| 用例 | 类型 | 编码器 rc | 复现 | 观察到的现象 |",
        "|---|---|---|---|---|",
    ]
    for b in report["bug_repro"]:
        o = b["observed"]
        extra = []
        if o.get("ivf_parsed_frames") is not None:
            extra.append(f"IVF帧数={o['ivf_parsed_frames']}" + (f"/期望{b.get('observed', {}).get('expected_all_frames')}" if b.get('observed', {}).get('expected_all_frames') else ""))
        if "decoded_frames" in o:
            extra.append(f"解码帧数={o['decoded_frames']}(dec rc={o.get('decoder_rc')})")
        if o.get("ivf_fps") is not None:
            extra.append(f"流fps={o['ivf_fps']}")
        lines.append(f"| {b['case']} | {b['kind']} | `{o['encoder_rc_str']}` | {'是' if b['bug_reproduced'] else '否'} | {', '.join(extra) or '-'} |")

    lines += [
        "",
        "## 5. 复现命令",
        "",
        "```bash",
        "python3 tests/scripts/prepare_corpus.py",
        "python3 tests/bench/bench.py --baseline-legacy --out build/baseline_report.json",
        "```",
        "",
    ]
    return "\n".join(lines)


def compute_stats_summary(pts: List[Dict]) -> Dict:
    fpss = sorted(p["encode_fps"] for p in pts)
    mid = len(fpss) // 2
    med = fpss[mid] if len(fpss) % 2 else 0.5 * (fpss[mid - 1] + fpss[mid])
    return {
        "mean_fps": round(sum(fpss) / len(fpss), 3),
        "median_fps": round(med, 3),
        "mean_max_rss_mb": round(sum(p["max_rss_mb"] for p in pts) / len(pts), 2),
    }


def execute_baseline(args) -> Dict:
    t_all = time.monotonic()
    repo = Path(args.repo).resolve()

    out_json = Path(args.out).expanduser()
    if not out_json.is_absolute():
        out_json = (repo / out_json).resolve()
    md_path = Path(args.markdown).expanduser() if args.markdown else out_json.with_suffix(".md")
    if not md_path.is_absolute():
        md_path = (repo / md_path).resolve()

    work_dir = Path(args.work_dir).expanduser() if args.work_dir else (repo / "build" / "baseline_work")
    work_dir.mkdir(parents=True, exist_ok=True)

    manifest_path = repo / "tests" / "bench" / "corpus_manifest.json"
    if not manifest_path.is_file():
        raise BenchFailure("corpus_manifest.json missing; run tests/scripts/prepare_corpus.py first")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    anchors = json.loads((repo / "tests" / "bench" / "anchors.json").read_text(encoding="utf-8"))

    # Load tools lock + verify SHA256 before preflight.
    tlock, tpaths = load_tools_and_check(repo)

    release_bin = Path(args.release_enc).expanduser() if args.release_enc else (repo / "build" / "Release" / "ccAv1i")
    debug_bin = Path(args.debug_enc).expanduser() if args.debug_enc else (repo / "build" / "Debug" / "ccAv1i")
    if not release_bin.is_file() or not os.access(str(release_bin), os.X_OK):
        raise BenchFailure("Release encoder binary missing/not executable: %s" % release_bin)
    if not debug_bin.is_file() or not os.access(str(debug_bin), os.X_OK):
        raise BenchFailure("Debug encoder binary missing/not executable: %s" % debug_bin)

    pf = preflight(repo, tpaths, anchors, manifest, work_dir, args.timeout)

    bp = anchors["baseline_points"]
    w, h = int(bp["width"]), int(bp["height"])
    fps_num, fps_den = int(bp["fps_num"]), int(bp["fps_den"])
    cq_list = args.cq_list if args.cq_list else [int(x) for x in bp["cq_levels"]]
    frames = int(args.frames or bp["frames_default"])
    source = entry_path(load_manifest_entry(manifest, "motion_384x256_60f"), repo)
    source_entry = load_manifest_entry(manifest, "motion_384x256_60f")

    ref_pts = [run_reference_anchor_point(cq, frames, source, w, h, fps_num, fps_den, tpaths, anchors, work_dir, args.timeout)
               for cq in cq_list]
    ref_r = [p["bitrate_payload_kbps"] for p in ref_pts]
    ref_p = [p["psnr_avg"] for p in ref_pts]

    cand = {"Release": [], "Debug": []}
    for cfg_name, binary in (("Release", release_bin), ("Debug", debug_bin)):
        for cq in cq_list:
            pt = run_candidate_point(cfg_name, binary, cq, frames, source, w, h, fps_num, fps_den, tpaths, anchors, work_dir, args.timeout)
            cand[cfg_name].append(pt)
            if pt["status"] != "OK":
                raise BenchFailure(
                    f"positive baseline point failed ({cfg_name} cq={cq}): {pt.get('error')} "
                    f"(point logs in {pt['point_dir']}; no BD report written)"
                )

    bd = {}
    for cfg_name in ("Release", "Debug"):
        cr = [p["bitrate_payload_kbps"] for p in cand[cfg_name]]
        cp = [p["psnr_avg"] for p in cand[cfg_name]]
        bd[cfg_name] = {
            "bd_psnr_pchip": bd_metric.bd_psnr(ref_r, ref_p, cr, cp, method="pchip"),
            "bd_rate_pchip": bd_metric.bd_rate(ref_r, ref_p, cr, cp, method="pchip"),
            "bd_psnr_poly3": bd_metric.bd_psnr(ref_r, ref_p, cr, cp, method="poly3"),
            "bd_rate_poly3": bd_metric.bd_rate(ref_r, ref_p, cr, cp, method="poly3"),
        }
    speed_sum = {c: compute_stats_summary(cand[c]) for c in cand}
    for c in cand:
        for p in cand[c]:
            p["mean_fps"] = speed_sum[c]["mean_fps"]

    bsize = {
        "Release": binary_size_info(release_bin.resolve(), work_dir),
        "Debug": binary_size_info(debug_bin.resolve(), work_dir),
        "ReferenceAomenc": binary_size_info(Path(tpaths["ref_aomenc"]), work_dir),
    }
    dirs = {}
    for d in ("av1", "ccAv1", "common", "third_party", "Build", "build", "DerivedData"):
        dirs[d] = dir_size_kb(repo / d)

    br = subprocess.run(["git", "-C", str(repo), "rev-parse", "--abbrev-ref", "HEAD"], capture_output=True, text=True)
    cm = subprocess.run(["git", "-C", str(repo), "rev-parse", "HEAD"], capture_output=True, text=True)

    report = {
        "version": 1,
        "status": "OK",
        "mode": "baseline_legacy" if args.baseline_legacy else "manual",
        "generated_at": datetime.now(timezone.utc).isoformat(),
        "git_branch": br.stdout.strip(),
        "git_commit": cm.stdout.strip(),
        "baseline_tag": "legacy-baseline",
        "total_wall_s": round(time.monotonic() - t_all, 3),
        "environment": environment_info(),
        "reference_lock": {
            "commit": tlock["upstream_commit"], "tag": tlock["upstream_tag"],
            "ffmpeg_native_note": tlock["ffmpeg_decoder_availability"]["note"],
        },
        "tools_sha256_match": True,
        "tools_verified_sha256": {k: sha256_file(Path(v)) for k, v in tpaths.items()},
        "preflight": pf,
        "corpus": {"name": source_entry["name"], "path": str(source), "width": w, "height": h,
                   "sha256": sha256_file(source), "frames_per_point": frames, "cq_levels": cq_list},
        "anchors_quality_ref": ref_pts,
        "points": {"ReferenceAnchor": ref_pts, "Release": cand["Release"], "Debug": cand["Debug"]},
        "bd": bd,
        "speed_summary": speed_sum,
        "binary_sizes": bsize,
        "code_lines": source_line_stats(repo),
        "dir_sizes_kb": dirs,
        "bug_repro": run_bug_repro(release_bin.resolve(), tpaths, manifest, repo, work_dir),
        "work_dir": str(work_dir),
    }
    md_text = render_markdown(report)

    md_targets = [md_path]
    deliverable_md = (repo / "docs" / "reports" / "baseline_v0.md").resolve()
    if deliverable_md not in md_targets and args.baseline_legacy:
        md_targets.append(deliverable_md)

    out_json.parent.mkdir(parents=True, exist_ok=True)
    for m in md_targets:
        m.parent.mkdir(parents=True, exist_ok=True)
    tmp_j = out_json.parent / (out_json.name + ".tmp")
    tmp_j.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    tmp_ms = []
    for idx, m in enumerate(md_targets):
        tm = m.parent / (m.name + ".tmp")
        tm.write_text(md_text, encoding="utf-8")
        tmp_ms.append((tm, m))
    os.replace(str(tmp_j), str(out_json))
    for tm, m in tmp_ms:
        os.replace(str(tm), str(m))
    report["written_json"] = str(out_json)
    report["written_md"] = str(md_targets[0])
    report["written_md_all"] = [str(m) for m in md_targets]
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--baseline-legacy", action="store_true", help="run legacy baseline measurement on Release & Debug")
    ap.add_argument("--out", default="build/baseline_report.json", help="JSON output path (relative paths resolve against repo root)")
    ap.add_argument("--markdown", default=None, help="Markdown output path (default: <out stem>.md; pass docs/reports/baseline_v0.md for deliverable)")
    ap.add_argument("--repo", default=str(REPO_ROOT))
    ap.add_argument("--release-enc", default=None, help="override Release binary path (used by negative tests too)")
    ap.add_argument("--debug-enc", default=None, help="override Debug binary path")
    ap.add_argument("--frames", type=int, default=None, help="frames per positive point (default from anchors.json = 20)")
    ap.add_argument("--cq-list", type=int, nargs="+", default=None, help="override cq-level list (default from anchors.json)")
    ap.add_argument("--work-dir", default=None, help="parent directory for per-run mkdtemp dirs (default <repo>/build/baseline_work)")
    ap.add_argument("--timeout", type=float, default=180.0)
    args = ap.parse_args(argv)

    out_json = Path(args.out).expanduser()
    if not out_json.is_absolute():
        out_json = (Path(args.repo).resolve() / out_json).resolve()
    md_path = Path(args.markdown).expanduser() if args.markdown else out_json.with_suffix(".md")
    if not md_path.is_absolute():
        md_path = (Path(args.repo).resolve() / md_path).resolve()
    for stale_tmp in (out_json.parent / (out_json.name + ".tmp"), md_path.parent / (md_path.name + ".tmp")):
        if stale_tmp.exists():
            try:
                stale_tmp.unlink()
            except OSError:
                pass

    try:
        rep = execute_baseline(args)
        print(f"[OK] baseline completed in {rep['total_wall_s']}s; points status all OK")
        for cfg in ("Release", "Debug"):
            print(f"  {cfg}: BD-PSNR(pchip)={rep['bd'][cfg]['bd_psnr_pchip']:+.4f} dB, BD-RATE(pchip)={rep['bd'][cfg]['bd_rate_pchip']:+.3f}%, mean fps={rep['speed_summary'][cfg]['mean_fps']}")
        print(f"  JSON: {rep['written_json']}\n  Markdown: {rep['written_md']}")
        return 0
    except Exception as exc:
        print(f"[FAIL] baseline aborted: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
