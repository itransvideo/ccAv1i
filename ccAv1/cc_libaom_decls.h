#ifndef CC_LIBAOM_DECLS_H_
#define CC_LIBAOM_DECLS_H_

#include "cc_video_enc.h"
#include "av1/common/common_data.h"
#include "av1/common/convolve.h"
#include "av1/common/reconinter.h"

extern const int16_t ac_qlookup_QTX[QINDEX_RANGE];
void aom_var_filter_block2d_bil_first_pass_c(const uint8_t *a, uint16_t *b, unsigned int src_pixels_per_line, unsigned int pixel_step, unsigned int output_height, unsigned int output_width, const uint8_t *filter);
void aom_var_filter_block2d_bil_second_pass_c(const uint16_t *a, uint8_t *b, unsigned int src_pixels_per_line, unsigned int pixel_step, unsigned int output_height, unsigned int output_width, const uint8_t *filter);
void av1_count_colors(const uint8_t *src, int stride, int rows, int cols, int *val_count, int *num_colors);
int16_t av1_dc_quant_QTX(int qindex, int delta, aom_bit_depth_t bit_depth);
int av1_fast_palette_color_index_context( const uint8_t *color_map, int stride, int r, int c, int *color_idx) ;
void av1_fwd_txfm(const int16_t *src_diff, tran_low_t *coeff, int diff_stride, TxfmParam *txfm_param);
int av1_get_palette_delta_bits_v(const PALETTE_MODE_INFO *const pmi, int bit_depth, int *zero_count, int *min_bits);
int av1_get_pred_context_switchable_interp(const MACROBLOCKD *xd, int dir);
void av1_get_ref_frames(RefFrameMapPair ref_frame_map_pairs[REF_FRAMES], int cur_frame_disp, int remapped_ref_idx[REF_FRAMES]);
uint8_t av1_get_txb_entropy_context(const tran_low_t *qcoeff, const SCAN_ORDER *scan_order, int eob);
int av1_index_color_cache(const uint16_t *color_cache, int n_cache, const uint16_t *colors, int n_colors, uint8_t *cache_color_found, int *out_cache_colors);
size_t av1_obu_memmove(size_t obu_header_size, size_t obu_payload_size,uint8_t *data);
extern const BLOCK_SIZE av1_ss_size_lookup[BLOCK_SIZES_ALL][2][2];
void build_intra_predictors( const uint8_t *ref, int ref_stride, uint8_t *dst, int dst_stride, PREDICTION_MODE mode, int p_angle, FILTER_INTRA_MODE filter_intra_mode, TX_SIZE tx_size, int disable_edge_filter, int n_top_px, int n_topright_px, int n_left_px, int n_bottomleft_px, int intra_edge_filter_type);
extern FILE *debugData;
extern FILE *debugData_colormap;
extern const nmv_context default_nmv_context;
void delta_encode_palette_colors(const int *colors, int num, int bit_depth, int min_val, aom_writer *w);
void enc_calc_subpel_params(const MV *const src_mv, InterPredParams *const inter_pred_params, uint8_t **pre, SubpelParams *subpel_params, int *src_stride);
extern FILE *enc_dec_debug;
void encode_mv_component(aom_writer *w, int comp, nmv_component *mvcomp, MvSubpelPrecision precision);
BLOCK_SIZE getBsize(int block_size);
int get_q_ctx(int q);
int get_refresh_idx(RefFrameMapPair ref_frame_map_pairs[REF_FRAMES], int update_arf, int cur_frame_disp);
extern const uint32_t horz_filter_length_chroma[TX_SIZES_ALL][TX_SIZES_ALL];
extern const uint32_t horz_filter_length_luma[TX_SIZES_ALL][TX_SIZES_ALL];
void init_intra_predictors_internal(void);
int intra_palette_prediction(ccAv1_s *ccAv1,int block_x,int block_y,int block_size,int plane, unsigned char *dst,int dst_stride);
extern int kf_high_motion_minq_8[QINDEX_RANGE];
extern int kf_low_motion_minq_8[QINDEX_RANGE];
extern const int mode_lf_lut[];
void pack_map_tokens(aom_writer *w, const TokenExtra **tp, int n, int num, MapCdf map_pb_cdf);
void palette_add_to_cache(uint16_t *cache, int *n, uint16_t val);
extern AV1_QUANT_FACADE quant_func_list[AV1_XFORM_QUANT_TYPES];
extern int quantizer_to_qindex[];
unsigned int sad(const uint8_t *a, int a_stride, const uint8_t *b, int b_stride, int width, int height);
extern const SEG_LVL_FEATURES seg_lvl_lf_lut[MAX_MB_PLANE][2];
void set_default_lf_deltas(struct loopfilter *lf);
int unscaled_value(int val, const struct scale_factors *sf) ;
void update_sharpness(loop_filter_info_n *lfi, int sharpness_lvl);
void variance(const uint8_t *a, int a_stride, const uint8_t *b, int b_stride, int w, int h, uint32_t *sse, int *sum);
extern const uint32_t vert_filter_length_chroma[TX_SIZES_ALL][TX_SIZES_ALL];
extern const uint32_t vert_filter_length_luma[TX_SIZES_ALL][TX_SIZES_ALL];
void write_frame_interp_filter(InterpFilter filter, struct aom_write_bit_buffer *wb) ;
void write_golomb(aom_writer *w, int level);
void write_intra_uv_mode(FRAME_CONTEXT *frame_ctx, UV_PREDICTION_MODE uv_mode, PREDICTION_MODE y_mode, CFL_ALLOWED_TYPE cfl_allowed, aom_writer *w);
void write_intra_y_mode_kf(FRAME_CONTEXT *frame_ctx, const MB_MODE_INFO *mi, const MB_MODE_INFO *above_mi, const MB_MODE_INFO *left_mi, PREDICTION_MODE mode, aom_writer *w);

#endif
