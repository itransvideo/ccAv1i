//
//  cc_video_inter_prediction.c
//  aom
//
//  Created by wang kai on 2023/2/14.
//

#include "cc_video_inter_prediction.h"
#include "av1/encoder/partition_model_weights.h"
#include "cc_video_frame.h"

#include "av1/common/enums.h"
#include "av1/common/common_data.h"
#include "av1/common/reconintra.h"
#include "av1/common/av1_common_int.h"
#include "av1/common/mvref_common.h"
#include "av1/encoder/encodemb.h"
#include "av1/encoder/encodetxb.h"
#include "cc_write_bitstream.h"
#include "config/aom_dsp_rtcd.h"

#if DUMP_DATA
extern FILE *dumpData;
#endif
#if (DEBUG_MODE==2)
extern FILE *debugData;
extern FILE *debugData_colormap;
#endif
extern FILE *enc_dec_debug;

extern const BLOCK_SIZE ss_size_lookup[BLOCK_SIZES_ALL][2][2];

static INLINE TX_TYPE cc_inter_uv_tx_type(TX_SIZE uv_tx, TX_TYPE luma_tt, bool reduced_tx_set) {
    if (txsize_sqr_up_map[uv_tx] > TX_32X32) return DCT_DCT;
    const TxSetType uv_set = av1_get_ext_tx_set_type(uv_tx, 1, reduced_tx_set);
    if (luma_tt != DCT_DCT && !av1_ext_tx_used[uv_set][luma_tt]) return DCT_DCT;
    return luma_tt;
}

int cc_fast_rate_on = 0;
unsigned long long cc_fast_rate_acc = 0;
uint16_t cc_rate_cost_lut[32768] = {0};

extern void av1_fwd_txfm(const int16_t *src_diff, tran_low_t *coeff, int diff_stride,
                         TxfmParam *txfm_param);

extern AV1_QUANT_FACADE quant_func_list[AV1_XFORM_QUANT_TYPES];
extern uint8_t av1_get_txb_entropy_context(const tran_low_t *qcoeff,
                                           const SCAN_ORDER *scan_order, int eob);

extern void cc_set_q_index(const EncQuantDequantParams *enc_quant_dequant_params,
                           int qindex, struct macroblock_plane *plane);

extern void build_intra_predictors(
    const uint8_t *ref, int ref_stride, uint8_t *dst, int dst_stride,
    PREDICTION_MODE mode, int p_angle, FILTER_INTRA_MODE filter_intra_mode,
    TX_SIZE tx_size, int disable_edge_filter, int n_top_px, int n_topright_px,
    int n_left_px, int n_bottomleft_px, int intra_edge_filter_type);

extern void enc_calc_subpel_params(const MV *const src_mv,
                                   InterPredParams *const inter_pred_params,
                                   uint8_t **pre,
                                   SubpelParams *subpel_params,
                                   int *src_stride);
extern  int unscaled_value(int val, const struct scale_factors *sf) ;

extern void encode_mv_component(aom_writer *w, int comp, nmv_component *mvcomp,
                                MvSubpelPrecision precision);

extern unsigned int sad(const uint8_t *a, int a_stride, const uint8_t *b,
                               int b_stride, int width, int height);

extern void aom_var_filter_block2d_bil_first_pass_c(const uint8_t *a, uint16_t *b,
                                                    unsigned int src_pixels_per_line,
                                                    unsigned int pixel_step,
                                                    unsigned int output_height,
                                                    unsigned int output_width,
                                                    const uint8_t *filter);
extern void aom_var_filter_block2d_bil_second_pass_c(const uint16_t *a, uint8_t *b,
                                                     unsigned int src_pixels_per_line,
                                                     unsigned int pixel_step,
                                                     unsigned int output_height,
                                                     unsigned int output_width,
                                                     const uint8_t *filter);

extern void variance(const uint8_t *a, int a_stride, const uint8_t *b,
                     int b_stride, int w, int h, uint32_t *sse, int *sum);

extern int cc_palette_tokenize_map(ccAv1_s *ccAv1,int block_x,int block_y,int block_size, int plane);
extern int intra_palette_prediction(ccAv1_s *ccAv1,int block_x,int block_y,int block_size,int plane, unsigned char *dst,int dst_stride);


#define CLIP(x, lo, hi) ((x) < (lo) ? (lo) : (x) > (hi) ? (hi) : (x))

void cc_write_intra_prediction_modes_inter(ccAv1_s *ccAv1, int block_x,int block_y,int block_size)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO * mbmi = ccAv1->mi_grid_base[p4x4];
//     MB_MODE_INFO * above_mi ;
//     MB_MODE_INFO * left_mi ;
    BLOCK_SIZE bsize =subsize_lookup[0][(int)(log2(block_size>>2))];

//      if((block_x>>2)>0) left_mi = ccAv1->mi_grid_base[p4x4-1];
//      if((block_y>>2)>0) above_mi = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];

    aom_write_symbol(ccAv1->w, mbmi->mode, ccAv1->tile_ctx->y_mode_cdf[size_group_lookup[bsize]],
                     INTRA_MODES);
    if (av1_use_angle_delta(mbmi->bsize) && av1_is_directional_mode(mbmi->mode)) {
        aom_write_symbol(ccAv1->w, mbmi->angle_delta[PLANE_TYPE_Y] + MAX_ANGLE_DELTA,
                         ccAv1->tile_ctx->angle_delta_cdf[mbmi->mode - V_PRED],
                         2 * MAX_ANGLE_DELTA + 1);
    }

    int is_cfl_allowed = (block_size <= 32);

    aom_write_symbol(ccAv1->w, mbmi->uv_mode, ccAv1->tile_ctx->uv_mode_cdf[is_cfl_allowed][mbmi->mode],
                     UV_INTRA_MODES - !is_cfl_allowed);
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
    if((ccAv1->mi_grid_base[p4x4]->mode==DC_PRED)&&(ccAv1->seq_params.enable_filter_intra))
    {
        cc_write_filter_intra_mode_info(ccAv1,block_x,block_y,block_size);
    }

}

//void cc_av1_collect_neighbors_ref_counts(ccAv1_s *ccAv1) {
//  av1_zero(xd->neighbors_ref_counts);
//
//  uint8_t *const ref_counts = xd->neighbors_ref_counts;
//
//  const MB_MODE_INFO *const above_mbmi = xd->above_mbmi;
//  const MB_MODE_INFO *const left_mbmi = xd->left_mbmi;
//  const int above_in_image = xd->up_available;
//  const int left_in_image = xd->left_available;
//
//  // Above neighbor
//  if (above_in_image && is_inter_block(above_mbmi)) {
//    ref_counts[above_mbmi->ref_frame[0]]++;
//    if (has_second_ref(above_mbmi)) {
//      ref_counts[above_mbmi->ref_frame[1]]++;
//    }
//  }
//
//  // Left neighbor
//  if (left_in_image && is_inter_block(left_mbmi)) {
//    ref_counts[left_mbmi->ref_frame[0]]++;
//    if (has_second_ref(left_mbmi)) {
//      ref_counts[left_mbmi->ref_frame[1]]++;
//    }
//  }
//}

void cc_add_ref_mv_candidate(
    const MB_MODE_INFO *const candidate, const MV_REFERENCE_FRAME rf,
    uint8_t *refmv_count, uint8_t *ref_match_count, uint8_t *newmv_count,
    CANDIDATE_MV *ref_mv_stack, uint16_t *ref_mv_weight,
    uint16_t weight) {
  if (!is_inter_block(candidate)) return;
  assert(weight % 2 == 0);
  int index, ref;

  {
    // single reference frame
    for (ref = 0; ref < 2; ++ref) {
      if (candidate->ref_frame[ref] == rf) {
        const int_mv this_refmv = get_block_mv(candidate, ref);
        for (index = 0; index < *refmv_count; ++index) {
          if (ref_mv_stack[index].this_mv.as_int == this_refmv.as_int) {
            ref_mv_weight[index] += weight;
            break;
          }
        }

        // Add a new item to the list.
        if (index == *refmv_count && *refmv_count < MAX_REF_MV_STACK_SIZE) {
          ref_mv_stack[index].this_mv = this_refmv;
          ref_mv_weight[index] = weight;
          ++(*refmv_count);
        }
        if (have_newmv_in_inter_mode(candidate->mode)) ++*newmv_count;
        ++*ref_match_count;
      }
    }
  }
}
void cc_clamp_mv_ref(MV *mv, ccAv1_s *ccAv1,int block_x,int block_y,int block_size) {
  const SubpelMvLimits mv_limits = {
    -block_x*8 - GET_MV_SUBPEL(block_size) - MV_BORDER,
    (ccAv1->width-block_x-block_size)*8 + GET_MV_SUBPEL(block_size) + MV_BORDER,
    -block_y*8- GET_MV_SUBPEL(block_size) - MV_BORDER,
    (ccAv1->height-block_y-block_size)*8 + GET_MV_SUBPEL(block_size) + MV_BORDER
  };
  clamp_mv(mv, &mv_limits);
}

int cc_get_ref_mode_ctx(ccAv1_s *ccAv1,int block_x,int block_y,int block_size)
{
    int mode_context[MODE_CTX_REF_FRAMES],col_match_count = 0,row_match_count=0;
    int row_start = -8,col_start = -8;
    CANDIDATE_MV *ref_mv_stack = ccAv1->ref_mv_stack;
    int_mv mv_ref_list[MAX_MV_REF_CANDIDATES]={0};
    uint8_t newmv_count=0;
    int max_row_offset = 0, max_col_offset = 0;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO* pthisMi =ccAv1->mi_grid_base[p4x4];
    
    ccAv1->refmv_count = 0;
    const int row_adj = ((block_size>>2) < mi_size_high[BLOCK_8X8]) && ((block_y>>2) & 0x01);
    const int col_adj = ((block_size>>2) < mi_size_wide[BLOCK_8X8]) && ((block_x>>2) & 0x01);

    if(((block_y)>>2)>0)
    {
        MB_MODE_INFO* ptop = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride];
        if( ((block_size>>2)>=2)&&((block_size>>2)<=mi_size_wide[ptop->bsize]) )
        {
            row_start = (block_size==8?-8:-16);
        }
        row_start = -mi_size_wide[ptop->bsize]*4;
        
//        max_row_offset = -(MVREF_ROW_COLS << 1) + row_adj;
//
//        if ((block_size>>2) < mi_size_high[BLOCK_8X8])
//          max_row_offset = -(2 << 1) + row_adj;
//
//        max_row_offset =clamp(max_row_offset, 0 - (block_x>>2), ccAv1->mi_width - (block_x>>2) - 1);

        for(int i=0;i<block_size>>2;)
        {
            int weight =(block_size>>2)<=mi_size_wide[ptop->bsize]?AOMMIN(6,mi_size_high[ptop->bsize]):2;
            int len = AOMMIN(mi_size_wide[ptop->bsize],(block_size>>2));
            len =((block_size>=64)?AOMMAX(4, len):len);
            
            cc_add_ref_mv_candidate(ptop,LAST_FRAME,&ccAv1->refmv_count,&row_match_count,&newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,weight*len);
            i+=len;
            ptop=ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride+i];
            
            row_start = -weight*4-4;
        }
    }
    if(((block_x)>>2)>0)
    {
        MB_MODE_INFO* pleft = ccAv1->mi_grid_base[p4x4-1];
        if( ((block_size>>2)>=2)&&((block_size>>2)<=mi_size_high[pleft->bsize]) )
        {
            col_start = (block_size==8?-8:-16);
        }
        col_start = -mi_size_wide[pleft->bsize]*4;
        
        for(int i=0;i<block_size>>2;)
        {
//            if((pleft->ref_frame[0]>INTRA_FRAME)&&(pleft->mv[0].as_int==pthisMi->mv[0].as_int))
//            {
//                col_match_count++;
//            }
            int weight =(block_size>>2)<=mi_size_high[pleft->bsize]?AOMMIN(6,mi_size_wide[pleft->bsize]):2;
            int len = AOMMIN(mi_size_high[pleft->bsize],(block_size>>2));
            len =((block_size>=64)?AOMMAX(4, len):len);
            
            cc_add_ref_mv_candidate(pleft,LAST_FRAME,&ccAv1->refmv_count,&col_match_count,&newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,len*weight);

            i+=len;
//            pleft+=ccAv1->mi_grid_base_stride*mi_size_high[pleft->bsize];
            pleft=ccAv1->mi_grid_base[p4x4-1+i*ccAv1->mi_grid_base_stride];
            col_start = -weight*4-4;
        }

    }
    if( ((block_y>>2)>0)&&(((block_x+block_size)>>2)<(ccAv1->mi_grid_base_stride-1)) )
    {
        MB_MODE_INFO* ptopright = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride+(block_size>>2)];
//        if((ptopright->ref_frame[0]>INTRA_FRAME)&&(ptopright->mv[0].as_int==pthisMi->mv[0].as_int))
//        {
//            row_match_count++;
//        }
        cc_add_ref_mv_candidate(ptopright,LAST_FRAME,&ccAv1->refmv_count,&row_match_count,&newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,4);

    }
    int nearest_refmv_count =ccAv1->refmv_count;
    for (int idx = 0; idx < nearest_refmv_count; ++idx)
        ccAv1->ref_mv_weight[idx] += REF_CAT_LEVEL;

    uint8_t nearest_match = (row_match_count > 0) + (col_match_count > 0);
    uint8_t dummy_newmv_count = 0;
    if( ((block_y>>2)>0)&&((block_x>>2)>0) )
    {
        MB_MODE_INFO* ptopleft = ccAv1->mi_grid_base[p4x4-ccAv1->mi_grid_base_stride-1];
//        if((ptopleft->ref_frame[0]>INTRA_FRAME)&&(ptopleft->mv[0].as_int==pthisMi->mv[0].as_int))
//        {
//            row_match_count++;
//        }
        cc_add_ref_mv_candidate(ptopleft,LAST_FRAME,&ccAv1->refmv_count,&row_match_count,&dummy_newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,4);

    }
    int stride = 8;
    
    for(int idx_row=-12,idx_col=-12;idx_row>=-20 || idx_col>=-20;)
    {
        stride = 8;
        if((idx_row<=row_start)&&(idx_row>=-20))
        {
            int row = idx_row;
            if(((block_y+row)>>2)>0)
            {
                MB_MODE_INFO* ptop = ccAv1->mi_grid_base[p4x4+(-1+(row>>2))*ccAv1->mi_grid_base_stride];
                for(int i=0;i<block_size>>2;)
                {
                    int max_weight = row>-16?4:2;
                    int weight =(block_size>>2)<=mi_size_wide[ptop->bsize]?AOMMIN(6,mi_size_high[ptop->bsize]):2;
                    int len = AOMMIN(mi_size_wide[ptop->bsize],(block_size>>2));
                    len =((block_size>=64)?AOMMAX(4, len):len);
                    cc_add_ref_mv_candidate(ptop,LAST_FRAME,&ccAv1->refmv_count,&row_match_count,&dummy_newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,AOMMIN(max_weight,weight)*len);

                    i+=len;
                    if((block_size>>2<=mi_size_wide[ptop->bsize])&&(stride<mi_size_high[ptop->bsize]*4))
                        stride =mi_size_high[ptop->bsize]*4;
                    ptop=ccAv1->mi_grid_base[p4x4+(-1+(row>>2))*ccAv1->mi_grid_base_stride+i];
                }
            }
        }
        idx_row-=stride;
        stride=8;
        if((idx_col<=col_start)&&(idx_col>=-20))
        {
            int col = idx_col;
            if(((block_x+col)>>2)>0)
            {
                MB_MODE_INFO* pleft = ccAv1->mi_grid_base[p4x4-1+(col>>2)];
                for(int i=0;i<block_size>>2;)
                {
                    int max_weight = col>-16?4:2;
                    int weight =(block_size>>2)<=mi_size_high[pleft->bsize]?AOMMIN(6,mi_size_wide[pleft->bsize]):2;
                    int len = AOMMIN(mi_size_high[pleft->bsize],(block_size>>2));
                    len =((block_size>=64)?AOMMAX(4, len):len);
                    cc_add_ref_mv_candidate(pleft,LAST_FRAME,&ccAv1->refmv_count,&col_match_count,&dummy_newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,AOMMIN(max_weight,weight)*len);

                    i+=len;
                    if((block_size>>2<=mi_size_high[pleft->bsize])&&(stride<mi_size_wide[pleft->bsize]*4))
                        stride =mi_size_wide[pleft->bsize]*4;
                    pleft=ccAv1->mi_grid_base[p4x4-1+(col>>2)+i*ccAv1->mi_grid_base_stride];
                }
            }
        }
        idx_col-=stride;
    }
#if 0
    for(int row=row_start;row>=-16;row-=stride)
    {
        if(((block_y+row)>>2)>0)
        {
            MB_MODE_INFO* ptop = ccAv1->mi_grid_base[p4x4+(-1+(row>>2))*ccAv1->mi_grid_base_stride];
            for(int i=0;i<block_size>>2;)
            {
                int max_weight = row>-16?4:2;
                cc_add_ref_mv_candidate(ptop,LAST_FRAME,&ccAv1->refmv_count,&row_match_count,&dummy_newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,AOMMIN(max_weight,mi_size_high[ptop->bsize])*AOMMIN(block_size>>2,mi_size_wide[ptop->bsize]));

                i+=mi_size_wide[ptop->bsize];
                if(stride<mi_size_high[ptop->bsize]*4)
                    stride =mi_size_high[ptop->bsize]*4;

//                ptop+=mi_size_wide[ptop->bsize];
                ptop=ccAv1->mi_grid_base[p4x4+(-1+(row>>2))*ccAv1->mi_grid_base_stride+i];
            }
        }
    }
    stride = 8;
    for(int col=col_start;col>=-16;col-=stride)
    {
        if(((block_x+col)>>2)>0)
        {
            MB_MODE_INFO* pleft = ccAv1->mi_grid_base[p4x4-1+(col>>2)];
            for(int i=0;i<block_size>>2;)
            {
                int max_weight = col>-16?4:2;
                cc_add_ref_mv_candidate(pleft,LAST_FRAME,&ccAv1->refmv_count,&col_match_count,&dummy_newmv_count,ref_mv_stack,ccAv1->ref_mv_weight,AOMMIN(max_weight,mi_size_wide[pleft->bsize])*AOMMIN(block_size>>2,mi_size_high[pleft->bsize]));

                i+=mi_size_high[pleft->bsize];
                if(stride<mi_size_wide[pleft->bsize]*4)
                    stride =mi_size_wide[pleft->bsize]*4;
//                pleft+=ccAv1->mi_grid_base_stride*mi_size_high[pleft->bsize];
                pleft=ccAv1->mi_grid_base[p4x4-1+(col>>2)+i*ccAv1->mi_grid_base_stride];
            }
        }
    }
#endif
    uint8_t ref_match_count = (row_match_count > 0) + (col_match_count > 0);
    
    int ref_frame = 1;
    mode_context[ref_frame]= 0;
    switch (nearest_match) {
      case 0:
        if (ref_match_count >= 1) mode_context[ref_frame] |= 1;
        if (ref_match_count == 1)
          mode_context[ref_frame] |= (1 << REFMV_OFFSET);
        else if (ref_match_count >= 2)
          mode_context[ref_frame] |= (2 << REFMV_OFFSET);
        break;
      case 1:
        mode_context[ref_frame] |= (newmv_count > 0) ? 2 : 3;
        if (ref_match_count == 1)
          mode_context[ref_frame] |= (3 << REFMV_OFFSET);
        else if (ref_match_count >= 2)
          mode_context[ref_frame] |= (4 << REFMV_OFFSET);
        break;
      case 2:
      default:
        if (newmv_count >= 1)
          mode_context[ref_frame] |= 4;
        else
          mode_context[ref_frame] |= 5;

        mode_context[ref_frame] |= (5 << REFMV_OFFSET);
        break;
    }
    int len = nearest_refmv_count;
    while (len > 0) {
      int nr_len = 0;
      for (int idx = 1; idx < len; ++idx) {
        if (ccAv1->ref_mv_weight[idx - 1] < ccAv1->ref_mv_weight[idx]) {
          const CANDIDATE_MV tmp_mv = ref_mv_stack[idx - 1];
          const uint16_t tmp_ref_mv_weight = ccAv1->ref_mv_weight[idx - 1];
          ref_mv_stack[idx - 1] = ref_mv_stack[idx];
          ref_mv_stack[idx] = tmp_mv;
          ccAv1->ref_mv_weight[idx - 1] = ccAv1->ref_mv_weight[idx];
          ccAv1->ref_mv_weight[idx] = tmp_ref_mv_weight;
          nr_len = idx;
        }
      }
      len = nr_len;
    }

    len = ccAv1->refmv_count;
    while (len > nearest_refmv_count) {
      int nr_len = nearest_refmv_count;
      for (int idx = nearest_refmv_count + 1; idx < len; ++idx) {
        if (ccAv1->ref_mv_weight[idx - 1] < ccAv1->ref_mv_weight[idx]) {
          const CANDIDATE_MV tmp_mv = ref_mv_stack[idx - 1];
          const uint16_t tmp_ref_mv_weight = ccAv1->ref_mv_weight[idx - 1];
          ref_mv_stack[idx - 1] = ref_mv_stack[idx];
          ref_mv_stack[idx] = tmp_mv;
          ccAv1->ref_mv_weight[idx - 1] = ccAv1->ref_mv_weight[idx];
          ccAv1->ref_mv_weight[idx] = tmp_ref_mv_weight;
          nr_len = idx;
        }
      }
      len = nr_len;
    }
    for(int i =0;i<ccAv1->refmv_count;i++){
        cc_clamp_mv_ref(&ref_mv_stack[i].this_mv.as_mv, ccAv1, block_x, block_y, block_size);
    }
    return mode_context[ref_frame];
}

void cc_update_txfm_context(ccAv1_s *ccAv1,int block_x,int block_y)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];

    const TX_SIZE max_tx_size = max_txsize_rect_lookup[mbmi->bsize];
    const int max_tx_wide = tx_size_wide[max_tx_size];
    const int max_tx_high = tx_size_high[max_tx_size];

    {
        memset(&ccAv1->left_txfm_context_buffer[(block_y>>2)%16],max_tx_high,max_tx_high>>2);
        memset(&ccAv1->above_contexts.txfm[0][(block_x>>2)],max_tx_wide,max_tx_wide>>2);
    }
}
void cc_write_drl_idx(ccAv1_s *ccAv1,int block_x,int block_y,int block_size)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];

    const int new_mv = mbmi->mode == NEWMV || mbmi->mode == NEW_NEWMV;
    if (new_mv) {
      int idx;
      for (idx = 0; idx < 2; ++idx) {
        if (ccAv1->refmv_count > idx + 1) {
          uint8_t drl_ctx = av1_drl_ctx(ccAv1->ref_mv_weight, idx);
          aom_write_symbol(ccAv1->w, mbmi->ref_mv_idx != idx, ccAv1->tile_ctx->drl_cdf[drl_ctx],
                           2);
          if (mbmi->ref_mv_idx == idx) return;
        }
      }
      return;
    }
    if (have_nearmv_in_inter_mode(mbmi->mode)) {
      int idx;
      // TODO(jingning): Temporary solution to compensate the NEARESTMV offset.
      for (idx = 1; idx < 3; ++idx) {
        if (ccAv1->refmv_count > idx + 1) {
          uint8_t drl_ctx = av1_drl_ctx(ccAv1->ref_mv_weight, idx);
          aom_write_symbol(ccAv1->w, mbmi->ref_mv_idx != (idx - 1),
                           ccAv1->tile_ctx->drl_cdf[drl_ctx], 2);
          if (mbmi->ref_mv_idx == (idx - 1)) return;
        }
      }
      return;
    }
}

void cc_av1_encode_mv(ccAv1_s *ccAv1,int block_x,int block_y,int block_size,MV *ref)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];
    nmv_context *mvctx = &ccAv1->tile_ctx->nmvc;
    int usehp = ccAv1->features.allow_high_precision_mv;

    const MV diff = {mbmi->mv[0].as_mv.row - ref->row, mbmi->mv[0].as_mv.col - ref->col };
    const MV_JOINT_TYPE j = cc_av1_get_mv_joint(&diff);
    
    aom_write_symbol(ccAv1->w, j, mvctx->joints_cdf, MV_JOINTS);
    if (mv_joint_vertical(j))
      encode_mv_component(ccAv1->w, diff.row, &mvctx->comps[0], usehp);

    if (mv_joint_horizontal(j))
      encode_mv_component(ccAv1->w, diff.col, &mvctx->comps[1], usehp);
}
void cc_clear_mv_ref(ccAv1_s *ccAv1)
{
    ccAv1->refmv_count=0;
    memset(ccAv1->ref_mv_weight,0,sizeof(uint16_t)*MAX_REF_MV_STACK_SIZE);
    memset(ccAv1->ref_mv_stack,0,sizeof(CANDIDATE_MV)*MAX_REF_MV_STACK_SIZE);
}
int cc_get_mv_rate(ccAv1_s *ccAv1,MV mv)
{
    int rate = 8;

    if(ccAv1->refmv_count>0)
    {
        if((mv.col==ccAv1->ref_mv_stack[0].this_mv.as_mv.col)&&
            (mv.row==ccAv1->ref_mv_stack[0].this_mv.as_mv.row))
        {
            rate = 1;
        }
        
        for(int i=1;i<AOMMIN(ccAv1->refmv_count,4);i++)
        {
            if((mv.col==ccAv1->ref_mv_stack[i].this_mv.as_mv.col)&&
                (mv.row==ccAv1->ref_mv_stack[i].this_mv.as_mv.row))
            {
                rate = i*2;
                break;
            }

        }
    }
    return rate;
}
static ccAv1_frame_s *cc_ref_img_for(ccAv1_s *ccAv1, MV_REFERENCE_FRAME rf) {
    if (rf < LAST_FRAME || rf > ALTREF_FRAME) return ccAv1->pRef_frame;
    return ccAv1->ref_frame_bufs[ccAv1->remapped_ref_idx[rf - LAST_FRAME]];
}

static uint64_t cc_subpel_y_ssd(ccAv1_s *ccAv1, int block_x, int block_y,
                                 int block_size, MV cand_mv, uint64_t limit,
                                 InterPredParams *inter_pred_params_p) {
    cc_clamp_mv_ref(&cand_mv, ccAv1, block_x, block_y, block_size);
    const int src_stride = ccAv1->pCur_frame->stride[0];
    const uint8_t *src_buf = ccAv1->pCur_frame->frame[0] + block_y * src_stride + block_x;
    uint8_t pred[64 * 64];
    uint8_t *src;
    int src_stride_ref;
    SubpelParams subpel_params;
    enc_calc_subpel_params(&cand_mv, inter_pred_params_p, &src, &subpel_params, &src_stride_ref);
    av1_make_inter_predictor(src, src_stride_ref, pred, block_size, inter_pred_params_p, &subpel_params);
    uint64_t ssd = 0;
    for (int r = 0; r < block_size; r += 16) {
        const int ch = AOMMIN(16, block_size - r);
        ssd += (uint64_t)aom_sse(src_buf + r * src_stride, src_stride, pred + r * block_size, block_size, block_size, ch);
        if (ssd >= limit) return ssd;
    }
    return ssd;
}



int findPredictMode(
    ccAv1_s *ccAv1,
    int block_x,
    int block_y,
    int block_size,
    MV *mv,
    PREDICTION_MODE *pmbmi_mode,
    int8_t *pskip_txfm,
    int8_t *ref_mv_idx,
    ccAv1_frame_s *ref_img,
    const MV *seed_mv
)
{
    int plane=0,sad_threshold=2,need_half_pixel=1;
    // check zero mv
    unsigned char *src_buf =ccAv1->pCur_frame->frame[plane]+block_y*ccAv1->pCur_frame->stride[plane]+block_x;
    unsigned char *ref_address =ref_img->frame[plane]+block_y*ref_img->stride[plane]+block_x;
    int src_stride = ccAv1->pCur_frame->stride[plane];
    int ref_stride = ref_img->stride[plane];
    int rdmult = cc_compute_rd_mult_based_on_qindex(ccAv1);
    MV mv0={0,0};
    
    float fsad0 = sad(src_buf, src_stride, ref_address, ref_stride,block_size,block_size);
    
    cc_get_ref_mode_ctx(ccAv1,block_x,block_y,block_size);
    
    int rate0 = cc_get_mv_rate(ccAv1,mv0);
    int rdbest = RDCOST(rdmult, rate0, fsad0);

    {
        (void)sad_threshold;
        (void)fsad0;
        static const int py_steps[6] = {32, 16, 8, 4, 2, 1};
        static const MV nb8[8] = {
            {-1,-1},{0,-1},{1,-1},{-1,0},{1,0},{-1,1},{0,1},{1,1}
        };
        MV starts[5];
        int n_starts = 0;
        starts[n_starts++] = seed_mv ? (MV){seed_mv->row / 8, seed_mv->col / 8} : (MV){0, 0};
        const int max_st = seed_mv ? 2 : 3;
        for (int i = 0; i < ccAv1->refmv_count && n_starts < max_st; ++i) {
            MV sm = {ccAv1->ref_mv_stack[i].this_mv.as_mv.row / 8,
                     ccAv1->ref_mv_stack[i].this_mv.as_mv.col / 8};
            int dup = 0;
            for (int k = 0; k < n_starts; ++k)
                if (starts[k].row == sm.row && starts[k].col == sm.col) dup = 1;
            if (!dup) starts[n_starts++] = sm;
        }

        int best_x = 0, best_y = 0;
        uint64_t best_sad_fp = (uint64_t)sad(src_buf, src_stride, ref_address, ref_stride, block_size, block_size);

        for (int si = 0; si < n_starts; ++si) {
            const int step_start = seed_mv ? 2 : 0;
            int cur_x = CLIP(starts[si].col, -64, 64);
            int cur_y = CLIP(starts[si].row, -64, 64);
            cur_x = CLIP(cur_x, -block_x, ccAv1->width - block_x - block_size);
            cur_y = CLIP(cur_y, -block_y, ccAv1->height - block_y - block_size);
            uint64_t cur_sad = (uint64_t)sad(src_buf, src_stride,
                                              ref_address + cur_y * ref_stride + cur_x,
                                              ref_stride, block_size, block_size);
            if (cur_sad < best_sad_fp) {
                best_sad_fp = cur_sad;
                best_x = cur_x;
                best_y = cur_y;
            }
            for (int li = step_start; li < 6; ++li) {
                const int step = py_steps[li];
                for (int pass = 0; pass < 3; ++pass) {
                    int next_x = cur_x, next_y = cur_y;
                    uint64_t step_best_sad = cur_sad;
                    for (int d = 0; d < 8; ++d) {
                        int nx = CLIP(cur_x + nb8[d].col * step, -64, 64);
                        int ny = CLIP(cur_y + nb8[d].row * step, -64, 64);
                        nx = CLIP(nx, -block_x, ccAv1->width - block_x - block_size);
                        ny = CLIP(ny, -block_y, ccAv1->height - block_y - block_size);
                        if (nx == cur_x && ny == cur_y) continue;
                        uint64_t nsad = (uint64_t)sad(src_buf, src_stride,
                                                       ref_address + ny * ref_stride + nx,
                                                       ref_stride, block_size, block_size);
                        if (nsad < step_best_sad) {
                            step_best_sad = nsad;
                            next_x = nx;
                            next_y = ny;
                        }
                    }
                    if (next_x == cur_x && next_y == cur_y) break;
                    cur_x = next_x;
                    cur_y = next_y;
                    cur_sad = step_best_sad;
                    if (cur_sad < best_sad_fp) {
                        best_sad_fp = cur_sad;
                        best_x = cur_x;
                        best_y = cur_y;
                    }
                }
            }
        }
        mv->col = best_x;
        mv->row = best_y;
    }
    mv->col*=8;
    mv->row*=8;
    cc_clamp_mv_ref(mv, ccAv1, block_x, block_y, block_size);

    if(need_half_pixel)
    {
        InterPredParams sub_ipp;
        struct buf_2d sub_pre_buf;
        struct scale_factors sub_sf = {16384, 16384, 1024, 1024};
        int_interpfilters sub_ifilters = av1_broadcast_interp_filter(EIGHTTAP_REGULAR);
        sub_pre_buf.width = ref_img->width[0];
        sub_pre_buf.height = ref_img->height[0];
        sub_pre_buf.stride = ref_img->stride[0];
        sub_pre_buf.buf = ref_img->frame[0];
        sub_pre_buf.buf0 = ref_img->frame[0];
        av1_init_inter_params(&sub_ipp, block_size, block_size, block_y, block_x,
                              0, 0, 8, 0, 0, &sub_sf, &sub_pre_buf, sub_ifilters);
        sub_ipp.conv_params = get_conv_params_no_round(0, 0, sub_pre_buf.buf0, MAX_SB_SIZE, 0, 8);

        MV best_mv = *mv;
        uint64_t besterr = cc_subpel_y_ssd(ccAv1, block_x, block_y, block_size, best_mv, UINT64_MAX, &sub_ipp);
        static const MV sub_off[8] = {{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1}};
        const int min_step = ccAv1->features.allow_high_precision_mv ? 1 : 2;
        const int start_step = 2;
        const int ndir = 4;
        for(int step=start_step; step>=min_step; step>>=1) {
            for (int pass = 0; pass < 3; ++pass) {
                const MV center = best_mv;
                for(int d=0; d<ndir; ++d) {
                    MV cand = {center.row + sub_off[d].row * step, center.col + sub_off[d].col * step};
                    uint64_t e = cc_subpel_y_ssd(ccAv1, block_x, block_y, block_size, cand, besterr, &sub_ipp);
                    if(e < besterr) {
                        besterr = e;
                        best_mv = cand;
                        cc_clamp_mv_ref(&best_mv, ccAv1, block_x, block_y, block_size);
                    }
                }
                if (best_mv.row == center.row && best_mv.col == center.col) break;
            }
        }
        mv->col = best_mv.col;
        mv->row = best_mv.row;
    }
    cc_clamp_mv_ref(mv, ccAv1, block_x, block_y, block_size);
    

    if(0)
    {
        int s = (rand()%16)-8;
        mv->col = (s>>1)<<1;//CLIP(s,0-block_x,ccAv1->width-block_x-block_size);
        s = (rand()%16)-8;
        mv->row = (s>>1)<<1;//CLIP(s,0-block_y,ccAv1->height-block_y-block_size);
    }

    *pmbmi_mode = NEWMV;

//    if(ccAv1->refmv_count>0)
    {
        if((mv->col==ccAv1->ref_mv_stack[0].this_mv.as_mv.col)&&
            (mv->row==ccAv1->ref_mv_stack[0].this_mv.as_mv.row))
        {
            *pmbmi_mode=NEARESTMV;
        }
        
        for(int i=1;i<AOMMIN(ccAv1->refmv_count,3);i++)
        {
            if((mv->col==ccAv1->ref_mv_stack[i].this_mv.as_mv.col)&&
                (mv->row==ccAv1->ref_mv_stack[i].this_mv.as_mv.row))
            {
                *pmbmi_mode=NEARMV;
                *ref_mv_idx = i-1;
                break;
            }

        }
    }

//    if((mv->col==0)&&(mv->row==0))
//    {
//        *pmbmi_mode=GLOBALMV;
//    }
//    *pskip_txfm = 0;
    return 0;
}
void read_inter_encode_info(
    ccAv1_s *ccAv1,
    int block_size,
    int *skip_mode,
    PREDICTION_MODE *mbmi_mode,
    UV_PREDICTION_MODE *mbmi_uv_mode,
    int8_t *skip_txfm,
    int *is_inter,
    MV *mv,
    uint8_t *ref_mv_idx,
    PALETTE_MODE_INFO *palette_mode_info_t,
    FILE *fp,
    FILE *fp_colormap)
{
    fread(skip_mode,1,sizeof(int),fp);
    fread(mbmi_mode,1,1,fp);
    fread(mbmi_uv_mode,1,1,fp);
    fread(skip_txfm,1,sizeof(int8_t),fp);
    fread(is_inter,1,sizeof(int),fp);
    fread(&(mv->col),1,sizeof(int16_t),fp);
    fread(&(mv->row),1,sizeof(int16_t),fp);
    fread(ref_mv_idx,1,sizeof(uint8_t),fp);
    if(!(*is_inter)){
        for(int i=0;i<2;i++){
            fread(&(palette_mode_info_t->palette_size[i]),1,sizeof(uint8_t),fp);
        }
        for(int j=0;j<PALETTE_MAX_SIZE*3;j++)
        {
            fread(&(palette_mode_info_t->palette_colors[j]),1,sizeof(uint16_t),fp);
        }
        for(int i=0;i<2;i++){
            if(palette_mode_info_t->palette_size[i]>0)
            {
                for(int k=0;k<(block_size>>(i>0))*(block_size>>(i>0));k++)
                    fread(&ccAv1->color_index_map[i][k],1,sizeof(uint8_t),fp_colormap);
            }
        }

    }

}
typedef struct {
    PREDICTION_MODE mode;
    int ref_mv_idx;
    MV mv;
} CCInterModeCand;

typedef struct {
    MV_REFERENCE_FRAME rf;
    MV_REFERENCE_FRAME ref_frame0;
    uint8_t ref_mv_count[MODE_CTX_REF_FRAMES];
    CANDIDATE_MV ref_mv_stack[MODE_CTX_REF_FRAMES][MAX_REF_MV_STACK_SIZE];
    uint16_t ref_mv_weight[MODE_CTX_REF_FRAMES][MAX_REF_MV_STACK_SIZE];
    int_mv ref_mvs[MODE_CTX_REF_FRAMES][MAX_MV_REF_CANDIDATES];
    int16_t inter_mode_ctx[MODE_CTX_REF_FRAMES];
    int_mv nearest_mv;
    int_mv near_mv;
    int16_t mode_ctx;
} CCStdMvRefs;

static void cc_apply_std_ref_stack(ccAv1_s *ccAv1, const CCStdMvRefs *refs);

static void cc_inter_set_cells_full(ccAv1_s *ccAv1, int blk_x, int blk_y,
                                    int bw, int bh, BLOCK_SIZE bsize, TX_SIZE tx_size,
                                    int is_inter, PREDICTION_MODE mode, UV_PREDICTION_MODE uv_mode,
                                    int ref_mv_idx, MV mv, int skip, MV_REFERENCE_FRAME ref_frame) {
    const int p4x4 = (blk_x >> 2) + (blk_y >> 2) * ccAv1->mi_grid_base_stride;
    for (int j = 0; j < bh; ++j) {
        for (int i = 0; i < bw; ++i) {
            MB_MODE_INFO *m = ccAv1->mi_grid_base[p4x4 + i + j * ccAv1->mi_grid_base_stride];
            m->mode = mode;
            m->uv_mode = uv_mode;
            m->angle_delta[PLANE_TYPE_Y] = 0;
            m->angle_delta[PLANE_TYPE_UV] = 0;
            m->bsize = bsize;
            m->partition = PARTITION_NONE;
            m->tx_size = tx_size;
            m->ref_frame[0] = is_inter ? ref_frame : INTRA_FRAME;
            m->ref_frame[1] = NONE_FRAME;
            m->ref_mv_idx = (uint8_t)ref_mv_idx;
            m->mv[0].as_mv = is_inter ? mv : (MV){0, 0};
            m->skip_txfm = (int8_t)skip;
            m->filter_intra_mode_info.use_filter_intra = 0;
            m->palette_mode_info.palette_size[0] = 0;
            m->palette_mode_info.palette_size[1] = 0;
        }
    }
}

static void cc_inter_set_cells(ccAv1_s *ccAv1, int blk_x, int blk_y,
                               int bw, int bh, BLOCK_SIZE bsize, TX_SIZE tx_size,
                               PREDICTION_MODE mode, int ref_mv_idx, MV mv, int skip,
                               MV_REFERENCE_FRAME ref_frame) {
    cc_inter_set_cells_full(ccAv1, blk_x, blk_y, bw, bh, bsize, tx_size,
                            1, mode, UV_DC_PRED, ref_mv_idx, mv, skip, ref_frame);
}

static MACROBLOCKD *cc_setup_if_xd(ccAv1_s *ccAv1, int blk_x, int blk_y, BLOCK_SIZE bsize,
                                   TX_SIZE luma_tx_size) {
    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    MACROBLOCKD *xd = &rs->if_xd_ring[rs->if_xd_idx & 3];
    rs->if_xd_idx++;
    const int mi_row = blk_y >> 2;
    const int mi_col = blk_x >> 2;
    const int bw = tx_size_wide[luma_tx_size] >> 2;
    const int bh = tx_size_high[luma_tx_size] >> 2;
    xd->mi_stride = ccAv1->mi_grid_base_stride;
    xd->mi = &ccAv1->mi_grid_base[mi_row * xd->mi_stride + mi_col];
    xd->tile.mi_row_start = 0;
    xd->tile.mi_col_start = 0;
    xd->tile.mi_row_end = ccAv1->mi_height;
    xd->tile.mi_col_end = ccAv1->mi_width;
    for (int p = 0; p < 3; ++p) {
        xd->plane[p].subsampling_x = (p > 0);
        xd->plane[p].subsampling_y = (p > 0);
    }
    set_plane_n4(xd, bw, bh, 3);
    set_mi_row_col(xd, &xd->tile, mi_row, bh, mi_col, bw,
                   ccAv1->mi_height, ccAv1->mi_width);
    (void)bsize;
    return xd;
}

static TX_TYPE cc_if_intra_tx_type(const MB_MODE_INFO *mbmi, int plane,
                                   TX_SIZE tx_size) {
    if (txsize_sqr_up_map[tx_size] > TX_32X32) return DCT_DCT;
    PLANE_TYPE plane_type = (plane == 0) ? PLANE_TYPE_Y : PLANE_TYPE_UV;
    TX_TYPE tx_type = intra_mode_to_tx_type(mbmi, plane_type);
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(tx_size, 0, false);
    if (!av1_ext_tx_used[tx_set_type][tx_type]) tx_type = DCT_DCT;
    return tx_type;
}

static void cc_set_neighbors_ref_counts_local(ccAv1_s *ccAv1, int block_x, int block_y) {
    const int p4x4 = (block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride;
    for (int i = 0; i < REF_FRAMES; ++i) ccAv1->neighbors_ref_counts[i] = 0;
    if ((block_y >> 2) > 0) {
        MB_MODE_INFO *above_mi = ccAv1->mi_grid_base[p4x4 - ccAv1->mi_grid_base_stride];
        if (above_mi->ref_frame[0] > INTRA_FRAME)
            ccAv1->neighbors_ref_counts[above_mi->ref_frame[0]]++;
    }
    if ((block_x >> 2) > 0) {
        MB_MODE_INFO *left_mi = ccAv1->mi_grid_base[p4x4 - 1];
        if (left_mi->ref_frame[0] > INTRA_FRAME)
            ccAv1->neighbors_ref_counts[left_mi->ref_frame[0]]++;
    }
}

extern int av1_get_pred_context_switchable_interp(const MACROBLOCKD *xd, int dir);
static int cc_get_switchable_filter_ctx(ccAv1_s *ccAv1, int block_x, int block_y) {
    MACROBLOCKD *xd = &((CCRdoScratch *)ccAv1->rdo_scratch)->filter_ctx_xd;
    const int p4 = (block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride;
    xd->mi = &ccAv1->mi_grid_base[p4];
    xd->mi_stride = ccAv1->mi_grid_base_stride;
    xd->left_available = ((block_x >> 2) > 0);
    xd->up_available = ((block_y >> 2) > 0);
    return av1_get_pred_context_switchable_interp(xd, 0);
}

static void cc_write_block_header_common(ccAv1_s *ccAv1, const CCStdMvRefs *refs,
                                         int block_x, int block_y, int block_size,
                                         int is_inter, int16_t mode_ctx, int skip) {
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
    cc_set_neighbors_ref_counts_local(ccAv1, block_x, block_y);
    cc_write_skip_mode(ccAv1, block_x, block_y);
    cc_write_skip(ccAv1, block_x, block_y);
    cc_write_delta_q_params(ccAv1, block_x, block_y);
    if (!mbmi->skip_mode)
        cc_write_is_inter(ccAv1, block_x, block_y, is_inter);
    if (is_inter) {
        cc_write_ref_frames(ccAv1, block_x, block_y, block_size);
        cc_write_inter_mode(ccAv1, block_x, block_y, block_size, mode_ctx);
        if ((mbmi->mode == NEWMV) || have_nearmv_in_inter_mode(mbmi->mode))
            cc_write_drl_idx(ccAv1, block_x, block_y, block_size);
        if (mbmi->mode == NEWMV) {
            int ref_mv_idx = mbmi->ref_mv_idx;
            int_mv ref_mv = ccAv1->ref_mv_stack[ref_mv_idx].this_mv;
            cc_av1_encode_mv(ccAv1, block_x, block_y, block_size, &ref_mv.as_mv);
        }
        if (ccAv1->features.interp_filter == SWITCHABLE) {
            MB_MODE_INFO *cur_mi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
            const InterpFilter filt = av1_extract_interp_filter(cur_mi->interp_filters, 0);
            const int ctx = cc_get_switchable_filter_ctx(ccAv1, block_x, block_y);
            aom_write_symbol(ccAv1->w, filt, ccAv1->tile_ctx->switchable_interp_cdf[ctx], SWITCHABLE_FILTERS);
        }
        if (!skip)
            cc_write_tx_size_vartx(ccAv1, block_x, block_y, block_size);
    } else {
        cc_write_intra_prediction_modes_inter(ccAv1, block_x, block_y, block_size);
        cc_write_selected_tx_size(ccAv1, block_x, block_y, block_size);
    }
}

static void cc_apply_std_ref_stack(ccAv1_s *ccAv1, const CCStdMvRefs *refs) {
    const int rf = refs->rf;
    ccAv1->refmv_count = refs->ref_mv_count[rf];
    memcpy(ccAv1->ref_mv_stack, refs->ref_mv_stack[rf], sizeof(CANDIDATE_MV) * MAX_REF_MV_STACK_SIZE);
    memcpy(ccAv1->ref_mv_weight, refs->ref_mv_weight[rf], sizeof(uint16_t) * MAX_REF_MV_STACK_SIZE);
}

static void cc_compute_std_mv_refs(ccAv1_s *ccAv1, int block_x, int block_y,
                                   BLOCK_SIZE bsize, MV_REFERENCE_FRAME ref_frame0, CCStdMvRefs *out) {
    AV1_COMMON *s_cm = (AV1_COMMON *)ccAv1->std_refs_cm;
    RefCntBuffer *s_cur_buf = (RefCntBuffer *)ccAv1->std_refs_cur_buf;
    if (s_cm == NULL) {
        s_cm = (AV1_COMMON *)calloc(1, sizeof(AV1_COMMON));
        s_cur_buf = (RefCntBuffer *)calloc(1, sizeof(RefCntBuffer));
        ccAv1->std_refs_cm = s_cm;
        ccAv1->std_refs_cur_buf = s_cur_buf;
    }
    s_cm->features = ccAv1->features;
    s_cm->features.allow_ref_frame_mvs = false;
    s_cm->seq_params = &ccAv1->seq_params;
    s_cm->cur_frame = s_cur_buf;
    s_cm->mi_params.mi_rows = ccAv1->mi_height;
    s_cm->mi_params.mi_cols = ccAv1->mi_width;
    s_cm->mi_params.mi_stride = ccAv1->mi_grid_base_stride;
    s_cm->mi_params.mi_grid_base = ccAv1->mi_grid_base;
    memset(s_cm->ref_frame_sign_bias, 0, sizeof(s_cm->ref_frame_sign_bias));

    const int mi_row = block_y >> 2;
    const int mi_col = block_x >> 2;
    const int bw = mi_size_wide[bsize];
    const int bh = mi_size_high[bsize];
    MACROBLOCKD *xd = &((CCRdoScratch *)ccAv1->rdo_scratch)->mvrefs_xd;
    xd->mi_stride = ccAv1->mi_grid_base_stride;
    xd->mi = &ccAv1->mi_grid_base[mi_row * xd->mi_stride + mi_col];
    xd->tile.mi_row_start = 0;
    xd->tile.mi_col_start = 0;
    xd->tile.mi_row_end = ccAv1->mi_height;
    xd->tile.mi_col_end = ccAv1->mi_width;
    for (int p = 0; p < 3; ++p) {
        xd->plane[p].subsampling_x = (p > 0);
        xd->plane[p].subsampling_y = (p > 0);
    }
    set_plane_n4(xd, bw, bh, 3);
    set_mi_row_col(xd, &xd->tile, mi_row, bh, mi_col, bw,
                   ccAv1->mi_height, ccAv1->mi_width);

    MB_MODE_INFO *mbmi = xd->mi[0];
    mbmi->bsize = bsize;
    mbmi->ref_frame[0] = ref_frame0;
    mbmi->ref_frame[1] = NONE_FRAME;

    const MV_REFERENCE_FRAME rf = av1_ref_frame_type(mbmi->ref_frame);
    memset(out->ref_mv_count, 0, sizeof(out->ref_mv_count));
    memset(out->ref_mv_stack[rf], 0, sizeof(out->ref_mv_stack[rf]));
    memset(out->ref_mv_weight[rf], 0, sizeof(out->ref_mv_weight[rf]));
    memset(out->ref_mvs, 0, sizeof(out->ref_mvs));
    memset(out->inter_mode_ctx, 0, sizeof(out->inter_mode_ctx));
    out->rf = rf;
    out->ref_frame0 = ref_frame0;
    av1_find_mv_refs(s_cm, xd, mbmi, rf, out->ref_mv_count, out->ref_mv_stack,
                     out->ref_mv_weight, out->ref_mvs, NULL, out->inter_mode_ctx);
    av1_find_best_ref_mvs(ccAv1->features.allow_high_precision_mv,
                          out->ref_mvs[rf], &out->nearest_mv, &out->near_mv,
                          ccAv1->features.cur_frame_force_integer_mv);
    out->mode_ctx = av1_mode_context_analyzer(out->inter_mode_ctx, mbmi->ref_frame);
}

static uint8_t *cc_get_plane_pred_cached(ccAv1_s *ccAv1, ccAv1_frame_s *ref_img, int block_x, int block_y,
                                         int w, int h, MV mv, int sel_f, int plane) {
    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    uint32_t hsh = (uint32_t)(block_x * 131) ^ (uint32_t)(block_y * 524287) ^
                   (uint32_t)(mv.row * 2654435761u) ^ (uint32_t)(mv.col * 2246822519u) ^
                   ((uint32_t)sel_f * 3266489917u) ^ ((uint32_t)plane * 668265263u) ^ ((uint32_t)w * 374761393u);
    int ins = 0, empty_idx = -1;
    const int fm_c = ccAv1->fast_mode;
    const int mask = fm_c ? 1023 : 511;
    const int base_slot = fm_c ? (int)((hsh >> 6) & 1023) : (int)((hsh >> 4) & 511);
    ins = base_slot;
    const int nprobe = fm_c ? 4 : 1;
    for (int k = 0; k < nprobe; ++k) {
        const int idx = (base_slot + k) & mask;
        CCPredCacheKey *pk = &rs->pred_key[idx];
        if (pk->ref_img == (const void *)ref_img && pk->block_x == block_x && pk->block_y == block_y &&
            pk->w == w && pk->h == h && pk->plane == plane &&
            pk->mv_row == mv.row && pk->mv_col == mv.col && pk->filter == sel_f) {
            return rs->pred_data[idx];
        }
        if (pk->ref_img == NULL && empty_idx < 0) empty_idx = idx;
    }
    if (fm_c && empty_idx >= 0) ins = empty_idx;
    uint8_t *dst = rs->pred_data[ins];
    const int ss = (plane > 0) ? 1 : 0;
    uint8_t *src_ref;
    int ref_stride;
    SubpelParams subpel_params;
    InterPredParams inter_pred_params;
    struct buf_2d pre_buf;
    struct scale_factors sf = {16384, 16384, 1024, 1024};
    int_interpfilters interp_filters = av1_broadcast_interp_filter((InterpFilter)sel_f);
    pre_buf.width = ref_img->width[plane];
    pre_buf.height = ref_img->height[plane];
    pre_buf.stride = ref_img->stride[plane];
    pre_buf.buf = ref_img->frame[plane];
    pre_buf.buf0 = ref_img->frame[plane];
    av1_init_inter_params(&inter_pred_params, h, w, block_y >> ss, block_x >> ss, ss, ss, 8, 0, 0, &sf, &pre_buf, interp_filters);
    inter_pred_params.conv_params = get_conv_params_no_round(0, plane, pre_buf.buf0, MAX_SB_SIZE, 0, 8);
    enc_calc_subpel_params(&mv, &inter_pred_params, &src_ref, &subpel_params, &ref_stride);
    av1_make_inter_predictor(src_ref, ref_stride, dst, w, &inter_pred_params, &subpel_params);
    CCPredCacheKey *wk = &rs->pred_key[ins];
    wk->block_x = block_x; wk->block_y = block_y; wk->w = w; wk->h = h; wk->plane = plane;
    wk->ref_img = (const void *)ref_img; wk->mv_row = mv.row; wk->mv_col = mv.col; wk->filter = sel_f;
    return dst;
}

static int cc_fast1_full_yuv_eval = 0;

static int64_t cc_inter_eval_mode_cand_ex(
    ccAv1_s *ccAv1, const CCStdMvRefs *refs, int block_x, int block_y, int block_size,
    BLOCK_SIZE bsize, TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
    int is_inter, PREDICTION_MODE mode, UV_PREDICTION_MODE uv_mode,
    int ref_mv_idx, MV mv, int64_t rdmult, int force_skip, int tx_type_override, int interp_filter_sel) {
    const int bw = tx_size_wide[luma_tx_size] >> 2;
    const int bh = tx_size_high[luma_tx_size] >> 2;
    const int sel_f = (interp_filter_sel >= 0 && interp_filter_sel < SWITCHABLE_FILTERS) ? interp_filter_sel : EIGHTTAP_REGULAR;
    const TX_SIZE plane_tx_arr[3] = {luma_tx_size, uv_tx_size, uv_tx_size};
    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, refs->ref_frame0);

    MB_MODE_INFO *top_mi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
    top_mi->mode = mode;
    top_mi->uv_mode = uv_mode;
    top_mi->angle_delta[PLANE_TYPE_Y] = 0;
    top_mi->angle_delta[PLANE_TYPE_UV] = 0;
    top_mi->bsize = bsize;
    top_mi->partition = PARTITION_NONE;
    top_mi->tx_size = luma_tx_size;
    top_mi->ref_frame[0] = is_inter ? refs->ref_frame0 : INTRA_FRAME;
    top_mi->ref_frame[1] = NONE_FRAME;
    top_mi->ref_mv_idx = (uint8_t)ref_mv_idx;
    top_mi->mv[0].as_mv = is_inter ? mv : (MV){0, 0};
    top_mi->skip_txfm = (int8_t)1;
    top_mi->filter_intra_mode_info.use_filter_intra = 0;
    top_mi->palette_mode_info.palette_size[0] = 0;
    top_mi->palette_mode_info.palette_size[1] = 0;
    top_mi->interp_filters = av1_broadcast_interp_filter((InterpFilter)sel_f);

    MACROBLOCKD *xd = is_inter ? NULL : cc_setup_if_xd(ccAv1, block_x, block_y, bsize, luma_tx_size);

    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    tran_low_t (*qcoeff)[4096] = rs->qcoeff;
    tran_low_t (*dqcoeff)[4096] = rs->dqcoeff;
    uint16_t eob[3] = {0, 0, 0};
    uint8_t ent[3] = {0, 0, 0};
    TX_TYPE plane_tx_type[3] = {DCT_DCT, DCT_DCT, DCT_DCT};
    int skip = 1;
    uint64_t dist = 0;
    MB_MODE_INFO *blk_mbmi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
    CCRdoScratch *qrs = (CCRdoScratch *)ccAv1->rdo_scratch;
    const int qkey = blk_mbmi->current_qindex + 1;
    if (qrs->cand_qparams_key != qkey) {
        cc_set_q_index(&(ccAv1->enc_quant_dequant_params), blk_mbmi->current_qindex, qrs->cand_qparams);
        qrs->cand_qparams_key = qkey;
    }
    struct macroblock_plane *qparams = qrs->cand_qparams;

    const int luma_ev = (ccAv1->fast_mode && is_inter) && !cc_fast1_full_yuv_eval;
    for (int plane = 0; plane < 3; ++plane) {
        TX_SIZE this_tx = plane_tx_arr[plane];
        if (luma_ev && plane > 0) {
            BLOCK_SIZE plane_bsize = get_plane_block_size(bsize, 1, 1);
            TXB_CTX txb_ctx;
            get_txb_ctx(plane_bsize, this_tx, plane,
                        ccAv1->above_contexts.entropy[plane][0] + (block_x >> 3),
                        &(ccAv1->left_entropy_context[plane][(block_y >> 3) % 16]), &txb_ctx);
            ent[plane] = (txb_ctx.txb_skip_ctx | txb_ctx.dc_sign_ctx << DC_SIGN_CTX_SHIFT);
            eob[plane] = 0;
            continue;
        }
        const int w = tx_size_wide[this_tx];
        const int h = tx_size_high[this_tx];
        const int ss = (plane > 0);
        const int stride = ccAv1->pRecon_frame->stride[plane];
        const int src_stride = ccAv1->pCur_frame->stride[plane];
        const int byp = block_y >> ss;
        const int bxp = block_x >> ss;
        uint8_t *pblock = ccAv1->pRecon_frame->frame[plane] + byp * stride + bxp;
        const uint8_t *src = ccAv1->pCur_frame->frame[plane] + byp * src_stride + bxp;

        uint8_t *recon_tmp = rs->eval_recon_tmp;
        const uint8_t *pred_p = rs->eval_pred_tmp;
        uint8_t *pred_tmp = rs->eval_pred_tmp;

        TX_TYPE this_tx_type = (tx_type_override >= 0 && (is_inter || plane == 0)) ? (TX_TYPE)tx_type_override : (is_inter ? DCT_DCT : cc_if_intra_tx_type(blk_mbmi, plane, this_tx));
        if (is_inter && plane > 0 && ccAv1->fast_mode) {
            const TX_TYPE l_tt = (eob[0] && get_ext_tx_types(luma_tx_size, 1, ccAv1->features.reduced_tx_set_used) > 1) ? this_tx_type : DCT_DCT;
            this_tx_type = cc_inter_uv_tx_type(this_tx, l_tt, ccAv1->features.reduced_tx_set_used);
        }

        if (is_inter) {
            pred_p = cc_get_plane_pred_cached(ccAv1, ref_img, block_x, block_y, w, h, mv, sel_f, plane);
        } else {
            const PREDICTION_MODE pred_mode = (plane == 0) ? mode : get_uv_mode(uv_mode);
            av1_predict_intra_block(xd, ccAv1->seq_params.sb_size,
                                    ccAv1->seq_params.enable_intra_edge_filter,
                                    xd->plane[plane].width, xd->plane[plane].height,
                                    this_tx, pred_mode, 0, 0, FILTER_INTRA_MODES,
                                    pblock, stride, pred_tmp, w, 0, 0, plane);
        }

        if (force_skip) {
            dist += (uint64_t)aom_sse(src, src_stride, pred_p, w, w, h);
            eob[plane] = 0;
            continue;
        }
        memcpy(recon_tmp, pred_p, (size_t)(w * h));

        int16_t *src_diff = rs->eval_src_diff;
        av1_subtract_block((BitDepthInfo){8, 0}, h, w, src_diff, 64, src, src_stride, pred_p, w);

        TxfmParam txfm_param = {0};
        txfm_param.tx_type = this_tx_type;
        txfm_param.tx_size = this_tx;
        txfm_param.lossless = 0;
        txfm_param.tx_set_type = av1_get_ext_tx_set_type(this_tx, is_inter, false);
        txfm_param.bd = 8;
        txfm_param.is_hbd = 0;
        QUANT_PARAM quant_param;
        av1_setup_quant(this_tx, 0, 1, 0, &quant_param);
        tran_low_t *tmp_coeff = rs->eval_tmp_coeff;
        av1_fwd_txfm(src_diff, tmp_coeff, 64, &txfm_param);

        quant_func_list[quant_param.xform_quant_idx](tmp_coeff, av1_get_max_eob(this_tx), qparams,
                                                    qcoeff[plane], dqcoeff[plane], &eob[plane],
                                                    get_scan(this_tx, this_tx_type), &quant_param);
        if (eob[plane] != 0) skip = 0;
        plane_tx_type[plane] = (plane == 0 && eob[plane] == 0) ? DCT_DCT : this_tx_type;

        if (eob[plane] != 0) {
            TxfmParam itxfm_param = {0};
            itxfm_param.tx_type = plane_tx_type[plane];
            itxfm_param.tx_size = this_tx;
            itxfm_param.eob = eob[plane];
            itxfm_param.lossless = 0;
            itxfm_param.bd = 8;
            itxfm_param.is_hbd = 0;
            itxfm_param.tx_set_type = av1_get_ext_tx_set_type(this_tx, is_inter, false);
            av1_inv_txfm_add(dqcoeff[plane], recon_tmp, w, &itxfm_param);
        }
        dist += (uint64_t)aom_sse(src, src_stride, recon_tmp, w, w, h);

        BLOCK_SIZE plane_bsize = get_plane_block_size(bsize, ss, ss);
        TXB_CTX txb_ctx;
        get_txb_ctx(plane_bsize, this_tx, plane,
                    ccAv1->above_contexts.entropy[plane][0] + (block_x >> (2 + ss)),
                    &(ccAv1->left_entropy_context[plane][(block_y >> (2 + ss)) % (16 >> ss)]),
                    &txb_ctx);
        ent[plane] = (txb_ctx.txb_skip_ctx | txb_ctx.dc_sign_ctx << DC_SIGN_CTX_SHIFT);
    }

    if (force_skip) skip = 1;
    top_mi->skip_txfm = (int8_t)skip;
    if (is_inter && (mode == NEWMV || have_nearmv_in_inter_mode(mode)))
        cc_apply_std_ref_stack(ccAv1, refs);

    if (tx_type_override >= 0 && eob[0] == 0) return INT64_MAX / 4;

    cc_init_rate_cost_lut();
    cc_fast_rate_acc = 0;
    cc_fast_rate_on = 1;

    cc_write_block_header_common(ccAv1, refs, block_x, block_y, block_size, is_inter, refs->mode_ctx, skip);
    unsigned long long racc = cc_fast_rate_acc;
    cc_fast_rate_on = 0;
    if (!skip) {
        for (int plane = 0; plane < 3; ++plane)
            cc_cost_coeffs_txb_direct(ccAv1, qcoeff[plane], eob[plane], ent[plane],
                                      plane, plane_tx_arr[plane], plane_tx_type[plane],
                                      is_inter, mode, &racc);
    }
    const int total_bits = (int)((racc + 128) >> 8);

    return (int64_t)total_bits * rdmult + (int64_t)dist * 128;
}

static int64_t cc_inter_eval_mode_cand(
    ccAv1_s *ccAv1, const CCStdMvRefs *refs, int block_x, int block_y, int block_size,
    BLOCK_SIZE bsize, TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
    int is_inter, PREDICTION_MODE mode, UV_PREDICTION_MODE uv_mode,
    int ref_mv_idx, MV mv, int64_t rdmult, int force_skip) {
    return cc_inter_eval_mode_cand_ex(ccAv1, refs, block_x, block_y, block_size, bsize, luma_tx_size, uv_tx_size,
                                      is_inter, mode, uv_mode, ref_mv_idx, mv, rdmult, force_skip, -1, -1);
}

static TX_TYPE cc_inter_intra_select_tx_type(ccAv1_s *ccAv1, const CCStdMvRefs *refs, int block_x, int block_y,
                                             int block_size, BLOCK_SIZE bsize, TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
                                             PREDICTION_MODE mode, UV_PREDICTION_MODE uv_mode, int ref_mv_idx,
                                             int64_t rdmult, TX_TYPE def_tx) {
    if (txsize_sqr_up_map[luma_tx_size] > TX_32X32) return def_tx;
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(luma_tx_size, 0, ccAv1->features.reduced_tx_set_used);
    const int w = tx_size_wide[luma_tx_size], h = tx_size_high[luma_tx_size];
    MACROBLOCKD *xd = cc_setup_if_xd(ccAv1, block_x, block_y, bsize, luma_tx_size);
    uint8_t pred[64 * 64];
    const int stride = ccAv1->pRecon_frame->stride[0];
    uint8_t *ref = ccAv1->pRecon_frame->frame[0] + block_y * stride + block_x;
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + block_y * ccAv1->pCur_frame->stride[0] + block_x;
    av1_predict_intra_block(xd, ccAv1->seq_params.sb_size, ccAv1->seq_params.enable_intra_edge_filter,
                            xd->plane[0].width, xd->plane[0].height,
                            luma_tx_size, mode, 0, 0, FILTER_INTRA_MODES,
                            ref, stride, pred, w, 0, 0, AOM_PLANE_Y);
    struct macroblock_plane qp[3];
    MB_MODE_INFO *blk_mbmi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
    cc_set_q_index(&(ccAv1->enc_quant_dequant_params), blk_mbmi->current_qindex, qp);

    double best_pre = 1e30;
    int chal_t = -1;
    for (int t = 0; t < TX_TYPES; ++t) {
        if (t == (int)def_tx || !av1_ext_tx_used[tx_set_type][t]) continue;
        int16_t src_diff[4096];
        av1_subtract_block((BitDepthInfo){8, 0}, h, w, src_diff, 64, src, ccAv1->pCur_frame->stride[0], pred, w);
        TxfmParam txfm_param = {0};
        txfm_param.tx_type = (TX_TYPE)t;
        txfm_param.tx_size = luma_tx_size;
        txfm_param.lossless = 0;
        txfm_param.tx_set_type = tx_set_type;
        txfm_param.bd = 8;
        txfm_param.is_hbd = 0;
        tran_low_t tmp_coeff[4096], qcoeff[4096], dqcoeff[4096];
        av1_fwd_txfm(src_diff, tmp_coeff, 64, &txfm_param);
        QUANT_PARAM quant_param;
        av1_setup_quant(luma_tx_size, 0, 1, 0, &quant_param);
        uint16_t eob = 0;
        quant_func_list[quant_param.xform_quant_idx](tmp_coeff, av1_get_max_eob(luma_tx_size), qp,
                                                    qcoeff, dqcoeff, &eob, get_scan(luma_tx_size, (TX_TYPE)t), &quant_param);
        if (eob == 0) continue;
        uint8_t recon_tmp[64 * 64];
        memcpy(recon_tmp, pred, (size_t)(w * h));
        TxfmParam itxfm_param = {0};
        itxfm_param.tx_type = (TX_TYPE)t;
        itxfm_param.tx_size = luma_tx_size;
        itxfm_param.eob = eob;
        itxfm_param.lossless = 0;
        itxfm_param.bd = 8;
        itxfm_param.is_hbd = 0;
        itxfm_param.tx_set_type = tx_set_type;
        av1_inv_txfm_add(dqcoeff, recon_tmp, w, &itxfm_param);
        uint64_t ssd = (uint64_t)aom_sse(src, ccAv1->pCur_frame->stride[0], recon_tmp, w, w, h), nnz = 0;
        const int16_t *const nnz_sc = get_scan(luma_tx_size, (TX_TYPE)t)->scan;
        for (int k = 0; k < (int)eob; ++k) if (qcoeff[nnz_sc[k]] != 0) nnz++;
        const double pre_score = (double)ssd * 128.0 + (double)rdmult * (double)nnz * 4.0;
        if (pre_score < best_pre) { best_pre = pre_score; chal_t = t; }
    }

    if (chal_t >= 0) {
        MV zero_mv = {0, 0};
        int64_t cost = cc_inter_eval_mode_cand_ex(ccAv1, refs, block_x, block_y, block_size,
                                                  bsize, luma_tx_size, uv_tx_size,
                                                  0, mode, uv_mode, ref_mv_idx, zero_mv, rdmult, 0, chal_t, -1);
        if (cost < INT64_MAX / 8) {
            int64_t base_cost = cc_inter_eval_mode_cand_ex(ccAv1, refs, block_x, block_y, block_size,
                                                           bsize, luma_tx_size, uv_tx_size,
                                                           0, mode, uv_mode, ref_mv_idx, zero_mv, rdmult, 0, -1, -1);
            if (cost < base_cost) return (TX_TYPE)chal_t;
        }
    }
    return def_tx;
}

static TX_TYPE cc_inter_select_tx_type(ccAv1_s *ccAv1, const CCStdMvRefs *refs, int block_x, int block_y,
                                       int block_size, BLOCK_SIZE bsize, TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
                                       PREDICTION_MODE mode, UV_PREDICTION_MODE uv_mode, int ref_mv_idx, MV mv,
                                       int64_t rdmult, int64_t base_cost, int sel_filter,
                                       int64_t *out_exact_cost) {
    if (txsize_sqr_up_map[luma_tx_size] > TX_32X32) { if (out_exact_cost) *out_exact_cost = base_cost; return DCT_DCT; }
    const int w = tx_size_wide[luma_tx_size], h = tx_size_high[luma_tx_size];
    const int src_stride = ccAv1->pCur_frame->stride[0];
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + block_y * src_stride + block_x;
    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, refs->ref_frame0);
    const uint8_t *pred = cc_get_plane_pred_cached(ccAv1, ref_img, block_x, block_y, w, h, mv, sel_filter, 0);

    const TxSetType tx_set_type = av1_get_ext_tx_set_type(luma_tx_size, 1, ccAv1->features.reduced_tx_set_used);
    struct macroblock_plane qp[3];
    MB_MODE_INFO *blk_mbmi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
    cc_set_q_index(&(ccAv1->enc_quant_dequant_params), blk_mbmi->current_qindex, qp);
    QUANT_PARAM quant_param;
    av1_setup_quant(luma_tx_size, 0, 1, 0, &quant_param);
    int16_t src_diff[4096];
    av1_subtract_block((BitDepthInfo){8, 0}, h, w, src_diff, 64, src, src_stride, pred, w);

    double top_score[3];
    int top_t[3];
    for (int q = 0; q < 3; ++q) { top_score[q] = 1e30; top_t[q] = -1; }
    for (int t = 1; t < TX_TYPES; ++t) {
        if (!av1_ext_tx_used[tx_set_type][t]) continue;
        TxfmParam txfm_param = {0};
        txfm_param.tx_type = (TX_TYPE)t;
        txfm_param.tx_size = luma_tx_size;
        txfm_param.lossless = 0;
        txfm_param.tx_set_type = tx_set_type;
        txfm_param.bd = 8;
        txfm_param.is_hbd = 0;
        tran_low_t tmp_coeff[4096], qcoeff[4096], dqcoeff[4096];
        av1_fwd_txfm(src_diff, tmp_coeff, 64, &txfm_param);
        uint16_t eob = 0;
        quant_func_list[quant_param.xform_quant_idx](tmp_coeff, av1_get_max_eob(luma_tx_size), qp,
                                                    qcoeff, dqcoeff, &eob, get_scan(luma_tx_size, (TX_TYPE)t), &quant_param);
        if (eob == 0) continue;
        uint8_t recon_tmp[64 * 64];
        memcpy(recon_tmp, pred, (size_t)(w * h));
        TxfmParam itxfm_param = {0};
        itxfm_param.tx_type = (TX_TYPE)t;
        itxfm_param.tx_size = luma_tx_size;
        itxfm_param.eob = eob;
        itxfm_param.lossless = 0;
        itxfm_param.bd = 8;
        itxfm_param.is_hbd = 0;
        itxfm_param.tx_set_type = tx_set_type;
        av1_inv_txfm_add(dqcoeff, recon_tmp, w, &itxfm_param);
        uint64_t ssd = (uint64_t)aom_sse(src, src_stride, recon_tmp, w, w, h), nnz = 0;
        const int16_t *const nnz_sc = get_scan(luma_tx_size, (TX_TYPE)t)->scan;
        for (int q = 0; q < (int)eob; ++q) if (qcoeff[nnz_sc[q]] != 0) nnz++;
        const double pre_score = (double)ssd * 128.0 + (double)rdmult * (double)nnz * 4.0;
        for (int pos = 0; pos < 3; ++pos) {
            if (pre_score < top_score[pos]) {
                for (int sh = 2; sh > pos; --sh) { top_score[sh] = top_score[sh - 1]; top_t[sh] = top_t[sh - 1]; }
                top_score[pos] = pre_score;
                top_t[pos] = t;
                break;
            }
        }
    }
    int64_t best_exact = base_cost;
    TX_TYPE best_t = DCT_DCT;
    for (int q = 0; q < 3; ++q) {
        if (top_t[q] < 0) continue;
        int64_t cost = cc_inter_eval_mode_cand_ex(ccAv1, refs, block_x, block_y, block_size,
                                                  bsize, luma_tx_size, uv_tx_size,
                                                  1, mode, uv_mode, ref_mv_idx, mv, rdmult, 0, top_t[q], sel_filter);
        if (cost < best_exact) { best_exact = cost; best_t = (TX_TYPE)top_t[q]; }
    }
    if (out_exact_cost) *out_exact_cost = best_exact;
    return best_t;
}

static int cc_inter_tx_shortlist3_impl(ccAv1_s *ccAv1, MV_REFERENCE_FRAME rf, int block_x, int block_y,
                                    BLOCK_SIZE bsize, TX_SIZE luma_tx_size, MV mv, int64_t rdmult,
                                    int sel_filter, TX_TYPE *out_t) {
    if (txsize_sqr_up_map[luma_tx_size] > TX_32X32) return 0;
    const int w = tx_size_wide[luma_tx_size], h = tx_size_high[luma_tx_size];
    const int src_stride = ccAv1->pCur_frame->stride[0];
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + block_y * src_stride + block_x;
    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, rf);
    const uint8_t *pred = cc_get_plane_pred_cached(ccAv1, ref_img, block_x, block_y, w, h, mv, sel_filter, 0);
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(luma_tx_size, 1, ccAv1->features.reduced_tx_set_used);
    struct macroblock_plane qp[3];
    MB_MODE_INFO *blk_mbmi = ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride];
    cc_set_q_index(&(ccAv1->enc_quant_dequant_params), blk_mbmi->current_qindex, qp);
    QUANT_PARAM quant_param;
    av1_setup_quant(luma_tx_size, 0, 1, 0, &quant_param);
    int16_t src_diff[4096];
    av1_subtract_block((BitDepthInfo){8, 0}, h, w, src_diff, 64, src, src_stride, pred, w);

    double top_score[3];
    int top_t[3];
    for (int q = 0; q < 3; ++q) { top_score[q] = 1e30; top_t[q] = -1; }
    static const int k_fm_tx_types[6] = {1, 2, 3, 9, 10, 11};
    const int use_short6 = ccAv1->fast_mode || ccAv1->encoding_stage == 0;
    const int n_t_iter = use_short6 ? 6 : (TX_TYPES - 1);
    for (int ti = 0; ti < n_t_iter; ++ti) {
        const int t = use_short6 ? k_fm_tx_types[ti] : (ti + 1);
        if (!av1_ext_tx_used[tx_set_type][t]) continue;
        TxfmParam txfm_param = {0};
        txfm_param.tx_type = (TX_TYPE)t;
        txfm_param.tx_size = luma_tx_size;
        txfm_param.lossless = 0;
        txfm_param.tx_set_type = tx_set_type;
        txfm_param.bd = 8;
        txfm_param.is_hbd = 0;
        tran_low_t tmp_coeff[4096], qcoeff[4096], dqcoeff[4096];
        av1_fwd_txfm(src_diff, tmp_coeff, 64, &txfm_param);
        uint16_t eob = 0;
        quant_func_list[quant_param.xform_quant_idx](tmp_coeff, av1_get_max_eob(luma_tx_size), qp,
                                                    qcoeff, dqcoeff, &eob, get_scan(luma_tx_size, (TX_TYPE)t), &quant_param);
        if (eob == 0) continue;
        uint8_t recon_tmp[64 * 64];
        memcpy(recon_tmp, pred, (size_t)(w * h));
        TxfmParam itxfm_param = {0};
        itxfm_param.tx_type = (TX_TYPE)t;
        itxfm_param.tx_size = luma_tx_size;
        itxfm_param.eob = eob;
        itxfm_param.lossless = 0;
        itxfm_param.bd = 8;
        itxfm_param.is_hbd = 0;
        itxfm_param.tx_set_type = tx_set_type;
        av1_inv_txfm_add(dqcoeff, recon_tmp, w, &itxfm_param);
        uint64_t ssd = (uint64_t)aom_sse(src, src_stride, recon_tmp, w, w, h), nnz = 0;
        const int16_t *const nnz_sc = get_scan(luma_tx_size, (TX_TYPE)t)->scan;
        for (int q = 0; q < (int)eob; ++q) if (qcoeff[nnz_sc[q]] != 0) nnz++;
        const double pre_score = (double)ssd * 128.0 + (double)rdmult * (double)nnz * 4.0;
        for (int pos = 0; pos < 3; ++pos) {
            if (pre_score < top_score[pos]) {
                for (int sh = 2; sh > pos; --sh) { top_score[sh] = top_score[sh - 1]; top_t[sh] = top_t[sh - 1]; }
                top_score[pos] = pre_score;
                top_t[pos] = t;
                break;
            }
        }
    }
    int n_out = 0;
    for (int q = 0; q < 3; ++q) {
        if (top_t[q] >= 0) out_t[n_out++] = (TX_TYPE)top_t[q];
    }
    return n_out;
}

static int cc_inter_tx_shortlist3(ccAv1_s *ccAv1, MV_REFERENCE_FRAME rf, int block_x, int block_y,
                                    BLOCK_SIZE bsize, TX_SIZE luma_tx_size, MV mv, int64_t rdmult,
                                    int sel_filter, TX_TYPE *out_t) {
    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, rf);
    const int w = tx_size_wide[luma_tx_size], h = tx_size_high[luma_tx_size];
    uint32_t hsh = (uint32_t)(block_x * 131u) ^ (uint32_t)(block_y * 524287u) ^
                   (uint32_t)(mv.row * 2654435761u) ^ (uint32_t)(mv.col * 2246822519u) ^
                   ((uint32_t)sel_filter * 3266489917u) ^ ((uint32_t)rf * 668265263u);
    const int fm_c = ccAv1->fast_mode;
    const int mask = fm_c ? 511 : 31;
    const int slot = fm_c ? (int)((hsh >> 6) & 511) : (int)((hsh >> 6) & 31);
    int ins = slot, empty_idx = -1;
    for (int k = 0; k < (fm_c ? 4 : 1); ++k) {
        const int idx = (slot + k) & mask;
        CCShortlistCacheEntry *q = &rs->sl_cache[idx];
        if (q->ref_img == (const void *)ref_img && q->block_x == block_x && q->block_y == block_y &&
            q->w == w && q->h == h && q->rf == (int)rf && q->mv_row == mv.row && q->mv_col == mv.col &&
            q->sel_filter == sel_filter && q->rdmult == rdmult) {
            for (int i = 0; i < q->n_out; ++i) out_t[i] = q->out_t[i];
            return q->n_out;
        }
        if (q->ref_img == NULL && empty_idx < 0) empty_idx = idx;
    }
    if (fm_c && empty_idx >= 0) ins = empty_idx;
    CCShortlistCacheEntry *e = &rs->sl_cache[ins];
    TX_TYPE tmp_out[3];
    int n_out = cc_inter_tx_shortlist3_impl(ccAv1, rf, block_x, block_y, bsize, luma_tx_size, mv, rdmult, sel_filter, tmp_out);
    for (int i = 0; i < n_out; ++i) e->out_t[i] = tmp_out[i];
    e->n_out = n_out;
    e->block_x = block_x; e->block_y = block_y; e->w = w; e->h = h;
    e->rf = (int)rf; e->mv_row = mv.row; e->mv_col = mv.col; e->sel_filter = sel_filter; e->rdmult = rdmult;
    e->ref_img = (const void *)ref_img;
    for (int i = 0; i < n_out; ++i) out_t[i] = tmp_out[i];
    return n_out;
}

static uint64_t cc_mvref_luma_ssd(ccAv1_s *ccAv1, MV_REFERENCE_FRAME rf, int block_x, int block_y,
                                   int block_size, MV mv, int filt) {
    MV cand = mv;
    cc_clamp_mv_ref(&cand, ccAv1, block_x, block_y, block_size);
    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, rf);
    const uint8_t *pred = cc_get_plane_pred_cached(ccAv1, ref_img, block_x, block_y,
                                                   block_size, block_size, cand, filt, 0);
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + block_y * ccAv1->pCur_frame->stride[0] + block_x;
    const int sst = ccAv1->pCur_frame->stride[0];
    return (uint64_t)aom_sse(src, sst, pred, block_size, block_size, block_size);
}


typedef struct {
    PREDICTION_MODE mode;
    int ref_mv_idx;
    MV mv;
    int64_t cost;
    CCStdMvRefs *refs;
    MV_REFERENCE_FRAME rf;
    uint64_t psse;
} CFastInterCand;

static CCSmsFeatVal cc_sms_me_get(ccAv1_s *ccAv1, int block_x, int block_y, int bs, int clear_key);

static uint64_t cc_fast_proxy_luma_sse(ccAv1_s *ccAv1, ccAv1_frame_s *ref_img, int bx, int by, int w, int h, MV mv) {
    const uint8_t *pred = cc_get_plane_pred_cached(ccAv1, ref_img, bx, by, w, h, mv, EIGHTTAP_REGULAR, 0);
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + by * ccAv1->pCur_frame->stride[0] + bx;
    return (uint64_t)aom_sse(src, ccAv1->pCur_frame->stride[0], pred, w, w, h);
}

static void cc_find_inter_mode_fast(ccAv1_s *ccAv1, int block_x, int block_y,
                                    int block_size, MV *best_mv_out,
                                    PREDICTION_MODE *best_mode_out,
                                    int *best_ref_idx_out,
                                    int *best_is_inter_out,
                                    UV_PREDICTION_MODE *best_uv_mode_out,
                                    int *best_force_skip_out,
                                    CCStdMvRefs *std_refs_out,
                                    TX_TYPE *best_tx_type_out,
                                    int *best_filter_out,
                                    MV_REFERENCE_FRAME *best_ref_frame_out) {
    const int fm_jtxn = (ccAv1->fast_mode == 1) ? 1 : 2;
    const int fm_uvn = (ccAv1->fast_mode == 1) ? 2 : 4;
    const int saved_yuv_eval = cc_fast1_full_yuv_eval;
    if (ccAv1->fast_mode == 1 && ccAv1->encoding_stage == 1) cc_fast1_full_yuv_eval = 1;
    const int fm_topk = 5, fm_jtopk = 2, fm_intra_n = 1, fm_sms_mv = 0, fm_g_search = 1, fm_yn = 8, fm_jfilt = (ccAv1->fast_mode == 1) ? 1 : 0;
    BLOCK_SIZE bsize = subsize_lookup[0][(int)(log2(block_size >> 2))];
    const TX_SIZE luma_tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
    const TX_SIZE uv_tx_size = max_txsize_rect_lookup[ss_size_lookup[bsize][1][1]];
    const int bw = tx_size_wide[luma_tx_size] >> 2;
    const int bh = tx_size_high[luma_tx_size] >> 2;
    const int w_px = tx_size_wide[luma_tx_size], h_px = tx_size_high[luma_tx_size];

    CCSmsFeatVal sm_l = cc_sms_me_get(ccAv1, block_x, block_y, block_size, 0);
    MV searched_l = {(int16_t)sm_l.mv_row, (int16_t)sm_l.mv_col};
    if (!fm_sms_mv) {
        PREDICTION_MODE smode = NEWMV; int8_t skt = 0, ridx = 0;
        MV seed = searched_l;
        findPredictMode(ccAv1, block_x, block_y, block_size, &searched_l, &smode, &skt, &ridx,
                        cc_ref_img_for(ccAv1, LAST_FRAME), &seed);
    }

    cc_inter_set_cells(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size, NEWMV, 0, searched_l, 1, LAST_FRAME);
    CCStdMvRefs std_l;
    cc_compute_std_mv_refs(ccAv1, block_x, block_y, bsize, LAST_FRAME, &std_l);
    const int rf_l = std_l.rf;
    const int rc_l = std_l.ref_mv_count[rf_l];

    CCStdMvRefs std_g;
    cc_inter_set_cells(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size, NEWMV, 0, searched_l, 1, GOLDEN_FRAME);
    cc_compute_std_mv_refs(ccAv1, block_x, block_y, bsize, GOLDEN_FRAME, &std_g);
    MV searched_g = searched_l;
    if (fm_g_search) {
        PREDICTION_MODE gmode = NEWMV; int8_t gsk = 0, gridx = 0;
        findPredictMode(ccAv1, block_x, block_y, block_size, &searched_g, &gmode, &gsk, &gridx,
                        cc_ref_img_for(ccAv1, GOLDEN_FRAME), &searched_l);
    }

    CFastInterCand pool[12];
    int np = 0;
    ccAv1_frame_s *ref_l_img = cc_ref_img_for(ccAv1, LAST_FRAME);
    ccAv1_frame_s *ref_g_img = cc_ref_img_for(ccAv1, GOLDEN_FRAME);

    CFastInterCand tmp;
    tmp.mode = NEWMV; tmp.ref_mv_idx = 0; tmp.mv = searched_l; tmp.refs = &std_l; tmp.rf = LAST_FRAME; pool[np++] = tmp;
    if (rc_l > 1) { tmp.mode = NEWMV; tmp.ref_mv_idx = 1; tmp.mv = searched_l; pool[np++] = tmp; }
    tmp.mode = NEARESTMV; tmp.ref_mv_idx = 0; tmp.mv = std_l.nearest_mv.as_mv; pool[np++] = tmp;
    if (rc_l > 0) { tmp.mode = NEARMV; tmp.ref_mv_idx = 0; tmp.mv = std_l.near_mv.as_mv; pool[np++] = tmp; }
    tmp.refs = &std_g; tmp.rf = GOLDEN_FRAME;
    tmp.mode = NEARESTMV; tmp.ref_mv_idx = 0; tmp.mv = std_g.nearest_mv.as_mv; pool[np++] = tmp;
    tmp.mode = NEWMV; tmp.ref_mv_idx = 0; tmp.mv = searched_g; pool[np++] = tmp;
    tmp.mode = NEARMV; tmp.ref_mv_idx = 0; tmp.mv = std_g.near_mv.as_mv; pool[np++] = tmp;

    for (int i = 0; i < np; ++i) {
        ccAv1_frame_s *ri = (pool[i].rf == GOLDEN_FRAME) ? ref_g_img : ref_l_img;
        pool[i].psse = cc_fast_proxy_luma_sse(ccAv1, ri, block_x, block_y, w_px, h_px, pool[i].mv);
    }
    for (int i = 1; i < np; ++i) {
        CFastInterCand key = pool[i];
        int j = i - 1;
        while (j >= 0 && pool[j].psse > key.psse) { pool[j + 1] = pool[j]; j--; }
        pool[j + 1] = key;
    }

    const int q = ccAv1->enc_quant_dequant_params.dequants.y_dequant_QTX[ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride]->current_qindex][0];
    const int64_t rdmult = (int64_t)(0.06 * (double)q * (double)q * (3.2 + 0.0015 * (double)q));

    int n_eval = AOMMIN(fm_topk, np);
    if (n_eval < 1) n_eval = 1;
    int64_t best_inter_cost = INT64_MAX;
    PREDICTION_MODE best_inter_mode = NEWMV;
    int best_inter_ref_idx = 0;
    MV best_inter_mv = searched_l;
    CCStdMvRefs *best_inter_refs = &std_l;
    MV_REFERENCE_FRAME best_inter_rf = LAST_FRAME;

    int64_t best_cost = INT64_MAX;
    int best_is_inter = 1;
    PREDICTION_MODE best_mode = NEWMV;
    UV_PREDICTION_MODE best_uv_mode = UV_DC_PRED;
    int best_ref_idx = 0;
    MV best_mv = searched_l;
    MV_REFERENCE_FRAME best_ref_frame = LAST_FRAME;
    CCStdMvRefs *best_refs = &std_l;

    CFastInterCand all_inter[12];
    int n_all = 0;
    for (int i = 0; i < n_eval; ++i) {
        int64_t cost = cc_inter_eval_mode_cand(ccAv1, pool[i].refs, block_x, block_y, block_size,
                                               bsize, luma_tx_size, uv_tx_size,
                                               1, pool[i].mode, UV_DC_PRED, pool[i].ref_mv_idx,
                                               pool[i].mv, rdmult, 0);
        all_inter[n_all].mode = pool[i].mode; all_inter[n_all].ref_mv_idx = pool[i].ref_mv_idx;
        all_inter[n_all].mv = pool[i].mv; all_inter[n_all].cost = cost;
        all_inter[n_all].refs = pool[i].refs; all_inter[n_all].rf = pool[i].rf; n_all++;
        if (cost < best_inter_cost) {
            best_inter_cost = cost; best_inter_mode = pool[i].mode;
            best_inter_ref_idx = pool[i].ref_mv_idx; best_inter_mv = pool[i].mv;
            best_inter_refs = pool[i].refs; best_inter_rf = pool[i].rf;
        }
    }
    best_cost = best_inter_cost;
    best_mode = best_inter_mode; best_ref_idx = best_inter_ref_idx; best_mv = best_inter_mv;
    best_ref_frame = best_inter_rf; best_refs = best_inter_refs;

    int j_best_tx_ok = 0;
    TX_TYPE j_best_tx = DCT_DCT;
    int j_best_filter = EIGHTTAP_REGULAR;
    {
        uint8_t j_used[12] = {0};
        int j_top_idx[3] = {0, 0, 0};
        int jt_topn = AOMMIN(fm_jtopk, AOMMIN(n_all, 3));
        for (int k = 0; k < jt_topn; ++k) {
            int bi = -1;
            for (int i = 0; i < n_all; ++i)
                if (!j_used[i] && (bi < 0 || all_inter[i].cost < all_inter[bi].cost)) bi = i;
            j_top_idx[k] = (bi >= 0) ? bi : 0;
            if (bi >= 0) j_used[bi] = 1;
        }
        int64_t j_global_cost = INT64_MAX;
        for (int k = 0; k < jt_topn; ++k) {
            const int ci = j_top_idx[k];
            ccAv1_frame_s *j_ref_img = cc_ref_img_for(ccAv1, all_inter[ci].rf);
            static const InterpFilter j_flist[3] = {EIGHTTAP_REGULAR, EIGHTTAP_SMOOTH, MULTITAP_SHARP};
            int j_sel_f = EIGHTTAP_REGULAR;
            uint64_t j_best_f_ssd = UINT64_MAX;
            const uint8_t *j_src_l = ccAv1->pCur_frame->frame[0] + block_y * ccAv1->pCur_frame->stride[0] + block_x;
            const int j_src_st = ccAv1->pCur_frame->stride[0];
            for (int fi = 0; fi < 3; ++fi) {
                const uint8_t *pred_f = cc_get_plane_pred_cached(ccAv1, j_ref_img, block_x, block_y, w_px, h_px, all_inter[ci].mv, (int)j_flist[fi], 0);
                uint64_t ssd_f = (uint64_t)aom_sse(j_src_l, j_src_st, pred_f, w_px, w_px, h_px);
                if (ssd_f < j_best_f_ssd) { j_best_f_ssd = ssd_f; j_sel_f = (int)j_flist[fi]; }
            }
            TX_TYPE jt_top[3];
            const int jt_n = cc_inter_tx_shortlist3(ccAv1, all_inter[ci].rf, block_x, block_y,
                                                    bsize, luma_tx_size, all_inter[ci].mv, rdmult, j_sel_f, jt_top);
            const InterpFilter j_flist2[2] = {j_sel_f, EIGHTTAP_REGULAR};
            const int j_nf = fm_jfilt ? 1 : ((j_sel_f == EIGHTTAP_REGULAR) ? 1 : 2);
            const int jt_lim = AOMMIN(jt_n, fm_jtxn);
            for (int fi = 0; fi < j_nf; ++fi) {
                int64_t c_best = all_inter[ci].cost;
                if (j_flist2[fi] != EIGHTTAP_REGULAR) {
                    c_best = cc_inter_eval_mode_cand_ex(ccAv1, all_inter[ci].refs, block_x, block_y, block_size,
                                                        bsize, luma_tx_size, uv_tx_size,
                                                        1, all_inter[ci].mode, UV_DC_PRED, all_inter[ci].ref_mv_idx,
                                                        all_inter[ci].mv, rdmult, 0, -1, j_flist2[fi]);
                }
                TX_TYPE t_best = DCT_DCT;
                for (int q = 0; q < jt_lim; ++q) {
                    int64_t ct = cc_inter_eval_mode_cand_ex(ccAv1, all_inter[ci].refs, block_x, block_y, block_size,
                                                            bsize, luma_tx_size, uv_tx_size,
                                                            1, all_inter[ci].mode, UV_DC_PRED, all_inter[ci].ref_mv_idx,
                                                            all_inter[ci].mv, rdmult, 0, jt_top[q], j_flist2[fi]);
                    if (ct < c_best) { c_best = ct; t_best = jt_top[q]; }
                }
                if (c_best < j_global_cost) {
                    j_global_cost = c_best;
                    if (c_best < best_cost) {
                        best_cost = c_best;
                        best_inter_cost = c_best;
                        best_is_inter = 1;
                        best_mode = all_inter[ci].mode; best_uv_mode = UV_DC_PRED;
                        best_ref_idx = all_inter[ci].ref_mv_idx; best_mv = all_inter[ci].mv;
                        best_ref_frame = all_inter[ci].rf; best_refs = all_inter[ci].refs;
                        best_inter_mode = all_inter[ci].mode; best_inter_ref_idx = all_inter[ci].ref_mv_idx;
                        best_inter_mv = all_inter[ci].mv; best_inter_refs = all_inter[ci].refs; best_inter_rf = all_inter[ci].rf;
                    }
                    j_best_tx = t_best; j_best_filter = j_flist2[fi]; j_best_tx_ok = 1;
                }
            }
        }
    }

    if (fm_intra_n > 0) {
    // Intra pre-screen (reduced fast set) + top intra RDO
    MACROBLOCKD *xd = cc_setup_if_xd(ccAv1, block_x, block_y, bsize, luma_tx_size);
    const int y_w = w_px, y_h = h_px;
    const int uv_w = tx_size_wide[uv_tx_size], uv_h = tx_size_high[uv_tx_size];
    uint8_t *recon_y = ccAv1->pRecon_frame->frame[0] + block_y * ccAv1->pRecon_frame->stride[0] + block_x;
    const uint8_t *src_y = ccAv1->pCur_frame->frame[0] + block_y * ccAv1->pCur_frame->stride[0] + block_x;
    uint8_t pred_y[64 * 64];
    static const int s_y_list[8] = {DC_PRED, V_PRED, H_PRED, D45_PRED, D135_PRED, SMOOTH_PRED, SMOOTH_V_PRED, SMOOTH_H_PRED};
    uint64_t best_iy_ssd = UINT64_MAX;
    int best_iy = DC_PRED;
    for (int m = 0; m < fm_yn; ++m) {
        int mm = s_y_list[m];
        av1_predict_intra_block(xd, ccAv1->seq_params.sb_size, ccAv1->seq_params.enable_intra_edge_filter,
                                xd->plane[0].width, xd->plane[0].height,
                                luma_tx_size, (PREDICTION_MODE)mm, 0, 0, FILTER_INTRA_MODES,
                                recon_y, ccAv1->pRecon_frame->stride[0], pred_y, y_w, 0, 0, AOM_PLANE_Y);
        uint64_t ssd = (uint64_t)aom_sse(src_y, ccAv1->pCur_frame->stride[0], pred_y, y_w, y_w, y_h);
        if (ssd < best_iy_ssd) { best_iy_ssd = ssd; best_iy = mm; }
    }
    uint8_t pred_u[64 * 64], pred_v[64 * 64];
    uint64_t best_iuv_ssd = UINT64_MAX;
    int best_iuv = UV_DC_PRED;
    static const int s_uv_list[6] = {UV_DC_PRED, UV_V_PRED, UV_H_PRED, UV_SMOOTH_PRED, UV_D45_PRED, UV_D135_PRED};
    const uint8_t *src_u = ccAv1->pCur_frame->frame[1] + (block_y >> 1) * ccAv1->pCur_frame->stride[1] + (block_x >> 1);
    const uint8_t *src_v = ccAv1->pCur_frame->frame[2] + (block_y >> 1) * ccAv1->pCur_frame->stride[2] + (block_x >> 1);
    for (int ui = 0; ui < fm_uvn; ++ui) {
        int m = s_uv_list[ui];
        av1_predict_intra_block(xd, ccAv1->seq_params.sb_size, ccAv1->seq_params.enable_intra_edge_filter,
                                xd->plane[1].width, xd->plane[1].height, uv_tx_size, get_uv_mode((UV_PREDICTION_MODE)m), 0, 0,
                                FILTER_INTRA_MODES,
                                ccAv1->pRecon_frame->frame[1] + (block_y >> 1) * ccAv1->pRecon_frame->stride[1] + (block_x >> 1),
                                ccAv1->pRecon_frame->stride[1], pred_u, uv_w, 0, 0, AOM_PLANE_U);
        av1_predict_intra_block(xd, ccAv1->seq_params.sb_size, ccAv1->seq_params.enable_intra_edge_filter,
                                xd->plane[2].width, xd->plane[2].height, uv_tx_size, get_uv_mode((UV_PREDICTION_MODE)m), 0, 0,
                                FILTER_INTRA_MODES,
                                ccAv1->pRecon_frame->frame[2] + (block_y >> 1) * ccAv1->pRecon_frame->stride[2] + (block_x >> 1),
                                ccAv1->pRecon_frame->stride[2], pred_v, uv_w, 0, 0, AOM_PLANE_V);
        uint64_t ssd = (uint64_t)aom_sse(src_u, ccAv1->pCur_frame->stride[1], pred_u, uv_w, uv_w, uv_h) +
                       (uint64_t)aom_sse(src_v, ccAv1->pCur_frame->stride[2], pred_v, uv_w, uv_w, uv_h);
        if (ssd < best_iuv_ssd) { best_iuv_ssd = ssd; best_iuv = m; }
    }
    int intra_modes_y[2] = {best_iy, DC_PRED};
    int intra_modes_uv[2] = {best_iuv, UV_DC_PRED};
    for (int ii = 0; ii < AOMMIN(fm_intra_n, 2); ++ii) {
        if (ii == 1 && intra_modes_y[0] == DC_PRED && intra_modes_uv[0] == UV_DC_PRED) continue;
        int64_t cost = cc_inter_eval_mode_cand(ccAv1, &std_l, block_x, block_y, block_size,
                                               bsize, luma_tx_size, uv_tx_size,
                                               0, (PREDICTION_MODE)intra_modes_y[ii],
                                               (UV_PREDICTION_MODE)intra_modes_uv[ii],
                                               0, (MV){0, 0}, rdmult, 0);
        cost = (int64_t)((double)cost * 1.03);
        if (cost < best_cost) {
            best_cost = cost; best_is_inter = 0;
            best_mode = (PREDICTION_MODE)intra_modes_y[ii];
            best_uv_mode = (UV_PREDICTION_MODE)intra_modes_uv[ii];
            best_ref_idx = 0; best_mv = (MV){0, 0};
        }
    }

    }
    int best_force_skip = 0;
    {
        int64_t sk_cost = cc_inter_eval_mode_cand_ex(ccAv1, best_inter_refs, block_x, block_y, block_size,
                                                    bsize, luma_tx_size, uv_tx_size,
                                                    1, best_inter_mode, UV_DC_PRED, best_inter_ref_idx,
                                                    best_inter_mv, rdmult, 1, -1, j_best_filter);
        if (sk_cost < best_cost) {
            best_cost = sk_cost; best_force_skip = 1; best_is_inter = 1;
            best_mode = best_inter_mode; best_uv_mode = UV_DC_PRED;
            best_ref_idx = best_inter_ref_idx; best_mv = best_inter_mv;
            best_ref_frame = best_inter_rf; best_refs = best_inter_refs;
        }
    }

    int best_filter = j_best_filter;
    TX_TYPE best_tx_type = (j_best_tx_ok && !best_force_skip) ? j_best_tx : DCT_DCT;
    if (!best_is_inter) {
        best_ref_frame = LAST_FRAME;
        best_refs = &std_l;
    }
    *std_refs_out = *best_refs;
    *best_ref_frame_out = best_ref_frame;
    *best_filter_out = best_filter;
    *best_tx_type_out = best_tx_type;
    *best_force_skip_out = best_force_skip;
    *best_mv_out = best_mv;
    *best_mode_out = best_mode;
    *best_ref_idx_out = best_ref_idx;
    *best_is_inter_out = best_is_inter;
    *best_uv_mode_out = best_uv_mode;
    cc_apply_std_ref_stack(ccAv1, std_refs_out);
    cc_fast1_full_yuv_eval = saved_yuv_eval;
}

static void cc_find_inter_mode_trial_fast(ccAv1_s *ccAv1, int block_x, int block_y,
                                          int block_size, MV *best_mv_out,
                                          PREDICTION_MODE *best_mode_out,
                                          int *best_ref_idx_out,
                                          int *best_is_inter_out,
                                          UV_PREDICTION_MODE *best_uv_mode_out,
                                          int *best_force_skip_out,
                                          CCStdMvRefs *std_refs_out,
                                          TX_TYPE *best_tx_type_out,
                                          int *best_filter_out,
                                          MV_REFERENCE_FRAME *best_ref_frame_out) {
    const int cfg_gold = 1;
    const double cfg_pen = 1.2;

    BLOCK_SIZE bsize = subsize_lookup[0][(int)(log2(block_size >> 2))];
    const TX_SIZE luma_tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
    const int bw = tx_size_wide[luma_tx_size] >> 2;
    const int bh = tx_size_high[luma_tx_size] >> 2;
    const int w_px = tx_size_wide[luma_tx_size], h_px = tx_size_high[luma_tx_size];

    CCSmsFeatVal sm_l = cc_sms_me_get(ccAv1, block_x, block_y, block_size, 0);
    MV mv_l = {(int16_t)sm_l.mv_row, (int16_t)sm_l.mv_col};
    cc_inter_set_cells(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size, NEWMV, 0, mv_l, 1, LAST_FRAME);
    CCStdMvRefs std_l;
    cc_compute_std_mv_refs(ccAv1, block_x, block_y, bsize, LAST_FRAME, &std_l);

    CCStdMvRefs std_g;
    ccAv1_frame_s *ref_l_img = cc_ref_img_for(ccAv1, LAST_FRAME);
    ccAv1_frame_s *ref_g_img = cfg_gold ? cc_ref_img_for(ccAv1, GOLDEN_FRAME) : NULL;
    if (cfg_gold) {
        cc_inter_set_cells(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size, NEWMV, 0, mv_l, 1, GOLDEN_FRAME);
        cc_compute_std_mv_refs(ccAv1, block_x, block_y, bsize, GOLDEN_FRAME, &std_g);
    }

    MV best_mv = mv_l;
    PREDICTION_MODE best_mode = NEWMV;
    int best_ref_idx = 0, best_is_inter = 1;
    MV_REFERENCE_FRAME best_rf = LAST_FRAME;
    CCStdMvRefs *best_refs = &std_l;
    double best_score = 1e30;

    PREDICTION_MODE pm_arr[4];
    MV pmv_arr[4];
    CCStdMvRefs *prp_arr[4];
    MV_REFERENCE_FRAME prf_arr[4];
    double psc_arr[4];
    int npool = 0;
    const int n_proxy_c = (ccAv1->fast_mode == 1) ? 6 : 4;
    for (int c = 0; c < n_proxy_c; ++c) {
        PREDICTION_MODE m;
        MV mv;
        int ridx = 0;
        CCStdMvRefs *rp = &std_l;
        MV_REFERENCE_FRAME rf = LAST_FRAME;
        ccAv1_frame_s *ri = ref_l_img;
        if (c == 0) { m = NEWMV; mv = mv_l; }
        else if (c == 1) { m = NEARESTMV; mv = std_l.nearest_mv.as_mv; }
        else if (c == 2) { m = NEARMV; mv = std_l.near_mv.as_mv; }
        else if (c == 3) {
            if (!cfg_gold) continue;
            m = NEWMV; mv = mv_l; rf = GOLDEN_FRAME; rp = &std_g; ri = ref_g_img;
        } else if (c == 4) {
            m = NEARESTMV; mv = std_g.nearest_mv.as_mv; rf = GOLDEN_FRAME; rp = &std_g; ri = ref_g_img;
        } else {
            m = NEARMV; mv = std_g.near_mv.as_mv; rf = GOLDEN_FRAME; rp = &std_g; ri = ref_g_img;
        }
        const uint64_t sse = cc_fast_proxy_luma_sse(ccAv1, ri, block_x, block_y, w_px, h_px, mv);
        const double score = (double)sse * (m == NEWMV ? cfg_pen : 1.0);
        if (ccAv1->fast_mode == 2 && npool < 4) {
            pm_arr[npool] = m; pmv_arr[npool] = mv; prp_arr[npool] = rp; prf_arr[npool] = rf;
            psc_arr[npool] = score; npool++;
        }
        if (score < best_score) {
            best_score = score; best_mode = m; best_mv = mv; best_ref_idx = ridx;
            best_rf = rf; best_refs = rp;
        }
    }

    if (ccAv1->fast_mode == 2 && npool > 0) {
        int ord[4] = {0, 1, 2, 3};
        for (int i = 1; i < npool; ++i) {
            int key = ord[i], j = i - 1;
            while (j >= 0 && psc_arr[ord[j]] > psc_arr[key]) { ord[j + 1] = ord[j]; --j; }
            ord[j + 1] = key;
        }
        const TX_SIZE uv_tx_size = max_txsize_rect_lookup[ss_size_lookup[bsize][1][1]];
        const int q_t = ccAv1->enc_quant_dequant_params.dequants.y_dequant_QTX[ccAv1->mi_grid_base[(block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride]->current_qindex][0];
        const int64_t rdm_t = (int64_t)(0.06 * (double)q_t * (double)q_t * (3.2 + 0.0015 * (double)q_t));
        const int n_ev = (npool < 2) ? npool : 2;
        int64_t bcost = INT64_MAX;
        for (int i = 0; i < n_ev; ++i) {
            const int ci = ord[i];
            int64_t ct = cc_inter_eval_mode_cand(ccAv1, prp_arr[ci], block_x, block_y, block_size,
                                                 bsize, luma_tx_size, uv_tx_size,
                                                 1, pm_arr[ci], UV_DC_PRED, 0, pmv_arr[ci], rdm_t, 0);
            if (ct < bcost) {
                bcost = ct; best_mode = pm_arr[ci]; best_mv = pmv_arr[ci];
                best_rf = prf_arr[ci]; best_refs = prp_arr[ci];
            }
        }
    }

    *std_refs_out = *best_refs;
    *best_ref_frame_out = best_rf;
    *best_filter_out = EIGHTTAP_REGULAR;
    *best_tx_type_out = DCT_DCT;
    *best_force_skip_out = 0;
    *best_mv_out = best_mv;
    *best_mode_out = best_mode;
    *best_ref_idx_out = best_ref_idx;
    *best_is_inter_out = best_is_inter;
    *best_uv_mode_out = UV_DC_PRED;
    cc_apply_std_ref_stack(ccAv1, std_refs_out);
}

static void cc_find_inter_mode_rdo(ccAv1_s *ccAv1, int block_x, int block_y,
                                   int block_size, MV *best_mv_out,
                                   PREDICTION_MODE *best_mode_out,
                                   int *best_ref_idx_out,
                                   int *best_is_inter_out,
                                   UV_PREDICTION_MODE *best_uv_mode_out,
                                   int *best_force_skip_out,
                                   CCStdMvRefs *std_refs_out,
                                   TX_TYPE *best_tx_type_out,
                                   int *best_filter_out,
                                   MV_REFERENCE_FRAME *best_ref_frame_out) {
    MV searched_l = {0, 0};
    PREDICTION_MODE search_mode = NEWMV;
    int8_t skip_tmp = 0;
    int8_t search_ref_idx = 0;
    MV sms_seed = {0, 0};
    const MV *seed_p = NULL;
    {
        CCRdoScratch *srs = (CCRdoScratch *)ccAv1->rdo_scratch;
        unsigned int hsh = (unsigned int)((block_x * 2654435761u) ^ (block_y * 2246822519u) ^ ((unsigned int)block_size * 3266489917u));
        const int fm_c = ccAv1->fast_mode;
        const int mask = fm_c ? 2047 : 255;
        int slot = fm_c ? ((hsh >> 11) & 2047) : ((hsh >> 8) & 255);
        for (int k = 0; k < (fm_c ? 16 : 4); ++k) {
            int idx = (slot + k) & mask;
            if (srs->sms_me_cache[idx].valid && srs->sms_me_cache[idx].block_x == block_x &&
                srs->sms_me_cache[idx].block_y == block_y && srs->sms_me_cache[idx].bs == block_size) {
                sms_seed.row = (int16_t)srs->sms_me_cache[idx].mv_row;
                sms_seed.col = (int16_t)srs->sms_me_cache[idx].mv_col;
                seed_p = &sms_seed;
                break;
            }
        }
    }
    findPredictMode(ccAv1, block_x, block_y, block_size, &searched_l,
                    &search_mode, &skip_tmp, &search_ref_idx,
                    cc_ref_img_for(ccAv1, LAST_FRAME), seed_p);

    BLOCK_SIZE bsize = subsize_lookup[0][(int)(log2(block_size >> 2))];
    const TX_SIZE luma_tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
    const TX_SIZE uv_tx_size = max_txsize_rect_lookup[ss_size_lookup[bsize][1][1]];
    const int bw = tx_size_wide[luma_tx_size] >> 2;
    const int bh = tx_size_high[luma_tx_size] >> 2;
    CCStdMvRefs std_l;
    cc_inter_set_cells(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size,
                       NEWMV, 0, searched_l, 1, LAST_FRAME);
    cc_compute_std_mv_refs(ccAv1, block_x, block_y, bsize, LAST_FRAME, &std_l);

    const int rf = std_l.rf;
    const int rc = std_l.ref_mv_count[rf];
    CCInterModeCand cands[10];
    int n_cands = 0;
    cands[n_cands].mode = NEWMV; cands[n_cands].ref_mv_idx = 0; cands[n_cands].mv = searched_l; n_cands++;
    if (rc > 1) { cands[n_cands].mode = NEWMV; cands[n_cands].ref_mv_idx = 1; cands[n_cands].mv = searched_l; n_cands++; }
    cands[n_cands].mode = NEARESTMV; cands[n_cands].ref_mv_idx = 0; cands[n_cands].mv = std_l.nearest_mv.as_mv; n_cands++;
    if (rc > 0) { cands[n_cands].mode = NEARMV; cands[n_cands].ref_mv_idx = 0; cands[n_cands].mv = std_l.near_mv.as_mv; n_cands++; }
    if (rc > 2) { cands[n_cands].mode = NEARMV; cands[n_cands].ref_mv_idx = 1; cands[n_cands].mv = std_l.ref_mv_stack[rf][2].this_mv.as_mv; n_cands++; }

    const int p4x4 = (block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride;
    const int q = ccAv1->enc_quant_dequant_params.dequants.y_dequant_QTX[ccAv1->mi_grid_base[p4x4]->current_qindex][0];
    const int64_t rdmult = (int64_t)(0.06 * (double)q * (double)q * (3.2 + 0.0015 * (double)q));

    typedef struct {
        PREDICTION_MODE mode; int ref_mv_idx; MV mv; int64_t cost; CCStdMvRefs *refs; MV_REFERENCE_FRAME rf;
    } JInterCand;
    JInterCand all_inter[16];
    int n_all_inter = 0;

    int64_t best_cost = INT64_MAX;
    int best_is_inter = 1;
    PREDICTION_MODE best_mode = NEWMV;
    UV_PREDICTION_MODE best_uv_mode = UV_DC_PRED;
    int best_ref_idx = 0;
    MV best_mv = searched_l;
    MV_REFERENCE_FRAME best_ref_frame = LAST_FRAME;
    CCStdMvRefs *best_refs = &std_l;

    int64_t best_inter_cost = INT64_MAX;
    PREDICTION_MODE best_inter_mode = NEWMV;
    int best_inter_ref_idx = 0;
    MV best_inter_mv = searched_l;
    best_inter_mv = searched_l;
    const int trial_rdo_light = (!ccAv1->fast_mode && ccAv1->encoding_stage == 0);
    for (int i = 0; i < n_cands; ++i) {
        if (trial_rdo_light &&
            ((cands[i].mode == NEWMV && cands[i].ref_mv_idx > 0) ||
             (cands[i].mode == NEARMV && cands[i].ref_mv_idx > 0))) continue;
        int64_t cost = cc_inter_eval_mode_cand(ccAv1, &std_l, block_x, block_y, block_size,
                                               bsize, luma_tx_size, uv_tx_size,
                                               1, cands[i].mode, UV_DC_PRED, cands[i].ref_mv_idx,
                                               cands[i].mv, rdmult, 0);
        all_inter[n_all_inter].mode = cands[i].mode; all_inter[n_all_inter].ref_mv_idx = cands[i].ref_mv_idx;
        all_inter[n_all_inter].mv = cands[i].mv; all_inter[n_all_inter].cost = cost;
        all_inter[n_all_inter].refs = &std_l; all_inter[n_all_inter].rf = LAST_FRAME; n_all_inter++;
        if (cost < best_inter_cost) {
            best_inter_cost = cost; best_inter_mode = cands[i].mode;
            best_inter_ref_idx = cands[i].ref_mv_idx; best_inter_mv = cands[i].mv;
        }
    }
    best_cost = best_inter_cost;
    best_mode = best_inter_mode;
    best_ref_idx = best_inter_ref_idx;
    best_mv = best_inter_mv;
    best_ref_frame = LAST_FRAME;
    best_refs = &std_l;

    CCStdMvRefs std_g;
    cc_inter_set_cells(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size,
                       NEWMV, 0, searched_l, 1, GOLDEN_FRAME);
    cc_compute_std_mv_refs(ccAv1, block_x, block_y, bsize, GOLDEN_FRAME, &std_g);
    MV searched_g = {0, 0};
    PREDICTION_MODE g_search_mode = NEWMV;
    int8_t g_skip_tmp = 0, g_sr_idx = 0;
    cc_apply_std_ref_stack(ccAv1, &std_g);
    findPredictMode(ccAv1, block_x, block_y, block_size, &searched_g,
                    &g_search_mode, &g_skip_tmp, &g_sr_idx,
                    cc_ref_img_for(ccAv1, GOLDEN_FRAME), &searched_l);
    CCInterModeCand g_cands[4];
    int n_gc = 0;
    g_cands[n_gc].mode = NEARESTMV; g_cands[n_gc].ref_mv_idx = 0; g_cands[n_gc].mv = std_g.nearest_mv.as_mv; n_gc++;
    g_cands[n_gc].mode = NEWMV; g_cands[n_gc].ref_mv_idx = 0; g_cands[n_gc].mv = searched_g; n_gc++;
    g_cands[n_gc].mode = NEARMV; g_cands[n_gc].ref_mv_idx = 0; g_cands[n_gc].mv = std_g.near_mv.as_mv; n_gc++;
    for (int i = 0; i < n_gc; ++i) {
        if (trial_rdo_light && g_cands[i].mode == NEARMV) continue;
        int64_t cost = cc_inter_eval_mode_cand(ccAv1, &std_g, block_x, block_y, block_size,
                                               bsize, luma_tx_size, uv_tx_size,
                                               1, g_cands[i].mode, UV_DC_PRED, g_cands[i].ref_mv_idx,
                                               g_cands[i].mv, rdmult, 0);
        all_inter[n_all_inter].mode = g_cands[i].mode; all_inter[n_all_inter].ref_mv_idx = g_cands[i].ref_mv_idx;
        all_inter[n_all_inter].mv = g_cands[i].mv; all_inter[n_all_inter].cost = cost;
        all_inter[n_all_inter].refs = &std_g; all_inter[n_all_inter].rf = GOLDEN_FRAME; n_all_inter++;
        if (cost < best_inter_cost) {
            best_inter_cost = cost; best_inter_mode = g_cands[i].mode;
            best_inter_ref_idx = g_cands[i].ref_mv_idx; best_inter_mv = g_cands[i].mv;
        }
        if (cost < best_cost) {
            best_cost = cost; best_is_inter = 1; best_mode = g_cands[i].mode;
            best_uv_mode = UV_DC_PRED; best_ref_idx = g_cands[i].ref_mv_idx;
            best_mv = g_cands[i].mv; best_ref_frame = GOLDEN_FRAME; best_refs = &std_g;
        }
    }

    int j_best_tx_ok = 0;
    TX_TYPE j_best_tx = DCT_DCT;
    int j_best_filter = EIGHTTAP_REGULAR;
    {
        uint8_t j_used[16] = {0};
        int j_top_idx[3];
        for (int k = 0; k < 3; ++k) {
            int bi = -1;
            for (int i = 0; i < n_all_inter; ++i)
                if (!j_used[i] && (bi < 0 || all_inter[i].cost < all_inter[bi].cost)) bi = i;
            j_top_idx[k] = (bi >= 0) ? bi : 0;
            if (bi >= 0) j_used[bi] = 1;
        }
        int64_t j_global_cost = INT64_MAX;
        const int jtop_cap = (!ccAv1->fast_mode && ccAv1->encoding_stage == 0) ? 2 : 3;
        for (int k = 0; k < jtop_cap; ++k) {
            const int ci = j_top_idx[k];
            if (n_all_inter == 0) continue;
            ccAv1_frame_s *j_ref_img = cc_ref_img_for(ccAv1, all_inter[ci].rf);
            static const InterpFilter j_flist[3] = {EIGHTTAP_REGULAR, EIGHTTAP_SMOOTH, MULTITAP_SHARP};
            int j_sel_f = EIGHTTAP_REGULAR;
            uint64_t j_best_f_ssd = UINT64_MAX;
            const int j_bw_px = tx_size_wide[luma_tx_size], j_bh_px = tx_size_high[luma_tx_size];
            const uint8_t *j_src_l = ccAv1->pCur_frame->frame[0] + block_y * ccAv1->pCur_frame->stride[0] + block_x;
            const int j_src_st = ccAv1->pCur_frame->stride[0];
            for (int fi = 0; fi < 3; ++fi) {
                const uint8_t *pred_f = cc_get_plane_pred_cached(ccAv1, j_ref_img, block_x, block_y,
                                                                 j_bw_px, j_bh_px, all_inter[ci].mv, (int)j_flist[fi], 0);
                uint64_t ssd_f = (uint64_t)aom_sse(j_src_l, j_src_st, pred_f, j_bw_px, j_bw_px, j_bh_px);
                if (ssd_f < j_best_f_ssd) { j_best_f_ssd = ssd_f; j_sel_f = (int)j_flist[fi]; }
            }
            TX_TYPE jt_top[3];
            const int jt_n = cc_inter_tx_shortlist3(ccAv1, all_inter[ci].rf, block_x, block_y,
                                                    bsize,
                                                    luma_tx_size, all_inter[ci].mv, rdmult, j_sel_f, jt_top);
            const InterpFilter j_flist2[2] = {j_sel_f, EIGHTTAP_REGULAR};
            const int j_nf = (j_sel_f == EIGHTTAP_REGULAR) ? 1 : 2;
            for (int fi = 0; fi < j_nf; ++fi) {
                int64_t c_best = all_inter[ci].cost;
                if (j_flist2[fi] != EIGHTTAP_REGULAR) {
                    c_best = cc_inter_eval_mode_cand_ex(ccAv1, all_inter[ci].refs, block_x, block_y, block_size,
                                                        bsize, luma_tx_size, uv_tx_size,
                                                        1, all_inter[ci].mode, UV_DC_PRED, all_inter[ci].ref_mv_idx,
                                                        all_inter[ci].mv, rdmult, 0, -1, j_flist2[fi]);
                }
                TX_TYPE t_best = DCT_DCT;
                const int qn_cap = (trial_rdo_light && jt_n > 2) ? 2 : jt_n;
                for (int q = 0; q < qn_cap; ++q) {
                    int64_t ct = cc_inter_eval_mode_cand_ex(ccAv1, all_inter[ci].refs, block_x, block_y, block_size,
                                                            bsize, luma_tx_size, uv_tx_size,
                                                            1, all_inter[ci].mode, UV_DC_PRED, all_inter[ci].ref_mv_idx,
                                                            all_inter[ci].mv, rdmult, 0, jt_top[q], j_flist2[fi]);
                    if (ct < c_best) { c_best = ct; t_best = jt_top[q]; }
                }
                if (c_best < j_global_cost) {
                    j_global_cost = c_best;
                    best_inter_cost = c_best;
                    best_inter_mode = all_inter[ci].mode; best_inter_ref_idx = all_inter[ci].ref_mv_idx; best_inter_mv = all_inter[ci].mv;
                    best_cost = c_best; best_is_inter = 1;
                    best_mode = all_inter[ci].mode; best_uv_mode = UV_DC_PRED;
                    best_ref_idx = all_inter[ci].ref_mv_idx; best_mv = all_inter[ci].mv;
                    best_ref_frame = all_inter[ci].rf; best_refs = all_inter[ci].refs;
                    j_best_tx = t_best; j_best_filter = j_flist2[fi]; j_best_tx_ok = 1;
                }
            }
        }
        if (j_best_tx_ok) best_cost = j_global_cost;
    }

    CCStdMvRefs *best_inter_refs = best_refs;
    MV_REFERENCE_FRAME best_inter_rf = best_ref_frame;
    if (!best_is_inter) { best_ref_frame = LAST_FRAME; best_refs = &std_l; }

    // Pre-screen intra Y and UV modes with angle_delta = 0 by SSD
    cc_inter_set_cells_full(ccAv1, block_x, block_y, bw, bh, bsize, luma_tx_size,
                            0, DC_PRED, UV_DC_PRED, 0, (MV){0, 0}, 1, LAST_FRAME);
    MACROBLOCKD *xd = cc_setup_if_xd(ccAv1, block_x, block_y, bsize, luma_tx_size);

    const int y_w = tx_size_wide[luma_tx_size];
    const int y_h = tx_size_high[luma_tx_size];
    const int uv_w = tx_size_wide[uv_tx_size];
    const int uv_h = tx_size_high[uv_tx_size];
    const int recon_y_stride = ccAv1->pRecon_frame->stride[0];
    const int cur_y_stride = ccAv1->pCur_frame->stride[0];
    uint8_t *recon_y = ccAv1->pRecon_frame->frame[0] + block_y * recon_y_stride + block_x;
    const uint8_t *src_y = ccAv1->pCur_frame->frame[0] + block_y * cur_y_stride + block_x;
    uint8_t pred_y[64 * 64];
    uint64_t best_iy_ssd = UINT64_MAX;
    int best_iy = DC_PRED;
    static const int k_tr_iy6[6] = {DC_PRED, V_PRED, H_PRED, SMOOTH_PRED, D45_PRED, D135_PRED};
    for (int mi6 = 0; mi6 < (trial_rdo_light ? 6 : INTRA_MODES); ++mi6) {
        const int m = trial_rdo_light ? k_tr_iy6[mi6] : mi6;
        av1_predict_intra_block(xd, ccAv1->seq_params.sb_size,
                                ccAv1->seq_params.enable_intra_edge_filter,
                                xd->plane[0].width, xd->plane[0].height,
                                luma_tx_size, (PREDICTION_MODE)m, 0, 0, FILTER_INTRA_MODES,
                                recon_y, recon_y_stride, pred_y, y_w, 0, 0, AOM_PLANE_Y);
        uint64_t ssd = (uint64_t)aom_sse(src_y, cur_y_stride, pred_y, y_w, y_w, y_h);
        if (ssd < best_iy_ssd) { best_iy_ssd = ssd; best_iy = m; }
    }

    const int recon_u_stride = ccAv1->pRecon_frame->stride[1];
    const int recon_v_stride = ccAv1->pRecon_frame->stride[2];
    const int cur_u_stride = ccAv1->pCur_frame->stride[1];
    const int cur_v_stride = ccAv1->pCur_frame->stride[2];
    uint8_t *recon_u = ccAv1->pRecon_frame->frame[1] + (block_y >> 1) * recon_u_stride + (block_x >> 1);
    uint8_t *recon_v = ccAv1->pRecon_frame->frame[2] + (block_y >> 1) * recon_v_stride + (block_x >> 1);
    const uint8_t *src_u = ccAv1->pCur_frame->frame[1] + (block_y >> 1) * cur_u_stride + (block_x >> 1);
    const uint8_t *src_v = ccAv1->pCur_frame->frame[2] + (block_y >> 1) * cur_v_stride + (block_x >> 1);
    uint8_t pred_u[64 * 64], pred_v[64 * 64];
    uint64_t best_iuv_ssd = UINT64_MAX;
    int best_iuv = UV_DC_PRED;
    static const int s_uv_list[6] = {UV_DC_PRED, UV_V_PRED, UV_H_PRED, UV_SMOOTH_PRED, UV_D45_PRED, UV_D135_PRED};
    for (int ui = 0; ui < (trial_rdo_light ? 4 : 6); ++ui) {
        int m = s_uv_list[ui];
        av1_predict_intra_block(xd, ccAv1->seq_params.sb_size,
                                ccAv1->seq_params.enable_intra_edge_filter,
                                xd->plane[1].width, xd->plane[1].height,
                                uv_tx_size, get_uv_mode((UV_PREDICTION_MODE)m), 0, 0, FILTER_INTRA_MODES,
                                recon_u, recon_u_stride, pred_u, uv_w, 0, 0, AOM_PLANE_U);
        av1_predict_intra_block(xd, ccAv1->seq_params.sb_size,
                                ccAv1->seq_params.enable_intra_edge_filter,
                                xd->plane[2].width, xd->plane[2].height,
                                uv_tx_size, get_uv_mode((UV_PREDICTION_MODE)m), 0, 0, FILTER_INTRA_MODES,
                                recon_v, recon_v_stride, pred_v, uv_w, 0, 0, AOM_PLANE_V);
        uint64_t ssd = (uint64_t)aom_sse(src_u, cur_u_stride, pred_u, uv_w, uv_w, uv_h) +
                       (uint64_t)aom_sse(src_v, cur_v_stride, pred_v, uv_w, uv_w, uv_h);
        if (ssd < best_iuv_ssd) { best_iuv_ssd = ssd; best_iuv = m; }
    }

    int intra_modes_y[2] = {best_iy, DC_PRED};
    int intra_modes_uv[2] = {best_iuv, UV_DC_PRED};
    for (int ii = 0; ii < 2; ++ii) {
        if (ii == 1 && intra_modes_y[0] == DC_PRED && intra_modes_uv[0] == UV_DC_PRED) continue;
        int64_t cost = cc_inter_eval_mode_cand(ccAv1, &std_l, block_x, block_y, block_size,
                                               bsize, luma_tx_size, uv_tx_size,
                                               0, (PREDICTION_MODE)intra_modes_y[ii],
                                               (UV_PREDICTION_MODE)intra_modes_uv[ii],
                                               0, (MV){0, 0}, rdmult, 0);
        cost = (int64_t)((double)cost * 1.03);
        if (cost < best_cost) {
            best_cost = cost;
            best_is_inter = 0;
            best_mode = (PREDICTION_MODE)intra_modes_y[ii];
            best_uv_mode = (UV_PREDICTION_MODE)intra_modes_uv[ii];
            best_ref_idx = 0;
            best_mv = (MV){0, 0};
        }
    }

    int best_force_skip = 0;
    {
        int64_t sk_cost = cc_inter_eval_mode_cand_ex(ccAv1, best_inter_refs, block_x, block_y, block_size,
                                                  bsize, luma_tx_size, uv_tx_size,
                                                  1, best_inter_mode, UV_DC_PRED, best_inter_ref_idx,
                                                  best_inter_mv, rdmult, 1, -1, j_best_filter);
        if (sk_cost < best_cost) {
            best_cost = sk_cost; best_force_skip = 1; best_is_inter = 1;
            best_mode = best_inter_mode; best_uv_mode = UV_DC_PRED;
            best_ref_idx = best_inter_ref_idx; best_mv = best_inter_mv;
            best_ref_frame = best_inter_rf; best_refs = best_inter_refs;
        }
    }

    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, best_ref_frame);
    int best_filter = j_best_filter;
    if (!j_best_tx_ok && best_is_inter && ccAv1->features.interp_filter == SWITCHABLE) {
        static const InterpFilter flist[3] = {EIGHTTAP_REGULAR, EIGHTTAP_SMOOTH, MULTITAP_SHARP};
        uint64_t best_f_ssd = UINT64_MAX;
        const int bw_px = tx_size_wide[luma_tx_size], bh_px = tx_size_high[luma_tx_size];
        const uint8_t *src_l = ccAv1->pCur_frame->frame[0] + block_y * ccAv1->pCur_frame->stride[0] + block_x;
        const int src_l_st = ccAv1->pCur_frame->stride[0];
        for (int fi = 0; fi < 3; ++fi) {
            uint8_t pred_f[64 * 64];
            uint8_t *src_ref;
            int ref_st;
            SubpelParams subpel_params;
            InterPredParams inter_pred_params;
            struct buf_2d pre_buf;
            struct scale_factors sf = {16384, 16384, 1024, 1024};
            int_interpfilters ifilters = av1_broadcast_interp_filter(flist[fi]);
            pre_buf.width = ref_img->width[0];
            pre_buf.height = ref_img->height[0];
            pre_buf.stride = ref_img->stride[0];
            pre_buf.buf = ref_img->frame[0];
            pre_buf.buf0 = ref_img->frame[0];
            av1_init_inter_params(&inter_pred_params, bh_px, bw_px, block_y, block_x, 0, 0, 8, 0, 0, &sf, &pre_buf, ifilters);
            inter_pred_params.conv_params = get_conv_params_no_round(0, 0, pre_buf.buf0, MAX_SB_SIZE, 0, 8);
            enc_calc_subpel_params(&best_mv, &inter_pred_params, &src_ref, &subpel_params, &ref_st);
            av1_make_inter_predictor(src_ref, ref_st, pred_f, bw_px, &inter_pred_params, &subpel_params);
            uint64_t ssd_f = (uint64_t)aom_sse(src_l, src_l_st, pred_f, bw_px, bw_px, bh_px);
            if (ssd_f < best_f_ssd) { best_f_ssd = ssd_f; best_filter = (int)flist[fi]; }
        }
    }
    TX_TYPE best_tx_type = (j_best_tx_ok && !best_force_skip) ? j_best_tx : DCT_DCT;
    if (!j_best_tx_ok && best_is_inter && !best_force_skip) {
        best_tx_type = cc_inter_select_tx_type(ccAv1, best_refs, block_x, block_y, block_size,
                                               bsize, luma_tx_size, uv_tx_size,
                                               best_mode, best_uv_mode, best_ref_idx, best_mv,
                                               rdmult, best_cost, best_filter, NULL);
    }
    if (best_is_inter && !best_force_skip && best_mode == NEWMV) {
        MV r_mv = best_mv;
        uint64_t init_ssd = 0, r_ssd = cc_mvref_luma_ssd(ccAv1, best_ref_frame, block_x, block_y, block_size, r_mv, best_filter);
        init_ssd = r_ssd;
        static const int roff[8][2] = {{0,-2},{0,2},{-2,0},{2,0},{-1,0},{1,0},{0,-1},{0,1}};
        for (int pass = 0; pass < 3; ++pass) {
            int improved = 0;
            for (int d = 0; d < 8; ++d) {
                MV cand = {r_mv.row + roff[d][1], r_mv.col + roff[d][0]};
                cc_clamp_mv_ref(&cand, ccAv1, block_x, block_y, block_size);
                uint64_t cs = cc_mvref_luma_ssd(ccAv1, best_ref_frame, block_x, block_y, block_size, cand, best_filter);
                if (cs < r_ssd) { r_ssd = cs; r_mv = cand; improved = 1; }
            }
            if (!improved) break;
        }
        if ((r_mv.row != best_mv.row || r_mv.col != best_mv.col) && (double)r_ssd < (double)init_ssd * 0.997) {
            int64_t rcost = INT64_MAX;
            int64_t base_c = cc_inter_eval_mode_cand_ex(ccAv1, best_refs, block_x, block_y, block_size,
                                                        bsize, luma_tx_size, uv_tx_size,
                                                        1, best_mode, best_uv_mode, best_ref_idx, r_mv,
                                                        rdmult, 0, -1, best_filter);
            if (base_c < INT64_MAX / 4) {
                TX_TYPE rtx2 = cc_inter_select_tx_type(ccAv1, best_refs, block_x, block_y, block_size,
                                                       bsize, luma_tx_size, uv_tx_size,
                                                       best_mode, best_uv_mode, best_ref_idx, r_mv,
                                                       rdmult, base_c, best_filter, &rcost);
                if (rcost < best_cost) {
                    best_cost = rcost;
                    best_mv = r_mv;
                    best_inter_mv = r_mv;
                    best_tx_type = rtx2;
                }
            }
        }
    }
    if (!best_is_inter) {
        best_ref_frame = LAST_FRAME;
        best_refs = &std_l;
    }
    *std_refs_out = *best_refs;
    *best_ref_frame_out = best_ref_frame;
    *best_filter_out = best_filter;
    *best_tx_type_out = best_tx_type;
    *best_force_skip_out = best_force_skip;
    *best_mv_out = best_mv;
    *best_mode_out = best_mode;
    *best_ref_idx_out = best_ref_idx;
    *best_is_inter_out = best_is_inter;
    *best_uv_mode_out = best_uv_mode;
    cc_apply_std_ref_stack(ccAv1, std_refs_out);
}

static CCSmsFeatVal cc_sms_me_compute(ccAv1_s *ccAv1, int block_x, int block_y, int bs) {
    CCSmsFeatVal out = {0, 0, 0, 0};
    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, LAST_FRAME);
    const int src_stride = ccAv1->pCur_frame->stride[0];
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + block_y * src_stride + block_x;
    const int ref_stride = ref_img->stride[0];
    const uint8_t *ref_base = ref_img->frame[0] + block_y * ref_stride + block_x;

    static const int steps[5] = {16, 8, 4, 2, 1};
    static const int dx[4] = {1, -1, 0, 0};
    static const int dy[4] = {0, 0, 1, -1};
    int fx = 0, fy = 0;
    uint64_t best_sad = (uint64_t)sad(src, src_stride, ref_base, ref_stride, bs, bs);
    for (int si = 0; si < 5; ++si) {
        const int step = steps[si];
        for (int pass = 0; pass < 2; ++pass) {
            int nx_best = fx, ny_best = fy;
            uint64_t sb = best_sad;
            for (int d = 0; d < 4; ++d) {
                int nx = CLIP(fx + dx[d] * step, -32, 32);
                int ny = CLIP(fy + dy[d] * step, -32, 32);
                nx = CLIP(nx, -block_x, ccAv1->width - block_x - bs);
                ny = CLIP(ny, -block_y, ccAv1->height - block_y - bs);
                if (nx == fx && ny == fy) continue;
                uint64_t cs = (uint64_t)sad(src, src_stride, ref_base + ny * ref_stride + nx,
                                            ref_stride, bs, bs);
                if (cs < sb) { sb = cs; nx_best = nx; ny_best = ny; }
            }
            if (nx_best == fx && ny_best == fy) break;
            fx = nx_best; fy = ny_best; best_sad = sb;
        }
    }
    MV mv8 = {(int16_t)(fy * 8), (int16_t)(fx * 8)};
    cc_clamp_mv_ref(&mv8, ccAv1, block_x, block_y, bs);

    InterPredParams sub_ipp;
    struct buf_2d pre_buf;
    struct scale_factors sf = {16384, 16384, 1024, 1024};
    int_interpfilters filt = av1_broadcast_interp_filter(EIGHTTAP_REGULAR);
    pre_buf.width = ref_img->width[0]; pre_buf.height = ref_img->height[0];
    pre_buf.stride = ref_img->stride[0]; pre_buf.buf = ref_img->frame[0]; pre_buf.buf0 = ref_img->frame[0];
    av1_init_inter_params(&sub_ipp, bs, bs, block_y, block_x, 0, 0, 8, 0, 0, &sf, &pre_buf, filt);
    sub_ipp.conv_params = get_conv_params_no_round(0, 0, pre_buf.buf0, MAX_SB_SIZE, 0, 8);

    uint64_t best_err = cc_subpel_y_ssd(ccAv1, block_x, block_y, bs, mv8, UINT64_MAX, &sub_ipp);
    static const MV s_off[4] = {{0, 4}, {0, -4}, {4, 0}, {-4, 0}};
    for (int pass = 0; pass < 2; ++pass) {
        MV center = mv8;
        for (int d = 0; d < 4; ++d) {
            MV cand = {(int16_t)(center.row + s_off[d].row), (int16_t)(center.col + s_off[d].col)};
            uint64_t e = cc_subpel_y_ssd(ccAv1, block_x, block_y, bs, cand, best_err, &sub_ipp);
            if (e < best_err) { best_err = e; mv8 = cand; cc_clamp_mv_ref(&mv8, ccAv1, block_x, block_y, bs); }
        }
        if (mv8.row == center.row && mv8.col == center.col) break;
    }

    const uint8_t *pred = cc_get_plane_pred_cached(ccAv1, ref_img, block_x, block_y, bs, bs, mv8, EIGHTTAP_REGULAR, 0);
    const uint32_t sse = aom_sse(src, src_stride, pred, bs, bs, bs);
    int64_t rsum = 0;
    for (int r = 0; r < bs; ++r) {
        for (int c = 0; c < bs; ++c) rsum += (int)src[r * src_stride + c] - (int)pred[r * bs + c];
    }
    out.sse = sse;
    out.var = sse - (uint32_t)(((uint64_t)(rsum * rsum)) / (uint32_t)(bs * bs));
    out.mv_row = mv8.row; out.mv_col = mv8.col;
    return out;
}

static CCSmsFeatVal cc_sms_me_get(ccAv1_s *ccAv1, int block_x, int block_y, int bs, int clear_key) {
    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    if (clear_key) {
        memset(rs->sms_me_cache, 0, sizeof(rs->sms_me_cache));
    }
    unsigned int hsh = (unsigned int)((block_x * 2654435761u) ^ (block_y * 2246822519u) ^ (bs * 3266489917u));
    const int fm_c = ccAv1->fast_mode;
    const int mask = fm_c ? 2047 : 255;
    int slot = fm_c ? ((hsh >> 11) & 2047) : ((hsh >> 8) & 255);
    for (int k = 0; k < (fm_c ? 16 : 4); ++k) {
        int idx = (slot + k) & mask;
        if (rs->sms_me_cache[idx].valid && rs->sms_me_cache[idx].block_x == block_x &&
            rs->sms_me_cache[idx].block_y == block_y && rs->sms_me_cache[idx].bs == bs) {
            CCSmsFeatVal r = {rs->sms_me_cache[idx].sse, rs->sms_me_cache[idx].var, rs->sms_me_cache[idx].mv_row, rs->sms_me_cache[idx].mv_col};
            return r;
        }
    }
    CCSmsFeatVal r = cc_sms_me_compute(ccAv1, block_x, block_y, bs);
    int ins = slot;
    for (int k = 0; k < (fm_c ? 16 : 4); ++k) {
        int idx = (slot + k) & mask;
        if (!rs->sms_me_cache[idx].valid) { ins = idx; break; }
    }
    rs->sms_me_cache[ins].valid = 1;
    rs->sms_me_cache[ins].block_x = block_x;
    rs->sms_me_cache[ins].block_y = block_y;
    rs->sms_me_cache[ins].bs = bs;
    rs->sms_me_cache[ins].sse = r.sse;
    rs->sms_me_cache[ins].var = r.var;
    rs->sms_me_cache[ins].mv_row = r.mv_row;
    rs->sms_me_cache[ins].mv_col = r.mv_col;
    return r;
}

static float cc_nn_forward_relu(const float *input, const NN_CONFIG *cfg) {
    float buf_a[128], buf_b[128];
    const float *cur_in = input;
    float *cur_out = buf_a;
    int n_in = cfg->num_inputs;
    for (int layer = 0; layer < cfg->num_hidden_layers; ++layer) {
        const int n_out = cfg->num_hidden_nodes[layer];
        const float *w = cfg->weights[layer];
        const float *b = cfg->bias[layer];
        for (int o = 0; o < n_out; ++o) {
            float acc = b[o];
            const float *wr = w + (size_t)o * n_in;
            for (int i = 0; i < n_in; ++i) acc += wr[i] * cur_in[i];
            cur_out[o] = acc > 0.0f ? acc : 0.0f;
        }
        if (cur_out == buf_a) { cur_in = buf_a; cur_out = buf_b; }
        else { cur_in = buf_b; cur_out = buf_a; }
        n_in = n_out;
    }
    float res = cfg->bias[cfg->num_hidden_layers][0];
    const float *w = cfg->weights[cfg->num_hidden_layers];
    for (int i = 0; i < n_in; ++i) res += w[i] * cur_in[i];
    const float inv_prec = 1.0f / 512.0f;
    res = (float)((int)(res * 512.0f + 0.5f)) * inv_prec;
    return res;
}

void cc_sms_ml_partition_flags(ccAv1_s *ccAv1, int block_x, int block_y, int block_size,
                               int agg_ns, float ns_off, int agg_so, float so_off,
                               int *no_split, int *split_only) {
    *no_split = 0; *split_only = 0;
    int bsize_idx = (block_size == 64) ? 1 : ((block_size == 32) ? 2 : ((block_size == 16) ? 3 : 4));
    CCSmsFeatVal whole = cc_sms_me_get(ccAv1, block_x, block_y, block_size, (block_x == 0 && block_y == 0));
    float features[17];
    features[0] = logf(1.0f + (float)whole.sse);
    features[1] = logf(1.0f + (float)whole.var);
    const int half = block_size >> 1;
    if (ccAv1->fast_mode == 1) {
        ccAv1_frame_s *lref = cc_ref_img_for(ccAv1, LAST_FRAME);
        const int rs_st = ccAv1->pCur_frame->stride[0], rf_st = lref->stride[0];
        const int bx0 = whole.mv_col / 8, by0 = whole.mv_row / 8;
        for (int r = 0; r < 4; ++r) {
            const int sx = block_x + (r & 1) * half, sy = block_y + (r >> 1) * half;
            const int px = CLIP(bx0, -sx, ccAv1->width - sx - half), py = CLIP(by0, -sy, ccAv1->height - sy - half);
            const uint8_t *sp = ccAv1->pCur_frame->frame[0] + sy * rs_st + sx;
            const uint8_t *rp = lref->frame[0] + (sy + py) * rf_st + (sx + px);
            const uint32_t sse = (uint32_t)aom_sse(sp, rs_st, rp, rf_st, half, half);
            int64_t rsum_s = 0;
            for (int rr = 0; rr < half; ++rr)
                for (int cc = 0; cc < half; ++cc) rsum_s += (int)sp[rr * rs_st + cc] - (int)rp[rr * rf_st + cc];
            const uint32_t var = sse - (uint32_t)(((uint64_t)(rsum_s * rsum_s)) / (uint32_t)(half * half));
            features[2 + 2 * r] = logf(1.0f + (float)sse);
            features[3 + 2 * r] = logf(1.0f + (float)var);
        }
    } else {
        for (int r = 0; r < 4; ++r) {
            const int sx = block_x + (r & 1) * half;
            const int sy = block_y + (r >> 1) * half;
            CCSmsFeatVal sub = cc_sms_me_get(ccAv1, sx, sy, half, 0);
            features[2 + 2 * r] = logf(1.0f + (float)sub.sse);
            features[3 + 2 * r] = logf(1.0f + (float)sub.var);
        }
    }
    const int q = av1_dc_quant_QTX(ccAv1->quant_params.base_qindex, 0, 8);
    features[10] = logf(1.0f + (float)(q * q) / 256.0f);
    const int p4x4 = (block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride;
    BLOCK_SIZE def_bs = subsize_lookup[0][(int)(log2(block_size >> 2))];
    const int has_above = ((block_y >> 2) > 0);
    const int has_left = ((block_x >> 2) > 0);
    BLOCK_SIZE above_bs = def_bs, left_bs = def_bs;
    if (has_above) above_bs = ccAv1->mi_grid_base[p4x4 - ccAv1->mi_grid_base_stride]->bsize;
    if (has_left) left_bs = ccAv1->mi_grid_base[p4x4 - 1]->bsize;
    features[11] = (float)has_above;
    features[12] = (float)mi_size_wide_log2[above_bs];
    features[13] = (float)mi_size_high_log2[above_bs];
    features[14] = (float)has_left;
    features[15] = (float)mi_size_wide_log2[left_bs];
    features[16] = (float)mi_size_high_log2[left_bs];

    const float *mean = av1_simple_motion_search_split_mean[bsize_idx];
    const float *stdv = av1_simple_motion_search_split_std[bsize_idx];
    float norm_f[17];
    for (int i = 0; i < 17; ++i) norm_f[i] = (features[i] - mean[i]) / stdv[i];
    const NN_CONFIG *nn_cfg = av1_simple_motion_search_split_nn_config[bsize_idx];
    const float score = cc_nn_forward_relu(norm_f, nn_cfg);

    const int min_dim = AOMMIN(ccAv1->width, ccAv1->height);
    const int res_idx = (min_dim >= 720) + (min_dim >= 480);
    int agg_ns_c = CLIP(agg_ns, 0, 3);
    int agg_so_c = CLIP(agg_so, 0, 3);
    const float so_th = av1_simple_motion_search_split_thresh[agg_so_c][res_idx][bsize_idx] + so_off;
    const float ns_th = av1_simple_motion_search_no_split_thresh[agg_ns_c][res_idx][bsize_idx] + ns_off;
    if (score < ns_th) *no_split = 1;
    if (score > so_th) *split_only = 1;
}

int inter_prediction(
    int block_x,
    int block_y,
    int block_size,
    ccAv1_s *ccAv1
)
{
    extern long g_fm_real_ip_calls;
    int err = 0;
    const int fm_lt = (ccAv1->fast_mode && ccAv1->encoding_stage == 0);
    const int n_pl_iter = fm_lt ? 1 : 3;
    int num_planes=3;
    int ref_stride;
    int dst_stride;
    int n_top_px=0;
    int n_left_px=0;
    BLOCK_SIZE bsize =subsize_lookup[0][(int)(log2(block_size>>2))];
    TX_SIZE tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
    const int txwpx = tx_size_wide[tx_size];
    const int txhpx = tx_size_high[tx_size];
    int sbcounter =ccAv1->pccAv1_SB->sb_y*ccAv1->SB_width+ccAv1->pccAv1_SB->sb_x;
    int skip_mode,is_inter=1;

//    printf("mb: %d,%d\n",block_x>>2,block_y>>2);


    if(enc_dec_debug!=NULL)
    {
        fprintf(enc_dec_debug,"mb: %d,%d\n",block_x,block_y);
        fflush(enc_dec_debug);
    }

//    int p4x4=((block_x+ccAv1->pccAv1_SB->sb_x)>>2)+((block_y+ccAv1->pccAv1_SB->sb_y)>>2)*ccAv1->mi_grid_base_stride;
    for(int j1=0;j1<block_size;j1+=txhpx){
        for(int i1=0;i1<block_size;i1+=txwpx){
            
            int p4x4=((block_x+i1)>>2)+((block_y+j1)>>2)*ccAv1->mi_grid_base_stride;
            MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];
            int8_t skip_txfm=0;
            cc_clear_mv_ref(ccAv1);
            

            for(int j=0;j<txwpx>>2;j++)
            {
                if(((block_y+j1)>>2)>0){
                    if(ccAv1->mi_grid_base[p4x4+j-ccAv1->mi_grid_base_stride]->current_qindex!=0){
                        n_top_px+=4;
                    }
                }
            }
            for(int j=0;j<txhpx>>2;j++)
            {
                if(((block_x+i1)>>2)>0){
                    if(ccAv1->mi_grid_base[p4x4+j*ccAv1->mi_grid_base_stride-1]->current_qindex!=0){
                        n_left_px+=4;
                    }
                }
            }
            PREDICTION_MODE mbmi_mode=NEWMV;
            UV_PREDICTION_MODE mbmi_uv_mode=0;
            MV mv={0,0};
            uint8_t ref_mv_idx=0;
            int chosen_force_skip = 0;
            TX_TYPE chosen_tx_type = DCT_DCT;
            TX_TYPE chosen_intra_tx = DCT_DCT;
            int chosen_filter = EIGHTTAP_REGULAR;
            CCStdMvRefs block_std_refs;
            CCInterReplayEntry *rent = NULL;
            MV_REFERENCE_FRAME chosen_ref_frame = LAST_FRAME;
            PALETTE_MODE_INFO palette_mode_info_t={0};
            
            if(ccAv1->encoding_stage == 1)
            {
#if (DEBUG_MODE==2)
                if(debugData!=NULL){
                    read_inter_encode_info(ccAv1,block_size,&skip_mode,&mbmi_mode, &mbmi_uv_mode,&skip_txfm,&is_inter,&mv,&ref_mv_idx,
                        &palette_mode_info_t,debugData,debugData_colormap);
                }
#endif
            }

            if(!is_inter){
                for(int i=0;i<2;i++){
                    if(palette_mode_info_t.palette_size[i]>0)
                    {
                        mbmi->palette_mode_info = palette_mode_info_t;
                        cc_palette_tokenize_map(ccAv1,block_x,block_y,(block_size>>(i>0)), i);
                    }
                }
#if (DEBUG_MODE==2)
                fread(&(mbmi->filter_intra_mode_info.use_filter_intra),1,1,debugData);
                fread(&(mbmi->filter_intra_mode_info.filter_intra_mode),1,1,debugData);
#endif
                if(mbmi->filter_intra_mode_info.use_filter_intra==0)
                    mbmi->filter_intra_mode_info.filter_intra_mode = FILTER_INTRA_MODES;

            }

#if (DEBUG_MODE==3)
            int ref_mv_idx_1 = 0;
            MV mv_1={0,0};
            PREDICTION_MODE mbmi_mode1=NEWMV;
            if(is_inter==1)
            {
#if 1
                MV rdo_mv = mv_1;
                PREDICTION_MODE rdo_mode = mbmi_mode1;
                int rdo_ref_idx = ref_mv_idx_1;
                int rdo_is_inter = 1;
                int rdo_force_skip = 0;
                UV_PREDICTION_MODE rdo_uv_mode = UV_DC_PRED;
                if (ccAv1->encoding_stage == 1 && !ccAv1->fast_mode) {
                    CCRdoScratch *rrs = (CCRdoScratch *)ccAv1->rdo_scratch;
                    int cidx = ((block_x + i1) >> 2) + ((block_y + j1) >> 2) * ccAv1->mi_grid_base_stride;
                    if (rrs->replay_cache) {
                        CCInterReplayEntry *ce = &rrs->replay_cache[cidx];
                        if (ce->valid && ce->block_x == block_x + i1 && ce->block_y == block_y + j1 && ce->block_size == block_size)
                            rent = ce;
                    }
                }
                if (rent) {
                    mv.row = rent->mv_row; mv.col = rent->mv_col;
                    ref_mv_idx = (uint8_t)rent->ref_mv_idx;
                    mbmi_mode = (PREDICTION_MODE)rent->mode;
                    mbmi_uv_mode = (UV_PREDICTION_MODE)rent->uv_mode;
                    chosen_force_skip = rent->chosen_force_skip;
                    chosen_tx_type = (TX_TYPE)rent->chosen_tx_type;
                    chosen_filter = rent->chosen_filter;
                    chosen_ref_frame = (MV_REFERENCE_FRAME)rent->chosen_ref_frame;
                    chosen_intra_tx = (TX_TYPE)rent->chosen_intra_tx;
                    is_inter = rent->is_inter;
                    block_std_refs.mode_ctx = (int16_t)rent->mode_ctx;
                    ccAv1->refmv_count = rent->refmv_count;
                    memcpy(ccAv1->ref_mv_stack, rent->ref_mv_stack, sizeof(rent->ref_mv_stack));
                    memcpy(ccAv1->ref_mv_weight, rent->ref_mv_weight, sizeof(rent->ref_mv_weight));
                } else {
                if (ccAv1->fast_mode && ccAv1->encoding_stage == 0) {
                    cc_find_inter_mode_trial_fast(ccAv1, block_x+i1, block_y+j1, block_size,
                                                  &rdo_mv, &rdo_mode, &rdo_ref_idx, &rdo_is_inter,
                                                  &rdo_uv_mode, &rdo_force_skip, &block_std_refs, &chosen_tx_type, &chosen_filter,
                                                  &chosen_ref_frame);
                } else if (ccAv1->fast_mode) {
                    cc_find_inter_mode_fast(ccAv1, block_x+i1, block_y+j1, block_size,
                                            &rdo_mv, &rdo_mode, &rdo_ref_idx, &rdo_is_inter,
                                            &rdo_uv_mode, &rdo_force_skip, &block_std_refs, &chosen_tx_type, &chosen_filter,
                                            &chosen_ref_frame);
                } else {
                cc_find_inter_mode_rdo(ccAv1, block_x+i1, block_y+j1, block_size,
                                       &rdo_mv, &rdo_mode, &rdo_ref_idx, &rdo_is_inter,
                                       &rdo_uv_mode, &rdo_force_skip, &block_std_refs, &chosen_tx_type, &chosen_filter,
                                       &chosen_ref_frame);
                }
                chosen_force_skip = rdo_force_skip;
                is_inter = rdo_is_inter;
                mv.row = rdo_mv.row;
                mv.col = rdo_mv.col;
                ref_mv_idx = (uint8_t)rdo_ref_idx;
                mbmi_mode = rdo_mode;
                mbmi_uv_mode = rdo_uv_mode;
                }
#else
                if((mv_1.row!=mv.row)||(mv_1.col!=mv.col)||(ref_mv_idx_1!=ref_mv_idx)||(mbmi_mode1!=mbmi_mode))
                {
                    mv_1.row = 0;
                    mv_1.col = 0;
                    ref_mv_idx_1 = 0;
                    findPredictMode(ccAv1,block_x+i1,block_y+j1,block_size,&mv_1,&mbmi_mode1,&skip_txfm,&ref_mv_idx_1,cc_ref_img_for(ccAv1,LAST_FRAME),NULL);
                }
#endif
            }
#endif
            if((enc_dec_debug!=NULL)&&(is_inter))
            {
                fprintf(enc_dec_debug,"mbmi size: %d\n",bsize);
                fprintf(enc_dec_debug,"mbmi_mode: %d\n",mbmi_mode);
                fprintf(enc_dec_debug,"ref_mv_idx: %d\n",ref_mv_idx);

                fflush(enc_dec_debug);
            }

            for(int j=0;j<txhpx>>2;j++)
                for(int i=0;i<txwpx>>2;i++)
                {
                    int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
                    ccAv1->mi_grid_base[idx]->interp_filters = av1_broadcast_interp_filter((InterpFilter)chosen_filter);
                    ccAv1->mi_grid_base[idx]->mode =mbmi_mode;
                    ccAv1->mi_grid_base[idx]->uv_mode =mbmi_uv_mode;
                    ccAv1->mi_grid_base[idx]->bsize =bsize;
                    ccAv1->mi_grid_base[idx]->tx_size =tx_size;
                    ccAv1->mi_grid_base[idx]->ref_frame[0]=is_inter?chosen_ref_frame:INTRA_FRAME;
                    ccAv1->mi_grid_base[idx]->ref_frame[1]=NONE_FRAME;
                    ccAv1->mi_grid_base[idx]->partition = PARTITION_NONE;
                    ccAv1->mi_grid_base[idx]->angle_delta[PLANE_TYPE_Y] = 0;
                    ccAv1->mi_grid_base[idx]->angle_delta[PLANE_TYPE_UV] = 0;
                    ccAv1->mi_grid_base[idx]->ref_mv_idx =ref_mv_idx;
                    ccAv1->mi_grid_base[idx]->mv[0].as_mv.col =mv.col;
                    ccAv1->mi_grid_base[idx]->mv[0].as_mv.row =mv.row;
                    ccAv1->mi_grid_base[idx]->palette_mode_info =  palette_mode_info_t;
                    ccAv1->mi_grid_base[idx]->filter_intra_mode_info.use_filter_intra = 0;
                }


            CCRdoScratch *rs_pre = (CCRdoScratch *)ccAv1->rdo_scratch;
            tran_low_t (*saved_qcoeff)[4096] = rs_pre->pre_qcoeff;
            tran_low_t (*saved_dqcoeff)[4096] = rs_pre->pre_dqcoeff;
            uint16_t saved_eob[3] = {0,0,0};
            uint8_t saved_ent[3] = {0,0,0};
            TX_SIZE plane_tx[3] = {0,0,0};
            TX_TYPE plane_tx_type[3] = {DCT_DCT,DCT_DCT,DCT_DCT};
            int block_skip = 1;
            const TX_SIZE luma_tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
            MACROBLOCKD *xd_intra_pre = is_inter ? NULL : cc_setup_if_xd(ccAv1, block_x+i1, block_y+j1, bsize, luma_tx_size);
            if (!is_inter && !rent) {
                const TX_SIZE uv_tx_sz = max_txsize_rect_lookup[ss_size_lookup[bsize][1][1]];
                const int q_i = ccAv1->enc_quant_dequant_params.dequants.y_dequant_QTX[mbmi->current_qindex][0];
                const int64_t rdmult_i = (int64_t)(0.06 * (double)q_i * (double)q_i * (3.2 + 0.0015 * (double)q_i));
                chosen_intra_tx = cc_inter_intra_select_tx_type(ccAv1, &block_std_refs, block_x+i1, block_y+j1,
                                                                block_size, bsize, luma_tx_size, uv_tx_sz,
                                                                mbmi_mode, mbmi_uv_mode, ref_mv_idx, rdmult_i,
                                                                cc_if_intra_tx_type(mbmi, 0, luma_tx_size));
            }
            if (ccAv1->encoding_stage == 0) {
                CCRdoScratch *rrs = (CCRdoScratch *)ccAv1->rdo_scratch;
                CCInterReplayEntry *rc = rrs->replay_cache ? rrs->replay_cache : cc_get_replay_cache(ccAv1);
                if (rc) {
                    CCInterReplayEntry ent;
                    ent.valid = 1;
                    ent.block_x = block_x + i1; ent.block_y = block_y + j1; ent.block_size = block_size;
                    ent.is_inter = is_inter;
                    ent.mv_row = mv.row; ent.mv_col = mv.col; ent.ref_mv_idx = ref_mv_idx;
                    ent.mode = mbmi_mode; ent.uv_mode = mbmi_uv_mode;
                    ent.chosen_force_skip = chosen_force_skip;
                    ent.chosen_tx_type = chosen_tx_type; ent.chosen_intra_tx = chosen_intra_tx;
                    ent.chosen_filter = chosen_filter; ent.chosen_ref_frame = chosen_ref_frame;
                    ent.mode_ctx = block_std_refs.mode_ctx;
                    ent.refmv_count = ccAv1->refmv_count;
                    memcpy(ent.ref_mv_stack, ccAv1->ref_mv_stack, sizeof(ent.ref_mv_stack));
                    memcpy(ent.ref_mv_weight, ccAv1->ref_mv_weight, sizeof(ent.ref_mv_weight));
                    const int cneed = rrs->replay_cache_cap;
                    for (int j = 0; j < (txhpx >> 2); ++j)
                        for (int i = 0; i < (txwpx >> 2); ++i) {
                            int ci = (((block_y + j1) >> 2) + j) * ccAv1->mi_grid_base_stride + ((block_x + i1) >> 2) + i;
                            if (ci >= 0 && ci < cneed) rc[ci] = ent;
                        }
                }
            }

            for (int plane = 0; plane < n_pl_iter; ++plane)
            {
                int pixel_offset = ccAv1->pccAv1_SB->pixel_offset[plane];
                int block_y_pixel = ((block_y+j1)>>(plane>0));
                int block_x_pixel = ((block_x+i1)>>(plane>0));
                unsigned char *pYUV = ccAv1->pRecon_frame->frame[plane];
                unsigned char *pblock = pYUV+block_y_pixel*ccAv1->pRecon_frame->stride[plane]+block_x_pixel;
                dst_stride = ref_stride = ccAv1->pRecon_frame->stride[plane];

                TX_SIZE this_tx = luma_tx_size;
                if (plane>0) this_tx = max_txsize_rect_lookup[ss_size_lookup[bsize][plane>0][plane>0]];
                plane_tx[plane] = this_tx;

                if (is_inter)
                {
                    uint8_t *src;
                    int src_stride;
                    SubpelParams subpel_params;
                    InterPredParams inter_pred_params;
                    struct buf_2d pre_buf;
                    struct scale_factors sf={16384,16384,1024,1024};
                    int_interpfilters interp_filters = av1_broadcast_interp_filter((InterpFilter)chosen_filter);

                    ccAv1_frame_s *ref_img = cc_ref_img_for(ccAv1, chosen_ref_frame);
                    pre_buf.width = ref_img->width[plane];
                    pre_buf.height = ref_img->height[plane];
                    pre_buf.stride = ref_img->stride[plane];
                    pre_buf.buf = ref_img->frame[plane];
                    pre_buf.buf0 = ref_img->frame[plane];

                    const int iw = tx_size_wide[this_tx], ih = tx_size_high[this_tx];
                    if (iw == (txwpx >> (plane > 0)) && ih == (txhpx >> (plane > 0))) {
                        const uint8_t *cp = cc_get_plane_pred_cached(ccAv1, ref_img, block_x + i1, block_y + j1,
                                                                    iw, ih, mbmi->mv[0].as_mv, chosen_filter, plane);
                        for (int rr = 0; rr < ih; ++rr) memcpy(pblock + rr * dst_stride, cp + rr * iw, (size_t)iw);
                    } else {
                        av1_init_inter_params(&inter_pred_params, txhpx>>(plane>0), txwpx>>(plane>0), block_y_pixel, block_x_pixel,
                                              (plane>0), (plane>0), 8, 0, 0, &sf, &pre_buf, interp_filters);
                        inter_pred_params.conv_params = get_conv_params_no_round(0, plane, pre_buf.buf0, MAX_SB_SIZE, 0, 8);
                        enc_calc_subpel_params(&mbmi->mv[0].as_mv, &inter_pred_params, &src, &subpel_params, &src_stride);
                        av1_make_inter_predictor(src, src_stride, pblock, dst_stride, &inter_pred_params, &subpel_params);
                    }
                }
                else
                {
                    const PREDICTION_MODE pred_mode = (plane == 0) ? mbmi_mode : get_uv_mode(mbmi_uv_mode);
                    av1_predict_intra_block(xd_intra_pre, ccAv1->seq_params.sb_size,
                                            ccAv1->seq_params.enable_intra_edge_filter,
                                            xd_intra_pre->plane[plane].width, xd_intra_pre->plane[plane].height,
                                            this_tx, pred_mode, 0, 0, FILTER_INTRA_MODES,
                                            pblock, dst_stride, pblock, dst_stride, 0, 0, plane);
                }

                int16_t src_diff[4096], diff_stride=64;
                const BitDepthInfo bd_info={8,0};
                int tx1d_height = txhpx>>(plane>0);
                int tx1d_width = txwpx>>(plane>0);
                unsigned char *src = ccAv1->pCur_frame->frame[plane]+block_y_pixel*ccAv1->pCur_frame->stride[plane]+block_x_pixel;
                int src_stride = ccAv1->pCur_frame->stride[plane];
                av1_subtract_block(bd_info, tx1d_height, tx1d_width, src_diff, diff_stride, src, src_stride, pblock, dst_stride);

                tran_low_t tmp_coeff[4096];
                TxfmParam txfm_param;
                QUANT_PARAM quant_param;
                TX_TYPE this_tx_type = is_inter ? chosen_tx_type : ((plane == 0) ? chosen_intra_tx : cc_if_intra_tx_type(mbmi, plane, this_tx));
                if (is_inter && plane > 0 && ccAv1->fast_mode) {
                    const TX_TYPE luma_sig_tt = (saved_eob[0] && get_ext_tx_types(luma_tx_size, 1, ccAv1->features.reduced_tx_set_used) > 1) ? chosen_tx_type : DCT_DCT;
                    this_tx_type = cc_inter_uv_tx_type(this_tx, luma_sig_tt, ccAv1->features.reduced_tx_set_used);
                }
                txfm_param.tx_type = this_tx_type;
                txfm_param.tx_size = this_tx;
                txfm_param.lossless = 0;
                txfm_param.tx_set_type = av1_get_ext_tx_set_type(this_tx, is_inter, false);
                txfm_param.bd = 8;
                txfm_param.is_hbd = 0;
                av1_setup_quant(this_tx, 0, 1, 0, &quant_param);
                av1_fwd_txfm(src_diff, tmp_coeff, diff_stride, &txfm_param);

                const SCAN_ORDER *const scan_order = get_scan(this_tx, this_tx_type);
                const int n_coeffs = av1_get_max_eob(this_tx);
                struct macroblock_plane p[3];
                cc_set_q_index(&(ccAv1->enc_quant_dequant_params), mbmi->current_qindex, p);
                uint16_t eob_v = 0;
                quant_func_list[quant_param.xform_quant_idx](tmp_coeff, n_coeffs, p, saved_qcoeff[plane], saved_dqcoeff[plane], &eob_v, scan_order, &quant_param);
                saved_eob[plane] = eob_v;
                plane_tx_type[plane] = (plane == 0 && eob_v == 0) ? DCT_DCT : this_tx_type;
                if (eob_v != 0) block_skip = 0;

                TXB_CTX txb_ctx;
                BLOCK_SIZE plane_bsize = get_plane_block_size(bsize, plane>0, plane>0);
                get_txb_ctx(plane_bsize, this_tx, plane,
                            ccAv1->above_contexts.entropy[plane][0]+(block_x>>(2+(plane>0))),
                            &(ccAv1->left_entropy_context[plane][(block_y>>(2+(plane>0)))%(16>>(plane>0))]) , &txb_ctx);
                saved_ent[plane] = (txb_ctx.txb_skip_ctx | txb_ctx.dc_sign_ctx << DC_SIGN_CTX_SHIFT);
            }

            if (chosen_force_skip && is_inter) {
                block_skip = 1;
                for (int plane = 0; plane < n_pl_iter; ++plane) saved_eob[plane] = 0;
            }
            skip_txfm = (int8_t)block_skip;
            for(int j=0;j<txhpx>>2;j++)
                for(int i=0;i<txwpx>>2;i++)
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->skip_txfm = (uint8_t)block_skip;
            mbmi->skip_txfm = (int8_t)block_skip;

            cc_write_block_header_common(ccAv1, &block_std_refs, block_x, block_y, block_size,
                                         is_inter, block_std_refs.mode_ctx, block_skip);
            cc_update_txfm_context(ccAv1,block_x,block_y);

            for (int plane = 0; plane < n_pl_iter; ++plane)
            {
                int pixel_offset = ccAv1->pccAv1_SB->pixel_offset[plane];
                int block_y_pixel = ((block_y+j1)>>(plane>0));
                int block_x_pixel = ((block_x+i1)>>(plane>0));
                unsigned char *pYUV = ccAv1->pRecon_frame->frame[plane];
                unsigned char *pblock = pYUV+block_y_pixel*ccAv1->pRecon_frame->stride[plane]+block_x_pixel;
                dst_stride = ccAv1->pRecon_frame->stride[plane];
                TX_SIZE this_tx = plane_tx[plane];
                tran_low_t *const coeff = ccAv1->coeff_buffer_base[sbcounter].tcoeff[plane] + pixel_offset;

                TX_TYPE this_tx_type = plane_tx_type[plane];
                if (!block_skip && saved_eob[plane] != 0) {
                    TxfmParam itxfm_param;
                    itxfm_param.tx_type = this_tx_type;
                    itxfm_param.tx_size = this_tx;
                    itxfm_param.eob = saved_eob[plane];
                    itxfm_param.lossless = 0;
                    itxfm_param.bd = 8;
                    itxfm_param.is_hbd = 0;
                    itxfm_param.tx_set_type = av1_get_ext_tx_set_type(itxfm_param.tx_size, is_inter, false);
                    av1_inv_txfm_add(saved_dqcoeff[plane], pblock, dst_stride, &itxfm_param);
                }

                memcpy(coeff, saved_qcoeff[plane], sizeof(tran_low_t) * tx_size_wide[this_tx] * tx_size_high[this_tx]);
                uint16_t *const eob_ptr = ccAv1->coeff_buffer_base[sbcounter].eobs[plane] + (int)(pixel_offset/16);
                *eob_ptr = saved_eob[plane];
                ccAv1->coeff_buffer_base[sbcounter].entropy_ctx[plane][(int)(pixel_offset/16)] = saved_ent[plane];

                if (!block_skip) {
                    cc_write_coeffs_txb(ccAv1, block_y+j1, block_x+i1, plane, 0, this_tx, this_tx_type);
                }

                const SCAN_ORDER *const scan_order = get_scan(this_tx, this_tx_type);
                uint8_t cul_level = block_skip ? 0 : av1_get_txb_entropy_context(saved_qcoeff[plane], scan_order, saved_eob[plane]);
                memset(ccAv1->above_contexts.entropy[plane][0]+(block_x>>(2+(plane>0))),cul_level,tx_size_wide_unit[this_tx]);
                memset(&(ccAv1->left_entropy_context[plane][(block_y>>(2+(plane>0)))%(16>>(plane>0))]),cul_level,tx_size_high_unit[this_tx]);
            }
//            pixel_offset+=txwpx*txhpx;
        }
    }
    return err;
}
