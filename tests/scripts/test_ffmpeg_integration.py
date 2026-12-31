#!/usr/bin/env python3
"""End-to-end test of the FFmpeg libccav1i encoder wrapper (macOS arm64 only).

Requires a built FFmpeg 9.1 binary configured with --enable-libccav1i (and preferably
--enable-libdav1d for software AV1 decoding on Macs without AV1 hardware decode).
Pass --ffmpeg /path/to/ffmpeg (and optionally --ffprobe /path/to/ffprobe).
External aomdec and dav1d are resolved via CLI flags, env or PATH. Pure stdlib;
all temporary outputs are written to an auto-cleaned temporary directory.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parents[1]
sys.path.insert(0, str(REPO / "tests" / "bench"))

from tool_env import resolve_tool  # noqa: E402


def run(cmd, expect_ok=True, timeout=180):
    r = subprocess.run([str(x) for x in cmd], capture_output=True, text=True, timeout=timeout)
    if expect_ok and r.returncode != 0:
        raise AssertionError(f"command failed ({r.returncode}): {' '.join(str(x) for x in cmd)}\nstderr:\n{r.stderr[-3000:]}")
    return r


def find_stream(streams_dir, name):
    candidates = []
    if streams_dir:
        candidates.append(Path(streams_dir) / name)
    if os.environ.get("CCAV1_STREAMS_DIR"):
        candidates.append(Path(os.environ["CCAV1_STREAMS_DIR"]) / name)
    candidates += [REPO / "streams" / name, REPO.parents[1] / "streams" / name]
    for c in candidates:
        if c.is_file():
            return c
    raise SystemExit(f"Required test clip '{name}' not found; pass --streams-dir")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ffmpeg", required=True, help="path to libccav1i-enabled ffmpeg binary")
    ap.add_argument("--ffprobe", default=None, help="path to matching ffprobe (default: sibling of --ffmpeg or PATH)")
    ap.add_argument("--aomdec", default=None)
    ap.add_argument("--dav1d", default=None)
    ap.add_argument("--streams-dir", default=None)
    args = ap.parse_args()

    ffmpeg = Path(args.ffmpeg).resolve()
    if not ffmpeg.is_file():
        raise SystemExit(f"ffmpeg binary not found: {ffmpeg}")
    ffprobe = Path(args.ffprobe).resolve() if args.ffprobe else (ffmpeg.parent / "ffprobe")
    if not ffprobe.is_file():
        ffprobe = Path(resolve_tool("ffprobe"))

    aomdec = resolve_tool("aomdec", args.aomdec)
    dav1d = resolve_tool("dav1d", args.dav1d)
    src_640 = find_stream(args.streams_dir, "tacomanarrows_640_480_30.yuv")
    src_384 = find_stream(args.streams_dir, "BasketballPass1.yuv")

    def probe_stream(path, extra=None):
        cmd = [ffprobe, "-v", "error", "-select_streams", "v:0", "-count_packets"]
        if extra:
            cmd += extra
        cmd += ["-show_entries",
                "stream=codec_name,width,height,nb_read_packets,color_range,color_space,color_primaries,color_transfer,pix_fmt",
                "-of", "json", path]
        return json.loads(run(cmd).stdout)["streams"][0]

    def keyframe_indices(path):
        r = run([ffprobe, "-v", "error", "-select_streams", "v:0", "-show_entries", "packet=flags", "-of", "json", path])
        pkts = json.loads(r.stdout)["packets"]
        return [i for i, f in enumerate(pkts) if "K" in f.get("flags", "")], len(pkts)

    def psnr_min(dec_yuv, src_yuv, w, h):
        r = run([ffmpeg, "-hide_banner", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", dec_yuv,
                 "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{w}x{h}", "-i", src_yuv,
                 "-lavfi", "[0:v]format=yuv420p[a];[1:v]format=yuv420p[b];[a][b]psnr", "-f", "null", "-"])
        m = re.findall(r"PSNR y:([0-9.inf]+) ", r.stderr)
        vals = [float(x) if x != "inf" else 99.0 for x in m]
        return min(vals) if vals else 0.0

    results = []
    with tempfile.TemporaryDirectory(prefix="ccav1_ffmpeg_e2e_") as tmp:
        td = Path(tmp)

        rh = run([ffmpeg, "-hide_banner", "-h", "encoder=libccav1i"])
        assert "preset" in rh.stdout and "crf" in rh.stdout and "scene-cut" in rh.stdout
        results.append("help_lists_options")

        for ext, muxer in (("mp4", "mp4"), ("mkv", "matroska"), ("ivf", "ivf")):
            out = td / f"basic.{ext}"
            run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "640x480", "-r", "30",
                 "-i", src_640, "-frames:v", "30", "-c:v", "libccav1i", "-preset", "default", "-crf", "32", "-f", muxer, out])
            st = probe_stream(out, ["-f", "ivf"] if ext == "ivf" else None)
            assert st["codec_name"] == "av1" and st["width"] == 640 and st["height"] == 480, st
            if ext != "ivf":
                assert st["nb_read_packets"] == "30", st

            dec_ff = td / f"basic_{ext}_ff.yuv"
            run([ffmpeg, "-y", "-v", "error", "-c:v", "libdav1d", "-i", out, "-f", "rawvideo", "-pix_fmt", "yuv420p", dec_ff])
            ivf_ref = out
            if ext != "ivf":
                ivf_ref = td / f"basic_{ext}.ivf"
                run([ffmpeg, "-y", "-v", "error", "-i", out, "-c:v", "copy", "-f", "ivf", ivf_ref])
            dec_aom, dec_dav = td / f"basic_{ext}_aom.yuv", td / f"basic_{ext}_dav.yuv"
            run([aomdec, "--rawvideo", "--i420", "-t", "1", "-o", dec_aom, ivf_ref])
            run([dav1d, "--demuxer", "ivf", "--muxer", "yuv", "--threads", "1", "-q", "-i", ivf_ref, "-o", dec_dav])
            assert dec_ff.read_bytes() == dec_aom.read_bytes() == dec_dav.read_bytes(), f"{ext}: decoder mismatch"
            pmin = psnr_min(dec_ff, src_640, 640, 480)
            assert pmin > 25.0, f"{ext} low PSNR {pmin}"
            results.append(f"basic_{ext}_decoders_bitexact_psnr_min={pmin:.2f}dB")

        expr = "expr:eq(n,0)+eq(n,7)+eq(n,8)+eq(n,21)"
        fk = td / "forced_kf.ivf"
        run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "384x256", "-r", "30",
             "-i", src_384, "-frames:v", "30", "-c:v", "libccav1i", "-preset", "fast", "-crf", "35",
             "-g", "100", "-keyint_min", "16", "-scene-cut", "0", "-force_key_frames", expr, fk])
        kfs, total = keyframe_indices(fk)
        assert total == 30 and kfs == [0, 7, 8, 21], f"forced kfs={kfs} total={total}"
        results.append(f"forced_keyframes_exact={kfs}")

        color_cases = [
            ("bt709_pc", "mp4", "colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=pc",
             {"color_range": "pc", "color_space": "bt709", "color_primaries": "bt709", "color_transfer": "bt709"}),
            ("bt601_tv", "mkv", "colorspace=smpte170m:color_primaries=smpte170m:color_trc=smpte170m:range=tv",
             {"color_range": "tv", "color_space": "smpte170m", "color_primaries": "smpte170m", "color_transfer": "smpte170m"}),
            ("bt2020_tv", "mp4", "colorspace=bt2020nc:color_primaries=bt2020:color_trc=bt2020-10:range=tv",
             {"color_range": "tv", "color_space": "bt2020nc", "color_primaries": "bt2020", "color_transfer": "bt2020-10"}),
        ]
        for tag, ext, vf, expect in color_cases:
            out = td / f"col_{tag}.{ext}"
            run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "640x480", "-r", "30",
                 "-i", src_640, "-frames:v", "20", "-vf", f"setparams={vf}", "-c:v", "libccav1i", "-crf", "32", out])
            st = probe_stream(out)
            ivf_r = td / f"col_{tag}_r.ivf"
            run([ffmpeg, "-y", "-v", "error", "-i", out, "-c:v", "copy", "-f", "ivf", ivf_r])
            st_ivf = probe_stream(ivf_r, ["-f", "ivf"])
            for k, v in expect.items():
                assert st.get(k) == v and st_ivf.get(k) == v, f"{tag} {k}: container={st.get(k)} inband={st_ivf.get(k)} expected={v}"
            dec_ff = td / f"col_{tag}_ff.yuv"
            run([ffmpeg, "-y", "-v", "error", "-c:v", "libdav1d", "-i", out, "-f", "rawvideo", "-pix_fmt", "yuv420p", dec_ff])
            dec_aom = td / f"col_{tag}_aom.yuv"
            run([aomdec, "--rawvideo", "--i420", "-t", "1", "-o", dec_aom, ivf_r])
            assert dec_ff.read_bytes() == dec_aom.read_bytes(), f"{tag}: decode mismatch"
            results.append(f"color_{tag}_signaling")

        cbr = td / "cbr.ivf"
        run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "640x480", "-r", "30",
             "-i", src_640, "-frames:v", "60", "-c:v", "libccav1i", "-b:v", "800k", cbr])
        kbps = cbr.stat().st_size * 8.0 / 2.0 / 1000.0
        assert 800 * 0.9 <= kbps <= 800 * 1.1, f"CBR kbps={kbps}"
        results.append(f"cbr_800k_measured={kbps:.1f}kbps")

        rc = run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "384x256",
                  "-i", src_384, "-frames:v", "5", "-c:v", "libccav1i", "-crf", "30", "-b:v", "800k", td / "conflict.ivf"], expect_ok=False)
        assert rc.returncode != 0 and "cannot be used together" in rc.stderr
        results.append("crf_bitrate_conflict_rejected")

        src_854 = td / "in_854.yuv"
        run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "640x480",
             "-i", src_640, "-frames:v", "10", "-vf", "scale=854:480", "-f", "rawvideo", "-pix_fmt", "yuv420p", src_854])
        r854 = run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "854x480", "-r", "30",
                    "-i", src_854, "-c:v", "libccav1i", td / "bad854.mp4"], expect_ok=False)
        assert r854.returncode != 0 and "multiples of 8" in r854.stderr
        pad_out = td / "pad856.mp4"
        run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "854x480", "-r", "30",
             "-i", src_854, "-vf", "pad=ceil(iw/8)*8:ceil(ih/8)*8", "-c:v", "libccav1i", pad_out])
        stp = probe_stream(pad_out)
        assert stp["width"] == 856 and stp["height"] == 480, stp
        results.append("non_mult8_rejected_and_pad_filter_works")

        for pr in ("fast", "slow"):
            po = td / f"p_{pr}.mkv"
            run([ffmpeg, "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "384x256", "-r", "30",
                 "-i", src_384, "-frames:v", "15", "-c:v", "libccav1i", "-preset", pr, po])
            assert probe_stream(po)["width"] == 384
        results.append("presets_fast_slow_default_cq")

    for line in results:
        print("PASS", line)
    print(f"\nFFmpeg libccav1i integration summary: {len(results)} groups ALL PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
