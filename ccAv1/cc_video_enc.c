//
//  cc_video_enc.c
//  aom
//
//  Created by wang kai on 2022/12/21.
//
#include <math.h>
#include "common/ivfenc.h"
#include "aom_dsp/bitwriter_buffer.h"
#include "av1/common/token_cdfs.h"
#include "common/args.h"

#include "cc_video_enc.h"
#include "cc_video_intra_prediction.h"
#include "cc_video_inter_prediction.h"
#include "cc_write_bitstream.h"
#include "cc_video_frame.h"
#include "cc_bitrate_control.h"

FILE *dumpBitstream=NULL;
FILE *dumpData=NULL;
int counter1=0;

#if (DEBUG_MODE==1)
FILE *debugData_spec = NULL;
FILE *debugData_colormap_spec = NULL;
#endif

#if (DEBUG_MODE==2)
FILE *debugData = NULL;
FILE *debugData_colormap = NULL;
#endif

FILE *enc_dec_debug = NULL;

extern void init_intra_predictors_internal(void);
extern size_t av1_obu_memmove(size_t obu_header_size, size_t obu_payload_size,uint8_t *data);
extern int get_q_ctx(int q);
extern void write_frame_interp_filter(InterpFilter filter, struct aom_write_bit_buffer *wb) ;
extern const nmv_context default_nmv_context;
extern void update_sharpness(loop_filter_info_n *lfi, int sharpness_lvl);
extern void set_default_lf_deltas(struct loopfilter *lf);
extern int quantizer_to_qindex[];

int *pEncoding_stage;

BLOCK_SIZE getBsize(int block_size)
{
    BLOCK_SIZE bsize;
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

int cc_encode_SB(
int block_x,
int block_y,
int block_size,
ccAv1_s *ccAv1)
{
    int err = 0;
    PARTITION_TYPE partition=PARTITION_NONE;
    
#if (DEBUG_MODE==3)
    if(block_size>=16)
    {
        partition = cc_get_partition_bySearch_Depth_First(block_x,block_y,block_size,ccAv1);
//        partition = cc_get_partition_bySearch_Breadth_First(block_x,block_y,block_size,ccAv1);
//        partition = cc_get_partition_byVariance(block_x,block_y,block_size,ccAv1);
    }
#else
    partition = cc_get_partition(block_x,block_y,block_size,ccAv1);
#endif
    
    cc_write_partition(ccAv1,partition,block_x,block_y,getBsize(block_size));

    if(partition==PARTITION_SPLIT){
        block_size>>=1;
        for(int j=0;j<2;j++){
            for(int i=0;i<2;i++){
                cc_encode_SB(block_x+i*block_size,block_y+j*block_size,block_size,ccAv1);                
            }
        }
    }else{
        {
//            fprintf(dumpData,"%d,%d,%d\n", (block_y)>>2, (block_x)>>2, bsize);
//            fflush(dumpData);
        }

        cc_encode_block(block_x,block_y,block_size,ccAv1);
        cc_updata_partition_context(ccAv1, block_y>>2,block_x>>2, getBsize(block_size));
        
//        ccAv1->pccAv1_SB->pixel_offset[0]+=block_size*block_size;
//        ccAv1->pccAv1_SB->pixel_offset[1]+=block_size*block_size>>2;
//        ccAv1->pccAv1_SB->pixel_offset[2]+=block_size*block_size>>2;
    }
    
    return err;
}

void cc_zero_above_context(ccAv1_s *ccAv1,
                          int mi_col_start, int mi_col_end,
                          const int tile_row) {
  const SequenceHeader *const seq_params =&(ccAv1->seq_params);
  const int num_planes = 3;
  const int width = mi_col_end - mi_col_start;
  const int aligned_width =
      ALIGN_POWER_OF_TWO(width, seq_params->mib_size_log2);
  const int offset_y = mi_col_start;
  const int width_y = aligned_width;
  const int offset_uv = offset_y >> seq_params->subsampling_x;
  const int width_uv = width_y >> seq_params->subsampling_x;
  CommonContexts *const above_contexts = &ccAv1->above_contexts;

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
 void cc_zero_left_context(ccAv1_s *ccAv1) {
  av1_zero(ccAv1->left_entropy_context);
  av1_zero(ccAv1->left_partition_context);

  memset(ccAv1->left_txfm_context_buffer, tx_size_high[TX_SIZES_LARGEST],
         sizeof(ccAv1->left_txfm_context_buffer));
}
void cc_av1_default_coef_probs(ccAv1_s *ccAv1) {
  const int index = get_q_ctx(ccAv1->quant_params.base_qindex);
#if CONFIG_ENTROPY_STATS
  cm->coef_cdf_category = index;
#endif

  av1_copy(ccAv1->fc->txb_skip_cdf, av1_default_txb_skip_cdfs[index]);
  av1_copy(ccAv1->fc->eob_extra_cdf, av1_default_eob_extra_cdfs[index]);
  av1_copy(ccAv1->fc->dc_sign_cdf, av1_default_dc_sign_cdfs[index]);
  av1_copy(ccAv1->fc->coeff_br_cdf, av1_default_coeff_lps_multi_cdfs[index]);
  av1_copy(ccAv1->fc->coeff_base_cdf, av1_default_coeff_base_multi_cdfs[index]);
  av1_copy(ccAv1->fc->coeff_base_eob_cdf,
           av1_default_coeff_base_eob_multi_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf16, av1_default_eob_multi16_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf32, av1_default_eob_multi32_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf64, av1_default_eob_multi64_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf128, av1_default_eob_multi128_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf256, av1_default_eob_multi256_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf512, av1_default_eob_multi512_cdfs[index]);
  av1_copy(ccAv1->fc->eob_flag_cdf1024, av1_default_eob_multi1024_cdfs[index]);
}

int cc_encode_frame(
    ccAv1_s *ccAv1,
    uint8_t *output_frame_data
)
{
    int err = 0;
    int SB_size=ccAv1->SB_size;
    int width =ccAv1->width;
    int height = ccAv1->height;
    
    ccAv1->SB_width= (int)(width/SB_size)+((width%SB_size)>0);
    ccAv1->SB_height= (int)(height/SB_size)+((height%SB_size)>0);
    ccAv1->encoding_stage = 1;
    
    cc_clear_context(ccAv1);
    for(int i=0;i<(ccAv1->mi_width)*(ccAv1->mi_height);i++)
    {
        memset(ccAv1->mi_grid_base[i],0,sizeof(MB_MODE_INFO));
    }

    // init frame level
    cc_zero_above_context(ccAv1,0,ccAv1->mi_width,0);
    if(ccAv1->current_frame.frame_type == KEY_FRAME)
    {
        cc_av1_default_coef_probs(ccAv1);
        ccAv1->cur_frame->pyramid_level = 1;
    }
    else
    {
        cc_av1_scale_references(ccAv1);
        ccAv1->cur_frame->pyramid_level = 1;
    }
    ccAv1->cur_frame->display_order_hint = ccAv1->frame_number;
    av1_init_mode_probs(ccAv1->fc);
    set_default_lf_deltas(&ccAv1->lf);
    
    //av1_init_mv_probs
    ccAv1->fc->nmvc = default_nmv_context;
    ccAv1->fc->ndvc = default_nmv_context;

    
    if(1)
    {
        fprintf(dumpData,"primary_ref_frame %d,ref_frame_flags %d,refresh_frame_flags %d\n", ccAv1->features.primary_ref_frame, ccAv1->ref_frame_flags, ccAv1->current_frame.refresh_frame_flags);
        fflush(dumpData);

    }

//    ccAv1->current_frame.refresh_frame_flags = 2;
    ccAv1->tile_ctx = ccAv1->fc;
    
    ccAv1->w = malloc(sizeof(aom_writer));
    ccAv1->w->allow_update_cdf = 0;
    aom_start_encode(ccAv1->w, output_frame_data);
    
    for(int j=0;j<ccAv1->SB_height;j++){
        cc_zero_left_context(ccAv1);

        for (int i=0;i<ccAv1->SB_width;i++){
            ccAv1->pccAv1_SB->SB_size=SB_size;
            ccAv1->pccAv1_SB->sb_x=i;
            ccAv1->pccAv1_SB->sb_y=j;
            ccAv1->pccAv1_SB->pixel_offset[0] =
            ccAv1->pccAv1_SB->pixel_offset[1] =
            ccAv1->pccAv1_SB->pixel_offset[2] = 0;
            
            cc_analysis_SB(i*SB_size,j*SB_size,SB_size,ccAv1);
            cc_encode_SB(i*SB_size,j*SB_size,SB_size,ccAv1);
        }
    }
    
    if ((ccAv1->lf.filter_level[0] || ccAv1->lf.filter_level[1])){
        cc_loop_filter_frame(ccAv1);
    }
    aom_stop_encode(ccAv1->w);
    
    if(ccAv1->current_frame.frame_type != KEY_FRAME)
    {
        cc_release_scaled_references(ccAv1);
    }
    cc_refresh_reference_frames(ccAv1);
    cc_updata_ref_frame(ccAv1);
    cc_update_fb_of_context_type(ccAv1);
    cc_frame_padding(ccAv1->pRef_frame);

    return err;
}

int cc_encode_create_frame(
    ccAv1_frame_s **pframe,
    int width,
    int height,
    int padding
)
{
    *pframe = (ccAv1_frame_s*)malloc(sizeof(ccAv1_frame_s));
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
        (*pframe)->pYUV[i] = (unsigned char*)malloc((*pframe)->stride[i]*((*pframe)->height[i]+2*(*pframe)->padding[i]));
        (*pframe)->frame[i] = (*pframe)->pYUV[i]+((*pframe)->padding[i])*((*pframe)->stride[i]+1);
        memset((*pframe)->pYUV[i] ,128,(*pframe)->stride[i]*((*pframe)->height[i]+2*(*pframe)->padding[i]));
    }
    return 0;
}
void cc_clear_context(ccAv1_s* pccAv1)
{
    CoeffBufferPool *coeff_buf_pool = &pccAv1->coeff_buffer_pool;
    const int num_sb_rows = CEIL_POWER_OF_TWO(pccAv1->width, 6);
    const int num_sb_cols = CEIL_POWER_OF_TWO(pccAv1->height, 6);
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
    
}
static void cc_alloc_txb_buf(ccAv1_s *pccAv1) {
  CoeffBufferPool *coeff_buf_pool = &pccAv1->coeff_buffer_pool;
  const int num_sb_rows = CEIL_POWER_OF_TWO(pccAv1->width, 6);
  const int num_sb_cols = CEIL_POWER_OF_TWO(pccAv1->height, 6);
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
  pccAv1->coeff_buffer_base=
                  aom_malloc(sizeof(*pccAv1->coeff_buffer_base) * size);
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
        pccAv1->coeff_buffer_base[i].tcoeff[plane] = tcoeff_ptr;
        pccAv1->coeff_buffer_base[i].eobs[plane] = eob_ptr;
        pccAv1->coeff_buffer_base[i].entropy_ctx[plane] = entropy_ctx_ptr;
      tcoeff_ptr += max_sb_square;
      eob_ptr += max_sb_square / txb_unit_size;
      entropy_ctx_ptr += max_sb_square / txb_unit_size;
    }
  }
}
static INLINE int does_level_match(int width, int height, double fps,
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
  if (does_level_match(width, height, init_framerate, 512, 288, 30.0, 4)) {
    level = SEQ_LEVEL_2_0;
  } else if (does_level_match(width, height, init_framerate, 704, 396, 30.0,
                              4)) {
    level = SEQ_LEVEL_2_1;
  } else if (does_level_match(width, height, init_framerate, 1088, 612, 30.0,
                              4)) {
    level = SEQ_LEVEL_3_0;
  } else if (does_level_match(width, height, init_framerate, 1376, 774, 30.0,
                              4)) {
    level = SEQ_LEVEL_3_1;
  } else if (does_level_match(width, height, init_framerate, 2048, 1152, 30.0,
                              3)) {
    level = SEQ_LEVEL_4_0;
  } else if (does_level_match(width, height, init_framerate, 2048, 1152, 60.0,
                              3)) {
    level = SEQ_LEVEL_4_1;
  } else if (does_level_match(width, height, init_framerate, 4096, 2176, 30.0,
                              2)) {
    level = SEQ_LEVEL_5_0;
  } else if (does_level_match(width, height, init_framerate, 4096, 2176, 60.0,
                              2)) {
    level = SEQ_LEVEL_5_1;
  } else if (does_level_match(width, height, init_framerate, 4096, 2176, 120.0,
                              2)) {
    level = SEQ_LEVEL_5_2;
  } else if (does_level_match(width, height, init_framerate, 8192, 4352, 30.0,
                              2)) {
    level = SEQ_LEVEL_6_0;
  } else if (does_level_match(width, height, init_framerate, 8192, 4352, 60.0,
                              2)) {
    level = SEQ_LEVEL_6_1;
  } else if (does_level_match(width, height, init_framerate, 8192, 4352, 120.0,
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

void cc_init_seq_coding_tools(ccAv1_s *pccAv1) {
  SequenceHeader *seq = &pccAv1->seq_params;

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

  seq->max_frame_width = pccAv1->width;
  seq->max_frame_height = pccAv1->height;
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
  seq->enable_warped_motion = 1;
  seq->enable_interintra_compound = 0;
  seq->enable_masked_compound = 1;
  seq->enable_intra_edge_filter = 1;
  seq->enable_filter_intra = 0;

  cc_set_bitstream_level_tier(seq, pccAv1->width, pccAv1->height,
                           30);

  if (seq->operating_points_cnt_minus_1 == 0) {
    seq->operating_point_idc[0] = 0;
  } else {
    // Set operating_point_idc[] such that the i=0 point corresponds to the
    // highest quality operating point (all layers), and subsequent
    // operarting points (i > 0) are lower quality corresponding to
    // skip decoding enhancement  layers (temporal first).
//    int i = 0;
//    assert(seq->operating_points_cnt_minus_1 ==
//           (int)(ppi->number_spatial_layers * ppi->number_temporal_layers - 1));
//    for (unsigned int sl = 0; sl < 0; sl++) {
//      for (unsigned int tl = 0; tl < 0; tl++) {
//        seq->operating_point_idc[i] =
//            (~(~0u << (ppi->number_spatial_layers - sl)) << 8) |
//            ~(~0u << (ppi->number_temporal_layers - tl));
//        i++;
//      }
//    }
  }
}
void ccav1_loop_filter_init(ccAv1_s *pccAv1)
{
    loop_filter_info_n *lfi = &pccAv1->lf_info;
    struct loopfilter *lf = &pccAv1->lf;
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
    unsigned char *ucp_stream
)
{
    ccAv1_s *pccAv1;
    
    pccAv1 = aom_calloc(1,sizeof(ccAv1_s));
    memset(pccAv1,0,sizeof(ccAv1_s));
    
    pccAv1->width = width;
    pccAv1->height = height;
    pccAv1->framerate = 30;
    pccAv1->mi_width = width>>2;
    pccAv1->mi_height = height>>2;
    pccAv1->ucp_stream =ucp_stream;
    pccAv1->SB_size = 64;
    pccAv1->gf_frame_index = 0;
    pccAv1->frame_number = 0;
    pccAv1->total_frame_counter = 0;
    
    pccAv1->pccAv1_SB = aom_calloc(1,sizeof(ccAv1_SB_s));
    
    cc_encode_create_frame(&pccAv1->pRecon_frame,width,height,64);
    cc_encode_create_frame(&pccAv1->pRef_frame,width,height,64);
    cc_encode_create_frame(&pccAv1->pCur_frame,width,height,0);
    cc_encode_create_frame(&pccAv1->pLast_frame,width,height,0);
    
    
    
    pccAv1->mi_grid_base = (MB_MODE_INFO**)aom_calloc(1,sizeof(MB_MODE_INFO*)*(pccAv1->mi_width)*(pccAv1->mi_height));
    pccAv1->mi_grid_base_stride =(pccAv1->mi_width);
    for(int i=0;i<(pccAv1->mi_width)*(pccAv1->mi_height);i++)
    {
        pccAv1->mi_grid_base[i]=(MB_MODE_INFO*)aom_calloc(1,sizeof(MB_MODE_INFO));
        memset(pccAv1->mi_grid_base[i],0,sizeof(MB_MODE_INFO));
    }
//    pccAv1->mi_grid_base[0]= (MB_MODE_INFO*)malloc(sizeof(MB_MODE_INFO)*(pccAv1->width>>2)*(pccAv1->height>>2));
//    for(int i=1;i<(pccAv1->width>>2)*(pccAv1->height>>2);i++)
//        pccAv1->mi_grid_base[i]=pccAv1->mi_grid_base[i-1]+sizeof(MB_MODE_INFO);

    cc_alloc_txb_buf(pccAv1);

    init_intra_predictors_internal();
    
    av1_build_quantizer(AOM_BITS_8,0,0,0,0,0,&(pccAv1->enc_quant_dequant_params.quants),&(pccAv1->enc_quant_dequant_params.dequants));
    
    cc_init_seq_coding_tools(pccAv1);
    
    CommonContexts *const above_contexts = &pccAv1->above_contexts;
    av1_alloc_above_context_buffers(above_contexts, 1,(pccAv1->width>>2),3);
    
    pccAv1->fc= (FRAME_CONTEXT *)aom_memalign(32, sizeof(*pccAv1->fc));
    pccAv1->default_frame_context=
        (FRAME_CONTEXT *)aom_memalign(32, sizeof(*pccAv1->default_frame_context));
    memset(pccAv1->fc, 0, sizeof(*pccAv1->fc));
    memset(pccAv1->default_frame_context, 0, sizeof(*pccAv1->default_frame_context));

    memset(pccAv1->update_type,0,sizeof(pccAv1->update_type)*MAX_STATIC_GF_GROUP_LENGTH);
    memset(pccAv1->arf_src_offset,0,sizeof(pccAv1->arf_src_offset)*MAX_STATIC_GF_GROUP_LENGTH);
    memset(pccAv1->frame_parallel_level,0,sizeof(pccAv1->frame_parallel_level)*MAX_STATIC_GF_GROUP_LENGTH);
    for(int i=0;i<REF_FRAMES;i++)
    {
        pccAv1->ref_frame_map[i]= aom_calloc(1,sizeof(RefCntBuffer));
        memset(pccAv1->ref_frame_map[i],0,sizeof(RefCntBuffer));
        pccAv1->remapped_ref_idx[i]=0;
        pccAv1->refresh[i]=0;
        pccAv1->fb_of_context_type[i]=0;
        pccAv1->neighbors_ref_counts[i]=0;
    }
    
    for(int i=0;i<INTER_REFS_PER_FRAME;i++)
    {
        pccAv1->scaled_ref_buf[i]=0;
    }
    pccAv1->buffer_pool = (BufferPool *)aom_calloc(1, sizeof(BufferPool));
    pccAv1->buffer_pool->frame_bufs=aom_calloc(1,sizeof(RefCntBuffer)*FRAME_BUFFERS);
    
    ccav1_loop_filter_init(pccAv1);
    
    pccAv1->starting_buffer_level = 2000000;
    pccAv1->optimal_buffer_level  = 2500000;
    pccAv1->frames_since_key = 0;
    pccAv1->under_shoot_pct = 25;
    pccAv1->over_shoot_pct = 25;
    pccAv1->bits_off_target = 0;
    
    for (int i = 0; i < RATE_FACTOR_LEVELS; ++i) {
        pccAv1->rate_correction_factors[i] = 0.7;
    }
    pccAv1->rate_correction_factors[KF_STD] = 1.0;
    
    pccAv1->encoding_stage = 1;

    return pccAv1;
}

int setCurFrame(
    unsigned char *ucp_yuv_frame,
    ccAv1_s * enc_handle
)
{
    int err =0;
    unsigned char *pC = ucp_yuv_frame;
    
    for(int i=0;i<3;i++){
        memcpy(enc_handle->pLast_frame->pYUV[i],enc_handle->pCur_frame->pYUV[i],enc_handle->pCur_frame->width[i]*enc_handle->pCur_frame->height[i]);
        
        memcpy(enc_handle->pCur_frame->pYUV[i],pC, enc_handle->pCur_frame->width[i]*enc_handle->pCur_frame->height[i]);
        pC+=enc_handle->pCur_frame->width[i]*enc_handle->pCur_frame->height[i];

    }

    return err;
}

int writeReconYUV(
    FILE *fp_output_yuv,
    ccAv1_s * enc_handle
)
{
    for(int plane = 0;plane<3;plane++)
    {
        for(int j=0;j<enc_handle->pRecon_frame->height[plane];j++)
        {
            fwrite(enc_handle->pRecon_frame->frame[plane]+j*enc_handle->pRecon_frame->stride[plane],1,enc_handle->pRecon_frame->width[plane],fp_output_yuv);
            
//            fwrite(enc_handle->pCur_frame->frame[plane]+j*enc_handle->pCur_frame->stride[plane],1,enc_handle->pCur_frame->width[plane],fp_output_yuv);

        }
    }
    return 0;
}

static INLINE int cc_encode_show_existing_frame(const ccAv1_s * enc_handle) {
  return enc_handle->show_existing_frame;
}
static INLINE int cc_frame_is_intra_only(const ccAv1_s *const enc_handle) {
  return enc_handle->current_frame.frame_type == KEY_FRAME ||
    enc_handle->current_frame.frame_type == INTRA_ONLY_FRAME;
}
static INLINE int cc_frame_is_sframe(const ccAv1_s *cm) {
  return cm->current_frame.frame_type == S_FRAME;
}
static INLINE int cc_av1_superres_scaled(const ccAv1_s *cm) {
  // Note: for some corner cases (e.g. cm->width of 1), there may be no scaling
  // required even though cm->superres_scale_denominator != SCALE_NUMERATOR.
  // So, the following check is more accurate.
  return !(cm->width == cm->superres_upscaled_width);
}
static INLINE int cc_av1_resize_scaled(const ccAv1_s *cm) {
  return !(cm->superres_upscaled_width == cm->render_width &&
           cm->superres_upscaled_height == cm->render_height);
}

static AOM_INLINE void cc_write_render_size(const ccAv1_s *cm,
                                         struct aom_write_bit_buffer *wb) {
  const int scaling_active = cc_av1_resize_scaled(cm);
  aom_wb_write_bit(wb, scaling_active);
  if (scaling_active) {
    aom_wb_write_literal(wb, cm->render_width - 1, 16);
    aom_wb_write_literal(wb, cm->render_height - 1, 16);
  }
}

static AOM_INLINE void cc_write_superres_scale(const ccAv1_s *const cm,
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

static AOM_INLINE void cc_write_frame_size(const ccAv1_s *cm,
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
static AOM_INLINE void write_delta_q(struct aom_write_bit_buffer *wb,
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
  write_delta_q(wb, quant_params->y_dc_delta_q);
  if (num_planes > 1) {
    int diff_uv_delta =
        (quant_params->u_dc_delta_q != quant_params->v_dc_delta_q) ||
        (quant_params->u_ac_delta_q != quant_params->v_ac_delta_q);
    if (separate_uv_delta_q) aom_wb_write_bit(wb, diff_uv_delta);
    write_delta_q(wb, quant_params->u_dc_delta_q);
    write_delta_q(wb, quant_params->u_ac_delta_q);
    if (diff_uv_delta) {
      write_delta_q(wb, quant_params->v_dc_delta_q);
      write_delta_q(wb, quant_params->v_ac_delta_q);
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

static AOM_INLINE void cc_encode_loopfilter(ccAv1_s *cm,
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
#if 0
  const RefCntBuffer *buf = get_primary_ref_frame_buf(cm);
  int8_t last_ref_deltas[REF_FRAMES];
  int8_t last_mode_deltas[MAX_MODE_LF_DELTAS];
  if (buf == NULL) {
    av1_set_default_ref_deltas(last_ref_deltas);
    av1_set_default_mode_deltas(last_mode_deltas);
  } else {
    memcpy(last_ref_deltas, buf->ref_deltas, REF_FRAMES);
    memcpy(last_mode_deltas, buf->mode_deltas, MAX_MODE_LF_DELTAS);
  }
  for (int i = 0; i < REF_FRAMES; i++) {
    const int delta = lf->ref_deltas[i];
    const int changed = delta != last_ref_deltas[i];
    aom_wb_write_bit(wb, changed);
    if (changed) aom_wb_write_inv_signed_literal(wb, delta, 6);
  }
  for (int i = 0; i < MAX_MODE_LF_DELTAS; i++) {
    const int delta = lf->mode_deltas[i];
    const int changed = delta != last_mode_deltas[i];
    aom_wb_write_bit(wb, changed);
    if (changed) aom_wb_write_inv_signed_literal(wb, delta, 6);
  }
#endif
}

static AOM_INLINE void cc_encode_cdef(const ccAv1_s *cm,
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
    ccAv1_s * enc_handle,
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
//      aom_wb_write_bit(wb, 1);  // show_existing_frame
//      aom_wb_write_literal(wb, cpi->existing_fb_idx_to_show, 3);
//
//      if (seq_params->decoder_model_info_present_flag &&
//          seq_params->timing_info.equal_picture_interval == 0) {
//        write_tu_pts_info(cm, wb);
//      }
//      if (seq_params->frame_id_numbers_present_flag) {
//        int frame_id_len = seq_params->frame_id_length;
//        int display_frame_id = cm->ref_frame_id[cpi->existing_fb_idx_to_show];
//        aom_wb_write_literal(wb, display_frame_id, frame_id_len);
//      }
//      return;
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
#if 0
  if (seq_params->decoder_model_info_present_flag) {
    aom_wb_write_bit(wb, cpi->ppi->buffer_removal_time_present);
    if (cpi->ppi->buffer_removal_time_present) {
      for (int op_num = 0;
           op_num < seq_params->operating_points_cnt_minus_1 + 1; op_num++) {
        if (seq_params->op_params[op_num].decoder_model_param_present_flag) {
          if (seq_params->operating_point_idc[op_num] == 0 ||
              ((seq_params->operating_point_idc[op_num] >>
                cm->temporal_layer_id) &
                   0x1 &&
               (seq_params->operating_point_idc[op_num] >>
                (cm->spatial_layer_id + 8)) &
                   0x1)) {
            aom_wb_write_unsigned_literal(
                wb, cm->buffer_removal_times[op_num],
                seq_params->decoder_model_info.buffer_removal_time_length);
            cm->buffer_removal_times[op_num]++;
            if (cm->buffer_removal_times[op_num] == 0) {
              aom_internal_error(cm->error, AOM_CODEC_UNSUP_BITSTREAM,
                                 "buffer_removal_time overflowed");
            }
          }
        }
      }
    }
  }
#endif
  // Shown keyframes and switch-frames automatically refreshes all reference
  // frames.  For all other frame types, we need to write refresh_frame_flags.
  if ((current_frame->frame_type == KEY_FRAME && !enc_handle->show_frame) ||
      current_frame->frame_type == INTER_FRAME ||
      current_frame->frame_type == INTRA_ONLY_FRAME)
    aom_wb_write_literal(wb, current_frame->refresh_frame_flags, REF_FRAMES);

//  if (!frame_is_intra_only(enc_handle) || current_frame->refresh_frame_flags != 0xff) {
//    // Write all ref frame order hints if error_resilient_mode == 1
//    if (features->error_resilient_mode &&
//        seq_params->order_hint_info.enable_order_hint) {
//      for (int ref_idx = 0; ref_idx < REF_FRAMES; ref_idx++) {
//        aom_wb_write_literal(
//            wb, cm->ref_frame_map[ref_idx]->order_hint,
//            seq_params->order_hint_info.order_hint_bits_minus_1 + 1);
//      }
//    }
//  }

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
//        if (seq_params->frame_id_numbers_present_flag) {
//          int i = get_ref_frame_map_idx(cm, ref_frame);
//          int frame_id_len = seq_params->frame_id_length;
//          int diff_len = seq_params->delta_frame_id_length;
//          int delta_frame_id_minus_1 =
//              ((cm->current_frame_id - cm->ref_frame_id[i] +
//                (1 << frame_id_len)) %
//               (1 << frame_id_len)) -
//              1;
//          if (delta_frame_id_minus_1 < 0 ||
//              delta_frame_id_minus_1 >= (1 << diff_len)) {
//            aom_internal_error(cm->error, AOM_CODEC_ERROR,
//                               "Invalid delta_frame_id_minus_1");
//          }
//          aom_wb_write_literal(wb, delta_frame_id_minus_1, diff_len);
//        }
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

//    write_tile_info(cm, saved_wb, wb);
//    tiles->uniform_spacing
    aom_wb_write_bit(wb, 1);
    aom_wb_write_bit(wb, 0);
    aom_wb_write_bit(wb, 0);
    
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

//    if (frame_might_allow_warped_motion(cm))
//      aom_wb_write_bit(wb, features->allow_warped_motion);
//    else
//      assert(!features->allow_warped_motion);
    if (!cc_frame_is_intra_only(enc_handle))
        aom_wb_write_bit(wb, features->allow_warped_motion);
    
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
ccav1_codec_arg_definitions_t g_ccav1_codec_arg_defs = {
    .width = ARG_DEF("w", "width", 1, "Frame width"),
    .height = ARG_DEF("h", "height", 1, "Frame height"),
    .target_bitrate = ARG_DEF(NULL, "target-bitrate", 1, "Bitrate (kbps)"),
    .cq_level =
        ARG_DEF(NULL, "cq-level", 1, "Constant/Constrained Quality level"),
    .limit = ARG_DEF(NULL, "limit", 1, "Stop encoding after n input frames"),
    .outputfile = ARG_DEF("o", "output", 1, "Output filename"),
    .framerate = ARG_DEF(NULL, "fps", 1, "Stream frame rate (rate/scale)"),

};
void parse_global_config(struct ccAv1EncoderConfig *global, const char ***argv)
{
    char **argi, **argj;
    struct arg arg;
    char **argv_local = (char **)*argv;
    
    memset(global, 0, sizeof(*global));
    for (argi = argj = argv_local; (*argj = *argi); argi += arg.argv_step) {
        arg.argv_step = 1;
        if (arg_match(&arg, &g_ccav1_codec_arg_defs.width, argi)) {
            global->width = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &g_ccav1_codec_arg_defs.height, argi)) {
            global->height = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &g_ccav1_codec_arg_defs.target_bitrate, argi)) {
            global->target_bitrate = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &g_ccav1_codec_arg_defs.cq_level, argi)) {
            global->cq_level = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &g_ccav1_codec_arg_defs.framerate, argi)) {
            global->framerate = arg_parse_int(&arg);
        } else if (arg_match(&arg, &g_ccav1_codec_arg_defs.outputfile, argi)) {
            int len = strlen(arg.val);
            memcpy(global->outputfile,arg.val,len);
            for(int j=len;j>0;j--)
            {
                if(arg.val[j]=='/')
                {
                    memcpy(global->temppath,arg.val,j+1);
                    break;
                }
            }
//            strcmp(global->outputfile,arg.val);
        } else if (arg_match(&arg, &g_ccav1_codec_arg_defs.limit, argi)) {
            global->framelimit = arg_parse_uint(&arg);
        } else {
            argj++;
        }
    }
}
uint8_t getFrameType(ccAv1_s *enc_handle,int counter)
{
    FRAME_TYPE frame_type;
#if (DEBUG_MODE==1)
    if(debugData_spec!=NULL){
        fread(&frame_type,1,sizeof(FRAME_TYPE),debugData_spec);
        return frame_type;
    }
#endif
#if (DEBUG_MODE==2)
    if(debugData!=NULL){
        fread(&frame_type,1,sizeof(FRAME_TYPE),debugData);
        return frame_type;
    }
#endif

    if(counter%100==0)
        return KEY_FRAME;
    return INTER_FRAME;
}

extern int main_(int argc, const char * argv[]);
int main(int argc, const char * argv_[]) {
//    main_(argc, argv);
//    return 0;
//    FILE *fp_input_yuv = fopen("../../BasketballPass.yuv","r");
//    int width=416,height=240;
    char **argv, **argi;
    struct ccAv1EncoderConfig global;
    argv = argv_dup(argc - 1, argv_ + 1);
    parse_global_config(&global, &argv);
    
    int width= global.width;
    int height=global.height;
    int fix_q=-1;
    char tempfile[1000];
    
    int err ,frameNumber=10,bitrate;
    unsigned int yuv_size = (unsigned int)(width*height*1.5);
    unsigned char *ucp_stream=(unsigned char *)malloc(1024*10);
//    void *enc_handle;
    ccAv1_s *enc_handle;
    int counter = 0;
    
    bitrate = global.target_bitrate;
    frameNumber = global.framelimit;
    fix_q = global.cq_level;
    
    // input file "/Users/wangkai/Documents/work/myprogram/ccAv1/cc_av1_v2/BasketballPass1.yuv"
    FILE *fp_input_yuv = fopen(argv[0],"r");

//    sprintf(recon_yuv_name, "/Users/wangkai/Documents/work/temp/recon_%dx%d.yuv", width,height);
    sprintf(tempfile,"%s%s",global.temppath,"ccav1_rec.yuv");
    FILE *fp_output_yuv = fopen(tempfile,"w");
    
    unsigned char *ucp_yuv_frame = (unsigned char*)malloc(yuv_size);
    
    // output file "/Users/wangkai/Documents/work/aom/myFile.ivf"
    FILE *outputFile = fopen(global.outputfile,"w");
    
    if(dumpBitstream==NULL)
    {
        sprintf(tempfile,"%s%s",global.temppath,"dumpBitStream_my.txt");
        dumpBitstream = fopen(tempfile,"w+");
    }
    if(dumpData==NULL)
    {
        sprintf(tempfile,"%s%s",global.temppath,"dumpData_my.txt");
        dumpData = fopen(tempfile,"w+");
    }
    if(enc_dec_debug==NULL)
    {
        sprintf(tempfile,"%s%s",global.temppath,"enc_debug.txt");
        enc_dec_debug = fopen(tempfile,"w+");
    }

    
#if (DEBUG_MODE==2)
    if(debugData==NULL)
    {
        sprintf(tempfile,"%s%s",global.temppath,"debugData");
        debugData = fopen(tempfile,"r");
    }
    if(debugData_colormap==NULL)
    {
        sprintf(tempfile,"%s%s",global.temppath,"debugData_colormap");
        debugData_colormap = fopen(tempfile,"r");
    }
#endif
#if (DEBUG_MODE==1)
    if(debugData_spec==NULL)
    {
        char fname[500];
        for(int i=0;i<argc;i++)
        {
            if(strlen(argv_[i])<10) continue;
            if(strncmp(argv_[i],"--cq-level",10)==0)
            {
                sprintf(fname, strcat(global.temppath,"spec%s"),argv_[i]);
                debugData_spec=fopen(fname,"r");
                sprintf(fname, strcat(global.temppath,"color_spec%s"),argv_[i]);
                debugData_colormap_spec=fopen(fname,"r");
                printf("open file %s\n",fname);
                break;
            }
        }
    }
    
#endif
    struct aom_codec_enc_cfg cfg;
    cfg.g_h=height;
    cfg.g_w=width;
    cfg.g_timebase.den=30;
    cfg.g_timebase.num=1;
    ivf_write_file_header(outputFile,&cfg,825251393, 0);

    AV1LevelParams level_params;
    level_params.keep_level_stats = 0;
    int frame_header_count=0,sequenceHeadLength=0,frameHeadLength=0;
    uint32_t total_size;
    uint8_t dst[1024*2000],tile_head[100];
    uint8_t *tile_data_curr = tile_head;

    
    enc_handle = cc_encode_init(width,height,ucp_stream);
    enc_handle->target_bandwidth = bitrate*1000;
    enc_handle->starting_buffer_level = enc_handle->target_bandwidth*4;
    enc_handle->optimal_buffer_level = enc_handle->target_bandwidth*5;
    enc_handle->bits_off_target = enc_handle->starting_buffer_level;
    enc_handle->features.allow_screen_content_tools = true;
    
    pEncoding_stage=&enc_handle->encoding_stage;

    
    cc_encoder_set(enc_handle);
    av1_rc_init_minq_luts();
    
    while(yuv_size==fread(ucp_yuv_frame,1,yuv_size,fp_input_yuv))
    {
        if(1)
        {
            fprintf(dumpBitstream,"frame: %d\n",counter);
            fflush(dumpBitstream);
        }

        if(counter>=250)
            printf("");
        if(getFrameType(enc_handle,counter)==KEY_FRAME)
        {
            enc_handle->current_frame.frame_type = KEY_FRAME;
            enc_handle->this_key_frame_forced = true;
            if(counter==0)enc_handle->this_key_frame_forced =false;
        }
        else
        {
            enc_handle->current_frame.frame_type = INTER_FRAME;
        }
#if (DEBUG_MODE==2)
        if(debugData!=NULL){
            fread(&enc_handle->quant_params.base_qindex,1,sizeof(int),debugData);
        }
#endif

        if(fix_q!=-1){
            enc_handle->quant_params.base_qindex = quantizer_to_qindex[fix_q];
            if(enc_handle->current_frame.frame_type == KEY_FRAME)
            {
                int active_best_quality = 1;
                int active_worst_quality = enc_handle->quant_params.base_qindex;

                cc_get_intra_q_and_bounds(enc_handle,&active_best_quality,&active_worst_quality,enc_handle->quant_params.base_qindex);
                
                enc_handle->quant_params.base_qindex = AOMMIN( enc_handle->quant_params.base_qindex,active_best_quality);
                
                enc_handle->last_boosted_qindex=enc_handle->quant_params.base_qindex;
            }
        }

        if(enc_handle->current_frame.frame_type == KEY_FRAME)
        {
            cc_write_sequence_header(enc_handle,dst,&sequenceHeadLength);

            enc_handle->update_type[enc_handle->gf_frame_index] = KF_UPDATE;
            enc_handle->gf_frame_index = 0;
            enc_handle->frame_number = 0;
        }
        if(enc_handle->current_frame.frame_type == INTER_FRAME)
        {
            enc_handle->update_type[enc_handle->gf_frame_index] = LF_UPDATE;
            enc_handle->frames_since_key++;
        }
        enc_handle->current_frame.frame_number = enc_handle->frame_number;
        
        cc_calc_target_frame_size_one_pass_cbr(enc_handle);
//        cc_pick_q_and_bounds_no_stats_cbr(enc_handle);
        cc_pick_filter_level(enc_handle);

        cc_assign_cur_frame_new_fb(enc_handle);
        cc_manage_refframes(enc_handle);
        cc_inter_frame_update_refframes(enc_handle);

        PackBSParams pack_bs_params;
        struct aom_write_bit_buffer saved_wb;

        pack_bs_params.dst = dst+sequenceHeadLength;
        pack_bs_params.curr_tg_hdr_size = 0;
        pack_bs_params.is_last_tile_in_tg = 1;
        pack_bs_params.new_tg = 1;
        pack_bs_params.obu_extn_header = '\0';
        pack_bs_params.obu_header_size = 0;
        pack_bs_params.saved_wb = &saved_wb;
        pack_bs_params.tile_col = 0;
        pack_bs_params.tile_row = 0;
        pack_bs_params.tile_data_curr = tile_data_curr;
        pack_bs_params.total_size = &total_size;
//        if(counter>=2) enc_handle->features.primary_ref_frame=3;

        
        cc_write_frame_header(enc_handle,&pack_bs_params,tile_head,&frameHeadLength);

        err = setCurFrame(ucp_yuv_frame,enc_handle);
        err = cc_encode_frame(enc_handle,pack_bs_params.dst);
        err = writeReconYUV(fp_output_yuv,enc_handle);
        
        size_t length_field_size =
            av1_obu_memmove(sequenceHeadLength+1, pack_bs_params.curr_tg_hdr_size+enc_handle->w->pos-1, dst);
        av1_write_uleb_obu_size(sequenceHeadLength+1, pack_bs_params.curr_tg_hdr_size+enc_handle->w->pos-1, dst);
        
        int frame_size =(int) (sequenceHeadLength+pack_bs_params.curr_tg_hdr_size+enc_handle->w->pos+length_field_size);
        {
            uint32_t obu_header_size = 1;
            const uint32_t obu_payload_size = 0;
            length_field_size = aom_uleb_size_in_bytes(0);

            const size_t move_offset = obu_header_size + length_field_size;
            memmove(dst + move_offset, dst, frame_size);
            obu_header_size =
                av1_write_obu_header(&level_params, &frame_header_count,
                                     OBU_TEMPORAL_DELIMITER, 0, dst);

            // OBUs are preceded/succeeded by an unsigned leb128 coded integer.
            av1_write_uleb_obu_size(obu_header_size, obu_payload_size,dst);

        }
        ivf_write_frame_header(outputFile, counter, frame_size+2);
        fwrite(dst,1, frame_size+2, outputFile);
        fflush(outputFile);
        
        cc_update_rate_correction_factors(enc_handle,frame_size);
        cc_update_buffer_level(enc_handle,frame_size);

        total_size = 0;
        sequenceHeadLength = 0;
        enc_handle->gf_frame_index++;
        enc_handle->frame_number++;
        if(enc_handle->current_frame.frame_type == KEY_FRAME)
        {
            enc_handle->frames_since_key = 0;
        }

//        fwrite(tile_data_curr,1,pack_bs_params.curr_tg_hdr_size+(*pack_bs_params.total_size),outputFile);
//        fwrite(enc_handle->w->buffer,1,enc_handle->w->pos,outputFile);
        printf("encode frame %d  q=%d factor=%.5f,%.5f\n",counter++, enc_handle->quant_params.base_qindex,enc_handle->rate_correction_factors[3],enc_handle->rate_correction_factors[0]);
        if (counter>=frameNumber) break;
        enc_handle->total_frame_counter++;
    }
    
    fseek(outputFile,0,SEEK_SET);
    ivf_write_file_header(outputFile,&cfg,825251393, counter);
    fclose(outputFile);

    free(ucp_yuv_frame);
    free(ucp_stream);
    fclose(fp_input_yuv);
    fclose(fp_output_yuv);
    if(dumpBitstream!=NULL)fclose(dumpBitstream);
#if (DEBUG_MODE==2)
    if(debugData!=NULL)fclose(debugData);
#endif
    if(dumpData!=NULL)fclose(dumpData);
}
