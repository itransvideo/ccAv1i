//
//  cc_write_bitstream.c
//  aom
//
//  Created by wang kai on 2023/1/23.
//

#include "cc_write_bitstream.h"
#include "cc_video_enc.h"
#include "av1/encoder/encodetxb.h"
#include "av1/common/reconintra.h"
#include "av1/common/av1_common_int.h"

#if DUMP_BITSTREAM
extern FILE *dumpBitstream;
extern int counter1;
#endif

extern  void write_intra_y_mode_kf(FRAME_CONTEXT *frame_ctx,
                                             const MB_MODE_INFO *mi,
                                             const MB_MODE_INFO *above_mi,
                                             const MB_MODE_INFO *left_mi,
                                             PREDICTION_MODE mode,
                                             aom_writer *w);
extern  void write_intra_uv_mode(FRAME_CONTEXT *frame_ctx,
                                 UV_PREDICTION_MODE uv_mode,
                                 PREDICTION_MODE y_mode,
                                 CFL_ALLOWED_TYPE cfl_allowed,
                                 aom_writer *w);

extern  void write_golomb(aom_writer *w, int level);
extern void palette_add_to_cache(uint16_t *cache, int *n, uint16_t val);
extern int av1_index_color_cache(const uint16_t *color_cache, int n_cache,
                                 const uint16_t *colors, int n_colors,
                                 uint8_t *cache_color_found, int *out_cache_colors);
extern void delta_encode_palette_colors(const int *colors, int num,
                                        int bit_depth, int min_val,
                                        aom_writer *w);
extern int av1_get_palette_delta_bits_v(const PALETTE_MODE_INFO *const pmi,
                                        int bit_depth, int *zero_count,
                                        int *min_bits);

static INLINE int cc_get_palette_bsize_ctx(BLOCK_SIZE bsize) {
  assert(bsize < BLOCK_SIZES_ALL);
  return num_pels_log2_lookup[bsize] - num_pels_log2_lookup[BLOCK_8X8];
}

static int cc_partition_plane_context(const ccAv1_s *ccAv1, int mi_row,
                                          int mi_col, BLOCK_SIZE bsize) {
  const PARTITION_CONTEXT *above_ctx = ccAv1->above_contexts.partition[0] + mi_col;
  const PARTITION_CONTEXT *left_ctx =
    ccAv1->left_partition_context + (mi_row & MAX_MIB_MASK);
  // Minimum partition point is 8x8. Offset the bsl accordingly.
  const int bsl = mi_size_wide_log2[bsize] - mi_size_wide_log2[BLOCK_8X8];
  int above = (*above_ctx >> bsl) & 1, left = (*left_ctx >> bsl) & 1;

  assert(mi_size_wide_log2[bsize] == mi_size_high_log2[bsize]);
  assert(bsl >= 0);

  return (left * 2 + above) + bsl * PARTITION_PLOFFSET;
}
void cc_update_partition_context_part(ccAv1_s *ccAv1, int mi_row, int mi_col,
                                      BLOCK_SIZE bsize, PARTITION_TYPE partition) {
    if (bsize < BLOCK_8X8) return;
    if (mi_row >= ccAv1->mi_height || mi_col >= ccAv1->mi_width) return;
    BLOCK_SIZE subsize;
    if (partition == PARTITION_NONE) {
        subsize = bsize;
    } else if (partition == PARTITION_SPLIT) {
        if (bsize != BLOCK_8X8) return;
        subsize = get_partition_subsize(bsize, PARTITION_SPLIT);
    } else {
        return;
    }
    PARTITION_CONTEXT *above_ctx = ccAv1->above_contexts.partition[0] + mi_col;
    PARTITION_CONTEXT *left_ctx = ccAv1->left_partition_context + (mi_row & MAX_MIB_MASK);
    const int bw = mi_size_wide[bsize];
    const int bh = mi_size_high[bsize];
    for (int i = 0; i < bw; ++i) above_ctx[i] = (PARTITION_CONTEXT)partition_context_lookup[subsize].above;
    for (int i = 0; i < bh; ++i) left_ctx[i] = (PARTITION_CONTEXT)partition_context_lookup[subsize].left;
}

int cc_updata_partition_context(const ccAv1_s *ccAv1, int mi_row,
                                          int mi_col, BLOCK_SIZE bsize) {
  const PARTITION_CONTEXT *above_ctx = ccAv1->above_contexts.partition[0] + mi_col;
  const PARTITION_CONTEXT *left_ctx =
    ccAv1->left_partition_context + (mi_row & MAX_MIB_MASK);

    BLOCK_SIZE subsize = get_partition_subsize(bsize, PARTITION_NONE);
    const int bw = mi_size_wide[bsize];
    const int bh = mi_size_high[bsize];
    for (int i = 0; i < bw; ++i) ((PARTITION_CONTEXT *)above_ctx)[i] = (PARTITION_CONTEXT)partition_context_lookup[subsize].above;
    for (int i = 0; i < bh; ++i) ((PARTITION_CONTEXT *)left_ctx)[i] = (PARTITION_CONTEXT)partition_context_lookup[subsize].left;
    
    return 0;
}

int cc_get_skip_txfm_context(const ccAv1_s *ccAv1,int block_x,
                                           int block_y)
{
  int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
   MB_MODE_INFO * above_mi = NULL;
   MB_MODE_INFO * left_mi = NULL;

    if((block_x>>2)>0) left_mi = ccAv1->mi_grid_base[p4x4-1];
    if((block_y>>2)>0) above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];

  const int above_skip_txfm = above_mi ? above_mi->skip_txfm : 0;
  const int left_skip_txfm = left_mi ? left_mi->skip_txfm : 0;
  return above_skip_txfm + left_skip_txfm;
}
void cc_write_coeffs_txb(ccAv1_s *ccAv1, int blk_row, int blk_col, int plane,
                          int block, TX_SIZE tx_size, TX_TYPE tx_type) {
    int p4x4=((blk_col)>>2)+((blk_row)>>2)*ccAv1->mi_grid_base_stride;
  int sbcounter =ccAv1->pccAv1_SB->sb_y*ccAv1->SB_width+ccAv1->pccAv1_SB->sb_x;
  const CB_COEFF_BUFFER *cb_coef_buff = &(ccAv1->coeff_buffer_base[sbcounter]);
  const PLANE_TYPE plane_type = get_plane_type(plane);
  const int txb_offset = ccAv1->pccAv1_SB->pixel_offset[plane];
  const uint16_t *eob_txb = cb_coef_buff->eobs[plane] + (txb_offset/16);
  const uint16_t eob = eob_txb[block];
  const uint8_t *entropy_ctx = cb_coef_buff->entropy_ctx[plane] + (txb_offset/16);
  const int txb_skip_ctx = entropy_ctx[block] & TXB_SKIP_CTX_MASK;
  const TX_SIZE txs_ctx = get_txsize_entropy_ctx(tx_size);
  FRAME_CONTEXT *ec_ctx = ccAv1->tile_ctx;
    int is_inter = (ccAv1->mi_grid_base[p4x4]->ref_frame[0]>INTRA_FRAME);
    const TX_SIZE square_tx_size = txsize_sqr_map[tx_size];
    const bool reduced_tx_set = ccAv1->features.reduced_tx_set_used;
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(
        tx_size, is_inter, reduced_tx_set);
    const int eset =
        get_ext_tx_set(tx_size, is_inter, reduced_tx_set);
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
#if DUMP_BITSTREAM
    if(0)
    {
        fprintf(dumpBitstream,"txs_ctx %d, txb_skip_ctx %d eob %d\n",txs_ctx,txb_skip_ctx,eob);
        fflush(dumpBitstream);
    }
#endif
    
  aom_write_symbol(ccAv1->w, eob == 0, ec_ctx->txb_skip_cdf[txs_ctx][txb_skip_ctx], 2);
  if (eob == 0) return;

  // Only y plane's tx_type is transmitted
  if (plane == 0) {
      if (get_ext_tx_types(tx_size, is_inter, reduced_tx_set) > 1)
      {
          if(is_inter)
          {
              aom_write_symbol(
                               ccAv1->w, av1_ext_tx_ind[tx_set_type][tx_type],
                  ec_ctx->inter_ext_tx_cdf[eset][square_tx_size],
                  av1_num_ext_tx_set[tx_set_type]);

          }
          else{
              PREDICTION_MODE intra_dir;
              if (mbmi->filter_intra_mode_info.use_filter_intra)
                intra_dir =
                    fimode_to_intradir[mbmi->filter_intra_mode_info.filter_intra_mode];
              else
                  intra_dir =mbmi->mode;
          aom_write_symbol(
                           ccAv1->w, av1_ext_tx_ind[tx_set_type][tx_type],
              ec_ctx->intra_ext_tx_cdf[eset][square_tx_size][intra_dir],
              av1_num_ext_tx_set[tx_set_type]);
          }
      }

  }

  int eob_extra;
  const int eob_pt = av1_get_eob_pos_token(eob, &eob_extra);
  const int eob_multi_size = txsize_log2_minus4[tx_size];
  const TX_CLASS tx_class = tx_type_to_class[tx_type];
  const int eob_multi_ctx = (tx_class == TX_CLASS_2D) ? 0 : 1;
  switch (eob_multi_size) {
    case 0:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf16[plane_type][eob_multi_ctx], 5);
      break;
    case 1:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf32[plane_type][eob_multi_ctx], 6);
      break;
    case 2:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf64[plane_type][eob_multi_ctx], 7);
      break;
    case 3:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf128[plane_type][eob_multi_ctx], 8);
      break;
    case 4:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf256[plane_type][eob_multi_ctx], 9);
      break;
    case 5:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf512[plane_type][eob_multi_ctx], 10);
      break;
    default:
      aom_write_symbol(ccAv1->w, eob_pt - 1,
                       ec_ctx->eob_flag_cdf1024[plane_type][eob_multi_ctx], 11);
      break;
  }

  const int eob_offset_bits = av1_eob_offset_bits[eob_pt];
  if (eob_offset_bits > 0) {
    const int eob_ctx = eob_pt - 3;
    int eob_shift = eob_offset_bits - 1;
    int bit = (eob_extra & (1 << eob_shift)) ? 1 : 0;
    aom_write_symbol(ccAv1->w, bit,
                     ec_ctx->eob_extra_cdf[txs_ctx][plane_type][eob_ctx], 2);
    for (int i = 1; i < eob_offset_bits; i++) {
      eob_shift = eob_offset_bits - 1 - i;
      bit = (eob_extra & (1 << eob_shift)) ? 1 : 0;
      aom_write_bit(ccAv1->w, bit);
    }
  }

  const int width = get_txb_wide(tx_size);
  const int height = get_txb_high(tx_size);
  uint8_t levels_buf[TX_PAD_2D];
  uint8_t *const levels = set_levels(levels_buf, width);
  const tran_low_t *tcoeff_txb =
      cb_coef_buff->tcoeff[plane] + txb_offset;
  const tran_low_t *tcoeff = tcoeff_txb + BLOCK_OFFSET(block);
  av1_txb_init_levels(tcoeff, width, height, levels);
  const SCAN_ORDER *const scan_order = get_scan(tx_size, tx_type);
  const int16_t *const scan = scan_order->scan;
  DECLARE_ALIGNED(16, int8_t, coeff_contexts[MAX_TX_SQUARE]);
  av1_get_nz_map_contexts(levels, scan, eob, tx_size, tx_class, coeff_contexts);

  const int bwl = get_txb_bhl(tx_size);
  for (int c = eob - 1; c >= 0; --c) {
    const int pos = scan[c];
    const int coeff_ctx = coeff_contexts[pos];
    const tran_low_t v = tcoeff[pos];
    const tran_low_t level = abs(v);

    if (c == eob - 1) {
      aom_write_symbol(
                       ccAv1->w, AOMMIN(level, 3) - 1,
          ec_ctx->coeff_base_eob_cdf[txs_ctx][plane_type][coeff_ctx], 3);
    } else {
      aom_write_symbol(ccAv1->w, AOMMIN(level, 3),
                       ec_ctx->coeff_base_cdf[txs_ctx][plane_type][coeff_ctx],
                       4);
    }
    if (level > NUM_BASE_LEVELS) {
      // level is above 1.
      const int base_range = level - 1 - NUM_BASE_LEVELS;
      const int br_ctx = get_br_ctx(levels, pos, bwl, tx_class);
      aom_cdf_prob *cdf =
          ec_ctx->coeff_br_cdf[AOMMIN(txs_ctx, TX_32X32)][plane_type][br_ctx];
      for (int idx = 0; idx < COEFF_BASE_RANGE; idx += BR_CDF_SIZE - 1) {
        const int k = AOMMIN(base_range - idx, BR_CDF_SIZE - 1);
        aom_write_symbol(ccAv1->w, k, cdf, BR_CDF_SIZE);
        if (k < BR_CDF_SIZE - 1) break;
      }
    }
  }

  // Loop to code all signs in the transform block,
  // starting with the sign of DC (if applicable)
  for (int c = 0; c < eob; ++c) {
    const tran_low_t v = tcoeff[scan[c]];
    const tran_low_t level = abs(v);
    const int sign = (v < 0) ? 1 : 0;
    if (level) {
      if (c == 0) {
        const int dc_sign_ctx =
            (entropy_ctx[block] >> DC_SIGN_CTX_SHIFT) & DC_SIGN_CTX_MASK;
#if DUMP_BITSTREAM
          if(0)
          {
              fprintf(dumpBitstream,"plane_type %d, dc_sign_ctx %d \n",plane_type,dc_sign_ctx);
              fflush(dumpBitstream);
          }
#endif
        aom_write_symbol(ccAv1->w, sign, ec_ctx->dc_sign_cdf[plane_type][dc_sign_ctx],
                         2);
      } else {
        aom_write_bit(ccAv1->w, sign);
      }
      if (level > COEFF_BASE_RANGE + NUM_BASE_LEVELS)
        write_golomb(ccAv1->w, level - COEFF_BASE_RANGE - 1 - NUM_BASE_LEVELS);
    }
  }
}

void cc_init_rate_cost_lut(void) {
  static int done = 0;
  if (done) return;
  cc_rate_cost_lut[0] = (uint16_t)(256 * 15);
  for (int p = 1; p < 32768; ++p) {
    double v = 256.0 * (log(32768.0 / (double)p) / log(2.0));
    cc_rate_cost_lut[p] = (uint16_t)(v + 0.5);
  }
  done = 1;
}

static INLINE uint64_t cc_fast_sym_cost(const aom_cdf_prob *cdf, int symb) {
  int p15 = (symb > 0) ? ((int)cdf[symb - 1] - (int)cdf[symb]) : (32768 - (int)cdf[0]);
  if (p15 < 1) p15 = 1;
  if (p15 > 32767) p15 = 32767;
  return cc_rate_cost_lut[p15];
}

void cc_cost_coeffs_txb_direct(ccAv1_s *ccAv1, const tran_low_t *tcoeff, int eob, int ent,
                               int plane, TX_SIZE tx_size, TX_TYPE tx_type,
                               int is_inter, PREDICTION_MODE intra_mode,
                               unsigned long long *rate_acc) {
  cc_init_rate_cost_lut();
  const PLANE_TYPE plane_type = get_plane_type(plane);
  const int txb_skip_ctx = ent & TXB_SKIP_CTX_MASK;
  const TX_SIZE txs_ctx = get_txsize_entropy_ctx(tx_size);
  FRAME_CONTEXT *ec_ctx = ccAv1->tile_ctx;
  uint64_t acc = *rate_acc;
  const uint64_t half_bit_cost = cc_rate_cost_lut[16384];

  acc += cc_fast_sym_cost(ec_ctx->txb_skip_cdf[txs_ctx][txb_skip_ctx], eob == 0);
  if (eob == 0) {
    *rate_acc = acc;
    return;
  }

  if (plane == 0) {
    const bool reduced_tx_set = ccAv1->features.reduced_tx_set_used;
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(tx_size, is_inter, reduced_tx_set);
    if (get_ext_tx_types(tx_size, is_inter, reduced_tx_set) > 1) {
      const int eset = get_ext_tx_set(tx_size, is_inter, reduced_tx_set);
      if (is_inter) {
        acc += cc_fast_sym_cost(ec_ctx->inter_ext_tx_cdf[eset][txsize_sqr_map[tx_size]],
                                av1_ext_tx_ind[tx_set_type][tx_type]);
      } else {
        acc += cc_fast_sym_cost(ec_ctx->intra_ext_tx_cdf[eset][txsize_sqr_map[tx_size]][intra_mode],
                                av1_ext_tx_ind[tx_set_type][tx_type]);
      }
    }
  }

  int eob_extra;
  const int eob_pt = av1_get_eob_pos_token(eob, &eob_extra);
  const int eob_multi_size = txsize_log2_minus4[tx_size];
  const TX_CLASS tx_class = tx_type_to_class[tx_type];
  const int eob_multi_ctx = (tx_class == TX_CLASS_2D) ? 0 : 1;
  switch (eob_multi_size) {
    case 0:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf16[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
    case 1:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf32[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
    case 2:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf64[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
    case 3:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf128[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
    case 4:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf256[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
    case 5:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf512[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
    default:
      acc += cc_fast_sym_cost(ec_ctx->eob_flag_cdf1024[plane_type][eob_multi_ctx], eob_pt - 1);
      break;
  }

  const int eob_offset_bits = av1_eob_offset_bits[eob_pt];
  if (eob_offset_bits > 0) {
    const int eob_ctx = eob_pt - 3;
    const int eob_shift = eob_offset_bits - 1;
    const int bit = (eob_extra & (1 << eob_shift)) ? 1 : 0;
    acc += cc_fast_sym_cost(ec_ctx->eob_extra_cdf[txs_ctx][plane_type][eob_ctx], bit);
    if (eob_offset_bits > 1) acc += (uint64_t)(eob_offset_bits - 1) * half_bit_cost;
  }

  const int width = get_txb_wide(tx_size);
  const int height = get_txb_high(tx_size);
  uint8_t levels_buf[TX_PAD_2D];
  uint8_t *const levels = set_levels(levels_buf, width);
  av1_txb_init_levels(tcoeff, width, height, levels);
  const SCAN_ORDER *const scan_order = get_scan(tx_size, tx_type);
  const int16_t *const scan = scan_order->scan;
  DECLARE_ALIGNED(16, int8_t, coeff_contexts[MAX_TX_SQUARE]);
  av1_get_nz_map_contexts(levels, scan, eob, tx_size, tx_class, coeff_contexts);

  const int bwl = get_txb_bhl(tx_size);
  const int dc_sign_ctx_ent = (ent >> DC_SIGN_CTX_SHIFT) & DC_SIGN_CTX_MASK;
  const int txs_br = AOMMIN(txs_ctx, TX_32X32);
#define CC_TXB_ONE_COST(CC_C, CC_IS_EOB, CC_IS_C0) do { \
    const int pos = scan[(CC_C)]; \
    const tran_low_t v = tcoeff[pos]; \
    const tran_low_t level = abs(v); \
    acc += cc_fast_sym_cost((CC_IS_EOB) ? ec_ctx->coeff_base_eob_cdf[txs_ctx][plane_type][coeff_contexts[pos]] \
                                        : ec_ctx->coeff_base_cdf[txs_ctx][plane_type][coeff_contexts[pos]], \
                            (CC_IS_EOB) ? (AOMMIN(level, 3) - 1) : AOMMIN(level, 3)); \
    if (level > NUM_BASE_LEVELS) { \
      const int base_range = level - 1 - NUM_BASE_LEVELS; \
      const int br_ctx = get_br_ctx(levels, pos, bwl, tx_class); \
      aom_cdf_prob *cdf = ec_ctx->coeff_br_cdf[txs_br][plane_type][br_ctx]; \
      for (int idx = 0; idx < COEFF_BASE_RANGE; idx += BR_CDF_SIZE - 1) { \
        const int k = AOMMIN(base_range - idx, BR_CDF_SIZE - 1); \
        acc += cc_fast_sym_cost(cdf, k); \
        if (k < BR_CDF_SIZE - 1) break; \
      } \
    } \
    if (level) { \
      if (CC_IS_C0) { \
        acc += cc_fast_sym_cost(ec_ctx->dc_sign_cdf[plane_type][dc_sign_ctx_ent], (v < 0) ? 1 : 0); \
      } else { \
        acc += half_bit_cost; \
      } \
      if (level > COEFF_BASE_RANGE + NUM_BASE_LEVELS) { \
        const unsigned int gl = (unsigned int)(level - COEFF_BASE_RANGE - 1 - NUM_BASE_LEVELS) + 1u; \
        const unsigned int length = 32u - (unsigned int)__builtin_clz(gl); \
        acc += (uint64_t)(2u * length - 1u) * half_bit_cost; \
      } \
    } \
  } while (0)
  if (eob > 0) CC_TXB_ONE_COST(eob - 1, 1, eob == 1);
  for (int c = eob - 2; c >= 1; --c) {
    CC_TXB_ONE_COST(c, 0, 0);
  }
  if (eob > 1) CC_TXB_ONE_COST(0, 0, 1);
#undef CC_TXB_ONE_COST
  *rate_acc = acc;
}
int cc_get_tx_size_context(ccAv1_s *ccAv1,int block_x,
                           int block_y) {
    int has_above =0,above=0;
    int has_left =0,left=0;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];

    MB_MODE_INFO * above_mi = NULL;
    MB_MODE_INFO * left_mi = NULL;

    const TX_SIZE max_tx_size = max_txsize_rect_lookup[mbmi->bsize];
    const int max_tx_wide = tx_size_wide[max_tx_size];
    const int max_tx_high = tx_size_high[max_tx_size];

    if((block_x>>2)>0)
    {
        has_left=1;
        left_mi = ccAv1->mi_grid_base[p4x4-1];
        left = ccAv1->left_txfm_context_buffer[(block_y>>2)%16] >= max_tx_high;
    }
    if((block_y>>2)>0)
    {
        has_above = 1;
        above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];
        above = ccAv1->above_contexts.txfm[0][(block_x>>2)] >= max_tx_wide;
    }

//  if (has_above)
//    if (is_inter_block(above_mbmi))
//      above = block_size_wide[above_mbmi->bsize] >= max_tx_wide;
//
//  if (has_left)
//    if (is_inter_block(left_mbmi))
//      left = block_size_high[left_mbmi->bsize] >= max_tx_high;

  if (has_above && has_left)
    return (above + left);
  else if (has_above)
    return above;
  else if (has_left)
    return left;
  else
    return 0;
}
int cc_get_intra_inter_context(ccAv1_s *ccAv1,int block_x,
                               int block_y) {
    int has_above =0,above=0;
    int has_left =0,left=0;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];

    MB_MODE_INFO * above_mi = NULL;
    MB_MODE_INFO * left_mi = NULL;
    if((block_x>>2)>0)
    {
        has_left=1;
        left_mi = ccAv1->mi_grid_base[p4x4-1];
    }
    if((block_y>>2)>0)
    {
        has_above = 1;
        above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];
    }
  if (has_above && has_left) {  // both edges available
    const int above_intra = !is_inter_block(above_mi);
    const int left_intra = !is_inter_block(left_mi);
    return left_intra && above_intra ? 3 : left_intra || above_intra;
  } else if (has_above || has_left) {  // one edge available
    return 2 * !is_inter_block(has_above ? above_mi : left_mi);
  } else {
    return 0;
  }
}
void cc_write_selected_tx_size(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    if (ccAv1->features.tx_mode != TX_MODE_SELECT) return;
    (void)block_size;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];

    const TX_SIZE tx_size = mbmi->tx_size;
    const int tx_size_ctx = cc_get_tx_size_context(ccAv1,block_x,block_y);
    const int depth = tx_size_to_depth(tx_size, mbmi->bsize);
    const int max_depths = bsize_to_max_depth(mbmi->bsize);
    const int32_t tx_size_cat = bsize_to_tx_size_cat(mbmi->bsize);


    aom_write_symbol(ccAv1->w, depth, ccAv1->tile_ctx->tx_size_cdf[tx_size_cat][tx_size_ctx],
                     max_depths + 1);

}
void cc_write_tx_size_vartx(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    if (ccAv1->features.tx_mode != TX_MODE_SELECT) return;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    MB_MODE_INFO * above_mi = NULL;
    MB_MODE_INFO * left_mi = NULL;
    int ctx;

    int has_above =0,above=0;
    int has_left =0,left=0;

    const TX_SIZE tx_size = max_txsize_rect_lookup[mbmi->bsize];
    const int max_tx_wide = tx_size_wide[tx_size];
    const int max_tx_high = tx_size_high[tx_size];

    if((block_x>>2)>0)
    {
        has_left=1;
        left_mi = ccAv1->mi_grid_base[p4x4-1];
        left = ccAv1->left_txfm_context_buffer[(block_y>>2)%16] < max_tx_high;
    }
    if((block_y>>2)>0)
    {
        has_above = 1;
        above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];
        above = ccAv1->above_contexts.txfm[0][(block_x>>2)] < max_tx_wide;
    }
    int category = TXFM_PARTITION_CONTEXTS;
    
    if (tx_size <= TX_4X4){
        ctx = 0;
    }
    else{
        TX_SIZE max_tx_size =
            get_sqr_tx_size(AOMMAX(block_size_wide[mbmi->bsize], block_size_high[mbmi->bsize]));
        if (max_tx_size >= TX_8X8) {
          category =
              (txsize_sqr_up_map[tx_size] != max_tx_size && max_tx_size > TX_8X8) +
              (TX_SIZES - 1 - max_tx_size) * 2;
        }
        ctx = category * 3 + above + left;
    }
    aom_write_symbol(ccAv1->w, 0, ccAv1->tile_ctx->txfm_partition_cdf[ctx], 2);

#if 0
    const TX_SIZE sub_txs = sub_tx_size_map[tx_size];
    const int bsw = tx_size_wide_unit[sub_txs];
    const int bsh = tx_size_high_unit[sub_txs];

    for (int row = 0; row < tx_size_high_unit[tx_size]; row += bsh) {
      const int offsetr = blk_row + row;
      for (int col = 0; col < tx_size_wide_unit[tx_size]; col += bsw) {
        const int offsetc = blk_col + col;
        write_tx_size_vartx(xd, mbmi, sub_txs, depth + 1, offsetr, offsetc, w);
      }
    }
#endif
}
void cc_write_filter_intra_mode_info(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    
    if(mbmi->palette_mode_info.palette_size[0]>0)
        return;
    if((mbmi->mode==DC_PRED) &&(block_size <= 32))
    {
        aom_write_symbol(ccAv1->w, mbmi->filter_intra_mode_info.use_filter_intra,
                         ccAv1->tile_ctx->filter_intra_cdfs[mbmi->bsize], 2);
        if (mbmi->filter_intra_mode_info.use_filter_intra) {
          const FILTER_INTRA_MODE mode =
              mbmi->filter_intra_mode_info.filter_intra_mode;
          aom_write_symbol(ccAv1->w, mode, ccAv1->tile_ctx->filter_intra_mode_cdf,
                           FILTER_INTRA_MODES);
        }

    }
}
int cc_get_palette_mode_ctx(ccAv1_s *ccAv1, int block_x,int block_y,int block_size) {
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    MB_MODE_INFO * above_mi = NULL;
    MB_MODE_INFO * left_mi = NULL;

    if((block_x>>2)>0) left_mi = ccAv1->mi_grid_base[p4x4-1];
    if((block_y>>2)>0) above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];
  
    int ctx = 0;
    if (above_mi) ctx += (above_mi->palette_mode_info.palette_size[0] > 0);
    if (left_mi) ctx += (left_mi->palette_mode_info.palette_size[0] > 0);
    return ctx;
}
int cc_get_palette_cache(ccAv1_s *ccAv1, int block_x,int block_y,int block_size, int plane,
                          uint16_t *cache) {
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    MB_MODE_INFO * above_mi = NULL;
    MB_MODE_INFO * left_mi = NULL;

    if((block_x>>2)>0) left_mi = ccAv1->mi_grid_base[p4x4-1];
    if((block_y>>2)>0) above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];
    // Do not refer to above SB row when on SB boundary.
    if(block_y%64==0) above_mi=NULL;
    
  int above_n = 0, left_n = 0;
  if (above_mi) above_n = above_mi->palette_mode_info.palette_size[plane != 0];
  if (left_mi) left_n = left_mi->palette_mode_info.palette_size[plane != 0];
  if (above_n == 0 && left_n == 0) return 0;
  int above_idx = plane * PALETTE_MAX_SIZE;
  int left_idx = plane * PALETTE_MAX_SIZE;
  int n = 0;
  const uint16_t *above_colors =
      above_mi ? above_mi->palette_mode_info.palette_colors : NULL;
  const uint16_t *left_colors =
      left_mi ? left_mi->palette_mode_info.palette_colors : NULL;
  // Merge the sorted lists of base colors from above and left to get
  // combined sorted color cache.
  while (above_n > 0 && left_n > 0) {
    uint16_t v_above = above_colors[above_idx];
    uint16_t v_left = left_colors[left_idx];
    if (v_left < v_above) {
      palette_add_to_cache(cache, &n, v_left);
      ++left_idx, --left_n;
    } else {
      palette_add_to_cache(cache, &n, v_above);
      ++above_idx, --above_n;
      if (v_left == v_above) ++left_idx, --left_n;
    }
  }
  while (above_n-- > 0) {
    uint16_t val = above_colors[above_idx++];
    palette_add_to_cache(cache, &n, val);
  }
  while (left_n-- > 0) {
    uint16_t val = left_colors[left_idx++];
    palette_add_to_cache(cache, &n, val);
  }
  assert(n <= 2 * PALETTE_MAX_SIZE);
  return n;
}
void cc_write_palette_colors_y(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    PALETTE_MODE_INFO *const pmi = &mbmi->palette_mode_info;
    
    const int n = pmi->palette_size[0];
    uint16_t color_cache[2 * PALETTE_MAX_SIZE];
    const int n_cache = cc_get_palette_cache(ccAv1, block_x,block_y,block_size, 0, color_cache);
    int out_cache_colors[PALETTE_MAX_SIZE];
    uint8_t cache_color_found[2 * PALETTE_MAX_SIZE];
    const int n_out_cache =
        av1_index_color_cache(color_cache, n_cache, pmi->palette_colors, n,
                              cache_color_found, out_cache_colors);
    int n_in_cache = 0;
    for (int i = 0; i < n_cache && n_in_cache < n; ++i) {
      const int found = cache_color_found[i];
      aom_write_bit(ccAv1->w, found);
      n_in_cache += found;
    }
    assert(n_in_cache + n_out_cache == n);
    delta_encode_palette_colors(out_cache_colors, n_out_cache, 8, 1, ccAv1->w);
}
void cc_write_palette_colors_uv(ccAv1_s *ccAv1, int block_x,int block_y,int block_size) {
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    PALETTE_MODE_INFO *const pmi = &mbmi->palette_mode_info;
    int bit_depth = 8;

  const int n = pmi->palette_size[1];
  const uint16_t *colors_u = pmi->palette_colors + PALETTE_MAX_SIZE;
  const uint16_t *colors_v = pmi->palette_colors + 2 * PALETTE_MAX_SIZE;
  // U channel colors.
  uint16_t color_cache[2 * PALETTE_MAX_SIZE];
  const int n_cache = cc_get_palette_cache(ccAv1, block_x,block_y,block_size, 1, color_cache);
  int out_cache_colors[PALETTE_MAX_SIZE];
  uint8_t cache_color_found[2 * PALETTE_MAX_SIZE];
  const int n_out_cache = av1_index_color_cache(
      color_cache, n_cache, colors_u, n, cache_color_found, out_cache_colors);
  int n_in_cache = 0;
  for (int i = 0; i < n_cache && n_in_cache < n; ++i) {
    const int found = cache_color_found[i];
    aom_write_bit(ccAv1->w, found);
    n_in_cache += found;
  }
  delta_encode_palette_colors(out_cache_colors, n_out_cache, 8, 0, ccAv1->w);

  // V channel colors. Don't use color cache as the colors are not sorted.
  const int max_val = 1 << bit_depth;
  int zero_count = 0, min_bits_v = 0;
  int bits_v =
      av1_get_palette_delta_bits_v(pmi, bit_depth, &zero_count, &min_bits_v);
  const int rate_using_delta =
      2 + bit_depth + (bits_v + 1) * (n - 1) - zero_count;
  const int rate_using_raw = bit_depth * n;
  if (rate_using_delta < rate_using_raw) {  // delta encoding
    assert(colors_v[0] < (1 << bit_depth));
    aom_write_bit(ccAv1->w, 1);
    aom_write_literal(ccAv1->w, bits_v - min_bits_v, 2);
    aom_write_literal(ccAv1->w, colors_v[0], bit_depth);
    for (int i = 1; i < n; ++i) {
      assert(colors_v[i] < (1 << bit_depth));
      if (colors_v[i] == colors_v[i - 1]) {  // No need to signal sign bit.
        aom_write_literal(ccAv1->w, 0, bits_v);
        continue;
      }
      const int delta = abs((int)colors_v[i] - colors_v[i - 1]);
      const int sign_bit = colors_v[i] < colors_v[i - 1];
      if (delta <= max_val - delta) {
        aom_write_literal(ccAv1->w, delta, bits_v);
        aom_write_bit(ccAv1->w, sign_bit);
      } else {
        aom_write_literal(ccAv1->w, max_val - delta, bits_v);
        aom_write_bit(ccAv1->w, !sign_bit);
      }
    }
  } else {  // Transmit raw values.
    aom_write_bit(ccAv1->w, 0);
    for (int i = 0; i < n; ++i) {
      assert(colors_v[i] < (1 << bit_depth));
      aom_write_literal(ccAv1->w, colors_v[i], bit_depth);
    }
  }
}
void cc_write_palette_mode_info(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    const int bsize_ctx = cc_get_palette_bsize_ctx(mbmi->bsize);

    const PALETTE_MODE_INFO *const pmi = &mbmi->palette_mode_info;
    
    if((block_x==0)&&(block_y==24))
        printf("");
    
    if (mbmi->mode == DC_PRED) {
      const int n = pmi->palette_size[0];
      const int palette_y_mode_ctx = cc_get_palette_mode_ctx(ccAv1, block_x,block_y,block_size);
        
        aom_write_symbol(
            ccAv1->w, n > 0,
                         ccAv1->tile_ctx->palette_y_mode_cdf[bsize_ctx][palette_y_mode_ctx], 2);
        if (n > 0) {
          aom_write_symbol(ccAv1->w, n - PALETTE_MIN_SIZE,
                           ccAv1->tile_ctx->palette_y_size_cdf[bsize_ctx],
                           PALETTE_SIZES);
          cc_write_palette_colors_y(ccAv1, block_x,block_y,block_size);
        }
        
    }
    if(mbmi->uv_mode == UV_DC_PRED){
        const int n = pmi->palette_size[1];
        const int palette_uv_mode_ctx = (pmi->palette_size[0] > 0);
        aom_write_symbol(ccAv1->w, n > 0,
                         ccAv1->tile_ctx->palette_uv_mode_cdf[palette_uv_mode_ctx], 2);
        if (n > 0) {
          aom_write_symbol(ccAv1->w, n - PALETTE_MIN_SIZE,
                           ccAv1->tile_ctx->palette_uv_size_cdf[bsize_ctx],
                           PALETTE_SIZES);
          cc_write_palette_colors_uv(ccAv1, block_x,block_y,block_size);
        }

    }
}
void cc_write_intra_prediction_modes(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
     MB_MODE_INFO * above_mi = NULL;
     MB_MODE_INFO * left_mi = NULL;

      if((block_x>>2)>0) left_mi = ccAv1->mi_grid_base[p4x4-1];
      if((block_y>>2)>0) above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];

    write_intra_y_mode_kf(ccAv1->tile_ctx, mbmi, above_mi, left_mi, mbmi->mode, ccAv1->w);
    if (av1_use_angle_delta(mbmi->bsize) && av1_is_directional_mode(mbmi->mode)) {
        aom_write_symbol(ccAv1->w, mbmi->angle_delta[PLANE_TYPE_Y] + MAX_ANGLE_DELTA,
                         ccAv1->tile_ctx->angle_delta_cdf[mbmi->mode - V_PRED],
                         2 * MAX_ANGLE_DELTA + 1);
    }
    int is_cfl_allowed = (block_size <= 32);

    write_intra_uv_mode(ccAv1->tile_ctx, mbmi->uv_mode, mbmi->mode, is_cfl_allowed, ccAv1->w);
    if (av1_use_angle_delta(mbmi->bsize) &&
        av1_is_directional_mode(get_uv_mode(mbmi->uv_mode))) {
        aom_write_symbol(ccAv1->w, mbmi->angle_delta[PLANE_TYPE_UV] + MAX_ANGLE_DELTA,
                         ccAv1->tile_ctx->angle_delta_cdf[mbmi->uv_mode - V_PRED],
                         2 * MAX_ANGLE_DELTA + 1);
    }
    
    if((ccAv1->features.allow_screen_content_tools==true)&&(block_size>=8))
    {
        cc_write_palette_mode_info(ccAv1, block_x,block_y,block_size);
    }
}
void cc_write_delta_q_params(ccAv1_s *ccAv1, int block_x,int block_y)
{
    return ;
}
void cc_write_cdef(ccAv1_s *ccAv1, int block_x,int block_y)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mi = ccAv1->mi_grid_base[p4x4];
    
    if((block_x%64==0)&&(block_y%64==0))
        aom_write_literal(ccAv1->w, mi->cdef_strength, ccAv1->cdef_info.cdef_bits);

}

int cc_write_skip(ccAv1_s *ccAv1, int block_x,int block_y)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mi = ccAv1->mi_grid_base[p4x4];
    
    const int skip_txfm = mi->skip_txfm;
    const int ctx = cc_get_skip_txfm_context(ccAv1,block_x,block_y);

    aom_write_symbol(ccAv1->w, skip_txfm, ccAv1->tile_ctx->skip_txfm_cdfs[ctx], 2);

    return skip_txfm;
}

int cc_write_skip_mode(ccAv1_s *ccAv1, int block_x,int block_y)
{
    return 0;
}
int cc_write_is_inter(ccAv1_s *ccAv1, int block_x,int block_y,int is_inter)
{
    int ctx = cc_get_intra_inter_context(ccAv1,block_x,block_y);
    aom_write_symbol(ccAv1->w, is_inter,ccAv1->tile_ctx->intra_inter_cdf[ctx], 2);
    return 0;
}
void cc_write_partition(ccAv1_s *ccAv1, PARTITION_TYPE p, int block_x, int block_y, int bsize) {
    if (bsize < BLOCK_8X8) return;
    FRAME_CONTEXT *ec_ctx = ccAv1->tile_ctx;
    const int mi_row = block_y >> 2;
    const int mi_col = block_x >> 2;
    const int hbs = mi_size_wide[bsize] >> 1;
    const int has_rows = (mi_row + hbs) < ccAv1->mi_height;
    const int has_cols = (mi_col + hbs) < ccAv1->mi_width;
    if (!has_rows && !has_cols) return;

    const int ctx = cc_partition_plane_context(ccAv1, mi_row, mi_col, (BLOCK_SIZE)bsize);
    aom_cdf_prob *partition_cdf = ec_ctx->partition_cdf[ctx];
    if (!has_rows && has_cols) {
        aom_cdf_prob cdf[2];
        partition_gather_vert_alike(cdf, partition_cdf, (BLOCK_SIZE)bsize);
        aom_write_symbol(ccAv1->w, (p == PARTITION_SPLIT) ? 1 : 0, cdf, 2);
    } else if (has_rows && !has_cols) {
        aom_cdf_prob cdf[2];
        partition_gather_horz_alike(cdf, partition_cdf, (BLOCK_SIZE)bsize);
        aom_write_symbol(ccAv1->w, (p == PARTITION_SPLIT) ? 1 : 0, cdf, 2);
    } else {
        aom_write_symbol(ccAv1->w, p, partition_cdf, partition_cdf_length((BLOCK_SIZE)bsize));
    }
}
#define WRITE_REF_BIT(bname, pname) \
  aom_write_symbol(ccAv1->w, bname, cc_av1_get_pred_cdf_##pname(ccAv1), 2)

int cc_av1_get_pred_context_single_ref_p1(const ccAv1_s *ccAv1) {
  const uint8_t *const ref_counts = &ccAv1->neighbors_ref_counts[0];

  // Count of forward reference frames
  const int fwd_count = ref_counts[LAST_FRAME] + ref_counts[LAST2_FRAME] +
                        ref_counts[LAST3_FRAME] + ref_counts[GOLDEN_FRAME];
  // Count of backward reference frames
  const int bwd_count = ref_counts[BWDREF_FRAME] + ref_counts[ALTREF2_FRAME] +
                        ref_counts[ALTREF_FRAME];

  const int pred_context =
      (fwd_count == bwd_count) ? 1 : ((fwd_count < bwd_count) ? 0 : 2);

  assert(pred_context >= 0 && pred_context < REF_CONTEXTS);
  return pred_context;
}
static int cc_get_pred_context_ll2_or_l3gld(const ccAv1_s *ccAv1) {
  const uint8_t *const ref_counts = &ccAv1->neighbors_ref_counts[0];

  // Count of LAST + LAST2
  const int last_last2_count = ref_counts[LAST_FRAME] + ref_counts[LAST2_FRAME];
  // Count of LAST3 + GOLDEN
  const int last3_gld_count =
      ref_counts[LAST3_FRAME] + ref_counts[GOLDEN_FRAME];

  const int pred_context = (last_last2_count == last3_gld_count)
                               ? 1
                               : ((last_last2_count < last3_gld_count) ? 0 : 2);

  assert(pred_context >= 0 && pred_context < REF_CONTEXTS);
  return pred_context;
}
int cc_get_pred_context_last_or_last2(const ccAv1_s *ccAv1) {
  const uint8_t *const ref_counts = &ccAv1->neighbors_ref_counts[0];

  // Count of LAST
  const int last_count = ref_counts[LAST_FRAME];
  // Count of LAST2
  const int last2_count = ref_counts[LAST2_FRAME];

  const int pred_context =
      (last_count == last2_count) ? 1 : ((last_count < last2_count) ? 0 : 2);

  assert(pred_context >= 0 && pred_context < REF_CONTEXTS);
  return pred_context;
}
int cc_av1_get_pred_context_single_ref_p3(const ccAv1_s *ccAv1) {
  return cc_get_pred_context_ll2_or_l3gld(ccAv1);
}
int cc_av1_get_pred_context_single_ref_p4(const ccAv1_s *ccAv1) {
  return cc_get_pred_context_last_or_last2(ccAv1);
}

static INLINE aom_cdf_prob *cc_av1_get_pred_cdf_single_ref_p1(
    const ccAv1_s *ccAv1) {
  return ccAv1->tile_ctx
      ->single_ref_cdf[cc_av1_get_pred_context_single_ref_p1(ccAv1)][0];
}

static INLINE aom_cdf_prob *cc_av1_get_pred_cdf_single_ref_p3(
    const ccAv1_s *ccAv1) {
  return ccAv1->tile_ctx
      ->single_ref_cdf[cc_av1_get_pred_context_single_ref_p3(ccAv1)][2];
}
static INLINE aom_cdf_prob *cc_av1_get_pred_cdf_single_ref_p4(
    const ccAv1_s *ccAv1) {
  return ccAv1->tile_ctx
      ->single_ref_cdf[cc_av1_get_pred_context_single_ref_p4(ccAv1)][3];
}

void cc_write_ref_frames(ccAv1_s *ccAv1,int block_x,int block_y,int bsize)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];

    const int bit0 = (mbmi->ref_frame[0] <= ALTREF_FRAME &&
                      mbmi->ref_frame[0] >= BWDREF_FRAME);
    WRITE_REF_BIT(bit0, single_ref_p1);

    const int bit2 = (mbmi->ref_frame[0] == LAST3_FRAME ||
                      mbmi->ref_frame[0] == GOLDEN_FRAME);
    WRITE_REF_BIT(bit2, single_ref_p3);

    if (!bit2) {
      const int bit3 = mbmi->ref_frame[0] != LAST_FRAME;
      WRITE_REF_BIT(bit3, single_ref_p4);
    } else{
        const int bit4 = (mbmi->ref_frame[0] == GOLDEN_FRAME);
        const int l3c = ccAv1->neighbors_ref_counts[LAST3_FRAME];
        const int gc = ccAv1->neighbors_ref_counts[GOLDEN_FRAME];
        const int p5_ctx = (l3c == gc) ? 1 : ((l3c < gc) ? 0 : 2);
        aom_write_symbol(ccAv1->w, bit4, ccAv1->tile_ctx->single_ref_cdf[p5_ctx][4], 2);
    }

}
void cc_write_inter_mode(ccAv1_s *ccAv1,int block_x,int block_y,int bsize,int16_t mode_ctx  )
{
    
    const int16_t newmv_ctx = mode_ctx & NEWMV_CTX_MASK;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
    PREDICTION_MODE mode = mbmi->mode;

    aom_write_symbol(ccAv1->w, mode != NEWMV, ccAv1->tile_ctx->newmv_cdf[newmv_ctx], 2);

    if (mode != NEWMV) {
      const int16_t zeromv_ctx =
          (mode_ctx >> GLOBALMV_OFFSET) & GLOBALMV_CTX_MASK;
      aom_write_symbol(ccAv1->w, mode != GLOBALMV, ccAv1->tile_ctx->zeromv_cdf[zeromv_ctx], 2);

      if (mode != GLOBALMV) {
        int16_t refmv_ctx = (mode_ctx >> REFMV_OFFSET) & REFMV_CTX_MASK;
        aom_write_symbol(ccAv1->w, mode != NEARESTMV, ccAv1->tile_ctx->refmv_cdf[refmv_ctx], 2);
      }
    }

}
