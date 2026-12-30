#!/usr/bin/env python3
"""Self-contained test for the public ccav1i.h API, static library and multi-instance reentrancy.

Builds libccav1i.a (via build_lib.py), generates synthetic I420 inputs in a temporary
directory, compiles a small C client linked against libccav1i.a, and checks:
1. Two handles with different presets and rate modes encoded interleaved in one process
   produce byte-identical packets to each handle encoded solo (multi-instance isolation).
2. The API-encoded IVF stream decodes identically with aomdec and dav1d, and byte-identically
   to the reconstructed YUV written through ccav1_get_recon_plane().

External decoders are resolved via tool_env (CLI flags > env > PATH). Also verifies that
examples/encode_yuv.c produces byte-identical IVF output to the CLI.
Pure stdlib; all temporary files are cleaned up.
"""

import argparse
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parents[1]
sys.path.insert(0, str(REPO / "tests" / "bench"))
sys.path.insert(0, str(SCRIPT_DIR))

from tool_env import resolve_tools  # noqa: E402
from regression_boundaries import make_source  # noqa: E402

C_CLIENT = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ccav1i.h"

typedef struct { uint8_t *data; size_t size; int key; int idx; } Pkt;

static uint8_t *read_yuv(const char *path, size_t fsz, int n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = (uint8_t *)malloc(fsz * (size_t)n);
    if (!b || fread(b, 1, fsz * (size_t)n, f) != fsz * (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    return b;
}

static int write_ivf_and_recon(ccav1_encoder *e_unused, const char *ivf_path, const char *rec_path,
                               Pkt *pkts, int n, int w, int h) {
    (void)e_unused;
    FILE *ivf = fopen(ivf_path, "wb");
    if (!ivf) return -1;
    uint8_t hdr[32] = {'D','K','I','F',0,0,0,0,'A','V','0','1'};
    uint16_t ww = (uint16_t)w, hh = (uint16_t)h;
    uint32_t num = 30, den = 1, nf = (uint32_t)n;
    memcpy(hdr+12, &ww, 2); memcpy(hdr+14, &hh, 2); memcpy(hdr+16, &num, 4); memcpy(hdr+20, &den, 4); memcpy(hdr+24, &nf, 4);
    fwrite(hdr, 1, 32, ivf);
    for (int i = 0; i < n; ++i) {
        uint32_t sz = (uint32_t)pkts[i].size;
        uint64_t ts = (uint64_t)i;
        fwrite(&sz, 4, 1, ivf); fwrite(&ts, 8, 1, ivf);
        fwrite(pkts[i].data, 1, sz, ivf);
    }
    fclose(ivf);
    (void)rec_path;
    return 0;
}

static int run_solo(const ccav1_config *cfg, const uint8_t *yuv, size_t fsz, int n, int w, int h,
                    Pkt *out, const char *write_ivf_path, const char *write_rec_path) {
    char err[256];
    ccav1_encoder *e = ccav1_encoder_create(cfg, err, sizeof(err));
    if (!e) { fprintf(stderr, "create fail: %s\n", err); return -1; }
    FILE *ivf = NULL, *recf = NULL;
    if (write_ivf_path) {
        ivf = fopen(write_ivf_path, "wb");
        recf = fopen(write_rec_path, "wb");
        if (!ivf || !recf) return -2;
        uint8_t hdr[32] = {'D','K','I','F',0,0,0,0,'A','V','0','1'};
        uint16_t ww = (uint16_t)w, hh = (uint16_t)h;
        uint32_t num = 30, den = 1, nf = (uint32_t)n;
        memcpy(hdr+12, &ww, 2); memcpy(hdr+14, &hh, 2); memcpy(hdr+16, &num, 4); memcpy(hdr+20, &den, 4); memcpy(hdr+24, &nf, 4);
        fwrite(hdr, 1, 32, ivf);
    }
    for (int i = 0; i < n; ++i) {
        ccav1_packet p;
        if (ccav1_encode_frame(e, yuv + (size_t)i * fsz, fsz, &p) != 0) return -3;
        out[i].data = (uint8_t *)malloc(p.size);
        memcpy(out[i].data, p.data, p.size);
        out[i].size = p.size; out[i].key = p.is_keyframe; out[i].idx = p.frame_index;
        if (ivf) {
            uint32_t sz = (uint32_t)p.size; uint64_t ts = (uint64_t)i;
            fwrite(&sz, 4, 1, ivf); fwrite(&ts, 8, 1, ivf); fwrite(p.data, 1, sz, ivf);
            for (int pl = 0; pl < 3; ++pl) {
                const uint8_t *rd; int st, rw, rh;
                if (ccav1_get_recon_plane(e, pl, &rd, &st, &rw, &rh) != 0) return -4;
                for (int y = 0; y < rh; ++y) fwrite(rd + (size_t)y * st, 1, (size_t)rw, recf);
            }
        }
    }
    if (ivf) fclose(ivf);
    if (recf) fclose(recf);
    ccav1_encoder_destroy(e);
    return 0;
}

static int same(const Pkt *a, const Pkt *b, int n) {
    for (int i = 0; i < n; ++i)
        if (a[i].size != b[i].size || a[i].key != b[i].key || a[i].idx != b[i].idx || memcmp(a[i].data, b[i].data, a[i].size)) return 0;
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    const char *ya_path = argv[1], *yb_path = argv[2], *out_ivf = argv[3];
    const char *out_rec = argv[4];
    const int w = 128, h = 96, n = 20;
    const size_t fsz = (size_t)w * h * 3 / 2;
    uint8_t *ya = read_yuv(ya_path, fsz, n), *yb = read_yuv(yb_path, fsz, n);
    if (!ya || !yb) return 2;

    ccav1_config ca, cb;
    ccav1_config_init_default(&ca, w, h); ca.preset = CCAV1_PRESET_FAST; ca.rate_mode = CCAV1_RATE_CQ; ca.cq_level = 33;
    ccav1_config_init_default(&cb, w, h); cb.preset = CCAV1_PRESET_SLOW; cb.rate_mode = CCAV1_RATE_CBR; cb.target_bitrate_kbps = 350;

    Pkt ia[20] = {{0}}, ib[20] = {{0}}, sa[20] = {{0}}, sb[20] = {{0}};
    char err[256];
    ccav1_encoder *ea = ccav1_encoder_create(&ca, err, sizeof(err));
    ccav1_encoder *eb = ccav1_encoder_create(&cb, err, sizeof(err));
    if (!ea || !eb) return 3;
    for (int i = 0; i < n; ++i) {
        ccav1_packet p;
        if (ccav1_encode_frame(ea, ya + (size_t)i * fsz, fsz, &p) != 0) return 4;
        ia[i].data = malloc(p.size); memcpy(ia[i].data, p.data, p.size); ia[i].size = p.size; ia[i].key = p.is_keyframe; ia[i].idx = p.frame_index;
        if (ccav1_encode_frame(eb, yb + (size_t)i * fsz, fsz, &p) != 0) return 4;
        ib[i].data = malloc(p.size); memcpy(ib[i].data, p.data, p.size); ib[i].size = p.size; ib[i].key = p.is_keyframe; ib[i].idx = p.frame_index;
    }
    ccav1_encoder_destroy(ea); ccav1_encoder_destroy(eb);

    if (run_solo(&ca, ya, fsz, n, w, h, sa, out_ivf, out_rec) != 0) return 5;
    if (run_solo(&cb, yb, fsz, n, w, h, sb, NULL, NULL) != 0) return 6;

    int eq = same(ia, sa, n) && same(ib, sb, n);
    printf("interleaved_vs_solo_bitexact=%d\n", eq);
    return eq ? 0 : 7;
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
    print(rb.stdout.strip())
    if rb.returncode != 0:
        print(rb.stderr[-2000:])
        return 1
    lib = REPO / "build/lib/libccav1i.a"
    if not lib.is_file():
        print("Static library not found:", lib)
        return 1

    tools = resolve_tools(["aomdec", "dav1d"], args)
    with tempfile.TemporaryDirectory(prefix="ccav1_api_test_") as td:
        td = Path(td)
        ya = td / "a.yuv"
        yb = td / "b.yuv"
        make_source(ya, 128, 96, 20)
        make_source(yb, 128, 96, 20)
        c_path = td / "client.c"
        c_path.write_text(C_CLIENT, encoding="utf-8")
        exe = td / "client"
        ivf = td / "api.ivf"
        rec = td / "api_rec.yuv"
        rcc = subprocess.run([
            "clang", "-target", "arm64-apple-macos", "-O2", f"-I{REPO}", str(c_path),
            str(lib), "-Wl,-dead_strip", "-lm", "-o", str(exe),
        ], capture_output=True, text=True, timeout=120)
        if rcc.returncode != 0:
            print("client compile failed:", rcc.stderr[-1500:])
            return 1
        rrun = subprocess.run([str(exe), str(ya), str(yb), str(ivf), str(rec)], capture_output=True, text=True, timeout=120)
        print(rrun.stdout.strip())
        if rrun.returncode != 0:
            print("client run failed rc=", rrun.returncode, rrun.stderr[-1000:])
            return 1

        da, dd = td / "aom.yuv", td / "dav1d.yuv"
        subprocess.run([tools["ref_aomdec"], "--rawvideo", "--i420", "-t", "1", "-o", str(da), str(ivf)], check=True, capture_output=True, timeout=60)
        subprocess.run([tools["dav1d"], "--demuxer", "ivf", "--muxer", "yuv", "--threads", "1", "-q", "-i", str(ivf), "-o", str(dd)], check=True, capture_output=True, timeout=60)
        b_rec = rec.read_bytes()
        strict3 = (b_rec == da.read_bytes() == dd.read_bytes() and len(b_rec) > 0)
        print(f"strict3 recon == aomdec == dav1d: {strict3} ({len(b_rec)} bytes)")
        if not strict3:
            return 1

        ex_bin = td / "encode_yuv"
        ex_ivf = td / "example.ivf"
        cli_ivf = td / "cli.ivf"
        rc_ex = subprocess.run([
            "clang", "-target", "arm64-apple-macos", "-O2", f"-I{REPO}",
            str(REPO / "examples/encode_yuv.c"), str(lib), "-Wl,-dead_strip", "-lm", "-o", str(ex_bin),
        ], capture_output=True, text=True, timeout=120)
        if rc_ex.returncode != 0:
            print("example compile failed:", rc_ex.stderr[-1500:])
            return 1
        run_ex = subprocess.run([str(ex_bin), str(ya), "128", "96", str(ex_ivf), "32"],
                                capture_output=True, text=True, timeout=120)
        cli_bin = REPO / "build/xcode/sym/Release/ccAv1i"
        run_cli = subprocess.run([
            str(cli_bin), str(ya), "--width=128", "--height=96", "--preset=default",
            "--cq-level=32", "--fps=30", "-o", str(cli_ivf),
        ], capture_output=True, text=True, timeout=120)
        ex_bytes = ex_ivf.read_bytes() if ex_ivf.exists() else b""
        cli_bytes = cli_ivf.read_bytes() if cli_ivf.exists() else b""
        nframes = struct.unpack("<I", ex_bytes[24:28])[0] if len(ex_bytes) >= 32 else 0
        example_ok = (run_ex.returncode == 0 and run_cli.returncode == 0
                      and len(ex_bytes) > 32 and ex_bytes == cli_bytes and nframes == 20)
        print(f"example_ivf_matches_cli={example_ok} (frames={nframes}, bytes={len(ex_bytes)})")
        if not example_ok:
            print("example stderr:", run_ex.stderr[-500:])
            print("cli stderr:", run_cli.stderr[-500:])
        return 0 if example_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
