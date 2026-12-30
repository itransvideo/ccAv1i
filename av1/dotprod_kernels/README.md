# ARM NEON dotprod kernels

This directory holds six ARM NEON dot-product (`dotprod`) SIMD kernels from upstream **libaom** and a self-contained header set `v315_inc/` used to compile them.

Files:

- `convolve_neon_dotprod.c`
- `sad_neon_dotprod.c`
- `sse_neon_dotprod.c`
- `subpel_variance_neon_dotprod.c`
- `sum_squares_neon_dotprod.c`
- `variance_neon_dotprod.c`

Source and license:

- Taken verbatim from libaom checkout commit `8054d70ba7eb3c832d2e2d69d0994b844da30b62` (`v3.15.3-565-g8054d70ba7`).
- Licensed under the BSD 2-Clause License (`../../LICENSE`) and subject to the Alliance for Open Media Patent License 1.0 (`../../PATENTS`). Original copyright/license headers in each `.c` and `.h` file are preserved.

Build integration:

- `ccAv1i.xcodeproj` compiles these six `.c` files with `-march=armv8.2-a+dotprod -iquote '$(SRCROOT)/av1/dotprod_kernels/v315_inc'`.
- `v315_inc/` provides the matching generated RTCD/config headers (`config/aom_config.h`, `config/aom_dsp_rtcd.h`, `config/av1_rtcd.h`) and upstream relative-path headers needed by these six translation units, so the build works on a fresh clone without any paths outside the repository.
- The resulting `*_neon_dotprod` symbols are referenced by the main encoder's RTCD mapping in `av1/`. See `../../UPSTREAM.md` for full details.
