# ccAv1i 基线报告（legacy baseline v0）

- 生成时间（UTC）：`2026-12-25T12:31:49.162738+00:00`
- 仓库分支/提交：`develop` / `29e93f6e7be1472ccf0ae0dfc1b8c59e46646dff`（基线 tag `legacy-baseline`）
- 运行模式：`baseline_legacy`，耗时 `40.14s`（Gate 0 上限 900s）
- 环境：`{"platform": "macOS-26.6.2-x86_64-i386-64bit", "machine": "x86_64", "python": "3.9.12", "cpu_count_logical": 8, "xcodebuild": "Xcode 13.4.1 / Build version 13F100"}`
- 测试输入：CI 内置确定性语料 `motion_384x256_60f`（`384x256`，SHA256 `ed79ffc3053ca8d9...`）
- 参考编码器：纯净上游 `v3.6.0`（commit `3c65175b1972da4a1992c1dae2365b48d13f9a8d`），已验证无自定义 `encode frame q=` 打印。

## 1. 384x256 基线汇总（同一输入、同一 fps=30、同一 GOP=100、同一帧数）

### 压缩率（PCHIP 默认；相对纯净 aomenc `--rt --cpu-used=8 --end-usage=q` 锚点）

| 配置 | BD-PSNR (dB) | BD-RATE (%) | BD-RATE poly3 (%) | 说明 |
|---|---:|---:|---:|---|
| Release | -0.6051 | +40.488 | +20.867 | payload 码率；BD-RATE>0 表示比参考多耗码率 |
| Debug | -0.6895 | +41.099 | +21.395 | payload 码率；BD-RATE>0 表示比参考多耗码率 |

### 速度与内存、PSNR（每点帧数见表）

| 配置 | CQ 档位 | 编码帧数 | 编码 fps | 平均编码 fps | 最大 RSS (MB) | payload 码率 (kbps) | PSNR Y/U/V/avg (dB) | 自产重建==aomdec |
|---|---|---:|---:|---|---:|---:|---|---|
| Release | 15 | 20 | 11.837 | 12.258 | 7.72 | 2092.992 | 45.81/48.75/46.57/46.31 | 是 |
| Release | 25 | 20 | 12.457 | 12.258 | 7.67 | 1645.752 | 41.54/44.70/42.22/42.05 | 是 |
| Release | 35 | 20 | 12.67 | 12.258 | 7.64 | 1248.576 | 36.49/40.40/37.82/37.16 | 是 |
| Release | 45 | 20 | 12.066 | 12.258 | 7.66 | 888.12 | 30.63/36.90/34.46/31.74 | 是 |
| Debug | 15 | 20 | 2.667 | 2.837 | 7.94 | 2098.62 | 45.85/48.78/46.58/46.34 | 是 |
| Debug | 25 | 20 | 2.777 | 2.837 | 7.88 | 1650.06 | 41.53/44.69/42.17/42.03 | 是 |
| Debug | 35 | 20 | 2.903 | 2.837 | 7.87 | 1253.532 | 36.48/40.48/37.78/37.15 | 是 |
| Debug | 45 | 20 | 2.999 | 2.837 | 7.82 | 885.312 | 30.52/36.87/34.52/31.65 | 是 |
| ReferenceAnchor | 15 | 20 | 209.926 | - | 11.66 | 1248.432 | 47.76/37.51/35.79/40.72 | 参考自身 |
| ReferenceAnchor | 25 | 20 | 218.328 | - | 11.94 | 1022.172 | 44.10/27.89/29.33/33.09 | 参考自身 |
| ReferenceAnchor | 35 | 20 | 223.395 | - | 11.61 | 723.444 | 39.23/34.94/34.58/37.19 | 参考自身 |
| ReferenceAnchor | 45 | 20 | 229.861 | - | 11.59 | 486.696 | 33.39/32.77/30.94/32.78 | 参考自身 |
- **Release 平均编码速度**：12.258 fps（逐点中位数 12.262 fps），平均峰值 RSS 7.67 MB
- **Debug 平均编码速度**：2.837 fps（逐点中位数 2.84 fps），平均峰值 RSS 7.88 MB

## 2. 参考锚点与解码器预检

- 参考 `aomenc` SHA256：`eeec0009654b07797b1b6082714c2f9dd8873ccff4169e20dc8eb255722cff3e`（与 `tools.lock.json` 一致：`True`）
- 10 帧纯净参考码流解码预检（全部通过）：`['ref_aomdec', 'dav1d', 'ffmpeg_libdav1d', 'ffmpeg_libaom']`
- 本机 ffmpeg `-c:v av1` 探测（仅信息记录，不作为软件解码器）：rc=`178`，解码帧数 `0`。原因：`On this host (Apple M1 without HW AV1 decode), ffmpeg '-c:v av1' maps to a hardware wrapper that fails even on clean aomenc streams ('Your platform doesn't support hardware accelerated AV1 decoding'). Locked software decoders for verification are: pristine ref_aomdec, dav1d CLI, and ffmpeg -c:v libdav1d / -c:v libaom-av1.`

## 3. 二进制体积与源码/目录规模

- **Release**：{"path": "/Users/wangkai/Documents/work/Project_ccAv1/ccAv1i/build/Release/ccAv1i", "universal_or_single_bytes": 3552576, "archs": ["x86_64", "arm64"], "arm64_or_single_bytes_unstripped": 1766720, "arm64_or_single_bytes_stripped": 1257744}
- **Debug**：{"path": "/Users/wangkai/Documents/work/Project_ccAv1/ccAv1i/build/Debug/ccAv1i", "universal_or_single_bytes": 4484272, "archs": ["x86_64", "arm64"], "arm64_or_single_bytes_unstripped": 2239664, "arm64_or_single_bytes_stripped": 1767776}
- **ReferenceAomenc**：{"path": "/Users/wangkai/Documents/work/Project_ccAv1/ref_upstream/ref_bins/aomenc", "universal_or_single_bytes": 6007475, "archs": ["arm64"], "arm64_or_single_bytes_unstripped": 6007475, "arm64_or_single_bytes_stripped": 5712776}
- **自研 `ccAv1/` 代码行数**：`{"files": 12, "total_lines": 6011, "non_comment_nonempty_lines": 4756}`
- **各目录磁盘占用（KB，`du -sk`）**：`{"av1": 18436, "ccAv1": 252, "common": 260, "third_party": 292, "Build": 273800, "build": 273800, "DerivedData": 55356}`（注：macOS 默认大小写不敏感卷上 `Build` 与 `build` 指向同一目录，数值相同非两份）

## 4. 当前未修编码器已知缺陷复现清单（诊断记录，returncode 汇总）

| 用例 | 类型 | 编码器 rc | 复现 | 观察到的现象 |
|---|---|---|---|---|
| non64_640x360 | crash | `-11 (SIGSEGV)` | 是 | - |
| non64_352x288 | crash | `-11 (SIGSEGV)` | 是 | - |
| non4_322x242 | crash | `-11 (SIGSEGV)` | 是 | - |
| omit_limit_12f_input | frame_count | `0` | 是 | IVF帧数=1/期望12, 流fps=30.0 |
| target_bitrate_only | bad_stream | `0` | 是 | IVF帧数=6, 解码帧数=0(dec rc=1), 流fps=30.0 |
| cq_level_0 | bad_stream | `0` | 是 | IVF帧数=4, 解码帧数=0(dec rc=1), 流fps=30.0 |
| fps60_ignored | fps | `0` | 是 | IVF帧数=3, 流fps=30.0 |
| cq_level_100_oob | crash | `-11 (SIGSEGV)` | 是 | - |
| missing_input_file | crash | `-11 (SIGSEGV)` | 是 | - |
| no_positional_input | crash | `-11 (SIGSEGV)` | 是 | - |
| width_zero_fpe | crash | `-8 (SIGFPE)` | 是 | - |
| short_o_equals_crash | crash | `-11 (SIGSEGV)` | 是 | - |

## 5. 复现命令

```bash
python3 tests/scripts/prepare_corpus.py
python3 tests/bench/bench.py --baseline-legacy --out build/baseline_report.json
```
