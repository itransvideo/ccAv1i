//
//  cc_video_enc.c
//  aom
//
//  Created by wang kai on 2022/12/21.
//
#include <math.h>
#include <stdlib.h>
#include "common/ivfenc.h"
#include "aom_dsp/bitwriter_buffer.h"
#include "av1/common/token_cdfs.h"
#include "av1/common/entropy.h"

#include "cc_video_enc.h"
#include "cc_video_intra_prediction.h"
#include "cc_video_inter_prediction.h"
#include "cc_write_bitstream.h"
#include "cc_video_frame.h"
#include "cc_bitrate_control.h"
#include "cc_libaom_decls.h"

static void cc_loop_filter_init(cc_encoder_state_t *owner_ctx);

static void cc_init_seq_coding_tools(cc_encoder_state_t *owner_ctx);

static void cc_clear_context(cc_encoder_state_t* owner_ctx);
static int cc_encode_create_frame( cc_frame_buf_t **pframe, int width, int height, int padding );
static void cc_av1_default_coef_probs(cc_encoder_state_t *enc_ctx);
static void cc_zero_left_context(cc_encoder_state_t *enc_ctx);
static void cc_zero_above_context(cc_encoder_state_t *enc_ctx, int mi_col_start, int mi_col_end, const int tile_row);
static int cc_encode_sb(int block_x, int block_y, int block_size, cc_encoder_state_t *enc_ctx);








BLOCK_SIZE cc_get_bsize(int block_size)
{
    BLOCK_SIZE bsize = BLOCK_INVALID;
    switch(block_size){
        case 64:
            bsize =BLOCK_64X64;
            break;
        case 32:
            bsize =BLOCK_32X32;
            break;
        case 16:
            bsize =BLOCK_16X16;
            break;
        case 8:
            bsize =BLOCK_8X8;
            break;
        case 4:
            bsize =BLOCK_4X4;
            break;

    }
    return bsize;
}

static int cc_encode_sb(int block_x, int block_y, int block_size, cc_encoder_state_t *enc_ctx)
{
    const int mi_row = block_y >> 2;
    const int mi_col = block_x >> 2;
    if (mi_row >= enc_ctx->mi_height || mi_col >= enc_ctx->mi_width) return 0;

    const BLOCK_SIZE bsize = cc_get_bsize(block_size);
    const int full_mi = mi_size_wide[bsize];
    const int full_rows = (mi_row + full_mi) <= enc_ctx->mi_height;
    const int full_cols = (mi_col + full_mi) <= enc_ctx->mi_width;

    PARTITION_TYPE partition = PARTITION_NONE;
    if (bsize < BLOCK_8X8) {
        partition = PARTITION_NONE;
    } else if (!full_rows || !full_cols) {
        partition = PARTITION_SPLIT;
    } else if (block_size >= 16) {
        partition = cc_get_partition_depth_first(block_x, block_y, block_size, enc_ctx);
    } else {
        partition = PARTITION_NONE;
    }

    cc_write_partition(enc_ctx, partition, block_x, block_y, bsize);
    if (partition == PARTITION_SPLIT) {
        const int sub = block_size >> 1;
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i)
                cc_encode_sb(block_x + i * sub, block_y + j * sub, sub, enc_ctx);
    } else {
        cc_encode_block(block_x, block_y, block_size, enc_ctx);
    }
    cc_update_partition_context_part(enc_ctx, mi_row, mi_col, bsize, partition);
    return 0;
}

static void cc_zero_above_context(cc_encoder_state_t *enc_ctx,
                          int mi_col_start, int mi_col_end,
                          const int tile_row) {
  const SequenceHeader *const seq_params =&(enc_ctx->seq_params);
  const int num_planes = 3;
  const int width = mi_col_end - mi_col_start;
  const int aligned_width =
      ALIGN_POWER_OF_TWO(width, seq_params->mib_size_log2);
  const int offset_y = mi_col_start;
  const int width_y = aligned_width;
  const int offset_uv = offset_y >> seq_params->subsampling_x;
  const int width_uv = width_y >> seq_params->subsampling_x;
  CommonContexts *const above_contexts = &enc_ctx->above_contexts;

  av1_zero_array(above_contexts->entropy[0][tile_row] + offset_y, width_y);
  if (num_planes > 1) {
    if (above_contexts->entropy[1][tile_row] &&
        above_contexts->entropy[2][tile_row]) {
      av1_zero_array(above_contexts->entropy[1][tile_row] + offset_uv,
                     width_uv);
      av1_zero_array(above_contexts->entropy[2][tile_row] + offset_uv,
                     width_uv);
    } else {
//      aom_internal_error(xd->error_info, AOM_CODEC_CORRUPT_FRAME,
//                         "Invalid value of planes");
    }
  }

  av1_zero_array(above_contexts->partition[tile_row] + mi_col_start,
                 aligned_width);

  memset(above_contexts->txfm[tile_row] + mi_col_start,
         tx_size_wide[TX_SIZES_LARGEST], aligned_width * sizeof(TXFM_CONTEXT));
}
 static void cc_zero_left_context(cc_encoder_state_t *enc_ctx) {
  av1_zero(enc_ctx->left_entropy_context);
  av1_zero(enc_ctx->left_partition_context);

  memset(enc_ctx->left_txfm_context_buffer, tx_size_high[TX_SIZES_LARGEST],
         sizeof(enc_ctx->left_txfm_context_buffer));
}
static void cc_av1_default_coef_probs(cc_encoder_state_t *enc_ctx) {
  const int index = get_q_ctx(enc_ctx->quant_params.base_qindex);
#if CONFIG_ENTROPY_STATS
  cm->coef_cdf_category = index;
#endif

  av1_copy(enc_ctx->fc->txb_skip_cdf, av1_default_txb_skip_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_extra_cdf, av1_default_eob_extra_cdfs[index]);
  av1_copy(enc_ctx->fc->dc_sign_cdf, av1_default_dc_sign_cdfs[index]);
  av1_copy(enc_ctx->fc->coeff_br_cdf, av1_default_coeff_lps_multi_cdfs[index]);
  av1_copy(enc_ctx->fc->coeff_base_cdf, av1_default_coeff_base_multi_cdfs[index]);
  av1_copy(enc_ctx->fc->coeff_base_eob_cdf,
           av1_default_coeff_base_eob_multi_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf16, av1_default_eob_multi16_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf32, av1_default_eob_multi32_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf64, av1_default_eob_multi64_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf128, av1_default_eob_multi128_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf256, av1_default_eob_multi256_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf512, av1_default_eob_multi512_cdfs[index]);
  av1_copy(enc_ctx->fc->eob_flag_cdf1024, av1_default_eob_multi1024_cdfs[index]);
}

int cc_encode_frame(
    cc_encoder_state_t *enc_ctx,
    uint8_t *output_frame_data
)
{
    int err = 0;
    int sb_size=enc_ctx->sb_size;
    int width =enc_ctx->width;
    int height = enc_ctx->height;
    
    enc_ctx->sb_width= (int)(width/sb_size)+((width%sb_size)>0);
    enc_ctx->sb_height= (int)(height/sb_size)+((height%sb_size)>0);
    enc_ctx->encoding_stage = 1;
    
    cc_clear_context(enc_ctx);

    // init frame level
    cc_zero_above_context(enc_ctx,0,enc_ctx->mi_width,0);
    const int primary_is_none = (enc_ctx->features.primary_ref_frame == PRIMARY_REF_NONE) ||
                                (enc_ctx->current_frame.frame_type == KEY_FRAME);
    if (primary_is_none)
    {
        cc_av1_default_coef_probs(enc_ctx);
        av1_init_mode_probs(enc_ctx->fc);
        enc_ctx->fc->nmvc = default_nmv_context;
        enc_ctx->fc->ndvc = default_nmv_context;
        av1_reset_cdf_symbol_counters(enc_ctx->fc);
        enc_ctx->fc->initialized = 1;
        if (enc_ctx->default_frame_context != NULL)
            *enc_ctx->default_frame_context = *enc_ctx->fc;
    }
    else
    {
        int map_idx = enc_ctx->remapped_ref_idx[enc_ctx->features.primary_ref_frame];
        RefCntBuffer *pbuf = (map_idx >= 0 && map_idx < REF_FRAMES) ? enc_ctx->ref_frame_map[map_idx] : NULL;
        if (pbuf != NULL) {
            *enc_ctx->fc = pbuf->frame_context;
        } else {
            cc_av1_default_coef_probs(enc_ctx);
            av1_init_mode_probs(enc_ctx->fc);
            enc_ctx->fc->nmvc = default_nmv_context;
            enc_ctx->fc->ndvc = default_nmv_context;
        }
        enc_ctx->fc->initialized = 1;
    }
    if(enc_ctx->current_frame.frame_type == KEY_FRAME)
    {
        if (enc_ctx->cur_frame) enc_ctx->cur_frame->pyramid_level = 1;
    }
    else
    {
        cc_av1_scale_references(enc_ctx);
        if (enc_ctx->cur_frame) enc_ctx->cur_frame->pyramid_level = 1;
    }
    enc_ctx->cur_frame->display_order_hint = enc_ctx->frame_number;
    set_default_lf_deltas(&enc_ctx->lf);


//    ccAv1->current_frame.refresh_frame_flags = 2;
    enc_ctx->tile_ctx = enc_ctx->fc;
    if (enc_ctx->fast_mode && enc_ctx->rdo_scratch) {
        cc_rdo_scratch_t *frs = (cc_rdo_scratch_t *)enc_ctx->rdo_scratch;
        memset(frs->pred_key, 0, sizeof(frs->pred_key));
        memset(frs->sl_cache, 0, sizeof(frs->sl_cache));
    }
    if (enc_ctx->rdo_scratch) {
        cc_rdo_scratch_t *rs_init = (cc_rdo_scratch_t *)enc_ctx->rdo_scratch;
        for (int i = 0; i < 512; ++i) rs_init->pred_key[i].ref_img = NULL;
        for (int i = 0; i < 32; ++i) rs_init->sl_cache[i].ref_img = NULL;
    }

    if (enc_ctx->w == NULL) enc_ctx->w = (aom_writer *)aom_calloc(1, sizeof(aom_writer));
    aom_start_encode(enc_ctx->w, output_frame_data);
    enc_ctx->w->allow_update_cdf = 1;
    
    for(int j=0;j<enc_ctx->sb_height;j++){
        cc_zero_left_context(enc_ctx);

        for (int i=0;i<enc_ctx->sb_width;i++){
            enc_ctx->sb_info->sb_size=sb_size;
            enc_ctx->sb_info->sb_x=i;
            enc_ctx->sb_info->sb_y=j;
            enc_ctx->sb_info->pixel_offset[0] =
            enc_ctx->sb_info->pixel_offset[1] =
            enc_ctx->sb_info->pixel_offset[2] = 0;
            
            cc_analysis_sb(i*sb_size,j*sb_size,sb_size,enc_ctx);
            cc_encode_sb(i*sb_size,j*sb_size,sb_size,enc_ctx);
        }
    }
    
    if ((enc_ctx->lf.filter_level[0] || enc_ctx->lf.filter_level[1])){
        cc_loop_filter_frame(enc_ctx);
    }
    aom_stop_encode(enc_ctx->w);
    av1_reset_cdf_symbol_counters(enc_ctx->fc);
    if (enc_ctx->cur_frame != NULL) {
        enc_ctx->cur_frame->frame_context = *enc_ctx->fc;
        enc_ctx->cur_frame->frame_context.initialized = 1;
    }
    
    if(enc_ctx->current_frame.frame_type != KEY_FRAME)
    {
        cc_release_scaled_references(enc_ctx);
    }
    cc_refresh_reference_frames(enc_ctx);
    for (int slot = 0; slot < REF_FRAMES; ++slot) {
        if ((enc_ctx->current_frame.refresh_frame_flags >> slot) & 1) {
            cc_frame_buf_t *dst_ref = enc_ctx->ref_frame_bufs[slot];
            for (int p = 0; p < 3; ++p) {
                memcpy(dst_ref->yuv[p], enc_ctx->recon_yuv->yuv[p],
                       enc_ctx->recon_yuv->stride[p] * (enc_ctx->recon_yuv->height[p] + 2 * enc_ctx->recon_yuv->padding[p]));
            }
            cc_frame_padding(dst_ref);
        }
    }
    cc_update_fb_of_context_type(enc_ctx);

    return err;
}

static int cc_encode_create_frame(
    cc_frame_buf_t **pframe,
    int width,
    int height,
    int padding
)
{
    *pframe = (cc_frame_buf_t*)malloc(sizeof(cc_frame_buf_t));
    (*pframe)->width[0] = width;
    (*pframe)->height[0] = height;
    (*pframe)->padding[0] = padding;
    (*pframe)->stride[0] = width+2*(*pframe)->padding[0];
    (*pframe)->width[1] = (*pframe)->width[2] = width>>1;
    (*pframe)->height[1] = (*pframe)->height[2] = height>>1;
    (*pframe)->padding[1] = (*pframe)->padding[2] = padding>>1;
    (*pframe)->stride[1] = (*pframe)->width[1]+2*(*pframe)->padding[1];
    (*pframe)->stride[2] = (*pframe)->width[2]+2*(*pframe)->padding[2];

    for(int i=0;i<3;i++){
        (*pframe)->yuv[i] = (unsigned char*)malloc((*pframe)->stride[i]*((*pframe)->height[i]+2*(*pframe)->padding[i]));
        (*pframe)->frame[i] = (*pframe)->yuv[i]+((*pframe)->padding[i])*((*pframe)->stride[i]+1);
        memset((*pframe)->yuv[i] ,128,(*pframe)->stride[i]*((*pframe)->height[i]+2*(*pframe)->padding[i]));
    }
    return 0;
}
static void cc_clear_context(cc_encoder_state_t* owner_ctx)
{
    CoeffBufferPool *coeff_buf_pool = &owner_ctx->coeff_buffer_pool;
    const int num_sb_rows = CEIL_POWER_OF_TWO(owner_ctx->width, 6);
    const int num_sb_cols = CEIL_POWER_OF_TWO(owner_ctx->height, 6);
    const int size = num_sb_rows * num_sb_cols;
    const int num_planes = 3;
    const int subsampling_x = 1;
    const int subsampling_y = 1;
    const int luma_max_sb_square =
        1 << num_pels_log2_lookup[BLOCK_64X64];
    const int chroma_max_sb_square =
        luma_max_sb_square >> (subsampling_x + subsampling_y);
    const int num_tcoeffs =
        size * (luma_max_sb_square + (num_planes - 1) * chroma_max_sb_square);
    const int txb_unit_size = TX_SIZE_W_MIN * TX_SIZE_H_MIN;

    memset(coeff_buf_pool->tcoeff,0,sizeof(*coeff_buf_pool->tcoeff) * num_tcoeffs);
    memset(coeff_buf_pool->eobs,0,sizeof(*coeff_buf_pool->eobs) * num_tcoeffs / txb_unit_size);
    memset(coeff_buf_pool->entropy_ctx,0,sizeof(*coeff_buf_pool->entropy_ctx) *
                               num_tcoeffs / txb_unit_size);
    
    for(int i=0;i<(owner_ctx->mi_width)*(owner_ctx->mi_height);i++)
    {
        memset(owner_ctx->mi_grid_base[i],0,sizeof(MB_MODE_INFO));
    }

}
static void cc_alloc_txb_buf(cc_encoder_state_t *owner_ctx) {
  CoeffBufferPool *coeff_buf_pool = &owner_ctx->coeff_buffer_pool;
  const int num_sb_rows = CEIL_POWER_OF_TWO(owner_ctx->width, 6);
  const int num_sb_cols = CEIL_POWER_OF_TWO(owner_ctx->height, 6);
  const int size = num_sb_rows * num_sb_cols;
  const int num_planes = 3;
  const int subsampling_x = 1;
  const int subsampling_y = 1;
  const int luma_max_sb_square =
      1 << num_pels_log2_lookup[BLOCK_64X64];
  const int chroma_max_sb_square =
      luma_max_sb_square >> (subsampling_x + subsampling_y);
  const int num_tcoeffs =
      size * (luma_max_sb_square + (num_planes - 1) * chroma_max_sb_square);
  const int txb_unit_size = TX_SIZE_W_MIN * TX_SIZE_H_MIN;

  // TODO(jingning): This should be further reduced.
  owner_ctx->coeff_buffer_base=
                  aom_malloc(sizeof(*owner_ctx->coeff_buffer_base) * size);
  coeff_buf_pool->tcoeff=
      aom_memalign(32, sizeof(*coeff_buf_pool->tcoeff) * num_tcoeffs);
  coeff_buf_pool->eobs=
      aom_malloc(sizeof(*coeff_buf_pool->eobs) * num_tcoeffs / txb_unit_size);
  coeff_buf_pool->entropy_ctx=
                  aom_malloc(sizeof(*coeff_buf_pool->entropy_ctx) *
                             num_tcoeffs / txb_unit_size);

  tran_low_t *tcoeff_ptr = coeff_buf_pool->tcoeff;
  uint16_t *eob_ptr = coeff_buf_pool->eobs;
  uint8_t *entropy_ctx_ptr = coeff_buf_pool->entropy_ctx;
  for (int i = 0; i < size; i++) {
    for (int plane = 0; plane < num_planes; plane++) {
      const int max_sb_square =
          (plane == AOM_PLANE_Y) ? luma_max_sb_square : chroma_max_sb_square;
        owner_ctx->coeff_buffer_base[i].tcoeff[plane] = tcoeff_ptr;
        owner_ctx->coeff_buffer_base[i].eobs[plane] = eob_ptr;
        owner_ctx->coeff_buffer_base[i].entropy_ctx[plane] = entropy_ctx_ptr;
      tcoeff_ptr += max_sb_square;
      eob_ptr += max_sb_square / txb_unit_size;
      entropy_ctx_ptr += max_sb_square / txb_unit_size;
    }
  }
}
static INLINE int cc_does_level_match(int width, int height, double fps,
                                   int lvl_width, int lvl_height,
                                   double lvl_fps, int lvl_dim_mult) {
  const int64_t lvl_luma_pels = lvl_width * lvl_height;
  const double lvl_display_sample_rate = lvl_luma_pels * lvl_fps;
  const int64_t luma_pels = width * height;
  const double display_sample_rate = luma_pels * fps;
  return luma_pels <= lvl_luma_pels &&
         display_sample_rate <= lvl_display_sample_rate &&
         width <= lvl_width * lvl_dim_mult &&
         height <= lvl_height * lvl_dim_mult;
}

static void cc_set_bitstream_level_tier(SequenceHeader *const seq_params, int width,
                                     int height, double init_framerate) {
  // TODO(any): This is a placeholder function that only addresses dimensions
  // and max display sample rates.
  // Need to add checks for max bit rate, max decoded luma sample rate, header
  // rate, etc. that are not covered by this function.
  AV1_LEVEL level = SEQ_LEVEL_MAX;
  if (cc_does_level_match(width, height, init_framerate, 512, 288, 30.0, 4)) {
    level = SEQ_LEVEL_2_0;
  } else if (cc_does_level_match(width, height, init_framerate, 704, 396, 30.0,
                              4)) {
    level = SEQ_LEVEL_2_1;
  } else if (cc_does_level_match(width, height, init_framerate, 1088, 612, 30.0,
                              4)) {
    level = SEQ_LEVEL_3_0;
  } else if (cc_does_level_match(width, height, init_framerate, 1376, 774, 30.0,
                              4)) {
    level = SEQ_LEVEL_3_1;
  } else if (cc_does_level_match(width, height, init_framerate, 2048, 1152, 30.0,
                              3)) {
    level = SEQ_LEVEL_4_0;
  } else if (cc_does_level_match(width, height, init_framerate, 2048, 1152, 60.0,
                              3)) {
    level = SEQ_LEVEL_4_1;
  } else if (cc_does_level_match(width, height, init_framerate, 4096, 2176, 30.0,
                              2)) {
    level = SEQ_LEVEL_5_0;
  } else if (cc_does_level_match(width, height, init_framerate, 4096, 2176, 60.0,
                              2)) {
    level = SEQ_LEVEL_5_1;
  } else if (cc_does_level_match(width, height, init_framerate, 4096, 2176, 120.0,
                              2)) {
    level = SEQ_LEVEL_5_2;
  } else if (cc_does_level_match(width, height, init_framerate, 8192, 4352, 30.0,
                              2)) {
    level = SEQ_LEVEL_6_0;
  } else if (cc_does_level_match(width, height, init_framerate, 8192, 4352, 60.0,
                              2)) {
    level = SEQ_LEVEL_6_1;
  } else if (cc_does_level_match(width, height, init_framerate, 8192, 4352, 120.0,
                              2)) {
    level = SEQ_LEVEL_6_2;
  }

  for (int i = 0; i < MAX_NUM_OPERATING_POINTS; ++i) {
    seq_params->seq_level_idx[i] = level;
    // Set the maximum parameters for bitrate and buffer size for this profile,
    // level, and tier
    seq_params->op_params[i].bitrate = av1_max_level_bitrate(
        seq_params->profile, seq_params->seq_level_idx[i], seq_params->tier[i]);
    // Level with seq_level_idx = 31 returns a high "dummy" bitrate to pass the
    // check
    if (seq_params->op_params[i].bitrate == 0)
//      aom_internal_error(
//          &ppi->error, AOM_CODEC_UNSUP_BITSTREAM,
//          "AV1 does not support this combination of profile, level, and tier.");
    // Buffer size in bits/s is bitrate in bits/s * 1 s
    seq_params->op_params[i].buffer_size = seq_params->op_params[i].bitrate;
  }
}
#define DEFAULT_EXPLICIT_ORDER_HINT_BITS 7

static void cc_init_seq_coding_tools(cc_encoder_state_t *owner_ctx) {
  SequenceHeader *seq = &owner_ctx->seq_params;

    seq->sb_size=BLOCK_64X64;
    seq->mib_size=16;
    seq->mib_size_log2=4;
    seq->subsampling_x = 1;
    seq->subsampling_y = 1;
    seq->matrix_coefficients = AOM_CICP_MC_UNSPECIFIED;
    seq->bit_depth = AOM_BITS_8;
    seq->color_primaries = AOM_CICP_CP_UNSPECIFIED;
    seq->transfer_characteristics = AOM_CICP_TC_UNSPECIFIED;
    seq->matrix_coefficients = AOM_CICP_MC_UNSPECIFIED;

    
  seq->still_picture = 0;
  seq->reduced_still_picture_hdr = 0;
  seq->force_screen_content_tools = 1;
  seq->force_integer_mv = 0;
  seq->order_hint_info.enable_order_hint = false;
  seq->frame_id_numbers_present_flag = 0;
  if (seq->reduced_still_picture_hdr) {
    seq->order_hint_info.enable_order_hint = 0;
    seq->force_screen_content_tools = 2;
    seq->force_integer_mv = 2;
  }
    seq->order_hint_info.order_hint_bits_minus_1 =
        seq->order_hint_info.enable_order_hint
            ? DEFAULT_EXPLICIT_ORDER_HINT_BITS - 1
            : -1;

  seq->max_frame_width = owner_ctx->width;
  seq->max_frame_height = owner_ctx->height;
  seq->num_bits_width =
      (seq->max_frame_width > 1) ? get_msb(seq->max_frame_width - 1) + 1 : 1;
  seq->num_bits_height =
      (seq->max_frame_height > 1) ? get_msb(seq->max_frame_height - 1) + 1 : 1;
  assert(seq->num_bits_width <= 16);
  assert(seq->num_bits_height <= 16);

  seq->frame_id_length = FRAME_ID_LENGTH;
  seq->delta_frame_id_length = DELTA_FRAME_ID_LENGTH;

  seq->enable_dual_filter = 0;
  seq->order_hint_info.enable_dist_wtd_comp = false;
  seq->order_hint_info.enable_dist_wtd_comp &=
      seq->order_hint_info.enable_order_hint;
  seq->order_hint_info.enable_ref_frame_mvs = true;
  seq->order_hint_info.enable_ref_frame_mvs &=
      seq->order_hint_info.enable_order_hint;
  seq->enable_superres = 0;
  seq->enable_cdef =  0;
  seq->enable_restoration = 0;
  seq->enable_warped_motion = 0;
  seq->enable_interintra_compound = 0;
  seq->enable_masked_compound = 0;
  seq->enable_intra_edge_filter = 1;
  seq->enable_filter_intra = 0;

  cc_set_bitstream_level_tier(seq, owner_ctx->width, owner_ctx->height,
                           30);

  if (seq->operating_points_cnt_minus_1 == 0) {
    seq->operating_point_idc[0] = 0;
  } else {
  }
}
static void cc_loop_filter_init(cc_encoder_state_t *owner_ctx)
{
    loop_filter_info_n *lfi = &owner_ctx->lf_info;
    struct loopfilter *lf = &owner_ctx->lf;
    int lvl;

    // init limits for given sharpness
    update_sharpness(lfi, lf->sharpness_level);

    // init hev threshold const vectors
    for (lvl = 0; lvl <= MAX_LOOP_FILTER; lvl++)
      memset(lfi->lfthr[lvl].hev_thr, (lvl >> 4), SIMD_WIDTH);
}
void* cc_encode_init(
    int width,
    int height,
    unsigned char *yuv_stream
)
{
    cc_encoder_state_t *owner_ctx;
    
    owner_ctx = aom_calloc(1,sizeof(cc_encoder_state_t));
    memset(owner_ctx,0,sizeof(cc_encoder_state_t));
    
    owner_ctx->width = width;
    owner_ctx->height = height;
    owner_ctx->framerate = 30;
    owner_ctx->mi_width = ALIGN_POWER_OF_TWO(width, 3) >> MI_SIZE_LOG2;
    owner_ctx->mi_height = ALIGN_POWER_OF_TWO(height, 3) >> MI_SIZE_LOG2;
    owner_ctx->yuv_stream =yuv_stream;
    owner_ctx->sb_size = 64;
    owner_ctx->gf_frame_index = 0;
    owner_ctx->frame_number = 0;
    owner_ctx->total_frame_counter = 0;
    
    owner_ctx->sb_info = aom_calloc(1,sizeof(cc_sb_info_t));
    owner_ctx->w = (aom_writer *)aom_calloc(1, sizeof(aom_writer));
    owner_ctx->kf_interval = 100;
    
    cc_encode_create_frame(&owner_ctx->recon_yuv,width,height,64);
    for (int i = 0; i < REF_FRAMES; ++i)
        cc_encode_create_frame(&owner_ctx->ref_frame_bufs[i],width,height,64);
    owner_ctx->ref_yuv = owner_ctx->ref_frame_bufs[0];
    cc_encode_create_frame(&owner_ctx->cur_yuv,width,height,0);
    cc_encode_create_frame(&owner_ctx->last_yuv,width,height,0);
    
    
    
    owner_ctx->mi_grid_base = (MB_MODE_INFO**)aom_calloc(1,sizeof(MB_MODE_INFO*)*(owner_ctx->mi_width)*(owner_ctx->mi_height));
    owner_ctx->mi_grid_base_stride =(owner_ctx->mi_width);
    for(int i=0;i<(owner_ctx->mi_width)*(owner_ctx->mi_height);i++)
    {
        owner_ctx->mi_grid_base[i]=(MB_MODE_INFO*)aom_calloc(1,sizeof(MB_MODE_INFO));
        memset(owner_ctx->mi_grid_base[i],0,sizeof(MB_MODE_INFO));
    }
//    pccAv1->mi_grid_base[0]= (MB_MODE_INFO*)malloc(sizeof(MB_MODE_INFO)*(pccAv1->width>>2)*(pccAv1->height>>2));
//    for(int i=1;i<(pccAv1->width>>2)*(pccAv1->height>>2);i++)
//        pccAv1->mi_grid_base[i]=pccAv1->mi_grid_base[i-1]+sizeof(MB_MODE_INFO);

    cc_alloc_txb_buf(owner_ctx);

    init_intra_predictors_internal();
    
    av1_build_quantizer(AOM_BITS_8,0,0,0,0,0,&(owner_ctx->enc_quant_dequant_params.quants),&(owner_ctx->enc_quant_dequant_params.dequants));
    
    cc_init_seq_coding_tools(owner_ctx);
    
    CommonContexts *const above_contexts = &owner_ctx->above_contexts;
    av1_alloc_above_context_buffers(above_contexts, 1, owner_ctx->mi_width, 3);
    
    owner_ctx->fc= (FRAME_CONTEXT *)aom_memalign(32, sizeof(*owner_ctx->fc));
    owner_ctx->default_frame_context=
        (FRAME_CONTEXT *)aom_memalign(32, sizeof(*owner_ctx->default_frame_context));
    memset(owner_ctx->fc, 0, sizeof(*owner_ctx->fc));
    memset(owner_ctx->default_frame_context, 0, sizeof(*owner_ctx->default_frame_context));

    memset(owner_ctx->update_type, 0, sizeof(owner_ctx->update_type));
    memset(owner_ctx->arf_src_offset, 0, sizeof(owner_ctx->arf_src_offset));
    memset(owner_ctx->frame_parallel_level, 0, sizeof(owner_ctx->frame_parallel_level));
    for(int i=0;i<REF_FRAMES;i++)
    {
        memset(&owner_ctx->init_ref_bufs[i], 0, sizeof(RefCntBuffer));
        owner_ctx->ref_frame_map[i]= &owner_ctx->init_ref_bufs[i];
        owner_ctx->remapped_ref_idx[i]=0;
        owner_ctx->refresh[i]=0;
        owner_ctx->fb_of_context_type[i]=0;
        owner_ctx->neighbors_ref_counts[i]=0;
    }
    
    for(int i=0;i<INTER_REFS_PER_FRAME;i++)
    {
        owner_ctx->scaled_ref_buf[i]=0;
    }
    owner_ctx->buffer_pool = (BufferPool *)aom_calloc(1, sizeof(BufferPool));
    owner_ctx->buffer_pool->frame_bufs=aom_calloc(1,sizeof(RefCntBuffer)*FRAME_BUFFERS);
    
    cc_loop_filter_init(owner_ctx);
    
    owner_ctx->frames_since_key = 0;
    
    owner_ctx->encoding_stage = 1;
    owner_ctx->full_yuv_eval = 0;
    owner_ctx->tree_depth = 0;
    owner_ctx->rdo_scratch = aom_calloc(1, sizeof(cc_rdo_scratch_t));

    return owner_ctx;
}

void cc_encode_free(cc_encoder_state_t *enc_ctx)
{
    if (enc_ctx == NULL) return;
    extern void av1_free_above_context_buffers(CommonContexts *above_contexts);
    cc_frame_buf_t *frames[3] = {enc_ctx->recon_yuv, enc_ctx->cur_yuv, enc_ctx->last_yuv};
    for (int f = 0; f < 3; ++f) {
        cc_frame_buf_t *fr = frames[f];
        if (fr) {
            for (int p = 0; p < 3; ++p) free(fr->yuv[p]);
            free(fr);
        }
    }
    for (int i = 0; i < REF_FRAMES; ++i) {
        cc_frame_buf_t *fr = enc_ctx->ref_frame_bufs[i];
        if (fr) {
            for (int p = 0; p < 3; ++p) free(fr->yuv[p]);
            free(fr);
        }
    }
    if (enc_ctx->mi_grid_base) {
        const int n = enc_ctx->mi_width * enc_ctx->mi_height;
        for (int i = 0; i < n; ++i) aom_free(enc_ctx->mi_grid_base[i]);
        aom_free(enc_ctx->mi_grid_base);
    }
    aom_free(enc_ctx->sb_info);
    if (enc_ctx->w) aom_free(enc_ctx->w);
    aom_free(enc_ctx->coeff_buffer_base);
    aom_free(enc_ctx->coeff_buffer_pool.tcoeff);
    aom_free(enc_ctx->coeff_buffer_pool.eobs);
    aom_free(enc_ctx->coeff_buffer_pool.entropy_ctx);
    av1_free_above_context_buffers(&enc_ctx->above_contexts);
    aom_free(enc_ctx->fc);
    aom_free(enc_ctx->default_frame_context);
    if (enc_ctx->buffer_pool) {
        aom_free(enc_ctx->buffer_pool->frame_bufs);
        aom_free(enc_ctx->buffer_pool);
    }
    free(enc_ctx->std_refs_cm);
    free(enc_ctx->std_refs_cur_buf);
    if (enc_ctx->rdo_scratch) {
        free(((cc_rdo_scratch_t *)enc_ctx->rdo_scratch)->ec_buf);
        aom_free(((cc_rdo_scratch_t *)enc_ctx->rdo_scratch)->replay_cache);
    }
    aom_free(enc_ctx->rdo_scratch);
    aom_free(enc_ctx);
}

void cc_set_cur_frame(
    unsigned char *input_yuv_buf,
    cc_encoder_state_t * enc_handle
)
{
    unsigned char *src_byte_ptr = input_yuv_buf;

    for(int i=0;i<3;i++){
        memcpy(enc_handle->last_yuv->yuv[i],enc_handle->cur_yuv->yuv[i],enc_handle->cur_yuv->width[i]*enc_handle->cur_yuv->height[i]);

        memcpy(enc_handle->cur_yuv->yuv[i],src_byte_ptr, enc_handle->cur_yuv->width[i]*enc_handle->cur_yuv->height[i]);
        src_byte_ptr+=enc_handle->cur_yuv->width[i]*enc_handle->cur_yuv->height[i];

    }
}


static INLINE int cc_encode_show_existing_frame(const cc_encoder_state_t * enc_handle) {
  return enc_handle->show_existing_frame;
}
static INLINE int cc_frame_is_intra_only(const cc_encoder_state_t *const enc_handle) {
  return enc_handle->current_frame.frame_type == KEY_FRAME ||
    enc_handle->current_frame.frame_type == INTRA_ONLY_FRAME;
}
static INLINE int cc_frame_is_sframe(const cc_encoder_state_t *cm) {
  return cm->current_frame.frame_type == S_FRAME;
}
static INLINE int cc_av1_superres_scaled(const cc_encoder_state_t *cm) {
  // Note: for some corner cases (e.g. cm->width of 1), there may be no scaling
  // required even though cm->superres_scale_denominator != SCALE_NUMERATOR.
  // So, the following check is more accurate.
  return !(cm->width == cm->superres_upscaled_width);
}
static INLINE int cc_av1_resize_scaled(const cc_encoder_state_t *cm) {
  return !(cm->superres_upscaled_width == cm->render_width &&
           cm->superres_upscaled_height == cm->render_height);
}

static AOM_INLINE void cc_write_render_size(const cc_encoder_state_t *cm,
                                         struct aom_write_bit_buffer *wb) {
  const int scaling_active = cc_av1_resize_scaled(cm);
  aom_wb_write_bit(wb, scaling_active);
  if (scaling_active) {
    aom_wb_write_literal(wb, cm->render_width - 1, 16);
    aom_wb_write_literal(wb, cm->render_height - 1, 16);
  }
}

static AOM_INLINE void cc_write_superres_scale(const cc_encoder_state_t *const cm,
                                            struct aom_write_bit_buffer *wb) {
  const SequenceHeader *const seq_params = &(cm->seq_params);
  if (!seq_params->enable_superres) {
    assert(cm->superres_scale_denominator == SCALE_NUMERATOR);
    return;
  }

  // First bit is whether to to scale or not
  if (cm->superres_scale_denominator == SCALE_NUMERATOR) {
    aom_wb_write_bit(wb, 0);  // no scaling
  } else {
    aom_wb_write_bit(wb, 1);  // scaling, write scale factor
    assert(cm->superres_scale_denominator >= SUPERRES_SCALE_DENOMINATOR_MIN);
    assert(cm->superres_scale_denominator <
           SUPERRES_SCALE_DENOMINATOR_MIN + (1 << SUPERRES_SCALE_BITS));
    aom_wb_write_literal(
        wb, cm->superres_scale_denominator - SUPERRES_SCALE_DENOMINATOR_MIN,
        SUPERRES_SCALE_BITS);
  }
}

static AOM_INLINE void cc_write_frame_size(const cc_encoder_state_t *cm,
                                        int frame_size_override,
                                        struct aom_write_bit_buffer *wb) {
  const int coded_width = cm->superres_upscaled_width - 1;
  const int coded_height = cm->superres_upscaled_height - 1;

  if (frame_size_override) {
    const SequenceHeader *seq_params = &(cm->seq_params);
    int num_bits_width = seq_params->num_bits_width;
    int num_bits_height = seq_params->num_bits_height;
    aom_wb_write_literal(wb, coded_width, num_bits_width);
    aom_wb_write_literal(wb, coded_height, num_bits_height);
  }

  cc_write_superres_scale(cm, wb);
  cc_write_render_size(cm, wb);
}
static AOM_INLINE void cc_write_delta_q(struct aom_write_bit_buffer *wb,
                                     int delta_q) {
  if (delta_q != 0) {
    aom_wb_write_bit(wb, 1);
    aom_wb_write_inv_signed_literal(wb, delta_q, 6);
  } else {
    aom_wb_write_bit(wb, 0);
  }
}
static AOM_INLINE void cc_encode_quantization(
    const CommonQuantParams *const quant_params, int num_planes,
    bool separate_uv_delta_q, struct aom_write_bit_buffer *wb) {
  aom_wb_write_literal(wb, quant_params->base_qindex, QINDEX_BITS);
  cc_write_delta_q(wb, quant_params->y_dc_delta_q);
  if (num_planes > 1) {
    int diff_uv_delta =
        (quant_params->u_dc_delta_q != quant_params->v_dc_delta_q) ||
        (quant_params->u_ac_delta_q != quant_params->v_ac_delta_q);
    if (separate_uv_delta_q) aom_wb_write_bit(wb, diff_uv_delta);
    cc_write_delta_q(wb, quant_params->u_dc_delta_q);
    cc_write_delta_q(wb, quant_params->u_ac_delta_q);
    if (diff_uv_delta) {
      cc_write_delta_q(wb, quant_params->v_dc_delta_q);
      cc_write_delta_q(wb, quant_params->v_ac_delta_q);
    }
  }
  aom_wb_write_bit(wb, quant_params->using_qmatrix);
  if (quant_params->using_qmatrix) {
    aom_wb_write_literal(wb, quant_params->qmatrix_level_y, QM_LEVEL_BITS);
    aom_wb_write_literal(wb, quant_params->qmatrix_level_u, QM_LEVEL_BITS);
    if (!separate_uv_delta_q)
      assert(quant_params->qmatrix_level_u == quant_params->qmatrix_level_v);
    else
      aom_wb_write_literal(wb, quant_params->qmatrix_level_v, QM_LEVEL_BITS);
  }
}

static AOM_INLINE void cc_encode_loopfilter(cc_encoder_state_t *cm,
                                         struct aom_write_bit_buffer *wb) {
  assert(!cm->features.coded_lossless);
  if (cm->features.allow_intrabc) return;
  const int num_planes = 3;
  struct loopfilter *lf = &cm->lf;

  // Encode the loop filter level and type
  aom_wb_write_literal(wb, lf->filter_level[0], 6);
  aom_wb_write_literal(wb, lf->filter_level[1], 6);
  if (num_planes > 1) {
    if (lf->filter_level[0] || lf->filter_level[1]) {
      aom_wb_write_literal(wb, lf->filter_level_u, 6);
      aom_wb_write_literal(wb, lf->filter_level_v, 6);
    }
  }
  aom_wb_write_literal(wb, lf->sharpness_level, 3);

  aom_wb_write_bit(wb, lf->mode_ref_delta_enabled);

  // Write out loop filter deltas applied at the MB level based on mode or
  // ref frame (if they are enabled), only if there is information to write.
//  int meaningful = is_mode_ref_delta_meaningful(cm);
    int meaningful = 0;
  aom_wb_write_bit(wb, meaningful);
  if (!meaningful) {
    return;
  }
}

static AOM_INLINE void cc_encode_cdef(const cc_encoder_state_t *cm,
                                   struct aom_write_bit_buffer *wb) {
  assert(!cm->features.coded_lossless);
  if (!cm->seq_params.enable_cdef) return;
  if (cm->features.allow_intrabc) return;
  const int num_planes = 3;// av1_num_planes(cm);
  int i;
  aom_wb_write_literal(wb, cm->cdef_info.cdef_damping - 3, 2);
  aom_wb_write_literal(wb, cm->cdef_info.cdef_bits, 2);
  for (i = 0; i < cm->cdef_info.nb_cdef_strengths; i++) {
    aom_wb_write_literal(wb, cm->cdef_info.cdef_strengths[i],
                         CDEF_STRENGTH_BITS);
    if (num_planes > 1)
      aom_wb_write_literal(wb, cm->cdef_info.cdef_uv_strengths[i],
                           CDEF_STRENGTH_BITS);
  }
}
int cc_write_uncompressed_header_obu(
    cc_encoder_state_t * enc_handle,
    struct aom_write_bit_buffer *saved_wb,
    struct aom_write_bit_buffer *wb)
{
    (void)saved_wb;
  const SequenceHeader *const seq_params = &enc_handle->seq_params;
  const CommonQuantParams *quant_params = &enc_handle->quant_params;
  CurrentFrame *const current_frame = &enc_handle->current_frame;
  FeatureFlags *const features = &enc_handle->features;

  current_frame->frame_refs_short_signaling = 0;

  if (!seq_params->reduced_still_picture_hdr) {
    if (cc_encode_show_existing_frame(enc_handle)) {
    } else {
      aom_wb_write_bit(wb, 0);  // show_existing_frame
    }

    aom_wb_write_literal(wb, current_frame->frame_type, 2);

    aom_wb_write_bit(wb, enc_handle->show_frame);
    if (enc_handle->show_frame) {
      if (seq_params->decoder_model_info_present_flag &&
          seq_params->timing_info.equal_picture_interval == 0)
//        write_tu_pts_info(cm, wb);
          ;
    } else {
//      aom_wb_write_bit(wb, enc_handle->showable_frame);
    }
//    if (frame_is_sframe(cm))
      if(false)
    {
      assert(features->error_resilient_mode);
    } else if (!(current_frame->frame_type == KEY_FRAME && enc_handle->show_frame)) {
      aom_wb_write_bit(wb, features->error_resilient_mode);
    }
  }
  aom_wb_write_bit(wb, features->disable_cdf_update);

  if (seq_params->force_screen_content_tools == 2) {
    aom_wb_write_bit(wb, features->allow_screen_content_tools);
  } else {
    assert(features->allow_screen_content_tools ==
           seq_params->force_screen_content_tools);
  }

  if (features->allow_screen_content_tools) {
    if (seq_params->force_integer_mv == 2) {
      aom_wb_write_bit(wb, features->cur_frame_force_integer_mv);
    } else {
      assert(features->cur_frame_force_integer_mv ==
             seq_params->force_integer_mv);
    }
  } else {
    assert(features->cur_frame_force_integer_mv == 0);
  }

  int frame_size_override_flag = 0;

  if (seq_params->reduced_still_picture_hdr) {
//    assert(cm->superres_upscaled_width == seq_params->max_frame_width &&
//           cm->superres_upscaled_height == seq_params->max_frame_height);
  } else {
    if (seq_params->frame_id_numbers_present_flag) {
//      int frame_id_len = seq_params->frame_id_length;
//      aom_wb_write_literal(wb, cm->current_frame_id, frame_id_len);
    }

//    if (cm->superres_upscaled_width > seq_params->max_frame_width ||
//        cm->superres_upscaled_height > seq_params->max_frame_height) {
//      aom_internal_error(cm->error, AOM_CODEC_UNSUP_BITSTREAM,
//                         "Frame dimensions are larger than the maximum values");
//    }

      frame_size_override_flag = 0;
//        frame_is_sframe(cm)
//            ? 1
//            : (cm->superres_upscaled_width != seq_params->max_frame_width ||
//               cm->superres_upscaled_height != seq_params->max_frame_height);
    if (!cc_frame_is_sframe(enc_handle)) aom_wb_write_bit(wb, frame_size_override_flag);

    if (seq_params->order_hint_info.enable_order_hint)
      aom_wb_write_literal(
          wb, current_frame->order_hint,
          seq_params->order_hint_info.order_hint_bits_minus_1 + 1);

    if (!features->error_resilient_mode &&
        (enc_handle->current_frame.frame_type != KEY_FRAME )) {
      aom_wb_write_literal(wb, features->primary_ref_frame, PRIMARY_REF_BITS);
    }
  }
  // Shown keyframes and switch-frames automatically refreshes all reference
  // frames.  For all other frame types, we need to write refresh_frame_flags.
  if ((current_frame->frame_type == KEY_FRAME && !enc_handle->show_frame) ||
      current_frame->frame_type == INTER_FRAME ||
      current_frame->frame_type == INTRA_ONLY_FRAME)
    aom_wb_write_literal(wb, current_frame->refresh_frame_flags, REF_FRAMES);


  if (current_frame->frame_type == KEY_FRAME) {
    cc_write_frame_size(enc_handle, frame_size_override_flag, wb);
    assert(!cc_av1_superres_scaled(enc_handle) || !features->allow_intrabc);
    if (features->allow_screen_content_tools && !cc_av1_superres_scaled(enc_handle))
      aom_wb_write_bit(wb, features->allow_intrabc);
  } else {
    if (current_frame->frame_type == INTRA_ONLY_FRAME) {
      cc_write_frame_size(enc_handle, frame_size_override_flag, wb);
      assert(!cc_av1_superres_scaled(enc_handle) || !features->allow_intrabc);
      if (features->allow_screen_content_tools && !cc_av1_superres_scaled(enc_handle))
        aom_wb_write_bit(wb, features->allow_intrabc);
    }
#if 1
    else if (current_frame->frame_type == INTER_FRAME ||
             current_frame->frame_type == S_FRAME) {
      MV_REFERENCE_FRAME ref_frame;

      // NOTE: Error resilient mode turns off frame_refs_short_signaling
      //       automatically.
#define FRAME_REFS_SHORT_SIGNALING 0
#if FRAME_REFS_SHORT_SIGNALING
      current_frame->frame_refs_short_signaling =
          seq_params->order_hint_info.enable_order_hint;
#endif  // FRAME_REFS_SHORT_SIGNALING

      if (current_frame->frame_refs_short_signaling) {
        // NOTE(zoeliu@google.com):
        //   An example solution for encoder-side implementation on frame refs
        //   short signaling, which is only turned on when the encoder side
        //   decision on ref frames is identical to that at the decoder side.
//        current_frame->frame_refs_short_signaling =
//            check_frame_refs_short_signaling(cm);
      }

      if (seq_params->order_hint_info.enable_order_hint)
        aom_wb_write_bit(wb, current_frame->frame_refs_short_signaling);

      if (current_frame->frame_refs_short_signaling) {
//        const int lst_ref = get_ref_frame_map_idx(cm, LAST_FRAME);
//        aom_wb_write_literal(wb, lst_ref, REF_FRAMES_LOG2);
//
//        const int gld_ref = get_ref_frame_map_idx(cm, GOLDEN_FRAME);
//        aom_wb_write_literal(wb, gld_ref, REF_FRAMES_LOG2);
      }

      for (ref_frame = LAST_FRAME; ref_frame <= ALTREF_FRAME; ++ref_frame) {
//        assert(get_ref_frame_map_idx(cm, ref_frame) != INVALID_IDX);
        if (!current_frame->frame_refs_short_signaling)
          aom_wb_write_literal(wb,cc_get_ref_frame_map_idx(enc_handle, ref_frame),
                               REF_FRAMES_LOG2);
      }

      if (!features->error_resilient_mode && frame_size_override_flag) {
//        write_frame_size_with_refs(cm, wb);
      } else {
//        write_frame_size(cm, frame_size_override_flag, wb);
          cc_write_frame_size(enc_handle, frame_size_override_flag, wb);
      }

      if (!features->cur_frame_force_integer_mv)
        aom_wb_write_bit(wb, features->allow_high_precision_mv);
      write_frame_interp_filter(features->interp_filter, wb);
      aom_wb_write_bit(wb, features->switchable_motion_mode);
//      if (frame_might_allow_ref_frame_mvs(cm)) {
//        aom_wb_write_bit(wb, features->allow_ref_frame_mvs);
//      } else {
//        assert(features->allow_ref_frame_mvs == 0);
//      }
    }
#endif
  }

    const int might_bwd_adapt = !(seq_params->reduced_still_picture_hdr) &&
                                !(features->disable_cdf_update);
//    if (cm->tiles.large_scale)
//      assert(features->refresh_frame_context == REFRESH_FRAME_CONTEXT_DISABLED);

    if (might_bwd_adapt) {
      aom_wb_write_bit(
          wb, features->refresh_frame_context == REFRESH_FRAME_CONTEXT_DISABLED);
    }

    {
        const int mib_log2 = seq_params->mib_size_log2;
        const int sb_size_log2 = mib_log2 + MI_SIZE_LOG2;
        const int sb_cols = CEIL_POWER_OF_TWO(enc_handle->mi_width, mib_log2);
        const int sb_rows = CEIL_POWER_OF_TWO(enc_handle->mi_height, mib_log2);
        const int max_width_sb = 4096 >> sb_size_log2;
        const int max_tile_area_sb = (4096 * 2304) >> (2 * sb_size_log2);
        int min_log2_cols = 0; while ((max_width_sb << min_log2_cols) < sb_cols) min_log2_cols++;
        int max_log2_cols = 0; while ((1 << max_log2_cols) < AOMMIN(sb_cols, MAX_TILE_COLS)) max_log2_cols++;
        int max_log2_rows = 0; while ((1 << max_log2_rows) < AOMMIN(sb_rows, MAX_TILE_ROWS)) max_log2_rows++;
        int min_log2 = 0; while ((max_tile_area_sb << min_log2) < (sb_cols * sb_rows)) min_log2++;
        min_log2 = AOMMAX(min_log2, min_log2_cols);
        const int log2_cols = min_log2_cols;
        const int min_log2_rows = AOMMAX(min_log2 - log2_cols, 0);

        aom_wb_write_bit(wb, 1); // uniform_tile_spacing_flag = 1
        if (min_log2_cols < max_log2_cols) aom_wb_write_bit(wb, 0);
        if (min_log2_rows < max_log2_rows) aom_wb_write_bit(wb, 0);
    }
    
    cc_encode_quantization(quant_params, 3,
                        enc_handle->seq_params.separate_uv_delta_q, wb);
//    encode_segmentation(cm, wb);
    // seg->enabled
    aom_wb_write_bit(wb,0);


    const DeltaQInfo *const delta_q_info = &enc_handle->delta_q_info;
    if (delta_q_info->delta_q_present_flag) assert(quant_params->base_qindex > 0);
    if (quant_params->base_qindex > 0) {
      aom_wb_write_bit(wb, delta_q_info->delta_q_present_flag);
      if (delta_q_info->delta_q_present_flag) {
        aom_wb_write_literal(wb, get_msb(delta_q_info->delta_q_res), 2);
          enc_handle->current_base_qindex = quant_params->base_qindex;
        if (features->allow_intrabc)
          assert(delta_q_info->delta_lf_present_flag == 0);
        else
          aom_wb_write_bit(wb, delta_q_info->delta_lf_present_flag);
//        if (delta_q_info->delta_lf_present_flag) {
//          aom_wb_write_literal(wb, get_msb(delta_q_info->delta_lf_res), 2);
//          aom_wb_write_bit(wb, delta_q_info->delta_lf_multi);
//          av1_reset_loop_filter_delta(xd, av1_num_planes(cm));
//        }
      }
    }

    if (features->all_lossless) {
//      assert(!av1_superres_scaled(cm));
    } else {
      if (!features->coded_lossless) {
        cc_encode_loopfilter(enc_handle, wb);
        cc_encode_cdef(enc_handle, wb);
      }
//      encode_restoration_mode(cm, wb);
    }

    // Write TX mode
    if (features->coded_lossless)
      assert(features->tx_mode == ONLY_4X4);
    else
      aom_wb_write_bit(wb, features->tx_mode == TX_MODE_SELECT);

    if (!cc_frame_is_intra_only(enc_handle)) {
      const int use_hybrid_pred =
          current_frame->reference_mode == REFERENCE_MODE_SELECT;

      aom_wb_write_bit(wb, use_hybrid_pred);
    }

//    if (current_frame->skip_mode_info.skip_mode_allowed)
//      aom_wb_write_bit(wb, current_frame->skip_mode_info.skip_mode_flag);

    if (!features->error_resilient_mode && !cc_frame_is_intra_only(enc_handle) &&
        enc_handle->seq_params.enable_warped_motion) {
        aom_wb_write_bit(wb, features->allow_warped_motion);
    }
    
    aom_wb_write_bit(wb, features->reduced_tx_set_used);

//    if (!frame_is_intra_only(enc_handle)) write_global_motion(cpi, wb);
    if (!cc_frame_is_intra_only(enc_handle))
    {
        for (int frame = LAST_FRAME; frame <= ALTREF_FRAME; ++frame)
            aom_wb_write_bit(wb, 0 /*type != IDENTITY*/);
    }

//    if (seq_params->film_grain_params_present &&
//        (enc_handle->show_frame || enc_handle->showable_frame))
//      write_film_grain_params(cpi, wb);

//    if (cm->tiles.large_scale) write_ext_tile_info(cm, saved_wb, wb);
    return aom_wb_bytes_written(wb);
    
}
 uint32_t cc_write_tile_group_header(uint8_t *const dst, int start_tile,
                                        int end_tile, int tiles_log2,
                                        int tile_start_and_end_present_flag) {
  struct aom_write_bit_buffer wb = { dst, 0 };
  uint32_t size = 0;

  if (!tiles_log2) return size;

  aom_wb_write_bit(&wb, tile_start_and_end_present_flag);

  if (tile_start_and_end_present_flag) {
    aom_wb_write_literal(&wb, start_tile, tiles_log2);
    aom_wb_write_literal(&wb, end_tile, tiles_log2);
  }

  size = aom_wb_bytes_written(&wb);
  return size;
}
