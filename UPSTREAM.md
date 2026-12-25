# Upstream Lineage and Zero-Patch Policy

## Legacy snapshot provenance (before refactor)

- The legacy `ccAv1i/av1/` source snapshot recorded `VERSION_STRING` = `3.6.0-326-g62e512207` in `av1/config/aom_version.h` (a libaom commit around Sept 2023, 326 commits after `v3.6.0`).
- It is **not** an unmodified upstream tree:
  - Compared with upstream parent commit `665d332a60fc6d348ebccf9891dea00be935ae37` (last upstream commit before the local author's own commits in `../aom` history), **40 source files are modified** (including `bitwriter.h` and `enums.h`), 0 added, 0 deleted.
  - An earlier informal count of "34" only covered modified `.c` files that were part of the 75 files listed in the Xcode Sources phase and omitted modified headers.
  - Full diff archive for archaeology only: `docs/reports/legacy_libaom_patches.diff`; file list and baseline explanation: `docs/reports/legacy_modified_files.txt`.

## Locked pristine upstream reference (Stage 0 baseline)

- Official upstream repository URL: `https://aomedia.googlesource.com/aom`
- Locked tag: `v3.6.0` (annotated tag object `b5fcaffbfd423cf49854805e5a6716e0c75e0c60`)
- Locked commit SHA: `3c65175b1972da4a1992c1dae2365b48d13f9a8d` (2023-02-03, official commit by Wan-Teh Chang)
- Fallback note: The exact intermediate snapshot commit `62e512207` is absent from the local git object database, and `git ls-remote` to official remote hosts timed out from this machine (network unavailable during Stage 0). Per the Stage-0 plan fallback rule, the nearest official release tag `v3.6.0` present in local git history was selected and locked. The pristine checkout was cloned via `--no-local` from local git objects and checked out at exact commit `3c65175b1972da4a1992c1dae2365b48d13f9a8d`; the `../aom` working tree was never used or modified.
- External pristine checkout and Release build (outside this repository): sibling directory `../ref_upstream/` relative to the workspace root (`ref_upstream/aom`, `ref_upstream/build-release`, `ref_upstream/install-release`). Tool paths and SHA256 hashes are recorded in `tests/bench/tools.lock.json` and `tests/bench/ref_aom.lock`.

## Policy from Stage 1 onward

1. From Stage 1 onward, upstream libaom code lives only under `third_party/libaom` as a pinned, **zero-modification** submodule/source snapshot, built with upstream's own CMake configuration so each CPU architecture gets its own correct RTCD and `aom_config.h` (macOS universal binaries via separate per-arch builds + `lipo`, never sharing a hand-edited `aom_config.h`).
2. CI enforces `git -C third_party/libaom diff --exit-code` and clean status.
3. Local adaptations belong in `src/kernel/` (or self-written `src/syntax/` helpers for functions that are `static` upstream); we never de-static upstream functions or patch `entenc.c` to control behavior via global pointers.
