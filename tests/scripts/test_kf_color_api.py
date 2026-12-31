#!/usr/bin/env python3
"""Self-contained test for forced keyframes, keyframe policy and color signaling in ccav1i.h.

Builds libccav1i.a (unless --no-build), compiles a C client against it, and verifies:
1. ccav1_encode_frame_flags(..., flags=0, ...) is byte-identical to ccav1_encode_frame().
2. CCAV1_FRAME_FLAG_KEY forces keyframes at exact requested frame indices, overriding kf_interval
   and kf_min_interval; keyframe intervals and scene_cut=0 behave as configured.
3. Streams with forced keyframes and custom color signaling decode with aomdec and dav1d
   byte-identically to ccav1_get_recon_plane(), and ffprobe reports the expected color properties.
4. Invalid color / keyframe policy values are rejected cleanly.
"""

import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parents[1]
sys.path.insert(0, str(REPO / "tests" / "bench"))
sys.path.insert(0, str(SCRIPT_DIR))

from regression_boundaries import make_source  # noqa: E402
from tool_env import resolve_tool, resolve_tools  # noqa: E402

C_CLIENT = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ccav1i.h"

static uint8_t *read_yuv(const char *path, size_t fsz, int n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = (uint8_t *)malloc(fsz * (size_t)n);
    if (!b || fread(b, 1, fsz * (size_t)n, f) != fsz * (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    return b;
}

static int write_stream(ccav1_encoder *e, const char *name, const uint8_t *yuv, size_t fsz,
                        int n, int w, int h, const int *force_idx, int n_force,
                        const char *out_dir, int *kf_indices) {
    char ivf_path[1024], rec_path[1024];
    snprintf(ivf_path, sizeof(ivf_path), "%s/%s.ivf", out_dir, name);
    snprintf(rec_path, sizeof(rec_path), "%s/%s_rec.yuv", out_dir, name);
    FILE *ivf = fopen(ivf_path, "wb");
    FILE *rec = fopen(rec_path, "wb");
    if (!ivf || !rec) return -1;
    uint8_t hdr[32] = {'D','K','I','F',0,0,0,0,'A','V','0','1'};
    uint16_t ww = (uint16_t)w, hh = (uint16_t)h;
    uint32_t num = 30, den = 1, nf = (uint32_t)n;
    memcpy(hdr+12, &ww, 2); memcpy(hdr+14, &hh, 2); memcpy(hdr+16, &num, 4); memcpy(hdr+20, &den, 4); memcpy(hdr+24, &nf, 4);
    fwrite(hdr, 1, 32, ivf);

    int k = 0;
    for (int i = 0; i < n; ++i) {
        unsigned flags = CCAV1_FRAME_FLAG_NONE;
        for (int j = 0; j < n_force; ++j) if (force_idx[j] == i) flags |= CCAV1_FRAME_FLAG_KEY;
        ccav1_packet p;
        if (ccav1_encode_frame_flags(e, yuv + (size_t)i * fsz, fsz, flags, &p) != CCAV1_OK) return -2;
        if (p.is_keyframe) kf_indices[k++] = i;
        uint32_t sz = (uint32_t)p.size; uint64_t ts = (uint64_t)i;
        fwrite(&sz, 4, 1, ivf); fwrite(&ts, 8, 1, ivf); fwrite(p.data, 1, sz, ivf);
        for (int pl = 0; pl < 3; ++pl) {
            const uint8_t *rd; int st, rw, rh;
            if (ccav1_get_recon_plane(e, pl, &rd, &st, &rw, &rh) != CCAV1_OK) return -3;
            for (int y = 0; y < rh; ++y) fwrite(rd + (size_t)y * st, 1, (size_t)rw, rec);
        }
    }
    kf_indices[k] = -1;
    fclose(ivf);
    fclose(rec);
    return 0;
}

static int run_forced(const char *yuv_path, const char *out_dir) {
    const int w = 128, h = 96, n = 30;
    const size_t fsz = (size_t)w * h * 3 / 2;
    uint8_t *yuv = read_yuv(yuv_path, fsz, n);
    if (!yuv) return 2;
    char err[256];

    /* Case 1: flags=0 must be byte-identical to ccav1_encode_frame */
    ccav1_config cfg;
    ccav1_config_init_default(&cfg, w, h);
    cfg.kf_interval = 100; cfg.scene_cut = 0;
    ccav1_encoder *ea = ccav1_encoder_create(&cfg, err, sizeof(err));
    ccav1_encoder *eb = ccav1_encoder_create(&cfg, err, sizeof(err));
    if (!ea || !eb) { fprintf(stderr, "create A/B fail: %s\n", err); return 3; }
    for (int i = 0; i < n; ++i) {
        ccav1_packet pa, pb;
        if (ccav1_encode_frame(ea, yuv + (size_t)i * fsz, fsz, &pa) != 0) return 4;
        if (ccav1_encode_frame_flags(eb, yuv + (size_t)i * fsz, fsz, 0, &pb) != 0) return 4;
        if (pa.size != pb.size || pa.is_keyframe != pb.is_keyframe || memcmp(pa.data, pb.data, pa.size)) return 5;
    }
    ccav1_encoder_destroy(ea); ccav1_encoder_destroy(eb);

    /* Case 2: forced keyframes at arbitrary indices, overriding kf_interval and kf_min_interval */
    int force1[] = {5, 6, 13};
    int kfs1[32];
    ccav1_config_init_default(&cfg, w, h);
    cfg.kf_interval = 100; cfg.scene_cut = 0; cfg.kf_min_interval = 50;
    ccav1_encoder *ec = ccav1_encoder_create(&cfg, err, sizeof(err));
    if (!ec) return 6;
    if (write_stream(ec, "forced", yuv, fsz, n, w, h, force1, 3, out_dir, kfs1) != 0) return 7;
    ccav1_encoder_destroy(ec);
    int expected1[] = {0, 5, 6, 13, -1};
    for (int i = 0; expected1[i] != -1 || kfs1[i] != -1; ++i)
        if (kfs1[i] != expected1[i]) { fprintf(stderr, "forced kf mismatch at %d: got %d want %d\n", i, kfs1[i], expected1[i]); return 8; }

    /* Case 3: scene_cut=0 with kf_interval=25 -> keyframes only at 0 and 25 */
    int kfs2[32];
    ccav1_config_init_default(&cfg, w, h);
    cfg.kf_interval = 25; cfg.scene_cut = 0;
    ccav1_encoder *ed = ccav1_encoder_create(&cfg, err, sizeof(err));
    if (!ed) return 9;
    if (write_stream(ed, "fixed_kf", yuv, fsz, n, w, h, NULL, 0, out_dir, kfs2) != 0) return 10;
    ccav1_encoder_destroy(ed);
    if (kfs2[0] != 0 || kfs2[1] != 25 || kfs2[2] != -1) { fprintf(stderr, "fixed kf mismatch: %d %d %d\n", kfs2[0], kfs2[1], kfs2[2]); return 11; }

    /* Case 4: invalid args rejected */
    ccav1_config_init_default(&cfg, w, h); cfg.color_matrix = 0;
    if (ccav1_encoder_create(&cfg, err, sizeof(err)) != NULL) return 12;
    ccav1_config_init_default(&cfg, w, h); cfg.color_range = 5;
    if (ccav1_encoder_create(&cfg, err, sizeof(err)) != NULL) return 13;
    ccav1_config_init_default(&cfg, w, h); cfg.kf_min_interval = -1;
    if (ccav1_encoder_create(&cfg, err, sizeof(err)) != NULL) return 14;
    ccav1_config_init_default(&cfg, w, h);
    ec = ccav1_encoder_create(&cfg, err, sizeof(err));
    if (!ec) return 15;
    ccav1_packet dummy;
    if (ccav1_encode_frame_flags(ec, yuv, fsz, 0x100u, &dummy) != CCAV1_ERR_INVALID_ARG) return 16;
    ccav1_encoder_destroy(ec);

    free(yuv);
    printf("kf_api_checks=OK\n");
    return 0;
}

static int run_color(const char *yuv_path, const char *out_dir) {
    const int w = 128, h = 96, n = 12;
    const size_t fsz = (size_t)w * h * 3 / 2;
    uint8_t *yuv = read_yuv(yuv_path, fsz, n);
    if (!yuv) return 20;
    char err[256];
    const struct { const char *name; int range, cp, tc, mc, csp; } cases[] = {
        {"color_bt709_full", 1, 1, 1, 1, 2},
        {"color_bt601_lim",  0, 6, 6, 6, 0},
        {"color_bt2020_lim", 0, 9, 14, 9, 1},
        {"color_mc_only",    1, 2, 2, 6, 2},
    };
    for (int i = 0; i < 4; ++i) {
        ccav1_config cfg;
        ccav1_config_init_default(&cfg, w, h);
        cfg.color_range = cases[i].range;
        cfg.color_primaries = cases[i].cp;
        cfg.color_trc = cases[i].tc;
        cfg.color_matrix = cases[i].mc;
        cfg.chroma_sample_position = cases[i].csp;
        ccav1_encoder *e = ccav1_encoder_create(&cfg, err, sizeof(err));
        if (!e) { fprintf(stderr, "color create fail %s: %s\n", cases[i].name, err); return 21 + i; }
        int kfs[4];
        int rc = write_stream(e, cases[i].name, yuv, fsz, n, w, h, NULL, 0, out_dir, kfs);
        ccav1_encoder_destroy(e);
        if (rc != 0 || kfs[0] != 0 || kfs[1] != -1) { fprintf(stderr, "color stream fail %s rc=%d\n", cases[i].name, rc); return 30 + i; }
    }
    free(yuv);
    printf("color_api_streams=OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3) return 99;
    if (run_forced(argv[1], argv[2]) != 0) return 1;
    if (run_color(argv[1], argv[2]) != 0) return 2;
    return 0;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--aomdec", default=None)
    ap.add_argument("--dav1d", default=None)
    args = ap.parse_args()

    cmd = [sys.executable, str(SCRIPT_DIR / "build_lib.py")]
    if args.no_build:
        cmd.append("--no-build")
    rb = subprocess.run(cmd, capture_output=True, text=True, timeout=900)
    if rb.returncode != 0:
        print(rb.stdout, rb.stderr)
        return 1
    lib = REPO / "build/lib/libccav1i.a"
    if not lib.is_file():
        print("Static library not found:", lib)
        return 1

    tools = resolve_tools(["aomdec", "dav1d"], args)
    ffprobe = resolve_tool("ffprobe", required=True)

    expected_ffprobe = {
        "color_bt709_full": {"color_range": "pc", "color_space": "bt709", "color_primaries": "bt709", "color_transfer": "bt709"},
        "color_bt601_lim": {"color_range": "tv", "color_space": "smpte170m", "color_primaries": "smpte170m", "color_transfer": "smpte170m"},
        "color_bt2020_lim": {"color_range": "tv", "color_space": "bt2020nc", "color_primaries": "bt2020", "color_transfer": "bt2020-10"},
        "color_mc_only": {"color_range": "pc"},
    }

    with tempfile.TemporaryDirectory(prefix="ccav1_kf_color_") as td:
        td = Path(td)
        yuv = td / "in.yuv"
        make_source(yuv, 128, 96, 30)
        c_path = td / "client.c"
        c_path.write_text(C_CLIENT, encoding="utf-8")
        exe = td / "client"
        rc = subprocess.run([
            "clang", "-target", "arm64-apple-macos", "-O2", f"-I{REPO}", str(c_path),
            str(lib), "-Wl,-dead_strip", "-lm", "-o", str(exe),
        ], capture_output=True, text=True, timeout=120)
        if rc.returncode != 0:
            print("client compile failed:", rc.stderr[-1500:])
            return 1
        rrun = subprocess.run([str(exe), str(yuv), str(td)], capture_output=True, text=True, timeout=120)
        print(rrun.stdout.strip())
        if rrun.returncode != 0:
            print("client failed rc=", rrun.returncode, rrun.stderr[-1000:])
            return 1

        failures = []
        ivfs = sorted(td.glob("*.ivf"))
        if len(ivfs) != 6:
            failures.append(f"expected 6 IVF files, found {len(ivfs)}")
        for ivf in ivfs:
            rec = td / f"{ivf.stem}_rec.yuv"
            da, dd = td / f"{ivf.stem}_aom.yuv", td / f"{ivf.stem}_dav1d.yuv"
            subprocess.run([tools["ref_aomdec"], "--rawvideo", "--i420", "-t", "1", "-o", str(da), str(ivf)], check=True, capture_output=True, timeout=60)
            subprocess.run([tools["dav1d"], "--demuxer", "ivf", "--muxer", "yuv", "--threads", "1", "-q", "-i", str(ivf), "-o", str(dd)], check=True, capture_output=True, timeout=60)
            if not (rec.read_bytes() == da.read_bytes() == dd.read_bytes()):
                failures.append(f"{ivf.stem}: recon != aomdec or dav1d")
            if ivf.stem in expected_ffprobe:
                pr = subprocess.run([
                    ffprobe, "-v", "error", "-select_streams", "v:0", "-show_entries",
                    "stream=pix_fmt,color_range,color_space,color_primaries,color_transfer",
                    "-of", "json", "-f", "ivf", str(ivf),
                ], capture_output=True, text=True, timeout=30)
                if pr.returncode != 0:
                    failures.append(f"{ivf.stem}: ffprobe failed {pr.stderr}")
                    continue
                st = json.loads(pr.stdout)["streams"][0]
                for k, v in expected_ffprobe[ivf.stem].items():
                    if st.get(k) != v:
                        failures.append(f"{ivf.stem}: ffprobe {k}={st.get(k)!r}, expected {v!r} (all: {st})")
        if failures:
            for f in failures:
                print("FAIL:", f)
            return 1
        print("strict_decoders_byteexact=6/6, ffprobe_color_props=OK")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
