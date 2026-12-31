# ccAv1i

[![CI](https://github.com/itransvideo/ccAv1i/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/itransvideo/ccAv1i/actions/workflows/ci.yml)

ccAv1i is a compact, standalone, single-pass **AV1 video encoder** written in C, targeting fast, low-latency, forward-only encoding on Apple Silicon.

It is designed to be small, self-contained, and easy to build: all encoder and bundled libaom-derived C sources and headers live inside this repository, with no git submodules and no source dependencies outside the repository.

## Highlights

- **Forward-only, low-latency GOP**: no backward (future) reference frames, no alt-ref lookahead delay (`lag-in-frames=0` style operation).
- **Single-pass encoding**: constant-quality CQ mode (`--cq-level`) and single-pass constant-bitrate mode (`--target-bitrate`).
- **Compact block toolset**: fixed 64x64 superblocks, square block partitions from 8x8 up to 64x64, custom encoder core in `ccAv1/` on top of bundled libaom entropy coding, transforms, prediction and loop-filter primitives.
- **Three presets**: `fast`, `default` (the default when omitted), and `slow` (highest compression).
- **Self-contained build and tests**: builds entirely from this repository; boundary tests generate their own YUV inputs, and the CBR gate falls back to deterministic synthetic clips when standard benchmark YUVs are absent.

## Platform and requirements

- **Platform**: macOS on Apple Silicon (`arm64`). The Xcode project compiles ARM NEON / dotprod kernels with `-march=armv8.2-a+dotprod`. Linux and x86-64 builds are not currently configured in this repository.
- **Build tools**: Xcode (providing `xcodebuild` and the macOS SDK) and Python 3. Build and verification scripts use only the Python standard library.
- **Verification tools (for running tests, not for encoding)**:
  - `aomdec` (from libaom)
  - `dav1d` (VideoLAN AV1 decoder)
  - `ffmpeg` (used for PSNR calculation and optional decoding)

External tools such as `aomenc`, `aomdec`, `dav1d` and `ffmpeg` are only ever invoked as separate processes by test/benchmark scripts; none are linked into `ccAv1i`.

## Build

From the repository root:

```bash
python3 tests/scripts/build_ext.py --config Release
```

On success, the script prints a JSON object with `"ok": true` and the binary path:

```text
<repo>/build/xcode/sym/Release/ccAv1i
```

Release builds enable linker dead-code stripping (`DEAD_CODE_STRIPPING = YES`), keeping the linked executable around 1 MB with no dead library modules.

The build output directory defaults to `<repo>/build/xcode` (note that macOS case-insensitive filesystems may display this as `Build/`; it is ignored by `.gitignore`). To place build products elsewhere:

```bash
python3 tests/scripts/build_ext.py --config Release --build-dir /tmp/ccav1i_build
```

Useful options:

- `--config Release|Debug` (default `Release`)
- `--archs arm64` (default `arm64`)
- `--repo PATH` (override repository root)
- `--build-dir PATH` (override build output directory)

You can also open `ccAv1i.xcodeproj` directly in Xcode and build the `ccAv1i` scheme.

A convenience `Makefile` wraps the common tasks (build outputs still go to `build/xcode/`):

```bash
make          # Release build of the ccAv1i CLI
make lib      # build build/lib/libccav1i.a static library
make test     # build and run boundary, CBR and API tests
make clean    # remove build/xcode
```

## Usage

Encode an 8-bit 4:2:0 raw YUV file (`yuv420p` / I420 layout, planar Y then U then V) to an IVF (`.ivf`) AV1 stream:

```bash
./build/xcode/sym/Release/ccAv1i input.yuv \
  --width=640 --height=480 \
  --preset=default \
  --cq-level=32 \
  --fps=30 \
  -o output.ivf
```

> **Note on option syntax:** use `--option=value` with an equals sign for long options (for example `--preset=fast`, not `--preset fast`).

### Input requirements

- Input format: uncompressed 8-bit 4:2:0 YUV (`yuv420p`), frame size `width * height * 3 / 2` bytes.
- `--width` and `--height` must be positive **multiples of 8**. Non-64-aligned sizes (such as `360x232` or `64x72`) are supported and tested.

### Command-line options

| Option | Description |
| --- | --- |
| `input.yuv` (positional) | Path to raw `yuv420p` input file (required) |
| `-o FILE` / `--output=FILE` | Output IVF file path (required; must differ from input) |
| `-w N` / `--width=N` | Frame width in pixels, multiple of 8 (required) |
| `-h N` / `--height=N` | Frame height in pixels, multiple of 8 (required) |
| `--preset=fast\|default\|slow` | Speed/compression preset. **`default` is used when omitted.** |
| `--fast=N` | Legacy numeric preset alias: `0=slow`, `1=fast`, `2=default` |
| `--cq-level=N` | Constant quality level in `0..63` (default `32` if no rate mode is given). Lower = higher quality / bitrate. |
| `--target-bitrate=KBPS` | Single-pass CBR target bitrate in kbps (positive integer). **Mutually exclusive with `--cq-level`.** |
| `--fps=F` | Frame rate: integer (`30`), decimal (`29.97`) or ratio (`30000/1001`). Default `30`. |
| `--limit=N` | Encode at most `N` frames. **Default encodes all frames in the input file.** |
| `--kf-interval=N` | Keyframe interval in frames (default `100`, also aliased as `--kf-max-dist`) |
| `--recon=FILE.yuv` | Also write the encoder's reconstructed YUV frames to `FILE.yuv` |

Invalid parameter combinations (negative `--limit`, out-of-range `--cq-level`, non-multiple-of-8 dimensions, `--cq-level` combined with `--target-bitrate`, etc.) exit with code `1` and remove any partially written output IVF file.

### Examples

Highest-compression preset at CQ 40:

```bash
./build/xcode/sym/Release/ccAv1i input.yuv --width=640 --height=480 --preset=slow --cq-level=40 -o slow.ivf
```

Fastest preset:

```bash
./build/xcode/sym/Release/ccAv1i input.yuv --width=640 --height=480 --preset=fast --cq-level=30 -o fast.ivf
```

CBR at 800 kbps, 30 fps, with reconstruction dump:

```bash
./build/xcode/sym/Release/ccAv1i input.yuv --width=640 --height=480 \
  --target-bitrate=800 --fps=30 --recon=rec.yuv -o cbr.ivf
```

### Decoding and playback

Decode with any standard AV1 decoder, e.g.:

```bash
aomdec --rawvideo --i420 -o decoded_aom.yuv output.ivf
dav1d --demuxer ivf --muxer yuv -i output.ivf -o decoded_dav1d.yuv
ffmpeg -c:v libaom-av1 -i output.ivf -f rawvideo -pix_fmt yuv420p decoded_ffmpeg.yuv
ffplay -f rawvideo -pix_fmt yuv420p -s 640x480 decoded_aom.yuv
```

When `--recon=rec.yuv` is passed, `rec.yuv` is byte-identical to the YUV decoded by both `aomdec` and `dav1d` (checked by the regression and CBR test gates).

## Library API and static library

In addition to the `ccAv1i` command-line tool, the encoder core exposes a small C API with an opaque handle and per-instance state (no shared mutable search/rate-control globals between handles).

- Public header: `ccav1i.h` (repository root).
- Implementation: `ccAv1/ccav1i.c`; CLI frontend is separate in `ccAv1/cli.c`.

### Build the static library

From the repository root:

```bash
python3 tests/scripts/build_lib.py
```

This runs a Release build (pass `--no-build` to reuse an existing Release build) and produces:

```text
<repo>/build/lib/libccav1i.a
```

The archive contains all encoder objects except the CLI `main` (`cli.o`).

### Minimal C usage

```c
#include <stdio.h>
#include <stdlib.h>
#include "ccav1i.h"

int main(void) {
    ccav1_config cfg;
    ccav1_config_init_default(&cfg, 640, 480);  /* defaults: 30/1 fps, kf 100, default preset, CQ 32 */
    cfg.preset = CCAV1_PRESET_FAST;              /* CCAV1_PRESET_FAST / CCAV1_PRESET_DEFAULT / CCAV1_PRESET_SLOW */
    /* For CBR instead of CQ:
       cfg.rate_mode = CCAV1_RATE_CBR; cfg.target_bitrate_kbps = 800; */

    char err[256];
    ccav1_encoder *enc = ccav1_encoder_create(&cfg, err, sizeof(err));
    if (!enc) { fprintf(stderr, "%s\n", err); return 1; }

    size_t fsz = (size_t)cfg.width * cfg.height * 3 / 2;  /* 8-bit I420 (yuv420p) frame */
    uint8_t *yuv = (uint8_t *)malloc(fsz);                /* fill yuv with one input frame */
    ccav1_packet pkt;
    if (ccav1_encode_frame(enc, yuv, fsz, &pkt) == 0) {
        /* pkt.data / pkt.size hold this frame's AV1 OBU payload (write into IVF/OBU muxer).
           pkt.is_keyframe and pkt.frame_index describe the frame. */
    }

    ccav1_encoder_destroy(enc);
    free(yuv);
    return 0;
}
```

Compile and link against `libccav1i.a` on macOS (linker dead-strip is required so unused helper bodies inside archive members are discarded):

```bash
clang -O2 -I. my_app.c build/lib/libccav1i.a -Wl,-dead_strip -lm -o my_app
```

Each `ccav1_packet.data` buffer is owned by the handle and remains valid until the next `ccav1_encode_frame()` or `ccav1_encoder_destroy()` call on that same handle. Reconstructed YUV from the most recent frame is available via `ccav1_get_recon_plane()`.

### Forced keyframes, keyframe policy and color signaling (API 1.1.0)

`ccav1_config` has additional fields after `target_bitrate_kbps` (always initialize via `ccav1_config_init_default()` so they get defaults that reproduce the original 1.0.0 bitstream):

| Field | Default | Meaning |
| --- | --- | --- |
| `kf_min_interval` | 16 | Minimum frame distance between automatic scene-cut keyframes (`>= 0`); forced keyframes ignore it |
| `scene_cut` | 1 | Set `0` to disable automatic scene-cut keyframes (periodic `kf_interval` keyframes still occur) |
| `color_range` | 0 | `0` = limited/studio range, `1` = full range |
| `color_primaries` | 2 | CICP color primaries (`1`=BT.709, `6`=BT.601/SMPTE170M, `9`=BT.2020, `2`=unspecified) |
| `color_trc` | 2 | CICP transfer characteristics (`1`=BT.709, `6`=BT.601, `13`=sRGB, `14`=BT.2020 10-bit, `2`=unspecified) |
| `color_matrix` | 2 | CICP matrix coefficients for 4:2:0 (`1`=BT.709, `6`=BT.601, `5`=BT.470BG, `4`=FCC, `7`=SMPTE240M, `9`=BT.2020-NCL, `12`=chroma-derived-NCL, `2`=unspecified); identity `0` is rejected |
| `chroma_sample_position` | 0 | `0`=unknown, `1`=vertical, `2`=colocated |

Color values use standard ISO CICP numbering (numerically identical to FFmpeg `AVColorPrimaries`, `AVColorTransferCharacteristic` and non-identity `AVColorSpace` values). When all three of primaries/trc/matrix are unspecified, the sequence header writes `color_description_present = 0` (original default behavior). Color configuration is fixed for the lifetime of the encoder handle and is signaled in the sequence header written on keyframes.

To force a keyframe on a specific input frame, call `ccav1_encode_frame_flags()` with `CCAV1_FRAME_FLAG_KEY`:

```c
ccav1_packet pkt;
ccav1_encode_frame_flags(enc, yuv, fsz, CCAV1_FRAME_FLAG_KEY, &pkt);  /* frame 0 is always a keyframe */
```

`ccav1_encode_frame()` is equivalent to `ccav1_encode_frame_flags(..., CCAV1_FRAME_FLAG_NONE, ...)` and remains byte-identical to earlier releases.

### Threading model

Handles own their per-instance encoder state, and sequential or interleaved use of multiple handles in one thread is verified to be bit-exact with solo encoding. Concurrent encoding calls from multiple threads on separate handles are **not** currently guaranteed to be thread-safe; serialize calls externally if using threads.

### Complete runnable example

`examples/encode_yuv.c` is a complete standalone program using only the public header `ccav1i.h`:

```bash
python3 tests/scripts/build_lib.py
clang -O2 -I. examples/encode_yuv.c build/lib/libccav1i.a -Wl,-dead_strip -lm -o build/lib/encode_yuv
./build/lib/encode_yuv input_640x480.yuv 640 480 out.ivf 32
```

Usage: `./encode_yuv <input.yuv> <width> <height> <output.ivf> [cq_level=32]`. It uses the `default` preset and writes a standard IVF container (30 fps). `test_public_api.py` compiles this example and verifies that its IVF output is byte-for-byte identical to the `ccAv1i` CLI with matching parameters.

### FFmpeg integration (`libccav1i`, macOS arm64 only)

ccAv1i can be used directly inside FFmpeg 9.1 as `-c:v libccav1i` via the wrapper file `libavcodec/libccav1ienc.c` (verified with FFmpeg tag `n9.1`, 9.1 "Gauss"). The ready-to-apply patch, standalone wrapper source and full integration guide (including manual porting steps) live in [`integrations/ffmpeg/`](integrations/ffmpeg/README.md).

1. Build the static library in this repository:

   ```bash
   python3 tests/scripts/build_lib.py
   ```

2. Apply the patch in a clean FFmpeg `n9.1` tree, then configure and build FFmpeg 9.1 (macOS arm64), pointing `configure` to the ccAv1i repository root. On Macs without hardware AV1 decoding (e.g. Apple M1), include `--enable-libdav1d` if you want FFmpeg to software-decode AV1 (`libdav1d` decoder; FFmpeg 9.1's native `av1` decoder is hardware-only on macOS):

   ```bash
   # In the FFmpeg source tree (tag n9.1):
   git apply /path/to/ccAv1i/integrations/ffmpeg/ffmpeg-n9.1-libccav1i.patch
   ./configure --disable-debug --disable-doc \
       --enable-libccav1i --ccav1i-dir=/path/to/ccAv1i \
       --enable-libdav1d
   make -j$(sysctl -n hw.ncpu) ffmpeg ffprobe
   ```

3. Usage examples (binary path `<ffmpeg-build>/ffmpeg`):

   ```bash
   FF=/path/to/ffmpeg-build/ffmpeg

   # Constant quality (default CQ 32; -preset: fast | default | slow)
   $FF -i input.mp4 -c:v libccav1i -preset default -crf 32 out.ivf
   $FF -i input.mp4 -c:v libccav1i -preset fast -crf 30 out.mp4

   # Single-pass CBR via -b:v (do not combine with -crf)
   $FF -i input.mp4 -c:v libccav1i -b:v 800k out.mkv

   # Forced keyframes and GOP control
   $FF -i input.mp4 -c:v libccav1i -g 100 -keyint_min 16 \
       -force_key_frames "expr:eq(n,0)+eq(n,7)+eq(n,8)" out.mp4

   # Color matrix / primaries / transfer / range tagging (FFmpeg 9.1 syncs encoder
   # color fields from filtered frames; setparams tags frames without pixel conversion)
   $FF -i input.mp4 -vf setparams=colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv \
       -c:v libccav1i -crf 32 out.mp4
   ```

Supported features: `fast`/`default`/`slow` presets, CQ (`-crf`) and single-pass CBR (`-b:v`), `g`/`keyint_min`/`scene-cut` GOP controls, forced keyframes via `-force_key_frames`, CICP color range/matrix/primaries/transfer signaling in both the sequence header and MP4/MKV container metadata, and `extract_extradata` integration for MP4 `av1C`. Input format is 8-bit `yuv420p` (FFmpeg auto-converts other formats via scale filters), and width/height must be multiples of 8 — non-multiple-of-8 input fails with a clear message suggesting `-vf pad=ceil(iw/8)*8:ceil(ih/8)*8`.

End-to-end verification script (run after building the wrapper FFmpeg binary; requires `aomdec`, `dav1d`, and `libdav1d` enabled in that FFmpeg build):

```bash
python3 tests/scripts/test_ffmpeg_integration.py --ffmpeg /path/to/ffmpeg-build/ffmpeg
```

### API, static-library and multi-instance test

```bash
python3 tests/scripts/test_public_api.py
```

This self-contained script builds the static library, generates synthetic inputs in a temporary directory, and verifies:
- two encoder handles with different presets/rate modes encoded **interleaved in one process** produce byte-identical packets to encoding each handle solo;
- `aomdec` and `dav1d` decode the API-produced IVF byte-identically to the reconstructed YUV obtained via `ccav1_get_recon_plane()` (`strict3`).

## Presets and reference performance

| Preset | CLI | Legacy alias | Positioning |
| --- | --- | --- | --- |
| `fast` | `--preset=fast` | `--fast=1` | Fastest tier, aimed at matching `aomenc --cpu-used=4` speed |
| `default` | `--preset=default` (or omitted) | `--fast=2` | Balanced middle tier |
| `slow` | `--preset=slow` | `--fast=0` | Highest compression tier |

Reference internal benchmark (5 real 640x480 / 384x256 clips, CQ `{10, 25, 40, 55}`, forward-only keyframe interval 100, single-threaded serial runs), compared against a **tool-aligned** libaom `aomenc` (3.15-era) configured with `--good --cpu-used=4 --passes=1 --end-usage=q --lag-in-frames=0 --threads=1 --kf-min-dist=100 --kf-max-dist=100` and matching encoder tool restrictions (e.g. no backward/alt-ref frames):

| Preset | Mean BD-RATE (luma Y) vs aligned `aomenc` | Relative encode wall time |
| --- | --- | --- |
| `slow` | about **-9.2%** (smaller bitrate) | about **2.1x** |
| `default` | about **+0.04%** (parity) | about **1.11x** |
| `fast` | about **+2.9%** | about **1.00x** |

These figures are internal measurements on a specific Apple Silicon machine and test set; results vary with content, resolution, machine load and libaom version. Without restricting `aomenc` to ccAv1i's tool subset (for example with `aomenc`'s full default toolset), the comparison point will differ.

## Self-contained tests

Install `aomdec` (libaom), `dav1d` and `ffmpeg` so they are on `PATH` (or pass explicit binary paths). Build the Release encoder first, then run:

### 1. Boundary and CLI regression gate (28 checks)

```bash
python3 tests/scripts/regression_boundaries.py
```

- Generates deterministic synthetic YUVs in a temporary directory (auto-cleaned) — **no external video files needed**.
- Covers standard sizes, non-64-aligned sizes (`360x232`, `640x360`, `64x72`, `192x64`, ...), single-superblock sizes, HD/FHD (`1280x720`, `1920x1080`), multi-keyframe interval, `CQ=0`, positive CBR, invalid-parameter rejection, and CLI ergonomics (input position, default encode-all frames, IVF fps header), and `--help` / `--version` (exit 0, expected text, no files written).
- On every valid encode, verifies `aomdec` and `dav1d` both decode the exact expected frame count, and that `--recon` output, `aomdec` output and `dav1d` output are **byte-identical**.
- Passes `28 passed, 0 failed` and exits `0` on success.

### 2. CBR acceptance gate

```bash
python3 tests/bench/cbr_eval.py --workers=2
```

- Tests default CBR at target bitrates `300, 800, 1500` kbps (default 30 frames per point).
- Checks IVF integrity and frame count, `aomdec`/`dav1d` decode, byte-exact recon agreement, container bitrate error within **±10%**, and ffmpeg PSNR frame-to-frame max step <= **15.0 dB**.
- If the standard benchmark YUV clips (`tacomanarrows_640_480_30.yuv`, `kirland_640_480_30.yuv`, `thaloundeskmtg_640_480_30.yuv`, `input.yuv` [384x256], `BasketballPass1.yuv` [384x256]) are found, it uses them. Otherwise it automatically generates deterministic, natural-spectrum synthetic clips and still runs all 15 points against the **same thresholds**.

### 3. Public API / static library test

```bash
python3 tests/scripts/test_public_api.py
```

Checks public C API multi-instance isolation, decoder/recon byte-exactness, and `examples/encode_yuv.c` IVF parity with the CLI using synthetic YUVs (needs `aomdec` and `dav1d`).

### External tool and test stream resolution

Decoders and `ffmpeg` are located in this order:

1. Explicit CLI flags (`--aomdec`, `--dav1d`, `--ffmpeg`, and `--ref-aomenc` / `--aomenc` for compression eval)
2. Environment variables (`CCAV1_AOMDEC` or `AOMDEC`, `CCAV1_DAV1D` or `DAV1D`, `CCAV1_FFMPEG` or `FFMPEG`, `CCAV1_AOMENC` or `REF_AOMENC` or `AOMENC`)
3. Search on `PATH` via `shutil.which`

If a required tool cannot be found, the script exits non-zero with a clear message (it never fabricates a pass).

For standard YUV test clips, `load_real_clips` searches `--streams-dir DIR` (if given), else `CCAV1_STREAMS_DIR` (if set), else `<repo>/streams` and `<repo>/../../streams` (i.e. two directories above the repository root).

### 4. Keyframe policy and color signaling API test

```bash
python3 tests/scripts/test_kf_color_api.py
```

Builds `libccav1i.a` and verifies forced-keyframe positions (overriding `kf_interval` and `kf_min_interval`), `scene_cut=0` fixed intervals, `flags=0` bit-exactness with `ccav1_encode_frame()`, invalid-argument rejection, and color CICP signaling: streams are decoded with `aomdec` and `dav1d` byte-identically to reconstructed YUV, and `ffprobe` reports the expected `color_range`/`color_space`/`color_primaries`/`color_transfer` values.

### 5. Optional BD-PSNR / BD-RATE evaluation

`tests/bench/compression_eval.py` compares a candidate binary against a reference `aomenc` (and optionally an older `ccAv1i` binary via `--self-baseline`):

```bash
python3 tests/bench/compression_eval.py \
  --label my_test \
  --encoder ./build/xcode/sym/Release/ccAv1i \
  --ref-aomenc /path/to/aomenc \
  --streams-dir /path/to/yuv_streams \
  --cq-list 10,25,40,55
```

It caches reference suites by binary SHA256 and parameters under `build/compression_cache/` and requires `--streams-dir` (or `CCAV1_STREAMS_DIR` / default stream locations) to contain the standard test clips.

## Repository layout

| Path | Contents |
| --- | --- |
| `ccAv1/` | ccAv1i encoder core (`ccav1i.c` public API implementation, rate control, mode/partition search, prediction, syntax writing) plus `cli.c` thin CLI frontend |
| `av1/` | Bundled libaom encoder/common sources, headers, config headers (`av1/config/`) and runtime CPU feature dispatch |
| `common/` | libaom common utility sources (`args.c`, `ivfenc.c`, etc.) |
| `third_party/vector/vector.h` | Single libaom third-party header still referenced via `encoder.h` type definitions (with `LICENSE` / `README.libaom`); all other unused `third_party` sources removed |
| `av1/dotprod_kernels/` | 4 ARM NEON dotprod kernels plus `v315_inc/` self-contained headers (see `UPSTREAM.md` and `av1/dotprod_kernels/README.md`) |
| `Makefile` | Convenience targets (`make`, `make lib`, `make test`, `make clean`) |
| `.github/workflows/ci.yml` | GitHub Actions CI workflow (macOS arm64 build and test gates) |
| `examples/encode_yuv.c` | Standalone example program using only the public C API |
| `tests/scripts/build_ext.py` | Standalone Xcode Release/Debug build wrapper |
| `ccav1i.h` | Public C API header for embedding the encoder (opaque `ccav1_encoder` handle) |
| `tests/scripts/build_lib.py` | Builds static library `libccav1i.a` (excludes CLI `main`) |
| `tests/scripts/test_public_api.py` | Self-contained API/static-library test (multi-instance bit-exactness + `strict3`) |
| `tests/scripts/test_kf_color_api.py` | Self-contained forced-keyframe and color-signaling API test |
| `tests/scripts/test_ffmpeg_integration.py` | Optional FFmpeg `libccav1i` wrapper end-to-end test (pass `--ffmpeg` path) |
| `tools/legacy/` | Archived pre-refactor Python comparison scripts (`bd_comp.py`, `bdrate.py`, `ccAv1_valid*.py`); historical reference only, not part of product gates |
| `tests/scripts/regression_boundaries.py` | Boundary, bit-exact recon, negative-CLI regression gate |
| `tests/bench/cbr_eval.py`, `compression_eval.py` | CBR and compression/BD evaluators |
| `ccAv1i.xcodeproj/` | Xcode project (`ccAv1i` scheme) |
| `docs/` | Archive guide; historical development records live in `docs/archive/` |

## Coding conventions

Custom encoder code (`ccAv1/`, `ccAv1/cli.c`, `ccav1i.h`) follows these conventions; bundled upstream libaom files (`av1/`, `common/`) retain libaom's own `av1_`/`aom_` conventions:

- **Functions**: internal functions use `cc_` + `snake_case`; public C API functions use `ccav1_` + `snake_case` (`ccav1_encode_frame`, ...). Only the CLI entry point is named `main`.
- **Types and structs**: internal struct/typedef types use `cc_..._t` (`cc_encoder_state_t`, `cc_rdo_scratch_t`); struct tags do not start with `_` (reserved in C). Public API types use `ccav1_` (`ccav1_config`, `ccav1_packet`, `ccav1_status`).
- **Variables and parameters**: snake_case with descriptive names (`cur_yuv`, `recon_yuv`, `sb_width`, `input_yuv_buf`); no Hungarian prefixes (`p...`/`ucp...`) and no mixed camelCase. File-scope and local identifiers do not start with `_`.
- **Linkage and headers**: file-local helpers are `static` with a file-local forward prototype where needed; cross-file internal functions are declared in headers (verified with `-Wmissing-prototypes` reporting zero warnings in `ccAv1/`). Every header has an include guard and compiles standalone. The CLI file depends on `ccav1i.h` and `common/` helpers, not on internal encoder structs.
- **Return and runtime rules**: public functions return `ccav1_status` (`CCAV1_OK = 0` on success, negative codes on failure); `void` helpers are used where no status is produced. Encoder decisions are deterministic (no `rand()`/`srand()`). Dead `if (1)`/`if (0)` wrappers and large commented-out dead code blocks are removed.

## License and upstream provenance

- Licensed under the **BSD 2-Clause License** (`LICENSE`), with the **Alliance for Open Media Patent License 1.0** (`PATENTS`).
- Original ccAv1i code is Copyright (c) 2026 **kai wang**; libaom-derived portions retain the Alliance for Open Media copyright notice. Both notices appear at the top of `LICENSE`.
- ccAv1i incorporates and derives code from **libaom** (`https://aomedia.googlesource.com/aom`) and retains the bundled `third_party/vector/vector.h` header from libaom.
- See `UPSTREAM.md` for exact upstream snapshot provenance and `THIRD_PARTY_NOTICES.md` for redistribution compliance notes (including binary distributions reproducing `LICENSE` and accompanying `PATENTS`).
