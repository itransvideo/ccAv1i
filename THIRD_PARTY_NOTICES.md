# Third-Party Notices

ccAv1i incorporates and derives code from **libaom** (Alliance for Open Media AV1 reference implementation), including the source trees under `av1/`, portions of `common/`, algorithm/data structures adapted in `ccAv1/`, the bundled `third_party/vector/vector.h` header from `third_party/vector`, and the ARM NEON dotprod kernels and their matching headers in `av1/dotprod_kernels/` (including `av1/dotprod_kernels/v315_inc/`). Upstream snapshot details are documented in `UPSTREAM.md`.

## libaom

- Upstream project: libaom (https://aomedia.googlesource.com/aom)
- License: BSD 2-Clause License (full text in `LICENSE`, which lists both the `kai wang` copyright for original ccAv1i code and the Alliance for Open Media copyright for libaom-derived code)
- Patent License: Alliance for Open Media Patent License 1.0 (full text in `PATENTS`)

### Redistribution compliance rules for this repository

1. Source distributions must retain the original Alliance for Open Media copyright and license notice headers in derived files (`av1/`, `common/`, and any libaom-derived files under `ccAv1/`). Removing those headers is not permitted.
2. Binary distributions and public-facing libraries/applications built from this repository must reproduce the copyright notice, conditions, and disclaimer in `LICENSE` in documentation and/or accompanying materials.
3. `PATENTS` must accompany source and binary distributions alongside `LICENSE`. Patent pool obligations or specific commercial licensing questions are for the distributor's legal counsel to evaluate; this document is an engineering compliance record, not legal advice.

## External reference and verification tools

During development and testing, external tools may be invoked as separate processes (`aomenc`, `aomdec`, `dav1d`, `ffmpeg`). They are **not linked into** the shipped encoder library/executable by this repository and their licenses remain with their respective distributions.
