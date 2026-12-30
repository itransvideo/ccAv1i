# 压缩性能优化小步迭代记录（develop 分支）

评估口径：`tests/bench/compression_eval.py`，CQ 模式，30 帧/点（单 GOP），`cq-level = [10,25,40,55]`，5 个 384x256 测试序列（3 个 CI 确定性生成序列 + `input` + `BasketballPass1`）。
- `vs SELF`：相对未改前原版编码器二进制（每个改动先与自身基线比，同时全部通过 aomdec/dav1d 解码及自产重建逐字节一致检查）；BD-RATE 负值 = 省码率，BD-PSNR 正值 = 提画质。
- `vs REF`：相对阶段 0 锁定的纯净上游 `aomenc 3.6.0 --rt --cpu-used=8` 锚点。
- 起点（未改前）：vs SELF = 0 / 0；vs REF 平均 BD-PSNR = -2.453 dB，BD-RATE = +65.39%。

| 步骤 | Commit | 改动摘要 | vs SELF BD-PSNR (dB) | vs SELF BD-RATE (%) | vs REF BD-PSNR (dB) | vs REF BD-RATE (%) | 正确性门禁 |
|---|---|---|---:|---:|---:|---:|---|
| 1A | 6ced9cc | CQ 关键帧 q 平滑缩放替代原 `cc_get_intra_q_and_bounds` 强压（`q_kf = max(1, round(q_cq * 0.65))`） | +0.4793 | -5.273 | -2.4142 | +55.54 | 全部通过 |
| 1B | 见本条 commit | 真实 `skip`（`skip_txfm`）跳过：三平面量化全零时写 `skip=1`、跳过系数写码与帧间 vartx 写码，按解码器规则更新熵上下文与重建预测像素 | +0.5065 | -5.578 | -2.4012 | +55.27 | 全部通过 |
| 2A | c512c6c | 开启 CDF 自适应（`allow_update_cdf=1`、`disable_cdf_update=false`、`refresh_frame_context=BACKWARD`），分区搜索试编码加 `FRAME_CONTEXT` 快照防污染；参考上下文暂用 `PRIMARY_REF_NONE`（帧首默认 CDF、帧内自适应） | +1.5332 | -16.521 | -1.6729 | +39.19 | 全部通过 |
| 2B | 见本条 commit | 开启跨帧 CDF 继承：按解码器 `get_primary_ref_frame_buf` 规则从 `remapped_ref_idx[primary_ref_frame]` 槽的 `frame_context` 加载初始 `fc`（关键帧/PRIMARY_NONE 重置默认），帧末对齐调用 `av1_reset_cdf_symbol_counters` 清零速率计数器后再存入刷新槽的 `frame_context`；`cc_refresh_reference_frames` 修复漏刷第 7 槽；`primary_ref_frame` 恢复按参考上下文选择 | +1.7320 | -18.928 | -1.4664 | +34.85 | 全部通过 |
| 3 | 见本条 commit | 关键帧帧内多模式：亮度/色度全模式与角度候选预筛（`av1_predict_intra_block` 与解码器同源，含 `angle_delta` 与 mode 相关 `tx_type`），短名单候选做完整三平面变换/量化/逆变换失真 + 临时 writer 精确比特数的 RDO 选择（AOM KF lambda）；`cc_write_coeffs_txb` 支持传入 `tx_type` 并按真实 `mbmi->mode` 写 intra_ext_tx 符号；写入 Y/UV `angle_delta` 符号（增量 vs 2B：+0.1375 dB / -1.484%） | +1.8523 | -20.050 | -1.2358 | +32.729 | 全部通过 |
| 4A | 见本条 commit | 帧间开启 1/8 像素 MV 精度：`allow_high_precision_mv = true`（帧头写对应标志位），`cc_av1_encode_mv` 传 `MV_SUBPEL_HIGH_PRECISION` 写 `hp` 比特，`findPredictMode` 亚像素细化增加 `step=1`（1/8 像素）步（增量 vs 3：+0.0864 dB / -2.308%） | +1.9628 | -22.064 | -1.1163 | +29.470 | 全部通过 |
| 4B | 见本条 commit | 帧间 MV 搜索范围由 ±16 像素扩至 ±64 像素（钳位到帧内有效像素位置防越界读），亚像素细化匹配准则由方差改为包含直流残差能量的 SSD（增量 vs 4A：+0.6905 dB / -4.982%） | +2.4970 | -25.911 | -0.1933 | +12.685 | 全部通过 |
| 4C | 见本条 commit | 亚像素 MV 搜索改用主流程同款真实插值预测器 `av1_make_inter_predictor` 的 SSD 代价（替代原双线性近似方差搜索），每步 8 邻域搜索并按 `cc_clamp_mv_ref` 钳位；曾尝试帧间多 `tx_type` RDO，因净收益为负已回退不纳入（增量 vs 4B：+0.2793 dB / -4.071%，5 序列全部正向） | +2.7812 | -28.852 | +0.0176 | +7.989 | 全部通过 |
| 5B | 见本条 commit | 帧间模式 RDO（NEWMV/NEARESTMV/NEARMV 与合法 `ref_mv_idx` 候选，比较三平面精确失真 + 完整语法/系数精确比特代价，`rdmult` 乘 0.6 权重因子）；直接调用标准 `av1_find_mv_refs`/`av1_find_best_ref_mvs` 计算 `ref_mv_count`/`weight`/`ref_mv` 栈与 `mode_ctx`，使 DRL 位数与上下文和解码器完全一致（修复自定义 `cc_get_ref_mode_ctx` 计数边界不一致导致的失步）。5A（全像素搜索计入 MV 比特惩罚，K=0.05/0.4/2.0）均负向，已回退（5B 增量 vs 4C：约 +0.28 dB / -8.0% 码率） | +3.3352 | -35.029 | -0.1134 | +7.041 | 全部通过 |
| 5C | 见本条 commit | 帧间块 intra 回退（`is_inter` 参与 RDO）：每块预筛最佳 Y/UV intra 模式（`angle_delta=0`）与 DC/DC 保底候选，用与帧间候选完全相同的统一评估器（三平面真实失真 + 完整块语法/系数比特）比较 RDO 代价，intra 候选代价乘 1.03 偏置抑制边缘误选；补齐 `cc_write_intra_prediction_modes_inter` 的 Y/UV `angle_delta` 写码，帧间 intra 分支用 `av1_predict_intra_block` 与 mode 相关 `tx_type`/`cc_write_selected_tx_size`，并抽出共享块头写码函数供 dummy 与正式写码复用（增量 vs 5B：+0.1378 dB / -3.319%，5 序列 PSNR 与码率全部同时改善） | +3.2908 | -37.279 | +0.4723 | -3.166 | 全部通过 |
| 6B | 见本条 commit | 修复全像素 MV 搜索轨迹局限（原模板偏移半径仅 ±2px，走不到大运动矢量）：改为多尺度金字塔菱形搜索（步长 32/16/8/4/2/1、8 邻域，起点含 0 与去重后的栈内前 4 个 MV，全程钳位有效帧内像素范围），亚像素真实预测精化不变（增量 vs 5C：+1.1762 dB / -9.566%，`ci_motion` 单序列增量 +3.017 dB / -23.24%） | +4.5952 | -42.503 | +1.2900 | -10.792 | 全部通过 |
| 6D | 见本条 commit | 帧间 RDO lambda 物理量纲校准（`rdmult` 系数由 `0.6` 降为 `0.06`，原系数导致比特惩罚约为物理 RD 斜率的 10 倍，促使模式 RDO 牺牲纹理/运动画质换比特），并新增主动 `skip_txfm=1` 候选 RDO（与正常残差编码同一评估器竞争，跳过残差时预测像素即重建、熵上下文清零）（增量 vs 6B：+0.5336 dB / -7.8526%） | +5.2033 | -46.014 | +1.7374 | -16.275 | 全部通过 |
| 6E | 见本条 commit | 分区 RD 代价修正：比特数由不可靠的 `ec.offs` 字节偏移差（漏乘8且忽略内部缓冲比特）改为精确 `od_ec_enc_tell` 比特差，失真由 L1 SAD 改为亮度 SSD，并使用与块 RDO 一致的校准 lambda（0.06 档）（增量 vs 6D：+0.2580 dB / -3.910%，其中纹理增量 +0.726 dB / -4.807%） | +5.4219 | -47.396 | +1.8087 | -18.497 | 全部通过 |
