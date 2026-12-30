"""Strict media measurement helpers for benchmark and verification scripts (stdlib only)."""

import re
import signal
import struct
import subprocess
from pathlib import Path
from typing import Dict, List, Optional, Tuple

IVF_HDR = struct.Struct("<4sHH4sHHIIII")
IVF_FH = struct.Struct("<IQ")


def format_rc(rc: int) -> str:
    if rc < 0:
        try:
            name = signal.Signals(-rc).name
        except ValueError:
            name = "SIG?"
        return "%d (%s)" % (rc, name)
    return str(rc)


def yuv_frame_bytes(w: int, h: int) -> int:
    cw, ch = (w + 1) // 2, (h + 1) // 2
    return w * h + 2 * cw * ch


def yuv_frame_count(path: Path, w: int, h: int) -> Tuple[int, int]:
    p = Path(path)
    if not p.is_file():
        return 0, 0
    fb = yuv_frame_bytes(w, h)
    sz = p.stat().st_size
    return sz // fb, sz % fb


def compare_files(a: Path, b: Path) -> Tuple[bool, Optional[int]]:
    a, b = Path(a), Path(b)
    if not a.is_file() or not b.is_file() or a.stat().st_size != b.stat().st_size:
        return False, 0
    offset = 0
    with open(a, "rb") as fa, open(b, "rb") as fb:
        while True:
            ca, cb = fa.read(1 << 20), fb.read(1 << 20)
            if not ca and not cb:
                return True, None
            if ca != cb:
                for i in range(min(len(ca), len(cb))):
                    if ca[i] != cb[i]:
                        return False, offset + i
                return False, offset + min(len(ca), len(cb))
            offset += len(ca)


def parse_ivf(path: Path) -> Dict:
    p = Path(path)
    res = {
        "path": str(p),
        "exists": p.is_file(),
        "valid": False,
        "error": "",
        "width": 0,
        "height": 0,
        "fourcc": "",
        "fps": 0.0,
        "timebase_den": 0,
        "timebase_num": 0,
        "header_frame_count": 0,
        "parsed_frame_count": 0,
        "payload_bytes": 0,
        "file_size": p.stat().st_size if p.is_file() else 0,
        "truncated": False,
        "trailing_bytes": 0,
    }
    if not p.is_file() or res["file_size"] < 32:
        res["error"] = "missing or <32B IVF"
        return res
    with open(p, "rb") as f:
        hdr = f.read(32)
        sig, _ver, hsize, fourcc, w, h, den, num, nframes, _u = IVF_HDR.unpack(hdr)
        if sig != b"DKIF" or hsize < 32 or hsize > res["file_size"]:
            res["error"] = "bad IVF signature/header_size"
            return res
        res["width"], res["height"] = w, h
        res["fourcc"] = fourcc.decode("ascii", errors="replace")
        res["timebase_den"], res["timebase_num"] = den, num
        res["fps"] = float(den) / num if num > 0 else 0.0
        res["header_frame_count"] = nframes
        off = hsize
        sizes: List[int] = []
        while off < res["file_size"]:
            rem = res["file_size"] - off
            if rem < 12:
                res["truncated"] = True
                res["trailing_bytes"] = rem
                break
            f.seek(off)
            fsize, _pts = IVF_FH.unpack(f.read(12))
            if off + 12 + fsize > res["file_size"]:
                res["truncated"] = True
                res["trailing_bytes"] = rem
                break
            sizes.append(fsize)
            off += 12 + fsize
        res["parsed_frame_count"] = len(sizes)
        res["payload_bytes"] = sum(sizes)
        res["valid"] = True
    return res


def decoder_cmd(kind: str, tools_paths: Dict[str, str], ivf: Path, out_yuv: Path) -> List[str]:
    ivf_s, out_s = str(ivf), str(out_yuv)
    if kind == "ref_aomdec":
        return [tools_paths["ref_aomdec"], "--rawvideo", "--i420", "-t", "1", "-o", out_s, ivf_s]
    if kind == "dav1d":
        return [tools_paths["dav1d"], "--demuxer", "ivf", "--muxer", "yuv", "--threads", "1", "-q", "-i", ivf_s, "-o", out_s]
    if kind == "ffmpeg_libdav1d":
        return [tools_paths["ffmpeg"], "-y", "-v", "error", "-xerror", "-c:v", "libdav1d", "-i", ivf_s, "-an", "-f", "rawvideo", "-pix_fmt", "yuv420p", out_s]
    if kind == "ffmpeg_libaom":
        return [tools_paths["ffmpeg"], "-y", "-v", "error", "-xerror", "-c:v", "libaom-av1", "-i", ivf_s, "-an", "-f", "rawvideo", "-pix_fmt", "yuv420p", out_s]
    if kind == "ffmpeg_native_av1":
        return [tools_paths["ffmpeg"], "-y", "-v", "error", "-xerror", "-c:v", "av1", "-i", ivf_s, "-an", "-f", "rawvideo", "-pix_fmt", "yuv420p", out_s]
    raise ValueError("unknown decoder kind %s" % kind)


def ffmpeg_psnr(ffmpeg: str, dec_yuv: Path, src_yuv: Path, w: int, h: int, frames: int, fps: float, log_path: Path, timeout: float = 120.0) -> Dict:
    fps_s = ("%.6f" % fps).rstrip("0").rstrip(".") if fps > 0 else "30"
    cmd = [
        ffmpeg, "-y", "-hide_banner",
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "%dx%d" % (w, h), "-r", fps_s, "-i", str(dec_yuv),
        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "%dx%d" % (w, h), "-r", fps_s, "-i", str(src_yuv),
        "-lavfi", "psnr", "-frames:v", str(frames), "-an", "-f", "null", "-",
    ]
    with open(log_path, "wb") as lf:
        proc = subprocess.Popen(cmd, cwd=str(log_path.parent), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=lf, start_new_session=True)
        try:
            rc = proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            import os
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except Exception:
                proc.kill()
            proc.wait()
            return {"ok": False, "error": "ffmpeg PSNR timeout", "rc": -9, "rc_str": format_rc(-9), "cmd": cmd}
    text = Path(log_path).read_text(encoding="utf-8", errors="replace")
    if rc != 0:
        return {"ok": False, "error": "ffmpeg PSNR rc=%d" % rc, "rc": rc, "rc_str": format_rc(rc), "stderr_tail": text[-400:], "cmd": cmd}
    lines = [l for l in text.splitlines() if "PSNR" in l and "average:" in l]
    if not lines:
        return {"ok": False, "error": "PSNR summary line missing", "rc": rc, "rc_str": format_rc(rc), "cmd": cmd}
    vals = {}
    for tok in lines[-1].split():
        if ":" in tok:
            k, v = tok.split(":", 1)
            if k in ("y", "u", "v", "average"):
                try:
                    vals[k] = float(v)
                except ValueError:
                    pass
    mframes = re.findall(r"frame=\s*(\d+)", text)
    processed = int(mframes[-1]) if mframes else None
    res = {"ok": "average" in vals, "rc": rc, "rc_str": format_rc(rc), "psnr": vals, "processed_frames": processed, "cmd": cmd}
    if processed is not None and processed != frames:
        res["ok"] = False
        res["error"] = "ffmpeg processed frame count %s != expected %s" % (processed, frames)
    return res
