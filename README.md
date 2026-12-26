# ccAv1i（分支开发状态说明）

本仓库当前位于 `develop` 分支，正在进行产品化改造。改造前基线已打 tag **`legacy-baseline`**（对应提交 `29e93f6`，原分支 `ccAV1i_main` 未改动）。

## 当前阶段：阶段 0（基线冻结与工程地基）

本阶段只做构建/测试/验证与合规地基，**尚未修改编码器 C 代码行为**：

- `tests/scripts/prepare_corpus.py`：生成确定性的 CI 测试语料（含奇数/非 64 对齐尺寸）并生成/校验 `tests/bench/corpus_manifest.json`（含真实 SHA256 与精确 I420 帧字节数校验），也支持在联网环境下载外测序列并写入真实 SHA256。
- `tests/bench/anchors.json`：冻结的参考编码锚点参数模板（对齐帧率、GOP、帧数）。
- `tests/bench/bench.py`：基线基准与验证脚本（独立临时目录、检查返回码与解码帧数、ffmpeg PSNR、PCHIP BD-RATE/BD-PSNR、RSS/体积/行数统计、已知崩溃/坏流复现矩阵）。无任何 `input()`/`ffplay` 交互，不写 `1.txt`/`2.txt` 到当前目录。
- `tests/bench/ref_aom.lock` / `tools.lock.json`：锁定的纯净上游 commit SHA 与工具二进制路径/SHA256（不再使用本地被魔改过的 `../aom` Debug `aomenc` 做参考）。

运行基线测量（示例，约数分钟内完成）：

```bash
python3 tests/bench/bench.py --baseline-legacy --out build/baseline_report.json
```

验证 Gate 0 负向测试（传入不存在的编码器路径，应非零退出且不生成伪造报告）：

```bash
python3 tests/bench/bench.py --baseline-legacy --release-enc /nonexistent/ccAv1i --out /tmp/should_not_exist.json --markdown /tmp/should_not_exist.md
```

已提交到 `develop` 的基线报告与 Gate 0 验收结果：

- `docs/reports/baseline_v0.md` / `baseline_v0.json`：Release / Debug 速度、RSS、BD 数据、strip 前后单架构体积、代码行数及 12 个已知 bug 的 returncode 复现汇总。
- `docs/reports/gate0_acceptance.md`：Gate 0 五项验收标准逐条核对与环境调整说明。
- 一键复核 Gate 0（在已提交状态运行）：`python3 tests/scripts/check_gate0.py`

## 合规与上游

见 `LICENSE`、`PATENTS`、`THIRD_PARTY_NOTICES.md` 与 `UPSTREAM.md`。

历史旧说明保存在 `readme.txt`（内容已标记为历史参考，部分描述已过时，以本文件与 `docs/reports/baseline_v0.md` 为准）。

## 压缩性能小步迭代工具（当前阶段）

- `tests/scripts/build_ext.py`：增量外部 Xcode 编译（产物在外部目录，不碰仓库内构建目录）。
- `tests/bench/compression_eval.py`：固定 CQ 压缩性能对比评估（多解码器一致性与自产重建一致性铁律 + 相对未改前自身二进制和参考 aomenc 的 BD-PSNR/BD-RATE），基线结果缓存加速迭代。结果归档在 `docs/compression/`。

## 当前编码模式与回归/码控验收工具（develop 最新）

编码器当前 CLI 要点：

- 位置参数为输入 YUV420p 文件，`-o`/`--output` 指定输出 IVF；宽高支持 **8 的倍数**（含非 64 对齐尺寸与单 SB 尺寸如 `64x64`、`128x64`），非 8 倍数干净报错退出。
- `--limit` 缺省或设为 0 时编码全部输入帧；`--fps` 支持整数、小数（如 `29.97`）与分数（如 `30000/1001`）；`--kf-interval` 指定关键帧间隔。
- 码控二选一：`--cq-level=0..63`（0 为非无损最高质量档，内部 qindex 下限为 1），或单遍 CBR `--target-bitrate=<kbps>`（不带 `--cq-level`；两者同时传入或 `--target-bitrate=0` 会在创建输出文件前干净报错退出）。CBR 采用基于实测锚点的对数速率模型前馈反演 + 累计预算反馈；建议验收窗口 ≥30 帧，前 1~2 帧为初值收敛期。
- 默认不写自产重建文件；传 `--recon=<路径>` 时输出编码器自产重建 YUV（应与 `aomdec`/`dav1d` 解码结果逐字节一致）。

推荐外部构建与验收命令（Apple Silicon 原生 arm64 构建，外部目录产物，不污染仓库）：

```bash
python3 tests/scripts/build_ext.py --config Release
python3 tests/scripts/regression_boundaries.py --workers=1
python3 tests/bench/cbr_eval.py --workers=2
```

- `build_ext.py`：增量外部 Xcode 编译，按源码最大 mtime 校验二进制新鲜度，禁用自动包解析并强制 `arch -arm64` 原生构建。
- `regression_boundaries.py`：覆盖标准/非 64 对齐/单 SB 窄边界尺寸、自定义 KF 间隔、`cq-level=0`、CBR 正反例、非法尺寸/参数负例与 CLI 位置参数/缺省全帧行为。
- `tests/bench/cbr_eval.py`：5 条 384x256 序列 × 3 档目标码率的 CBR 验收，检查双解码器帧数与自产 recon 一致性、ffmpeg 逐帧 PSNR 与码率偏差（默认门限 `|误差| ≤ 10%`），支持 `--fps`、`--kf-interval`、`--max-err-pct` 参数化复测。
