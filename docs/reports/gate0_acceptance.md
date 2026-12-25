# 阶段 0 Gate 0 验收报告

验收日期：2026-12-25
分支 / 基线：`develop` 分支（从 `ccAV1i_main` 切出），基线 tag `legacy-baseline`（原提交 `29e93f6`）。
**本阶段未修改 `ccAv1i` 编码器 C 代码行为**；所有改动仅为测试/验证脚本、构建配置元数据卫生、许可证与文档。

## 四项用户确认决策

详见 `docs/DECISIONS.md`：

1. 独立路线 = 编码主流程自研 + 官方原版零修改 libaom 底层算子静态内核；
2. v1.0 范围 = 精简工具集（Main Profile 8-bit 4:2:0、宽高 ≥16 任意整数尺寸、方形分区与单参考起步，不做复合双向/10-bit/两遍/ARF）；
3. 分支与提交策略 = `legacy-baseline` tag + `develop` 分支逐阶段 commit，不碰 `ccAV1i_main`、不 push；
4. 执行节奏 = 先完成阶段 0 验收，经确认后再进阶段 1。

## Gate 0 五项标准逐条核对

### 1. 干净 shell 基线运行时长与负向测试 — PASS

- 干净环境（剔除所有 `CCAV1_*` 环境变量、stdin 关闭无交互）执行：
  `python3 tests/bench/bench.py --baseline-legacy --out build/baseline_report.json`
  实际墙钟耗时 **43.7s**（脚本内测量总编码/解码/统计耗时 `total_wall_s = 40.14s`），远低于 **900s（15 分钟）** 上限；返回码 **0**。
- 负向测试 1（`--release-enc` 指向不存在路径）：返回码非零，指定 `--out` JSON 和 `--markdown` 文件均**未生成**。
- 负向测试 2（`--debug-enc` 指向不存在路径）：返回码非零，输出文件均**未生成**。
- 负向测试 3（使用真实编码器但 `--cq-list 15 0`，让第 2 个 QP 点 `cq=0` 产出坏码流触发**中途失败**）：返回码非零，输出文件均**未生成**。
- 不指定自定义 `--markdown` 再跑负向失败测试：此前生成的 `docs/reports/baseline_v0.md` 与基线 JSON SHA256 保持不变（事务式写入，失败绝不覆盖已有好报告）。

### 2. 纯净参考编码器与解码器 — PASS

- `tools.lock.json` 中锁定的纯净 `aomenc` 版本输出为官方 **3.6.0**（由官方 CMake 从纯净 tag `v3.6.0` 编译 Release，`-O3 -DNDEBUG`），10 帧编码输出日志已断言**不含**本地魔改版特有的 `encode frame ... q=... factor=` 打印。
- 4 个锁定工具（`ref_aomenc`、`ref_aomdec`、`dav1d`、`ffmpeg`）的 SHA256 实测与 `tools.lock.json` 完全一致。
- 纯净参考 10 帧码流被以下解码器独立解码通过（返回码 0、精确 10 帧、字节数严格匹配）：`ref_aomdec`（libaom 3.6.0）、`dav1d` 1.5.1 CLI、ffmpeg `libdav1d`、ffmpeg `libaom`。
- **环境调整说明**：原计划文字里提到的 ffmpeg 原生 `av1` 解码器在本机实测是硬件包装器（Apple M1 无 AV1 硬件解码），对纯净参考 10 帧码流也失败（探测返回码 `178`，解出 `0` 帧）。已按实测把软件符合性解码器固定为上面 4 个独立通路，`ffmpeg -c:v av1` 保留为信息探测并写入报告（详见 `docs/DECISIONS.md`）。

### 3. git 卫生 — PASS

- `.gitignore` 已加入 git 跟踪（`git ls-files` 包含 `.gitignore`），修正了原先忽略 `*.txt`、忽略整个 `ccAv1i.xcodeproj/` 的规则。
- `git ls-files` 中不再包含任何 `xcuserdata` 文件（已 `git rm --cached` 从索引移除，磁盘文件保留）。
- 仓库根目录无 `1.txt`、`2.txt`、`.DS_Store`（已清理，后续由 `.gitignore` 忽略）。
- 共享 scheme `ccAv1i.xcodeproj/xcshareddata/xcschemes/ccAv1i.xcscheme` 已纳入跟踪（外部构建 `-scheme ccAv1i` 所需），其中无 `/Users/` 硬编码。

### 4. 许可证与版权头 — PASS

- `LICENSE` 和 `PATENTS` 位于仓库根，与纯净上游 `v3.6.0` 官方文件 `diff -q` 差异为空。
- 固定随机种子从 `av1/` 源文件中随机抽查 **20** 个 `.c/.h` 文件，文件头版权与许可声明（`Copyright` + `License`/`PATENTS`）保留率 **20/20 = 100%**。
- 新增 `THIRD_PARTY_NOTICES.md` 明确派生文件保留版权头红线。

### 5. 基线报告内容完整性 — PASS

报告文件：`docs/reports/baseline_v0.md` 和 `docs/reports/baseline_v0.json`（同内容也生成在 `build/baseline_report.json`）。包含：

- **384x256（20 帧/点，CQ `[15,25,35,45]`，GOP=100，fps=30，纯净 `aomenc 3.6.0 --rt --cpu-used=8` 锚点）**：
  - **Release**：平均编码速度 **12.258 fps**，峰值 RSS 见报告表（约 8 MB 量级）；PCHIP `BD-PSNR = -0.6051 dB`、`BD-RATE = +40.488%`（poly3 数据同列报告）；每个点自产重建 `ccav1_rec.yuv` 与 `aomdec` 解码结果逐字节一致。
  - **Debug**：平均编码速度 **2.837 fps**；PCHIP `BD-PSNR = -0.6895 dB`、`BD-RATE = +41.099%`；自产重建与 `aomdec` 逐字节一致。
  - 注：该 BD 是相对**纯净官方 3.6.0 `--rt --cpu-used=8`** 且 GOP 对齐锚点测得，与旧 README 对魔改 Debug `aomenc` 的口径不同，数值更严格可比。
- **二进制体积**：
  - Release universal 3,552,576 字节；arm64 单架构 strip 前 **1,766,720** 字节 -> strip 后 **1,257,744** 字节；
  - Debug 单架构 strip 前后体积同样记录在报告 `binary_sizes` 表。
- **规模数据**：自研 `ccAv1/` 12 个文件共 **6011** 行（非空非注释 **4756** 行）；`av1/` 目录约 18,436 KB（约 18 MB），`third_party` 约 292 KB，构建产物目录约 273,800 KB（注：macOS 大小写不敏感卷上 `Build` 与 `build` 为同一目录）。
- **12 个已知缺陷复现矩阵（12/12 全部复现）**：每个用例均记录命令、编码器精确 returncode（如 `-11 (SIGSEGV)`、`-8 (SIGFPE)`、`-4 (SIGILL)`）、IVF 实际帧数、解码器 rc 与流 fps：
  - 非 64/非 4 对齐尺寸（640x360、352x288、322x242）：`SIGSEGV (-11)`；
  - 缺省不传 `--limit`（12 帧输入只编 1 帧）：退出码 0 但 IVF 只有 1 帧；
  - 纯 `--target-bitrate` 和 `cq-level=0`：编码退出码 0 但解码器 `Corrupt frame` 解出 0 帧；
  - `--fps=60`：IVF timebase 仍为 30fps；
  - `--cq-level=100`、`--cq-level=-1`、`--limit=-1`（分别 SIGSEGV/SIGILL）、文件不存在/无位置参数（SIGSEGV）、`--width=0`（SIGFPE）、`-o=...`（SIGSEGV）。

## 已记录的考古与来源说明

- `docs/reports/legacy_libaom_patches.diff`：相对上游作者自有提交之前的父提交 `665d332a60fc6d348ebccf9891dea00be935ae37` 的**真实本地补丁全量 diff**（**40 个源文件**被修改，含之前漏算的 `bitwriter.h`、`enums.h` 等头文件，55,939 字节）。
- `docs/reports/legacy_modified_files.txt`：列明相对上游父提交（40）、相对本地 `../aom` 工作树（49）、相对官方 `v3.6.0` tag（185）三种口径差异原因（之前“34”只是编译 `.c` 子集口径）。
- 纯净上游参考因外网不可达按预置回退规则锁定官方 tag `v3.6.0` commit `3c65175b1972da4a1992c1dae2365b48d13f9a8d`，详见 `UPSTREAM.md`、`tests/bench/ref_aom.lock`。

## 可重复复核

提交到 `develop` 后运行：

```bash
python3 tests/scripts/check_gate0.py
```

输出 `GATE0_ALL_CHECKS_PASSED` 并以退出码 0 结束；机器可读结果写入 gitignored 的 `build/gate0_check_output.json`，复核脚本本身不会在仓库内留下未跟踪垃圾文件。
