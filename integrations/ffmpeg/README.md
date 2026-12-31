# Integrating ccAv1i into FFmpeg (`libccav1i`)

This directory contains everything needed to build ccAv1i as an FFmpeg video
encoder named `libccav1i` (`-c:v libccav1i`).

Supported target:

- **Platform:** macOS on Apple Silicon (`arm64`) only.
- **FFmpeg version:** tag `n9.1` (FFmpeg 9.1 "Gauss", commit
  `74e4393595cf2b5857f0da925c4e0dd74ea306e5`), where the patch was tested.
- **ccAv1i version:** API `1.1.0` or newer (uses `ccav1_encode_frame_flags()`,
  `ccav1_config.kf_min_interval`, `ccav1_config.scene_cut` and the
  `ccav1_config.color_*` fields).

## Files in this directory

| File | Purpose |
| --- | --- |
| `ffmpeg-n9.1-libccav1i.patch` | Complete `git apply`-ready patch against FFmpeg `n9.1`. Touches `configure`, `libavcodec/Makefile`, `libavcodec/allcodecs.c`, `doc/encoders.texi` and adds `libavcodec/libccav1ienc.c`. |
| `libccav1ienc.c` | Standalone copy of `libavcodec/libccav1ienc.c` for manual integration or porting to another FFmpeg release. |
| `README.md` | This guide. |

## Method 1: apply the patch (recommended)

1. Build the ccAv1i static library first so that `<ccAv1i>/build/lib/libccav1i.a`
   exists and includes the 1.1.0 API:

   ```bash
   cd /path/to/ccAv1i
   python3 tests/scripts/build_lib.py
   ```

2. In a clean FFmpeg `n9.1` checkout, apply and verify the patch:

   ```bash
   cd /path/to/ffmpeg
   git checkout -b ccav1i-9.1 n9.1     # optional but recommended
   git apply --check /path/to/ccAv1i/integrations/ffmpeg/ffmpeg-n9.1-libccav1i.patch
   git apply /path/to/ccAv1i/integrations/ffmpeg/ffmpeg-n9.1-libccav1i.patch
   ```

   If your FFmpeg tree is slightly newer than `n9.1` and context lines shifted,
   try `git apply --3way ...` or fall back to Method 2.

## Method 2: manual integration

Use these steps if you are porting to a different FFmpeg version or do not want
to apply the patch.

### 1. Copy the wrapper source

Copy `integrations/ffmpeg/libccav1ienc.c` to `libavcodec/libccav1ienc.c` in the
FFmpeg tree.

### 2. Edit `libavcodec/Makefile`

Add the object rule next to the other external encoders (near
`libastcenc` / `libcodec2`):

```make
OBJS-$(CONFIG_LIBCCAV1I_ENCODER)          += libccav1ienc.o
```

### 3. Edit `libavcodec/allcodecs.c`

Add the codec declaration with the other `extern const FFCodec` lines (keeping
alphabetical order is customary):

```c
extern const FFCodec ff_libccav1i_encoder;
```

FFmpeg's `configure` script scans `allcodecs.c` for `ff_*_encoder` externs and
generates `codec_list.c` automatically; no other registration file is needed.

### 4. Edit `configure`

Make the following five additions:

1. Help text block (with the other `--enable-lib...` lines):

   ```sh
   --enable-libccav1i       enable AV1 video encoding via ccAv1i (macOS arm64) [no]
   --ccav1i-dir=DIR         path to ccAv1i repository root (for --enable-libccav1i)
   ```

2. `EXTERNAL_LIBRARY_LIST`: add `libccav1i` to the list.

3. Component dependency block (near `libcodec2_encoder_deps`):

   ```sh
   libccav1i_encoder_deps="libccav1i"
   libccav1i_encoder_select="extract_extradata_bsf"
   ```

4. Custom option parsing inside `for opt do ... case "$opt" in` (next to
   `--extra-ldflags=*`):

   ```sh
           --ccav1i-dir=*)
               ccav1i_dir="$optval"
           ;;
   ```

5. External library check section (near `enabled libcodec2 ...`):

   ```sh
   enabled libccav1i         && {
       if [ -z "$ccav1i_dir" ]; then ccav1i_dir=$CCAV1I_DIR; fi
       if [ -z "$ccav1i_dir" ] || [ ! -f "$ccav1i_dir/ccav1i.h" ]; then
           die "libccav1i requires --ccav1i-dir=PATH (or CCAV1I_DIR) pointing to the ccAv1i repo root containing ccav1i.h"
       fi
       ccav1i_a="$ccav1i_dir/build/lib/libccav1i.a"
       if [ ! -f "$ccav1i_a" ]; then
           die "libccav1i static library not found at $ccav1i_a; build it with 'python3 tests/scripts/build_lib.py' in $ccav1i_dir"
       fi
       check_cppflags "-I$ccav1i_dir"
       check_lib libccav1i ccav1i.h ccav1_encoder_create "$ccav1i_a" -lm -Wl,-dead_strip ||
           die "failed to link test program with libccav1i ($ccav1i_a)"
   }
   ```

   `CCAV1I_DIR` environment variable works as an alternative to
   `--ccav1i-dir=...`. `-Wl,-dead_strip` drops unused library sections from the
   static archive; `-lm` satisfies libm references.

### 5. Edit `doc/encoders.texi` (optional, documentation only)

Add a `@section libccav1i` block describing the options (see the patch file for
the exact text). This only matters when building HTML/Info docs.

## Building FFmpeg

On macOS, FFmpeg's native `av1` decoder in 9.1 is hardware-only
(`hwaccel` required). On Apple Silicon machines without AV1 hardware decode
(e.g. M1/M2), pass `--enable-libdav1d` if you want `ffmpeg` itself to decode the
AV1 streams it produces (requires `dav1d` via Homebrew/pkg-config). Decoding with
external `aomdec` or `dav1d` works regardless.

```bash
python3 tests/scripts/build_lib.py        # in ccAv1i, produces build/lib/libccav1i.a

cd /path/to/ffmpeg
./configure --disable-debug --disable-doc \
    --enable-libccav1i --ccav1i-dir=/path/to/ccAv1i \
    --enable-libdav1d
make -j$(sysctl -n hw.ncpu) ffmpeg ffprobe

./ffmpeg -hide_banner -encoders | grep libccav1i
```

If you place FFmpeg's build artifacts in a separate build directory, run
`configure` from that build directory using `/path/to/ffmpeg/configure` with the
same flags.

## Usage examples

```bash
FF=/path/to/ffmpeg

# Constant quality (default CQ 32 when neither -crf nor -b:v is given)
$FF -f rawvideo -pix_fmt yuv420p -s 640x480 -r 30 -i input.yuv \
    -c:v libccav1i -crf 32 out.ivf

# Presets: fast (fastest) | default (balanced) | slow (best compression)
$FF -i input.mp4 -c:v libccav1i -preset fast -crf 30 out.mp4
$FF -i input.mp4 -c:v libccav1i -preset slow -crf 32 out.mkv

# Single-pass CBR via -b:v (mutually exclusive with -crf)
$FF -i input.mp4 -c:v libccav1i -b:v 800k out.mkv

# GOP control and forced keyframes (forces frames 0, 7, 8 to be keyframes)
$FF -i input.mp4 -c:v libccav1i -g 100 -keyint_min 16 \
    -force_key_frames "expr:eq(n,0)+eq(n,7)+eq(n,8)" out.mp4

# Disable automatic scene-cut keyframes
$FF -i input.mp4 -c:v libccav1i -scene-cut 0 out.mp4

# Color tagging: CICP matrix/primaries/transfer/range in sequence header + MP4 colr
$FF -i input.mp4 \
    -vf setparams=colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv \
    -c:v libccav1i -crf 32 out.mp4
```

### Important behavior and limitations

- **Color flags:** FFmpeg 9.1 (`fftools/ffmpeg_enc.c`) overwrites the encoder
  context's `color_range` / `colorspace` / `color_primaries` / `color_trc` from
  the filtered `AVFrame` before `avcodec_open2`. Therefore passing only
  `-color_primaries ...` on the command line does not stick (it becomes
  unspecified). Use `-vf setparams=...` as shown above: it tags frames without
  pixel conversion, and the wrapper also re-opens the encoder on frame 0 if frame
  color properties differ from the context. Supported matrix values for 4:2:0
  profile 0 are `unspecified`, `bt709`, `fcc`, `bt470bg` (BT.601),
  `smpte170m` (BT.601), `smpte240m`, `bt2020nc`, `chroma-derived-ncl`; `identity`
  (RGB matrix) and `bt2020c` are rejected with a clear error.
- **Dimensions:** width and height must be positive multiples of 8 (and at most
  8192), and non-multiples are rejected with `EINVAL`. Non-multiple-of-8 input is
  intentionally not supported by ccAv1i to keep the encoder simple; pad in FFmpeg:
  `-vf pad=ceil(iw/8)*8:ceil(ih/8)*8` (or `-vf pad=856:480` for 854x480).
- **Pixel format:** only 8-bit `yuv420p` is accepted directly (FFmpeg inserts
  `scale` automatically to convert other input pixel formats).
- **Forced keyframes:** `-force_key_frames` works because FFmpeg's encoder
  frontend sets `frame->pict_type = AV_PICTURE_TYPE_I` for forced keyframes. Do
  not test `AV_FRAME_FLAG_KEY` for this purpose (it is set on raw video input
  frames).

## Wrapper implementation notes

- **8 MB stack thread:** `ccAv1i`'s partition RDO recursion (`cc_trial_partition_search`)
  uses several hundred KB of stack per frame. macOS pthreads default to 512 KB
  stacks, which causes a stack overflow (`___chkstk_darwin` SIGBUS) on inter
  frames when called from an FFmpeg worker thread. `ccav1i_encode_on_big_stack`
  runs `ccav1_encode_frame_flags()` on a temporary pthread with an 8 MB stack
  (matching the macOS main thread used by the standalone CLI). The overhead is
  under 0.1% and bitstream output is unchanged. If the encoder core's stack usage
  is reduced in the future, this wrapper can call `ccav1_encode_frame_flags`
  directly.
- **Zero frame delay:** encoding is forward-only and uses
  `FF_CODEC_ENCODE_CB` with no lookahead delay; each input frame produces one
  packet immediately.
- **Container headers:** under `AV_CODEC_FLAG_GLOBAL_HEADER` (MP4/MKV), the
  wrapper runs packets through the `extract_extradata` bitstream filter so that
  sequence headers travel in `AV_PKT_DATA_NEW_EXTRADATA` side data and
  `movenc` writes a proper `av1C` box.

## End-to-end verification

After building FFmpeg, run ccAv1i's integration test script (pure stdlib Python,
writes temporary files only to an auto-cleaned temp directory):

```bash
python3 tests/scripts/test_ffmpeg_integration.py \
    --ffmpeg /path/to/ffmpeg \
    --ffprobe /path/to/ffprobe
```

It runs 12 test groups covering MP4/MKV/IVF muxing decoded byte-identically by
libdav1d, `aomdec` and `dav1d`, PSNR, exact forced-keyframe positions, color CICP
signaling in containers and bitstreams, CBR bitrate accuracy, conflicting option
rejection, non-multiple-of-8 rejection plus `pad` success, and `fast`/`slow`
presets. To exercise your real test clips, pass `--streams-dir /path/to/streams`
(or set `CCAV1_STREAMS_DIR`). External `aomdec`/`dav1d` binaries can be specified
via `--aomdec`/`--dav1d` or `PATH`.
