# 产品化开发已确认决策记录

日期：2026-12-25

由用户在启动阶段 0 前确认（对应工作区计划文档《ccAv1i_产品化开发计划》§1.1、§1.2、§14）：

1. **独立技术路线**：采用 **“编码主流程自研 + 原版零修改 libaom 底层算子静态内核”**。
   - 自研范围：帧/参考缓冲管理、模式与运动搜索决策、RDO、码率控制、AV1 语法写码层、公开 C API 与 CLI。
   - 静态复用范围：变换、量化、插值滤波、SAD/方差、熵编码器等底层算子，来自官方原版、源码零修改、由上游自身 CMake 配置构建的 libaom；静态链接按对象抽取、隐藏符号，不导出 `av1_*`/`aom_*` 内部符号。
   - 运行时不依赖系统 libaom 动态库，也不调用外部编码器进程。
2. **v1.0 功能范围（精简工具集）**：
   - Main Profile 8-bit 4:2:0；宽高 ≥ 16 的任意整数尺寸（含奇数和任意非 64 对齐）；
   - 方形分区起步、单参考为主（可选前向多参考）；
   - 明确不在 v1.0 做：复合双向预测（compound）、10-bit、两遍编码、ALTREF/ARF B 帧金字塔、`<16` 极小尺寸。
3. **仓库与分支/提交权限**：
   - 在 `ccAv1i` 打基线 tag `legacy-baseline`（指向原提交 `29e93f6`），新建并切换到 `develop` 分支；
   - 所有阶段 0 及后续改造都在 `develop` 分支逐阶段 commit；**不修改/强推原分支 `ccAV1i_main`，不执行 push**。
4. **执行节奏**：
   - 先完整完成阶段 0 并跑完 Gate 0 验收汇报，经用户确认后再进入阶段 1。

## 阶段 0 环境限制下的两项已核实调整（按计划在回退规则内执行并记录）

- **纯净上游锁定 commit 回退为官方 tag `v3.6.0`**：
  - 原快照标注的中间提交 `62e512207` 不在本地 git 对象库中；向 `https://aomedia.googlesource.com/aom` 与 GitHub 执行 `git ls-remote` 均 20 秒超时（本机网络无法连接外网仓库）。
  - 按开发计划 §1.1 预先写明的回退规则，选最近的官方 tag `v3.6.0`，锁定 commit `3c65175b1972da4a1992c1dae2365b48d13f9a8d`（annotated tag object `b5fcaffbfd423cf49854805e5a6716e0c75e0c60`）。
  - 通过 `git clone --no-local` 从本地 git 对象库克隆到仓库外独立目录（`<workspace>/ref_upstream/aom`）并切到该精确 SHA；官方 CMake 构建 Release 参考 `aomenc`（版本输出 3.6.0，无自定义打印）。从未使用或修改 `../aom` 工作树。
- **软件解码器组合调整（替代本机不可用硬件包装器 `ffmpeg -c:v av1`）**：
  - 实测本机（Apple M1，无 AV1 硬件解码）Homebrew ffmpeg 7.1.1 和 anaconda ffmpeg 4.4.1 中的 `av1` 解码器均为硬件加速包装器，对纯净官方 `aomenc` 生成的标准码流也报 `Your platform doesn't support hardware accelerated AV1 decoding` 并解出 0 帧。
  - 因此 Gate 0 要求的“独立解码器验证”固定使用：**纯净构建的 `ref_aomdec`（libaom 3.6.0）+ 独立 VideoLAN `dav1d` CLI（1.5.1）+ ffmpeg 的 `libdav1d` / `libaom` 解码通路**。`ffmpeg -c:v av1` 仍保留在测试里作为信息探测并记录结果，但不作为软件符合性判据。
