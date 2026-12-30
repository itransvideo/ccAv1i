# ccAv1i 编码流程体检与四阶段问题修复总结

日期：2026-12-26
分支：`develop`（未 push；`ccAV1i_main` 保持不变）
修复前基线提交：`8dbcdb3`（压缩 6E）

## 1. 总体结论

此前在 CQ 模式、384x256（宽高均为 64 的整数倍）测试集上虽然稳定通过双解码器逐字节校验，但流程体检发现 CLI、内存与生命周期、Release 断言、边界尺寸、帧头/序列头标志一致性等方面存在多处隐患。本次按优先级分为 4 个阶段完成修复，每阶段均单独测试并提交。

修复完成后：

- **压缩算法行为与性能零回退**：标准 20 点压缩评估（5 序列 × CQ 10/25/40/55，30 帧单 GOP）全部通过 `ref_aomdec` / `dav1d` 解码与自产重建逐字节一致性门禁，累计指标与修复前完全一致（vs 未改前 SELF：BD-PSNR **+5.4219 dB**、BD-RATE **-47.40%**；vs 纯净 `aomenc` REF：BD-PSNR **+1.81 dB**、BD-RATE **-18.50%**）。
- **非 64 整数倍尺寸可正常编码**：支持 **8 像素倍数**的分辨率（含 CIF `352x288`、QCIF `176x144`、`1280x720`、`1920x1080`、`640x360`、`320x200`、`360x232` 等），双解码器与自产重建逐字节一致；非 8 倍数尺寸干净报错退出（rc=1），不再段错误。
- **新增持久化边界回归门禁**：`tests/scripts/regression_boundaries.py` 共 **16 项检查**，默认单进程串行运行，全部通过。

## 2. 各阶段提交与修复明细

### 阶段 1：CLI、文件输出、内存/栈与共享状态（commit `48c5d55`）

修复内容：

- **输入路径与参数位置解耦**：`main` 不再使用重排后 `argv[argc-1]` 当输入文件。`parse_global_config` 在原地压缩参数数组时显式记录首个非选项位置参数到 `global.inputfile`。实测把输入路径放在 `--width` 与 `--height` 之间也能正确识别。
- **文件打开与路径安全**：所有 `fopen` 均做空指针检查（二进制模式 `"rb"/"wb"`）；输入输出路径相同、缺少输入/输出参数、文件不存在时打印明确错误并以 `rc=1` 退出。`outputfile`、`temppath` 拷贝改为 `snprintf` / 长度受限拷贝；目录提取改用 `strrchr`。
- **默认参数与选项语义**：
  - `--limit` 缺省（0）表示编码全部完整输入帧，不再默认只编 1 帧。
  - `--fps` 支持整数或分数（如 `15`、`30000/1001`），并正确写入 `cfg.g_timebase`（IVF 头 `rate/scale`），`enc_handle->framerate` 同步更新；之前 IVF 头始终写死 `30/1`。
  - 新增 `--kf-interval`（及别名 `--kf-max-dist`）配置关键帧间隔，替代硬编码的 `counter % 100 == 0`。
  - `--target-bitrate`（CBR）未指定 `--cq-level` 时明确报错 `rc=1` 退出，不再默默落入错误的 `fix_q=0` 路径。默认未指定质量参数时使用缺省 CQ=32。
- **默认关闭非预期文件与控制台噪音**：
  - 默认不再写出 `ccav1_rec.yuv` 和 `enc_debug.txt`（此前每次都写到输出目录旁并逐块 `fflush`）。新增 `--recon <path>` 显式指定重建 YUV 输出、 `--debug` 显式开启 `enc_debug.txt` 调试日志。`enc_dec_debug` 在结束和出错路径都会正确 `fclose` 并置 `NULL`。
  - 去掉每帧 `printf("encode frame ...")` 与大量调试空 `printf("")`，正常编码 stdout 无输出。
  - 同步更新 `tests/bench/compression_eval.py` 与 `tests/bench/bench.py`，测试评估时显式传 `--recon=<point_dir>/ccav1_rec.yuv`，原有自产重建逐字节一致性校验能力保持不变。GUI 不依赖 `ccav1_rec.yuv`（已 grep 确认 GUI 自行解码 IVF）。
- **内存泄漏修复**：
  - 修复 `cc_encode_frame` 每帧 `malloc(sizeof(aom_writer))` 覆盖旧指针且不释放的逐帧泄漏：`cc_encode_init` 一次性分配 `ccAv1->w`，统一由释放函数回收。
  - 新增 `cc_encode_free()`，释放输入/参考/重建帧缓冲、`mi_grid_base` 各格及数组、系数缓冲池、`above_contexts`、`fc` / `default_frame_context`、`buffer_pool`、静态引用辅助缓冲等。初始 `ref_frame_map` 改用结构体内嵌 `init_ref_bufs` 存储，避免后续槽位指向池内缓冲产生 double-free 或初始块泄漏。
- **去除静态共享状态与大栈帧**：
  - `cc_compute_std_mv_refs` 中静态全局 `s_cm` / `s_cur_buf` 改为挂在编码器实例上（`ccAv1->std_refs_cm/std_refs_cur_buf`）并在结束时释放。
  - 范围编码底层 `entenc.c` 的 `*pEncoding_stage` 解引用改为空指针安全判断；`pEncoding_stage` 在 `cc_encode_frame` 内绑定当前实例成员，保证非 `main` 入口调用也安全。
  - 大体积 RDO 候选/pre-pass 数组（`qcoeff`/`dqcoeff` 等）集中到实例堆上的 `CCRdoScratch`（分时复用）统一分配；`main` 的 2MB `dst` 和帧头缓冲改堆分配（并扩大安全余量）；分区搜索递归函数内的 `mi_grid_base_mb[16][16]` 改为独立堆分配。
  - 验证：阶段 1 重构后同参数输出 IVF 与 `ccav1_rec.yuv` 和重构前基线**逐字节完全一致**。

### 阶段 2：Release 断言、质量/码率模式边界处理（commit `f8dba3b`）

修复内容：

- **Release 关闭 `assert` 崩溃**：`ccAv1i.xcodeproj/project.pbxproj` Release 目标配置加入 `GCC_PREPROCESSOR_DEFINITIONS = ($(inherited), NDEBUG=1)`。已用 `nm` 验证 Release 二进制中 `__assert_rtn` 符号数为 **0**（全工程 `assert` 均无副作用表达式）。此前嵌入 GUI 时内部断言失败会 `SIGABRT` 杀掉整个 App。
- **区分“未指定 `--cq-level`”与“显式 `cq-level=0`”**：新增 `cq_level_set` 标志。显式 `--cq-level` 超出 `[0,63]`（如 `-1`、`64`）时干净报错 `rc=1`，且不会留下半成品 IVF 文件。
- **无损 qindex 0 边界**：未实现无损编码路径，因此对所有帧的 `base_qindex`（含帧间帧）设最小值下限 `1`，`cc_encode_block` 内 `q_index` 同步下限 1。实测 `--cq-level=0` 现在能生成合法的高画质非无损码流（`qindex=1`），双解码器完整解码且重建逐字节一致。
- **CBR 明确拒绝**：CBR q 调节函数仍处于注释停用状态，在实现前 `--target-bitrate` 无 `--cq-level` 时明确报错 `rc=1` 退出，不再输出损坏码流。
- **尺寸基础校验**：输入宽高要求为偶数/正整数（后续在阶段 3 收紧为 8 像素倍数）；非偶数尺寸明确报错 `rc=1`。

### 阶段 3：非 64 整数倍边缘块支持与边界回归门禁（commit `9b97aa2`）

根因定位过程：

- 用 macOS 崩溃报告 `.ips` + 精确 PC 反汇编定位到两类崩溃：
  1. 分区试编码里 `for (j=0;j<16;...)` 的 `mi_grid_base` 快照/恢复循环假设每个 64x64 SB 都有完整 16x16 个 MI 格，在部分 SB 行/列读出分配数组外的 NULL 指针并向其写结构体。
  2. 对解码器 `has_rows/has_cols` 语义的误读：解码器定义为 `(mi_row + hbs) < mi_rows`（其中 `hbs` 为半块 MI 宽），只代表**上半块/左半块在界内**，不代表整块在界内。原代码让半界内的 64x64 块进入正方形块分区试编码和块编码，子块超出 `mi_height`，在 `cc_encode_block` 写 `current_qindex` 时解引用越界 NULL 指针。

修复方案（严格按 AV1 规范和解码器代码对齐）：

- **`mi_width`/`mi_height` 与解码器 `dec_set_mb_mi` 对齐**：采用 `ALIGN_POWER_OF_TWO(width/height, 3) >> MI_SIZE_LOG2`；`above_contexts` 分配按 `mi_width`；`cc_write_bitstream.c` 中所有 `mi_grid_base` 行步长统一改用 `mi_grid_base_stride`。
- **`cc_encode_SB` 边界规则**：
  - 递归入口若 `mi_row >= mi_height || mi_col >= mi_width` 直接返回（对应解码器 `decode_partition` 的早退分支，不读不写任何符号）。
  - 只有**整块完全在 `mi_rows/mi_cols` 内**（`mi_row + mi_size_wide(bsize) <= mi_height`，列同理）才允许选择 `PARTITION_NONE` 或做分区 RD 搜索；不完全在界内的节点一律选择 `PARTITION_SPLIT`（全 CDF 分支下 SPLIT 也是合法值，边界分支下 SPLIT 亦被允许）。
  - 由于支持尺寸统一为 **8 像素倍数**（MI 行列数为偶数），按 64→32→16→8 二分下去必然终止于完全落在帧内的 ≥8x8 正方形叶子块，不会产生触发 4:2:0 色度共享判定的 4x4 叶子块。非 8 倍数尺寸在参数校验阶段明确报错拒绝。
- **`cc_write_partition` 与解码器 `read_partition` 四分支逐一对应**：
  - `bsize < BLOCK_8X8` 不写符号；
  - `!has_rows && !has_cols` 隐式 `PARTITION_SPLIT`，不写任何比特；
  - `!has_rows && has_cols` 使用局部 `partition_gather_vert_alike` CDF 写符号（`SPLIT` 写 `1`）；
  - `has_rows && !has_cols` 使用局部 `partition_gather_horz_alike` CDF 写符号（`SPLIT` 写 `1`）；
  - `has_rows && has_cols` 走正常 `partition_cdf[ctx]`。局部栈上 CDF 不影响 `FRAME_CONTEXT` 持久 CDF，与解码器 `aom_read_cdf` 行为一致。
- **`cc_update_partition_context_part` 与解码器 `update_ext_partition_context` 对齐**：在 `decode_partition` 末尾更新上下文的时机上同步更新（包含 `bsize == BLOCK_8X8` 且 `PARTITION_SPLIT` 时 fallthrough 到 `update_partition_context` 的情形），原 `cc_updata_partition_context` 仅保留给试编码内部（试后整体回滚上下文）。
- **分区快照循环越界保护**：`cc_video_frame.c` 中全部 8 处 `mi_grid_base` 快照/恢复循环均增加有效 MI 行列范围和数组总长度判断。

验证：

- 标准 20 点门禁全过且压缩指标与修复前完全一致。
- 新增 `tests/scripts/regression_boundaries.py` **16/16 全部通过**（覆盖 `384x256`、`352x288`、`176x144`、`360x232`、`640x360`、`1280x720`、`1920x1080` 多档 CQ、自定义关键帧间隔跨 4 个关键帧、`cq-level=0`、非法参数/CBR/非 8 倍数干净拒绝且无残留 IVF、输入路径居中与默认 `--limit` 全帧、`--fps=15` IVF 头与 cwd 无多余文件）。
- 非 8 倍数尺寸（如 `360x236`）验证为 `rc=1` 干净退出并打印明确原因，无崩溃。

### 阶段 4：帧头/序列头标志与实际实现一致性（commit `0b8599e`）

修复内容：

- **`enable_warped_motion` / `allow_warped_motion`**：编码器并未实现扭曲运动预测，此前序列头设 `enable_warped_motion=1` 且 `allow_warped_motion=true`，并在非 intra 帧无条件写 `allow_warped_motion` 位（写码条件本身也不规范）。现设 `seq->enable_warped_motion = 0`、`features.allow_warped_motion = false`，帧头写位条件改为与解码器 `frame_might_allow_warped_motion` 完全一致的表达式（`!error_resilient_mode && !intra_only && seq_params.enable_warped_motion`）。`enable_warped_motion=0` 后两侧都不读/写该位，解码一致性不受影响。
- **`enable_masked_compound`**：设 `0`（编码器无掩码复合预测实现）。
- **运动补偿插值器来源统一**：`features.interp_filter` 显式设为 `EIGHTTAP_REGULAR`，运动补偿（预测、RDO 评估、亚像素 MV 搜索三处）不再硬编码 `{0}`，统一用 `av1_broadcast_interp_filter(ccAv1->features.interp_filter)` 生成，消除“帧头写一套、预测用硬编码另一套”的巧合耦合。默认值与原来数值相同，因此像素预测与压缩指标完全不变。

## 3. 测试与验证汇总

执行的标准验证（每阶段提交前均通过）：

1. 标准压缩回归（CQ 10/25/40/55，5 个 384x256 序列 30 帧）：
   - `python3 tests/bench/compression_eval.py --workers=2 --label <label> --encoder <bin> --out-json ...`
   - 结果：20/20 编码帧数精确，`ref_aomdec` 与 `dav1d` 均解出精确帧数，自产重建与两者逐字节一致。BD 指标各阶段稳定在 `vs SELF +5.4219 dB / -47.40%`、`vs REF +1.81 dB / -18.50%`。
2. 边界与 CLI 回归：
   - `python3 tests/scripts/regression_boundaries.py`（默认 `--workers=1` 单进程串行）
   - 结果：阶段 3 和阶段 4 均为 **16 passed, 0 failed**。

复跑命令（仓库根目录执行）：

```bash
python3 tests/scripts/build_ext.py --config Release
python3 tests/bench/compression_eval.py --label verify --encoder /Users/wangkai/Documents/work/Project_ccAv1/ref_upstream/iter_build/sym/Release/ccAv1i --workers=2 --out-json /tmp/verify_eval.json
python3 tests/scripts/regression_boundaries.py --workers=1
```

## 4. 过程中遇到的问题与经验教训

- **增量编译目录 `.o` 混链假象**：阶段 3 中途在 `iter_build` 增量编译后曾出现 1 个点段错误和指标变动，而全新外部目录全量重编同一源码后 20/20 通过且指标与 6E 完全一致（此前并行 Edit 与编译/中断试编译造成 `iter_build` 内新旧 `.o` 不一致）。已清空 `iter_build/obj` 和 `sym` 做干净重建并复测通过。教训：绝不在同一源码文件并行 Edit 与编译，怀疑对象不一致时清外部 `obj/sym` 全量重编，不凭增量产物下结论。
- **ASan 内存扫描导致机器死机（重要）**：为追阶段 3 内存问题曾构建外部 AddressSanitizer 版本并行跑多分辨率编码。ASan 影子内存与 quarantine 叠加多进程并发 RDO 编码造成内存压力激增，导致宿主机两次卡死。已按用户指示**彻底删除所有 ASan 二进制、构建目录、脚本和日志，杀净相关进程**，并承诺不再在本机运行 ASan。后续如再需查内存问题，改用系统静态分析、Xcode Analyzer 或单进程小样本非 ASan 校验手段，不引入高内存放大工具。所有新增测试默认降低并发（边界回归默认 `--workers=1`）。ASan 二进制链接参数 `GCC_ENABLE_ADDRESS_SANITIZER=YES` 对本工程无效（需 `OTHER_CFLAGS/OTHER_LDFLAGS` 显式传 `-fsanitize=address`）这一点也不再用于本机测试。

## 5. 当前仍保留的边界与后续建议（非本次 4 阶段正确性缺陷）

以下是明确的产品范围边界或后续压缩/速度路线项，当前行为均为安全/受控而非崩溃或坏流：

- **尺寸限制**：支持宽高均为 **8 像素倍数**的分辨率；非 8 倍数尺寸会明确报错退出。若后续需支持任意偶数宽度/高度（非 8 倍数会产生 4x4 或特殊部分色度块），需补齐 4:2:0 色度 `is_chroma_ref` 条件分支与边界部分块 tx 循环逻辑。
- **CBR 未实现**：`--target-bitrate`（不带 `--cq-level`）会明确报错退出，不输出码流。后续实现 CBR 需恢复并校准码控 q 选择、比特预算反馈和缓冲区模型。
- **无损模式未实现**：`--cq-level=0` 目前映射为 `qindex=1` 的准无损高质量非无损编码（避免 `qindex=0` 的无损语法与系数路径）。真正的 `lossless=1` 无损编码需要单独实现无损残差与变换路径。
- **编码速度**：速度优化按用户要求暂缓。当前分区试编码内部嵌套完整块级 RDO，计算量很大（这是编码耗时高的主要原因）；大栈数组虽已移堆，但多层嵌套 RDO 重复计算仍存在，后续速度阶段建议做分区候选剪枝、RDO 结果缓存复用、快速早停以及 SIMD/多线程（需先消除剩余全局指针如 `pEncoding_stage` 的多线程竞态）。
- **压缩工具扩展**：多参考帧（GOLDEN/ALTREF 单参考）、B 帧/双向复合预测、矩形分区（HORZ/VERT）、CDEF、滤波帧内等仍未开启；这是继续追赶默认 medium x264/x265 的主要压缩性能方向。
