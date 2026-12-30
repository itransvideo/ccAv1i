# Upstream Lineage and Source Layout

ccAv1i is a **self-contained** source repository. Building `ccAv1i.xcodeproj` does not read source or header files outside this directory and does not require git submodules or network access.

## 1. libaom-derived source layout

ccAv1i incorporates and derives from **libaom** (`https://aomedia.googlesource.com/aom`), distributed under the BSD 2-Clause License (`LICENSE`) and the Alliance for Open Media Patent License 1.0 (`PATENTS`).

- `av1/` contains a bundled libaom source tree snapshot (encoder, common, DSP, and config headers under `av1/config/`). The recorded base version header (`av1/config/aom_version.h`) reports `3.6.0-326-g62e512207`, with subsequent local encoder modifications and selected updates from newer libaom snapshots.
- `common/` contains libaom utility sources (e.g. `args.c`, `ivfenc.c`) used by the standalone encoder executable.
- `ccAv1/` is the custom ccAv1i encoder core, which also reuses or adapts libaom data structures, headers and algorithm implementations (original copyright/license headers are retained where applicable).
- `third_party/vector/vector.h` (plus its `LICENSE` and `README.libaom`) is retained because it is included in type definitions pulled in by `av1/encoder/encoder.h`. Unused libaom encoder/decoder sources, x86 SIMD/assembly files, CMake templates and the unused `third_party/fastfeat` sources were removed so the tree contains only sources/headers used by the build.

Unlike upstream's CMake build, ccAv1i is compiled via `ccAv1i.xcodeproj`. Pre-generated configuration/RTCD headers in `av1/config/` and macro mappings in the project's headers wire the build to the pre-generated and dotprod kernel symbols used by the target.

## 2. Vendored ARM dotprod kernels (`av1/dotprod_kernels/`)

`av1/dotprod_kernels/` contains four ARM NEON dotprod translation units and a private include root `av1/dotprod_kernels/v315_inc/`:

- `convolve_neon_dotprod.c`
- `sad_neon_dotprod.c`
- `sse_neon_dotprod.c`
- `variance_neon_dotprod.c`

Provenance for these 4 `.c` files and the headers in `v315_inc/`:

- Upstream checkout commit: **`8054d70ba7eb3c832d2e2d69d0994b844da30b62`** (`git describe`: `v3.15.3-565-g8054d70ba7`), which is byte-identical in content to the corresponding upstream `aom_dsp/arm/*_dotprod.c` and `av1/common/arm/convolve_neon_dotprod.c` sources.
- `v315_inc/` contains the exact set of external headers required to compile these 4 translation units (42 headers remaining after removing two unused dotprod kernels): `config/aom_config.h`, `config/aom_dsp_rtcd.h`, `config/av1_rtcd.h` from that checkout's generated build config plus the referenced `aom_dsp/`, `av1/`, `aom_ports/` headers). All are copied verbatim with their original copyright/license headers intact.
- Why a private include root is used: these dotprod kernels depend on matching RTCD/config declarations (for example the `horizontal_long_add_u32x2` helper and dotprod RTCD prototypes from this snapshot). Passing `-iquote $(SRCROOT)/av1/dotprod_kernels/v315_inc` for **only these dotprod files** keeps them consistent and self-contained, while the rest of the target uses the main in-tree `av1/config/` headers and maps to the resulting `_neon_dotprod` symbols. No external absolute include paths are needed.

## 3. Historical provenance notes

Earlier Stage-0 development notes referenced external sibling directories (such as `../ref_upstream`) for pristine reference `aomenc`/`aomdec` binaries and compliance comparisons. Those external checkouts were only used to produce comparison binaries and archived development reports in `docs/archive/reports/`; they are **not required** to build or run the self-contained regression/CBR test gates in this repository. Historical reports under `docs/archive/` are retained as an engineering record and may mention paths or Stage-0 policies that no longer apply to the standalone repository.

## 4. Redistribution checklist

- Retain `LICENSE` and `PATENTS` alongside source and binary distributions.
- Keep original upstream copyright/license headers in libaom-derived files (including `av1/dotprod_kernels/` and `v315_inc/`).
- Reproduce the BSD copyright notice, conditions and disclaimer (`LICENSE`) in documentation/accompanying materials when distributing compiled binaries.
