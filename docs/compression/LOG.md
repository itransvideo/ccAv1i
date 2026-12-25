# 压缩性能优化小步迭代记录（develop 分支）

评估口径：`tests/bench/compression_eval.py`，CQ 模式，30 帧/点（单 GOP），`cq-level = [10,25,40,55]`，5 个 384x256 测试序列（3 个 CI 确定性生成序列 + `input` + `BasketballPass1`）。
- `vs SELF`：相对未改前原版编码器二进制（每个改动先与自身基线比，同时全部通过 aomdec/dav1d 解码及自产重建逐字节一致检查）；BD-RATE 负值 = 省码率，BD-PSNR 正值 = 提画质。
- `vs REF`：相对阶段 0 锁定的纯净上游 `aomenc 3.6.0 --rt --cpu-used=8` 锚点。
- 起点（未改前）：vs SELF = 0 / 0；vs REF 平均 BD-PSNR = -2.453 dB，BD-RATE = +65.39%。

| 步骤 | Commit | 改动摘要 | vs SELF BD-PSNR (dB) | vs SELF BD-RATE (%) | vs REF BD-PSNR (dB) | vs REF BD-RATE (%) | 正确性门禁 |
|---|---|---|---:|---:|---:|---:|---|
| 1A | 6ced9cc | CQ 关键帧 q 平滑缩放替代原 `cc_get_intra_q_and_bounds` 强压（`q_kf = max(1, round(q_cq * 0.65))`） | +0.4793 | -5.273 | -2.4142 | +55.54 | 全部通过 |
| 1B | 见本条 commit | 真实 `skip`（`skip_txfm`）跳过：三平面量化全零时写 `skip=1`、跳过系数写码与帧间 vartx 写码，按解码器规则更新熵上下文与重建预测像素 | +0.5065 | -5.578 | -2.4012 | +55.27 | 全部通过 |
| 2A | 见本条 commit | 开启 CDF 自适应（`allow_update_cdf=1`、`disable_cdf_update=false`、`refresh_frame_context=BACKWARD`），分区搜索试编码加 `FRAME_CONTEXT` 快照防污染；参考上下文暂用 `PRIMARY_REF_NONE`（帧首默认 CDF、帧内自适应） | +1.5332 | -16.521 | -1.6729 | +39.19 | 全部通过 |
