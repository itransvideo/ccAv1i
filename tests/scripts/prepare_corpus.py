#!/usr/bin/env python3
"""Prepare deterministic CI YUV corpora and corpus_manifest.json (stdlib only).

- CI built-in clips: deterministic generator, exact I420 4:2:0 frame bytes
  (width*height + 2*ceil(w/2)*ceil(h/2)), fixed size, verified SHA256 in manifest.
  Files are written under tests/bench/.corpus_cache/ (gitignored) while manifest
  stores relative paths and SHA256 so any clean checkout regenerates identical files.
- Local supplement clips: optional input.yuv / BasketballPass1.yuv if present.
- External standard clips: optional download via --external-url URL:WxH:FRAMES (or
  from tests/bench/external_sources.json) using urllib + ffmpeg conversion, writing
  real computed SHA256. If network is unavailable, external entries are marked
  status='pending_network' without fabricated SHA256.
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import urllib.request
from datetime import datetime, timezone
from pathlib import Path
from typing import Dict, List, Optional, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_CACHE_DIR = REPO_ROOT / "tests" / "bench" / ".corpus_cache"
DEFAULT_MANIFEST = REPO_ROOT / "tests" / "bench" / "corpus_manifest.json"
DEFAULT_EXTERNAL_SPEC = REPO_ROOT / "tests" / "bench" / "external_sources.json"

# Official release tag v3.6.0 was locked from local objects; Xiph hosts classic test clips.
# URLs here are only downloaded when network is explicitly requested; hashes are always computed after download.
DEFAULT_EXTERNAL_SPECS = [
    {"name": "akiyo_cif", "url": "https://media.xiph.org/video/derf/y4m/akiyo_cif.y4m", "width": 352, "height": 288, "frames": 100},
    {"name": "foreman_cif", "url": "https://media.xiph.org/video/derf/y4m/foreman_cif.y4m", "width": 352, "height": 288, "frames": 100},
    {"name": "container_cif", "url": "https://media.xiph.org/video/derf/y4m/container_cif.y4m", "width": 352, "height": 288, "frames": 100},
    {"name": "coastguard_cif", "url": "https://media.xiph.org/video/derf/y4m/coastguard_cif.y4m", "width": 352, "height": 288, "frames": 100},
    {"name": "bus_cif", "url": "https://media.xiph.org/video/derf/y4m/bus_cif.y4m", "width": 352, "height": 288, "frames": 100},
    {"name": "highway_cif", "url": "https://media.xiph.org/video/derf/y4m/highway_cif.y4m", "width": 352, "height": 288, "frames": 100},
]

BUILTIN_SPECS = [
    {"name": "motion_64x64_60f", "content": "motion", "width": 64, "height": 64, "frames": 60, "fps": 30},
    {"name": "motion_128x64_60f", "content": "motion", "width": 128, "height": 64, "frames": 60, "fps": 30},
    {"name": "motion_384x256_60f", "content": "motion", "width": 384, "height": 256, "frames": 60, "fps": 30},
    {"name": "motion_352x288_40f", "content": "motion", "width": 352, "height": 288, "frames": 40, "fps": 30},
    {"name": "motion_640x360_30f", "content": "motion", "width": 640, "height": 360, "frames": 30, "fps": 30},
    {"name": "texture_384x256_40f", "content": "texture", "width": 384, "height": 256, "frames": 40, "fps": 30},
    {"name": "texture_63x65_30f", "content": "texture", "width": 63, "height": 65, "frames": 30, "fps": 30},
    {"name": "edges_640x360_30f", "content": "edges", "width": 640, "height": 360, "frames": 30, "fps": 30},
    {"name": "edges_322x242_30f", "content": "edges", "width": 322, "height": 242, "frames": 30, "fps": 30},
    {"name": "edges_128x64_40f", "content": "edges", "width": 128, "height": 64, "frames": 40, "fps": 30},
    {"name": "smooth_384x256_60f", "content": "smooth", "width": 384, "height": 256, "frames": 60, "fps": 30},
    {"name": "smooth_16x16_30f", "content": "smooth", "width": 16, "height": 16, "frames": 30, "fps": 30},
]


def i420_dims(w: int, h: int) -> Tuple[int, int, int, int]:
    cw, ch = (w + 1) // 2, (h + 1) // 2
    fbytes = w * h + 2 * cw * ch
    return cw, ch, fbytes


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def generate_clip(path: Path, content: str, width: int, height: int, frames: int) -> Dict:
    path.parent.mkdir(parents=True, exist_ok=True)
    w, h = width, height
    cw, ch, fbytes = i420_dims(w, h)
    seed_base = (w * 1315423911) ^ (h * 2654435761) ^ (len(content) * 97531)

    # Precompute 64 deterministic rows per plane using fast integer mixing (stdlib only).
    y_rows = []
    for r in range(64):
        row = bytearray(w)
        if content == "smooth":
            for x in range(w):
                row[x] = (80 + (x * 120) // max(1, w - 1) + (r * 50) // max(1, h - 1)) & 255
        elif content == "texture":
            for x in range(w):
                v = (x * 374761393 + r * 668265263 + seed_base) & 0xFFFFFFFF
                v = ((v ^ (v >> 13)) * 1274126177) & 0xFFFFFFFF
                row[x] = (v ^ (v >> 16)) & 255
        elif content == "edges":
            for x in range(w):
                if (x % 19) < 2 or (r % 13) < 2:
                    row[x] = 235
                elif ((x // 19) + (r // 13)) % 2 == 0:
                    row[x] = 40
                else:
                    row[x] = 200
        else:  # motion
            for x in range(w):
                row[x] = (60 + ((x * 5 + r * 9) % 160)) & 255
        y_rows.append(bytes(row))

    u_rows = [bytes((110 + ((x + r) % 40)) & 255 for x in range(cw)) for r in range(32)]
    v_rows = [bytes((130 + ((x * 3 - r) % 40)) & 255 for x in range(cw)) for r in range(32)]

    bw = max(4, min(w, max(8, w // 4)))
    bh = max(4, min(h, max(8, h // 4)))
    box_rows = [bytes(((30 + x * 3 + r * 7) % 200) + 20 for x in range(bw)) for r in range(bh)]

    with open(path, "wb") as f:
        for n in range(frames):
            ybuf = bytearray(w * h)
            for y in range(h):
                ybuf[y * w:(y + 1) * w] = y_rows[(y + (n * 2 if content == "motion" else 0)) & 63]
            bx = int((n * max(1, w // max(2, frames // 4))) % max(1, w - bw + 1))
            by = int((n * 3) % max(1, h - bh + 1))
            for r in range(bh):
                s = (by + r) * w + bx
                ybuf[s:s + bw] = box_rows[r]
            ubuf = bytearray(cw * ch)
            vbuf = bytearray(cw * ch)
            for y in range(ch):
                ubuf[y * cw:(y + 1) * cw] = u_rows[(y + n) & 31]
                vbuf[y * cw:(y + 1) * cw] = v_rows[(y + n) & 31]
            f.write(ybuf)
            f.write(ubuf)
            f.write(vbuf)

    size = path.stat().st_size
    if size != fbytes * frames or size % fbytes != 0:
        raise RuntimeError(f"corpus size mismatch {path}: size={size} expected={fbytes * frames} frame_bytes={fbytes}")
    return {
        "width": w,
        "height": h,
        "frames": frames,
        "available_frames": size // fbytes,
        "frame_bytes": fbytes,
        "frame_bytes_formula": "w*h + 2*ceil(w/2)*ceil(h/2)",
        "pix_fmt": "yuv420p",
        "bit_depth": 8,
        "size_bytes": size,
        "sha256": sha256_file(path),
    }


def local_supplement_entry(name: str, path: Path, width: int, height: int, fps: int) -> Optional[Dict]:
    if not path.is_file():
        return None
    cw, ch, fbytes = i420_dims(width, height)
    size = path.stat().st_size
    if size % fbytes != 0:
        raise RuntimeError(f"local supplement {path} size {size} is not a multiple of frame_bytes {fbytes}")
    return {
        "name": name,
        "scope": "local_supplement",
        "path": str(path.resolve()),
        "width": width,
        "height": height,
        "frames": size // fbytes,
        "available_frames": size // fbytes,
        "frame_bytes": fbytes,
        "pix_fmt": "yuv420p",
        "bit_depth": 8,
        "fps": fps,
        "size_bytes": size,
        "sha256": sha256_file(path),
        "status": "ready",
    }


def download_external(spec: Dict, cache_dir: Path, ffmpeg: str, timeout: float = 60.0) -> Dict:
    name = spec["name"]
    url = spec["url"]
    w, h, frames = int(spec["width"]), int(spec["height"]), int(spec["frames"])
    dest_yuv = cache_dir / f"ext_{name}_{w}x{h}_{frames}f.yuv"
    base_entry = {
        "name": name, "scope": "external_standard", "url": url,
        "width": w, "height": h, "frames": frames, "fps": spec.get("fps", 30),
        "pix_fmt": "yuv420p", "bit_depth": 8,
    }
    try:
        src = cache_dir / f"download_{name}{Path(url).suffix}"
        req = urllib.request.Request(url, headers={"User-Agent": "ccav1-benchmark/1.0"})
        with urllib.request.urlopen(req, timeout=timeout) as resp, open(src, "wb") as out:
            while True:
                chunk = resp.read(1 << 20)
                if not chunk:
                    break
                out.write(chunk)
        cmd = [
            ffmpeg, "-y", "-v", "error", "-i", str(src),
            "-pix_fmt", "yuv420p", "-frames:v", str(frames),
            "-f", "rawvideo", str(dest_yuv),
        ]
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=120, stdin=subprocess.DEVNULL)
        if r.returncode != 0:
            raise RuntimeError(f"ffmpeg convert failed rc={r.returncode}: {r.stderr[-300:]}")
        _, _, fbytes = i420_dims(w, h)
        size = dest_yuv.stat().st_size
        avail = size // fbytes
        if size % fbytes != 0 or avail < frames:
            raise RuntimeError(f"converted YUV incomplete: size={size} frame_bytes={fbytes} frames={avail} expected={frames}")
        base_entry.update({
            "path": str(dest_yuv.resolve()),
            "available_frames": avail,
            "frame_bytes": fbytes,
            "size_bytes": size,
            "sha256": sha256_file(dest_yuv),
            "status": "ready",
        })
        return base_entry
    except Exception as e:
        base_entry.update({"status": "pending_network", "sha256": None, "error": f"{type(e).__name__}: {str(e)[:200]}"})
        return base_entry


def build_manifest(args) -> Dict:
    cache_dir = Path(args.cache_dir).expanduser().resolve()
    cache_dir.mkdir(parents=True, exist_ok=True)
    entries: List[Dict] = []

    for spec in BUILTIN_SPECS:
        name = spec["name"]
        rel_path = f"tests/bench/.corpus_cache/{name}.yuv"
        abs_path = cache_dir / f"{name}.yuv"
        meta = generate_clip(abs_path, spec["content"], spec["width"], spec["height"], spec["frames"])
        meta.update({
            "name": name,
            "scope": "ci_builtin",
            "content": spec["content"],
            "relative_path": rel_path,
            "path": str(abs_path),
            "fps": spec["fps"],
            "status": "ready",
        })
        entries.append(meta)

    work_streams = REPO_ROOT.parent.parent / "streams"
    for nm, w, h in (("input", 384, 256), ("BasketballPass1", 384, 256)):
        e = local_supplement_entry(nm, work_streams / f"{nm}.yuv", w, h, 30)
        if e:
            entries.append(e)

    if args.download_external or args.external_url:
        specs = list(DEFAULT_EXTERNAL_SPECS) if args.download_external else []
        for item in args.external_url or []:
            parts = item.split(":")
            if len(parts) != 4:
                raise ValueError(f"--external-url expects URL:WxH:FRAMES:NAME, got {item}")
            u, wh, nf, nm = parts
            ww, hh = [int(v) for v in wh.split("x")]
            specs.append({"url": u, "width": ww, "height": hh, "frames": int(nf), "name": nm})
        for spec in specs:
            entries.append(download_external(spec, cache_dir, args.ffmpeg))
    else:
        for spec in DEFAULT_EXTERNAL_SPECS:
            entries.append({
                "name": spec["name"], "scope": "external_standard", "url": spec["url"],
                "width": spec["width"], "height": spec["height"], "frames": spec["frames"],
                "fps": 30, "pix_fmt": "yuv420p", "bit_depth": 8,
                "status": "pending_network", "sha256": None,
                "note": "Network unavailable in Stage 0 environment; pass --download-external on a networked machine to fetch and compute verified SHA256.",
            })

    manifest = {
        "version": 1,
        "generated_at": datetime.now(timezone.utc).isoformat(),
        "frame_bytes_formula_8bit_i420": "w*h + 2*ceil(w/2)*ceil(h/2) (equals w*h*3//2 for even w,h)",
        "cache_dir": str(cache_dir),
        "entries": entries,
    }
    Path(args.manifest).parent.mkdir(parents=True, exist_ok=True)
    Path(args.manifest).write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return manifest


def verify_manifest(manifest_path: Path, cache_dir: Path, check_local: bool = False) -> Dict:
    m = json.loads(Path(manifest_path).read_text(encoding="utf-8"))
    checked, failed = 0, []
    for e in m["entries"]:
        if e["scope"] == "ci_builtin":
            p = Path(cache_dir) / (Path(e["relative_path"]).name)
            if not p.is_file():
                failed.append(f"{e['name']}: missing {p}")
                continue
            size = p.stat().st_size
            fbytes = e["frame_bytes"]
            if size % fbytes != 0 or sha256_file(p) != e["sha256"]:
                failed.append(f"{e['name']}: size/hash mismatch")
                continue
            checked += 1
        elif e["scope"] == "local_supplement" and check_local:
            p = Path(e["path"])
            if not p.is_file() or sha256_file(p) != e["sha256"]:
                failed.append(f"{e['name']}: local supplement hash mismatch or missing")
            else:
                checked += 1
        elif e.get("status") == "ready" and e.get("path"):
            p = Path(e["path"])
            if not p.is_file() or sha256_file(p) != e["sha256"]:
                failed.append(f"{e['name']}: ready file hash mismatch")
            else:
                checked += 1
    return {"checked": checked, "failed": failed, "ok": not failed}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache-dir", default=str(DEFAULT_CACHE_DIR))
    ap.add_argument("--manifest", default=str(DEFAULT_MANIFEST))
    ap.add_argument("--download-external", action="store_true")
    ap.add_argument("--external-url", action="append", default=None, help="URL:WIDTHxHEIGHT:FRAMES:NAME (repeatable)")
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--verify-only", action="store_true")
    ap.add_argument("--check-local", action="store_true")
    args = ap.parse_args()

    if args.verify_only:
        r = verify_manifest(Path(args.manifest), Path(args.cache_dir), args.check_local)
        print(json.dumps(r, indent=2))
        return 0 if r["ok"] else 1

    m = build_manifest(args)
    ready_ci = [e for e in m["entries"] if e["scope"] == "ci_builtin"]
    ready_local = [e for e in m["entries"] if e["scope"] == "local_supplement"]
    ready_ext = [e for e in m["entries"] if e["scope"] == "external_standard" and e["status"] == "ready"]
    pending_ext = [e for e in m["entries"] if e["scope"] == "external_standard" and e["status"] != "ready"]
    v = verify_manifest(Path(args.manifest), Path(args.cache_dir), check_local=True)
    print(f"manifest written: {args.manifest}")
    print(f"ci_builtin={len(ready_ci)} local_supplement={len(ready_local)} external_ready={len(ready_ext)} external_pending_network={len(pending_ext)}")
    print(f"verify result: {v}")
    return 0 if v["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
