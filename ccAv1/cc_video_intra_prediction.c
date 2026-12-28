//
//  cc_video_intra_prediction.h
//  aom
//
//  Created by wang kai on 2022/12/23.
//

#ifndef cc_video_intra_prediction_h
#define cc_video_intra_prediction_h

#include <stdio.h>
#include "av1/common/enums.h"
#include "av1/common/common_data.h"
#include "av1/common/reconintra.h"
#include "av1/common/av1_common_int.h"
#include "av1/encoder/encodemb.h"
#include "av1/encoder/encodetxb.h"
#include "cc_video_enc.h"
#include "cc_write_bitstream.h"

#if DUMP_DATA
extern FILE *dumpData;
#endif
#if (DEBUG_MODE==2)
extern FILE *debugData;
extern FILE *debugData_colormap;
#endif

const BLOCK_SIZE ss_size_lookup[BLOCK_SIZES_ALL][2][2] = {
  //  ss_x == 0      ss_x == 0          ss_x == 1      ss_x == 1
  //  ss_y == 0      ss_y == 1          ss_y == 0      ss_y == 1
  { { BLOCK_4X4,     BLOCK_4X4 },     { BLOCK_4X4,     BLOCK_4X4 } },
  { { BLOCK_4X8,     BLOCK_4X4 },     { BLOCK_INVALID, BLOCK_4X4 } },
  { { BLOCK_8X4,     BLOCK_INVALID }, { BLOCK_4X4,     BLOCK_4X4 } },
  { { BLOCK_8X8,     BLOCK_8X4 },     { BLOCK_4X8,     BLOCK_4X4 } },
  { { BLOCK_8X16,    BLOCK_8X8 },     { BLOCK_INVALID, BLOCK_4X8 } },
  { { BLOCK_16X8,    BLOCK_INVALID }, { BLOCK_8X8,     BLOCK_8X4 } },
  { { BLOCK_16X16,   BLOCK_16X8 },    { BLOCK_8X16,    BLOCK_8X8 } },
  { { BLOCK_16X32,   BLOCK_16X16 },   { BLOCK_INVALID, BLOCK_8X16 } },
  { { BLOCK_32X16,   BLOCK_INVALID }, { BLOCK_16X16,   BLOCK_16X8 } },
  { { BLOCK_32X32,   BLOCK_32X16 },   { BLOCK_16X32,   BLOCK_16X16 } },
  { { BLOCK_32X64,   BLOCK_32X32 },   { BLOCK_INVALID, BLOCK_16X32 } },
  { { BLOCK_64X32,   BLOCK_INVALID }, { BLOCK_32X32,   BLOCK_32X16 } },
  { { BLOCK_64X64,   BLOCK_64X32 },   { BLOCK_32X64,   BLOCK_32X32 } },
  { { BLOCK_64X128,  BLOCK_64X64 },   { BLOCK_INVALID, BLOCK_32X64 } },
  { { BLOCK_128X64,  BLOCK_INVALID }, { BLOCK_64X64,   BLOCK_64X32 } },
  { { BLOCK_128X128, BLOCK_128X64 },  { BLOCK_64X128,  BLOCK_64X64 } },
  { { BLOCK_4X16,    BLOCK_4X8 },     { BLOCK_INVALID, BLOCK_4X8 } },
  { { BLOCK_16X4,    BLOCK_INVALID }, { BLOCK_8X4,     BLOCK_8X4 } },
  { { BLOCK_8X32,    BLOCK_8X16 },    { BLOCK_INVALID, BLOCK_4X16 } },
  { { BLOCK_32X8,    BLOCK_INVALID }, { BLOCK_16X8,    BLOCK_16X4 } },
  { { BLOCK_16X64,   BLOCK_16X32 },   { BLOCK_INVALID, BLOCK_8X32 } },
  { { BLOCK_64X16,   BLOCK_INVALID }, { BLOCK_32X16,   BLOCK_32X8 } }
};

extern void build_intra_predictors(
    const uint8_t *ref, int ref_stride, uint8_t *dst, int dst_stride,
    PREDICTION_MODE mode, int p_angle, FILTER_INTRA_MODE filter_intra_mode,
    TX_SIZE tx_size, int disable_edge_filter, int n_top_px, int n_topright_px,
    int n_left_px, int n_bottomleft_px, int intra_edge_filter_type);

extern void av1_fwd_txfm(const int16_t *src_diff, tran_low_t *coeff, int diff_stride,
                         TxfmParam *txfm_param);

AV1_QUANT_FACADE quant_func_list[AV1_XFORM_QUANT_TYPES] = {
    av1_quantize_fp_facade, av1_quantize_b_facade, av1_quantize_dc_facade, NULL
  };
extern uint8_t av1_get_txb_entropy_context(const tran_low_t *qcoeff,
                                           const SCAN_ORDER *scan_order, int eob);

extern  int av1_fast_palette_color_index_context(
                                                 const uint8_t *color_map, int stride, int r, int c, int *color_idx) ;

extern void pack_map_tokens(aom_writer *w, const TokenExtra **tp,
                            int n, int num, MapCdf map_pb_cdf);

extern void av1_count_colors(const uint8_t *src, int stride, int rows, int cols,
                             int *val_count, int *num_colors);

void cc_set_q_index(const EncQuantDequantParams *enc_quant_dequant_params,
                     int qindex, struct macroblock_plane *plane) {
  const QUANTS *const quants = &enc_quant_dequant_params->quants;
  const Dequants *const dequants = &enc_quant_dequant_params->dequants;
//  x->qindex = qindex;
//  x->seg_skip_block =
//      0;  // TODO(angiebird): Find a proper place to init this variable.

  // Y
  plane[0].quant_QTX = quants->y_quant[qindex];
  plane[0].quant_fp_QTX = quants->y_quant_fp[qindex];
  plane[0].round_fp_QTX = quants->y_round_fp[qindex];
  plane[0].quant_shift_QTX = quants->y_quant_shift[qindex];
  plane[0].zbin_QTX = quants->y_zbin[qindex];
  plane[0].round_QTX = quants->y_round[qindex];
  plane[0].dequant_QTX = dequants->y_dequant_QTX[qindex];

  // U
  plane[1].quant_QTX = quants->u_quant[qindex];
  plane[1].quant_fp_QTX = quants->u_quant_fp[qindex];
  plane[1].round_fp_QTX = quants->u_round_fp[qindex];
  plane[1].quant_shift_QTX = quants->u_quant_shift[qindex];
  plane[1].zbin_QTX = quants->u_zbin[qindex];
  plane[1].round_QTX = quants->u_round[qindex];
  plane[1].dequant_QTX = dequants->u_dequant_QTX[qindex];

  // V
  plane[2].quant_QTX = quants->v_quant[qindex];
  plane[2].quant_fp_QTX = quants->v_quant_fp[qindex];
  plane[2].round_fp_QTX = quants->v_round_fp[qindex];
  plane[2].quant_shift_QTX = quants->v_quant_shift[qindex];
  plane[2].zbin_QTX = quants->v_zbin[qindex];
  plane[2].round_QTX = quants->v_round[qindex];
  plane[2].dequant_QTX = dequants->v_dequant_QTX[qindex];
}

int intra_palette_prediction(
    ccAv1_s *ccAv1,
    int block_x,
    int block_y,
    int block_size,
    int plane,
    unsigned char *dst,
    int dst_stride)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];

  int r, c;
  const uint8_t *const map = ccAv1->color_index_map[plane>0];
  const uint16_t *const palette =
      mbmi->palette_mode_info.palette_colors + plane * PALETTE_MAX_SIZE;
  
    for (r = 0; r < block_size; ++r) {
      for (c = 0; c < block_size; ++c) {
        dst[r * dst_stride + c] =
            (uint8_t)palette[map[(r ) * block_size + c ]];
      }
    }
  
  return 0;
}
int cc_palette_tokenize_map(ccAv1_s *ccAv1,int block_x,int block_y,int block_size, int plane)
{
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];

    int allow_update_cdf = 0;
  const uint8_t *const color_map = ccAv1->color_index_map[plane];
  MapCdf map_cdf = plane ? ccAv1->tile_ctx->palette_uv_color_index_cdf
    : ccAv1->tile_ctx->palette_y_color_index_cdf;
//  ColorCost color_cost = param->color_cost;
  const int plane_block_width = block_size;
  const int rows = block_size;
  const int cols = block_size;
  const int n = mbmi->palette_mode_info.palette_size[plane>0];
  const int palette_size_idx = n - PALETTE_MIN_SIZE;
  int this_rate = 0;
    TokenExtra *t = ccAv1->color_token[plane];

    (*t).token = color_map[0];
    (*t).color_ctx = -1;
    ++(t);

  for (int k = 1; k < rows + cols - 1; ++k) {
    for (int j = AOMMIN(k, cols - 1); j >= AOMMAX(0, k - rows + 1); --j) {
      int i = k - j;
      int color_new_idx;
      const int color_ctx = av1_fast_palette_color_index_context(
          color_map, plane_block_width, i, j, &color_new_idx);
      assert(color_new_idx >= 0 && color_new_idx < n);
//      if (calc_rate) {
//        this_rate += color_cost[palette_size_idx][color_ctx][color_new_idx];
//      } else
      {
        (*t).token = color_new_idx;
        (*t).color_ctx = color_ctx;
        ++(t);
        if (allow_update_cdf)
          update_cdf(map_cdf[palette_size_idx][color_ctx], color_new_idx, n);

      }
    }
  }
//  if (calc_rate) return this_rate;
  return 0;
}
void read_intra_encode_info(
    ccAv1_s *ccAv1,
    int block_size,
    PREDICTION_MODE *mbmi_mode,
    UV_PREDICTION_MODE *mbmi_uv_mode,
    PALETTE_MODE_INFO *palette_mode_info_t,
    FILE *fp,
    FILE *fp_colormap)
{
    fread(mbmi_mode,1,1,fp);
    fread(mbmi_uv_mode,1,1,fp);
    for(int i=0;i<2;i++){
        fread(&palette_mode_info_t->palette_size[i],1,sizeof(uint8_t),fp);
    }
    for(int j=0;j<PALETTE_MAX_SIZE*3;j++)
    {
        fread(&palette_mode_info_t->palette_colors[j],1,sizeof(uint16_t),fp);
    }
    for(int i=0;i<2;i++){
        if(palette_mode_info_t->palette_size[i]>0)
        {
            for(int k=0;k<(block_size>>(i>0))*(block_size>>(i>0));k++)
                fread(&ccAv1->color_index_map[i][k],1,sizeof(uint8_t),fp_colormap);
        }
    }
    
}
void cc_fill_centroids(unsigned char *pblock, int src_stride, int block_size,int16_t * centroids,int16_t *cent_num)
{
    
    for (int r = 0; r < block_size; ++r) {
      for (int c = 0; c < block_size; ++c) {
          int n;
          for (n=0;n<*cent_num;n++)
          {
              if(centroids[n]==pblock[r * src_stride + c])
                  break;
          }
          if(n==(*cent_num))
          {
              centroids[n] =pblock[r * src_stride + c];
              (*cent_num)++;
              for(int j=(*cent_num)-2;j>=0;j--)
              {
                  if(centroids[j]>centroids[j+1])
                  {
                      int t = centroids[j];
                      centroids[j] = centroids[j+1];
                      centroids[j+1] = t;
                  }
              }
          }
      }
    }
}
void cc_map_palette(unsigned char *pblock, int src_stride, int block_size,int16_t * centroids,int16_t *cent_num,uint8_t *color_index_map)
{
    for (int r = 0; r < block_size; ++r) {
      for (int c = 0; c < block_size; ++c) {
          uint8_t pixel = pblock[r * src_stride + c];
          for(int i=0;i<*cent_num;i++)
          {
              if(centroids[i]==pixel)
              {
                  color_index_map[r*block_size+c]=i;
                  break;
              }
          }
      }
    }
}
void cc_make_palette_v(uint8_t *pblock,int src_stride,int block_size,int num ,uint8_t *color_index_map,uint16_t *palette_v)
{
    int color_sum[PALETTE_MAX_SIZE]={0},color_num[PALETTE_MAX_SIZE]={0};
    
    for (int r = 0; r < block_size; ++r) {
      for (int c = 0; c < block_size; ++c) {
          uint8_t pixel = pblock[r * src_stride + c];
          uint8_t idx = color_index_map[r * block_size + c];
          color_sum[idx]+=pixel;
          color_num[idx]++;
      }
    }
    for(int i=0;i<num;i++)
        palette_v[i]=(int)(color_sum[i]/color_num[i]);
}
int findIntraPredictMode(
    ccAv1_s *ccAv1,
    int block_x,
    int block_y,
    int block_size,
    PREDICTION_MODE *pmbmi_mode,
    UV_PREDICTION_MODE *pmbmi_uv_mode,
    PALETTE_MODE_INFO *palette_mode_info_t)
{
    for(int plane=0;plane<2;plane++)
    {
        int block_y_pixel =((block_y)>>(plane>0));
        int block_x_pixel =((block_x)>>(plane>0));
        unsigned char *pYUV =ccAv1->pCur_frame->frame[plane];
        unsigned char *pblock =pYUV+block_y_pixel*ccAv1->pCur_frame->stride[plane]+block_x_pixel;
        int  src_stride=ccAv1->pRecon_frame->stride[plane];

        int colors;
        int count_buf[1 << 12];
        av1_count_colors(pblock, src_stride, (block_size>>(plane>0)), (block_size>>(plane>0)), count_buf, &colors);
        
        if((colors>8)||(colors<2))
            continue;
//        if((plane==1)&&(colors>4)&&(block_size==8))
//            continue;
        int16_t centroids[PALETTE_MAX_SIZE]={0},cent_num=0;
        cc_fill_centroids(pblock, src_stride, (block_size>>(plane>0)),centroids,&cent_num);

        palette_mode_info_t->palette_size[plane>0]=cent_num;
        for(int i=0;i<cent_num;i++)
            palette_mode_info_t->palette_colors[i+plane*PALETTE_MAX_SIZE]=centroids[i];
        
        cc_map_palette(pblock, src_stride, (block_size>>(plane>0)),centroids,&cent_num,ccAv1->color_index_map[plane>0]);
        
    }
    if(palette_mode_info_t->palette_size[1]>0)
    {
        int plane=2;
        int block_y_pixel =((block_y)>>(plane>0));
        int block_x_pixel =((block_x)>>(plane>0));
        unsigned char *pYUV =ccAv1->pCur_frame->frame[plane];
        unsigned char *pblock =pYUV+block_y_pixel*ccAv1->pCur_frame->stride[plane]+block_x_pixel;
        int  src_stride=ccAv1->pRecon_frame->stride[plane];

        cc_make_palette_v(pblock,src_stride,(block_size>>(plane>0)),palette_mode_info_t->palette_size[1],ccAv1->color_index_map[plane>0],&(palette_mode_info_t->palette_colors[plane*PALETTE_MAX_SIZE]));
        
    }
    return 1;
}
typedef struct {
    int mode;
    int angle;
    uint64_t ssd;
} CCIntraCand;

static uint64_t cc_intra_pred_ssd(const uint8_t *src, int src_stride,
                                  const uint8_t *pred, int pred_stride,
                                  int w, int h) {
    uint64_t ssd = 0;
    for (int r = 0; r < h; ++r) {
        for (int c = 0; c < w; ++c) {
            const int d = (int)src[r * src_stride + c] - (int)pred[r * pred_stride + c];
            ssd += (uint64_t)(d * d);
        }
    }
    return ssd;
}

static TX_TYPE cc_intra_plane_tx_type(const MB_MODE_INFO *mbmi, int plane,
                                      TX_SIZE tx_size, bool reduced_tx_set) {
    if (txsize_sqr_up_map[tx_size] > TX_32X32) return DCT_DCT;
    PLANE_TYPE plane_type = (plane == 0) ? PLANE_TYPE_Y : PLANE_TYPE_UV;
    TX_TYPE tx_type = intra_mode_to_tx_type(mbmi, plane_type);
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(tx_size, 0, reduced_tx_set);
    if (!av1_ext_tx_used[tx_set_type][tx_type]) tx_type = DCT_DCT;
    return tx_type;
}

static void cc_intra_set_block_mi(ccAv1_s *ccAv1, int blk_x, int blk_y,
                                  int bw, int bh, BLOCK_SIZE bsize,
                                  TX_SIZE tx_size, int y_mode, int y_angle,
                                  int uv_mode, int uv_angle, int skip) {
    const int p4x4 = (blk_x >> 2) + (blk_y >> 2) * ccAv1->mi_grid_base_stride;
    for (int j = 0; j < bh; ++j) {
        for (int i = 0; i < bw; ++i) {
            MB_MODE_INFO *m = ccAv1->mi_grid_base[p4x4 + i + j * ccAv1->mi_grid_base_stride];
            m->mode = (PREDICTION_MODE)y_mode;
            m->uv_mode = (UV_PREDICTION_MODE)uv_mode;
            m->angle_delta[PLANE_TYPE_Y] = (int8_t)y_angle;
            m->angle_delta[PLANE_TYPE_UV] = (int8_t)uv_angle;
            m->bsize = bsize;
            m->partition = PARTITION_NONE;
            m->tx_size = tx_size;
            m->ref_frame[0] = INTRA_FRAME;
            m->ref_frame[1] = NONE_FRAME;
            m->skip_txfm = (int8_t)skip;
            m->filter_intra_mode_info.use_filter_intra = 0;
            m->filter_intra_mode_info.filter_intra_mode = FILTER_INTRA_MODES;
            m->palette_mode_info.palette_size[0] = 0;
            m->palette_mode_info.palette_size[1] = 0;
        }
    }
}

static int cc_write_intra_block_syntax(ccAv1_s *ccAv1, int block_x, int block_y,
                                       int block_size) {
    cc_write_skip(ccAv1, block_x, block_y);
    cc_write_delta_q_params(ccAv1, block_x, block_y);
    cc_write_intra_prediction_modes(ccAv1, block_x, block_y, block_size);
    const int p4x4 = (block_x >> 2) + (block_y >> 2) * ccAv1->mi_grid_base_stride;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];
    if ((mbmi->mode == DC_PRED) && ccAv1->seq_params.enable_filter_intra)
        cc_write_filter_intra_mode_info(ccAv1, block_x, block_y, block_size);
    cc_write_selected_tx_size(ccAv1, block_x, block_y, block_size);
    return 0;
}

static int64_t cc_intra_eval_rdo_candidate_ex(
    ccAv1_s *ccAv1, MACROBLOCKD *xd, int block_x, int block_y,
    int blk_x, int blk_y, int block_size, BLOCK_SIZE bsize,
    TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
    int y_mode, int y_angle, int uv_mode, int uv_angle,
    int64_t rdmult, int luma_tx_override) {
    const bool reduced_tx_set = ccAv1->features.reduced_tx_set_used;
    const BLOCK_SIZE sb_size = ccAv1->seq_params.sb_size;
    const int enable_edge_filter = ccAv1->seq_params.enable_intra_edge_filter;
    const int sbcounter = ccAv1->pccAv1_SB->sb_y * ccAv1->SB_width + ccAv1->pccAv1_SB->sb_x;
    const int bw = tx_size_wide[luma_tx_size] >> 2;
    const int bh = tx_size_high[luma_tx_size] >> 2;

    cc_intra_set_block_mi(ccAv1, blk_x, blk_y, bw, bh, bsize, luma_tx_size,
                          y_mode, y_angle, uv_mode, uv_angle, 1);
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[(blk_x >> 2) + (blk_y >> 2) * ccAv1->mi_grid_base_stride];

    uint8_t pred_plane[3][64 * 64];
    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    tran_low_t (*qcoeff)[4096] = rs->qcoeff;
    tran_low_t (*dqcoeff)[4096] = rs->dqcoeff;
    uint16_t eob[3] = {0, 0, 0};
    uint8_t ent[3] = {0, 0, 0};
    TX_TYPE plane_tx_type[3] = {DCT_DCT, DCT_DCT, DCT_DCT};
    TX_SIZE plane_tx[3] = {luma_tx_size, uv_tx_size, uv_tx_size};
    int skip = 1;
    uint64_t dist = 0;

    for (int plane = 0; plane < 3; ++plane) {
        const int stride = ccAv1->pRecon_frame->stride[plane];
        const uint8_t *ref = ccAv1->pRecon_frame->frame[plane] +
                             ((blk_y >> (plane > 0)) * stride) + (blk_x >> (plane > 0));
        const uint8_t *src = ccAv1->pCur_frame->frame[plane] +
                             ((blk_y >> (plane > 0)) * ccAv1->pCur_frame->stride[plane]) +
                             (blk_x >> (plane > 0));
        TX_SIZE this_tx = plane_tx[plane];
        TX_TYPE this_tx_type = (plane == 0 && luma_tx_override >= 0) ? (TX_TYPE)luma_tx_override : cc_intra_plane_tx_type(mbmi, plane, this_tx, reduced_tx_set);
        plane_tx_type[plane] = this_tx_type;
        const int w = tx_size_wide[this_tx];
        const int h = tx_size_high[this_tx];

        av1_predict_intra_block(xd, sb_size, enable_edge_filter,
                                xd->plane[plane].width, xd->plane[plane].height,
                                this_tx, (plane == 0) ? (PREDICTION_MODE)y_mode : get_uv_mode((UV_PREDICTION_MODE)uv_mode),
                                ((plane == 0) ? y_angle : uv_angle) * ANGLE_STEP,
                                0, FILTER_INTRA_MODES,
                                ref, stride, pred_plane[plane], w, 0, 0, plane);

        int16_t src_diff[4096];
        av1_subtract_block((BitDepthInfo){8, 0}, h, w, src_diff, 64, src,
                           ccAv1->pCur_frame->stride[plane], pred_plane[plane], w);

        tran_low_t tmp_coeff[4096];
        TxfmParam txfm_param = {0};
        QUANT_PARAM quant_param;
        txfm_param.tx_type = this_tx_type;
        txfm_param.tx_size = this_tx;
        txfm_param.lossless = 0;
        txfm_param.tx_set_type = av1_get_ext_tx_set_type(this_tx, 0, reduced_tx_set);
        txfm_param.bd = 8;
        txfm_param.is_hbd = 0;
        av1_setup_quant(this_tx, 0, 1, 0, &quant_param);
        av1_fwd_txfm(src_diff, tmp_coeff, 64, &txfm_param);

        struct macroblock_plane p[3];
        cc_set_q_index(&(ccAv1->enc_quant_dequant_params), mbmi->current_qindex, p);
        quant_func_list[quant_param.xform_quant_idx](tmp_coeff, av1_get_max_eob(this_tx), p,
                                                    qcoeff[plane], dqcoeff[plane],
                                                    &eob[plane], get_scan(this_tx, this_tx_type),
                                                    &quant_param);
        if (eob[plane] != 0) skip = 0;

        uint8_t recon_tmp[64 * 64];
        for (int r = 0; r < h; ++r)
            memcpy(&recon_tmp[r * w], &pred_plane[plane][r * w], w);
        if (eob[plane] != 0) {
            TxfmParam itxfm_param = {0};
            itxfm_param.tx_type = this_tx_type;
            itxfm_param.tx_size = this_tx;
            itxfm_param.eob = eob[plane];
            itxfm_param.lossless = 0;
            itxfm_param.bd = 8;
            itxfm_param.is_hbd = 0;
            itxfm_param.tx_set_type = av1_get_ext_tx_set_type(this_tx, 0, reduced_tx_set);
            av1_inv_txfm_add(dqcoeff[plane], recon_tmp, w, &itxfm_param);
        }
        dist += cc_intra_pred_ssd(src, ccAv1->pCur_frame->stride[plane], recon_tmp, w, w, h);

        BLOCK_SIZE plane_bsize = get_plane_block_size(bsize, plane > 0, plane > 0);
        TXB_CTX txb_ctx;
        get_txb_ctx(plane_bsize, this_tx, plane,
                    ccAv1->above_contexts.entropy[plane][0] + (block_x >> (2 + (plane > 0))),
                    &(ccAv1->left_entropy_context[plane][(block_y >> (2 + (plane > 0))) % (16 >> (plane > 0))]),
                    &txb_ctx);
        ent[plane] = (txb_ctx.txb_skip_ctx | txb_ctx.dc_sign_ctx << DC_SIGN_CTX_SHIFT);
    }

    cc_intra_set_block_mi(ccAv1, blk_x, blk_y, bw, bh, bsize, luma_tx_size,
                          y_mode, y_angle, uv_mode, uv_angle, skip);

    for (int plane = 0; plane < 3; ++plane) {
        const int pixel_offset = ccAv1->pccAv1_SB->pixel_offset[plane];
        tran_low_t *coeff = ccAv1->coeff_buffer_base[sbcounter].tcoeff[plane] + pixel_offset;
        memcpy(coeff, qcoeff[plane], sizeof(tran_low_t) * tx_size_wide[plane_tx[plane]] * tx_size_high[plane_tx[plane]]);
        ccAv1->coeff_buffer_base[sbcounter].eobs[plane][pixel_offset / 16] = eob[plane];
        ccAv1->coeff_buffer_base[sbcounter].entropy_ctx[plane][pixel_offset / 16] = ent[plane];
    }

    if (luma_tx_override >= 0 && eob[0] == 0) return INT64_MAX / 4;

    aom_writer test_w;
    memset(&test_w, 0, sizeof(test_w));
    aom_start_encode(&test_w, NULL);
    test_w.allow_update_cdf = 1;

    FRAME_CONTEXT *fc_backup = &rs->fc_backup;
    *fc_backup = *ccAv1->tile_ctx;
    aom_writer *real_w = ccAv1->w;
    ccAv1->w = &test_w;

    cc_write_intra_block_syntax(ccAv1, block_x, block_y, block_size);
    for (int plane = 0; plane < 3; ++plane) {
        if (!skip)
            cc_write_coeffs_txb(ccAv1, block_y, block_x, plane, 0, plane_tx[plane], plane_tx_type[plane]);
    }

    uint32_t encoded_bytes = 0;
    (void)od_ec_enc_done(&test_w.ec, &encoded_bytes);
    const int total_bits = od_ec_enc_tell(&test_w.ec);
    od_ec_enc_clear(&test_w.ec);
    ccAv1->w = real_w;
    *ccAv1->tile_ctx = *fc_backup;

    return (int64_t)total_bits * rdmult + (int64_t)dist * 128;
}

static int64_t cc_intra_eval_rdo_candidate(
    ccAv1_s *ccAv1, MACROBLOCKD *xd, int block_x, int block_y,
    int blk_x, int blk_y, int block_size, BLOCK_SIZE bsize,
    TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
    int y_mode, int y_angle, int uv_mode, int uv_angle,
    int64_t rdmult) {
    return cc_intra_eval_rdo_candidate_ex(ccAv1, xd, block_x, block_y, blk_x, blk_y, block_size, bsize,
                                          luma_tx_size, uv_tx_size, y_mode, y_angle, uv_mode, uv_angle,
                                          rdmult, -1);
}

static TX_TYPE cc_intra_select_luma_tx_type(ccAv1_s *ccAv1, MACROBLOCKD *xd, int block_x, int block_y,
                                            int blk_x, int blk_y, int block_size, BLOCK_SIZE bsize,
                                            TX_SIZE luma_tx_size, TX_SIZE uv_tx_size,
                                            int y_mode, int y_angle, int uv_mode, int uv_angle,
                                            int64_t rdmult, int64_t base_cost, TX_TYPE def_tx) {
    if (txsize_sqr_up_map[luma_tx_size] > TX_32X32) return def_tx;
    const bool reduced_tx_set = ccAv1->features.reduced_tx_set_used;
    const TxSetType tx_set_type = av1_get_ext_tx_set_type(luma_tx_size, 0, reduced_tx_set);
    const int w = tx_size_wide[luma_tx_size], h = tx_size_high[luma_tx_size];
    uint8_t pred[64 * 64];
    const int stride = ccAv1->pRecon_frame->stride[0];
    uint8_t *ref = ccAv1->pRecon_frame->frame[0] + (blk_y * stride) + blk_x;
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + (blk_y * ccAv1->pCur_frame->stride[0]) + blk_x;
    av1_predict_intra_block(xd, ccAv1->seq_params.sb_size, ccAv1->seq_params.enable_intra_edge_filter,
                            xd->plane[0].width, xd->plane[0].height,
                            luma_tx_size, (PREDICTION_MODE)y_mode, y_angle * ANGLE_STEP, 0, FILTER_INTRA_MODES,
                            ref, stride, pred, w, 0, 0, AOM_PLANE_Y);
    struct macroblock_plane qp[3];
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[(blk_x >> 2) + (blk_y >> 2) * ccAv1->mi_grid_base_stride];
    cc_set_q_index(&(ccAv1->enc_quant_dequant_params), mbmi->current_qindex, qp);

    double top_score[3];
    int top_t[3];
    for (int q = 0; q < 3; ++q) { top_score[q] = 1e30; top_t[q] = -1; }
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
        for (int r = 0; r < h; ++r) memcpy(&recon_tmp[r * w], &pred[r * w], w);
        TxfmParam itxfm_param = {0};
        itxfm_param.tx_type = (TX_TYPE)t;
        itxfm_param.tx_size = luma_tx_size;
        itxfm_param.eob = eob;
        itxfm_param.lossless = 0;
        itxfm_param.bd = 8;
        itxfm_param.is_hbd = 0;
        itxfm_param.tx_set_type = tx_set_type;
        av1_inv_txfm_add(dqcoeff, recon_tmp, w, &itxfm_param);
        uint64_t ssd = 0, nnz = 0;
        for (int r = 0; r < h; ++r)
            for (int c = 0; c < w; ++c) {
                int d = (int)src[r * ccAv1->pCur_frame->stride[0] + c] - (int)recon_tmp[r * w + c];
                ssd += (uint64_t)(d * d);
            }
        for (int k = 0; k < (int)av1_get_max_eob(luma_tx_size); ++k) if (qcoeff[k] != 0) nnz++;
        const double pre_score = (double)ssd * 128.0 + (double)rdmult * (double)nnz * 4.0;
        for (int pos = 0; pos < 3; ++pos) {
            if (pre_score < top_score[pos]) {
                for (int sh = 2; sh > pos; --sh) { top_score[sh] = top_score[sh - 1]; top_t[sh] = top_t[sh - 1]; }
                top_score[pos] = pre_score; top_t[pos] = t;
                break;
            }
        }
    }
    int64_t best_exact = base_cost;
    TX_TYPE best_t = def_tx;
    for (int q = 0; q < 3; ++q) {
        if (top_t[q] < 0) continue;
        int64_t cost = cc_intra_eval_rdo_candidate_ex(ccAv1, xd, block_x, block_y, blk_x, blk_y, block_size, bsize,
                                                      luma_tx_size, uv_tx_size, y_mode, y_angle, uv_mode, uv_angle,
                                                      rdmult, top_t[q]);
        if (cost < best_exact) { best_exact = cost; best_t = (TX_TYPE)top_t[q]; }
    }
    return best_t;
}

static int cc_intra_shortlist(const CCIntraCand *cands, int n, CCIntraCand *out,
                              int max_n, int force_mode) {
    uint8_t used[64] = {0};
    int out_n = 0;
    while (out_n < max_n && out_n < n) {
        int best = -1;
        for (int i = 0; i < n; ++i) {
            if (!used[i] && (best < 0 || cands[i].ssd < cands[best].ssd)) best = i;
        }
        if (best < 0) break;
        used[best] = 1;
        out[out_n++] = cands[best];
    }
    int has_force = 0;
    for (int i = 0; i < out_n; ++i)
        if (out[i].mode == force_mode && out[i].angle == 0) has_force = 1;
    if (!has_force && out_n < 8) {
        out[out_n].mode = force_mode;
        out[out_n].angle = 0;
        out[out_n].ssd = 0;
        out_n++;
    }
    return out_n;
}

int intra_prediction(
    int block_x,
    int block_y,
    int block_size,
    ccAv1_s *ccAv1
)
{
    int err = 0;
    int num_planes=3;
    int dst_stride;
    BLOCK_SIZE bsize =subsize_lookup[0][(int)(log2(block_size>>2))];
    TX_SIZE tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
    const int txwpx = tx_size_wide[tx_size];
    const int txhpx = tx_size_high[tx_size];
    int sbcounter =ccAv1->pccAv1_SB->sb_y*ccAv1->SB_width+ccAv1->pccAv1_SB->sb_x;
    const bool reduced_tx_set = ccAv1->features.reduced_tx_set_used;
    const BLOCK_SIZE sb_size = ccAv1->seq_params.sb_size;
    const int enable_edge_filter = ccAv1->seq_params.enable_intra_edge_filter;
    static const int search_angles[5] = {-3, -1, 0, 1, 3};

    for(int j1=0;j1<block_size;j1+=txhpx){
        for(int i1=0;i1<block_size;i1+=txwpx){

            const int blk_x = block_x + i1;
            const int blk_y = block_y + j1;
            int p4x4=(blk_x>>2)+(blk_y>>2)*ccAv1->mi_grid_base_stride;
            MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];

            MACROBLOCKD xd;
            memset(&xd, 0, sizeof(xd));
            const int mi_row = blk_y >> 2;
            const int mi_col = blk_x >> 2;
            const int bw = txwpx >> 2;
            const int bh = txhpx >> 2;
            xd.mi_stride = ccAv1->mi_grid_base_stride;
            xd.mi = &ccAv1->mi_grid_base[mi_row * xd.mi_stride + mi_col];
            xd.tile.mi_row_start = 0;
            xd.tile.mi_col_start = 0;
            xd.tile.mi_row_end = ccAv1->mi_height;
            xd.tile.mi_col_end = ccAv1->mi_width;
            for (int p = 0; p < 3; ++p) {
                xd.plane[p].subsampling_x = (p > 0);
                xd.plane[p].subsampling_y = (p > 0);
            }
            set_plane_n4(&xd, bw, bh, num_planes);
            set_mi_row_col(&xd, &xd.tile, mi_row, bh, mi_col, bw,
                           ccAv1->mi_height, ccAv1->mi_width);
            cc_intra_set_block_mi(ccAv1, blk_x, blk_y, bw, bh, bsize, tx_size,
                                  DC_PRED, 0, UV_DC_PRED, 0, 1);

            const TX_SIZE luma_tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
            const TX_SIZE uv_tx_size = av1_get_max_uv_txsize(bsize, 1, 1);
            const int y_w = tx_size_wide[luma_tx_size];
            const int y_h = tx_size_high[luma_tx_size];
            const int uv_w = tx_size_wide[uv_tx_size];
            const int uv_h = tx_size_high[uv_tx_size];

            uint8_t pred_y[64 * 64];
            const int recon_y_stride = ccAv1->pRecon_frame->stride[0];
            const int cur_y_stride = ccAv1->pCur_frame->stride[0];
            uint8_t *recon_y = ccAv1->pRecon_frame->frame[0] + blk_y * recon_y_stride + blk_x;
            const uint8_t *src_y = ccAv1->pCur_frame->frame[0] + blk_y * cur_y_stride + blk_x;

            CCIntraCand y_cands[64];
            int n_y_cands = 0;
            for (int m = 0; m < INTRA_MODES; ++m) {
                const int is_dir = av1_is_directional_mode((PREDICTION_MODE)m);
                const int n_ang = is_dir ? 5 : 1;
                for (int ai = 0; ai < n_ang; ++ai) {
                    const int ang = is_dir ? search_angles[ai] : 0;
                    av1_predict_intra_block(&xd, sb_size, enable_edge_filter,
                                            xd.plane[0].width, xd.plane[0].height,
                                            luma_tx_size, (PREDICTION_MODE)m, ang * ANGLE_STEP,
                                            0, FILTER_INTRA_MODES,
                                            recon_y, recon_y_stride,
                                            pred_y, y_w, 0, 0, AOM_PLANE_Y);
                    y_cands[n_y_cands].mode = m;
                    y_cands[n_y_cands].angle = ang;
                    y_cands[n_y_cands].ssd = cc_intra_pred_ssd(src_y, cur_y_stride, pred_y, y_w, y_w, y_h);
                    n_y_cands++;
                }
            }

            CCIntraCand uv_cands[64];
            int n_uv_cands = 0;
            for (int m = 0; m < 13; ++m) {
                const PREDICTION_MODE uv_y_mode = get_uv_mode((UV_PREDICTION_MODE)m);
                const int is_dir = av1_is_directional_mode(uv_y_mode);
                const int n_ang = is_dir ? 5 : 1;
                for (int ai = 0; ai < n_ang; ++ai) {
                    const int ang = is_dir ? search_angles[ai] : 0;
                    uint8_t pred_u[64 * 64], pred_v[64 * 64];
                    av1_predict_intra_block(&xd, sb_size, enable_edge_filter,
                                            xd.plane[1].width, xd.plane[1].height,
                                            uv_tx_size, uv_y_mode, ang * ANGLE_STEP,
                                            0, FILTER_INTRA_MODES,
                                            ccAv1->pRecon_frame->frame[1] + (blk_y >> 1) * ccAv1->pRecon_frame->stride[1] + (blk_x >> 1),
                                            ccAv1->pRecon_frame->stride[1],
                                            pred_u, uv_w, 0, 0, AOM_PLANE_U);
                    av1_predict_intra_block(&xd, sb_size, enable_edge_filter,
                                            xd.plane[2].width, xd.plane[2].height,
                                            uv_tx_size, uv_y_mode, ang * ANGLE_STEP,
                                            0, FILTER_INTRA_MODES,
                                            ccAv1->pRecon_frame->frame[2] + (blk_y >> 1) * ccAv1->pRecon_frame->stride[2] + (blk_x >> 1),
                                            ccAv1->pRecon_frame->stride[2],
                                            pred_v, uv_w, 0, 0, AOM_PLANE_V);
                    const uint8_t *src_u = ccAv1->pCur_frame->frame[1] + (blk_y >> 1) * ccAv1->pCur_frame->stride[1] + (blk_x >> 1);
                    const uint8_t *src_v = ccAv1->pCur_frame->frame[2] + (blk_y >> 1) * ccAv1->pCur_frame->stride[2] + (blk_x >> 1);
                    uv_cands[n_uv_cands].mode = m;
                    uv_cands[n_uv_cands].angle = ang;
                    uv_cands[n_uv_cands].ssd =
                        cc_intra_pred_ssd(src_u, ccAv1->pCur_frame->stride[1], pred_u, uv_w, uv_w, uv_h) +
                        cc_intra_pred_ssd(src_v, ccAv1->pCur_frame->stride[2], pred_v, uv_w, uv_w, uv_h);
                    n_uv_cands++;
                }
            }

            CCIntraCand y_short[8], uv_short[8];
            const int n_y_short = cc_intra_shortlist(y_cands, n_y_cands, y_short, 4, DC_PRED);
            const int n_uv_short = cc_intra_shortlist(uv_cands, n_uv_cands, uv_short, 2, UV_DC_PRED);

            const int q = ccAv1->enc_quant_dequant_params.dequants.y_dequant_QTX[mbmi->current_qindex][0];
            const double mult = 3.3 + 0.0015 * (double)q;
            const int64_t rdmult = (int64_t)(0.25 * (double)q * (double)q * mult);

            int64_t best_cost = INT64_MAX;
            int best_y_mode = DC_PRED, best_y_angle = 0;
            int best_uv_mode = UV_DC_PRED, best_uv_angle = 0;
            for (int ui = 0; ui < n_uv_short; ++ui) {
                for (int yi = 0; yi < n_y_short; ++yi) {
                    int64_t cost = cc_intra_eval_rdo_candidate(
                        ccAv1, &xd, block_x, block_y, blk_x, blk_y, block_size, bsize,
                        luma_tx_size, uv_tx_size,
                        y_short[yi].mode, y_short[yi].angle,
                        uv_short[ui].mode, uv_short[ui].angle, rdmult);
                    if (cost < best_cost) {
                        best_cost = cost;
                        best_y_mode = y_short[yi].mode;
                        best_y_angle = y_short[yi].angle;
                        best_uv_mode = uv_short[ui].mode;
                        best_uv_angle = uv_short[ui].angle;
                    }
                }
            }

            const PREDICTION_MODE mbmi_mode = (PREDICTION_MODE)best_y_mode;
            const UV_PREDICTION_MODE mbmi_uv_mode = (UV_PREDICTION_MODE)best_uv_mode;
            cc_intra_set_block_mi(ccAv1, blk_x, blk_y, bw, bh, bsize, tx_size,
                                  best_y_mode, best_y_angle, best_uv_mode, best_uv_angle, 1);
            const TX_TYPE def_luma_tx = cc_intra_plane_tx_type(mbmi, 0, luma_tx_size, reduced_tx_set);
            const TX_TYPE best_luma_tx = cc_intra_select_luma_tx_type(
                ccAv1, &xd, block_x, block_y, blk_x, blk_y, block_size, bsize, luma_tx_size, uv_tx_size,
                best_y_mode, best_y_angle, best_uv_mode, best_uv_angle, rdmult, best_cost, def_luma_tx);

            CCRdoScratch *rs_pre = (CCRdoScratch *)ccAv1->rdo_scratch;
            tran_low_t (*saved_qcoeff)[4096] = rs_pre->pre_qcoeff;
            tran_low_t (*saved_dqcoeff)[4096] = rs_pre->pre_dqcoeff;
            uint16_t saved_eob[3] = {0,0,0};
            uint8_t saved_ent[3] = {0,0,0};
            TX_SIZE plane_tx[3] = {0,0,0};
            TX_TYPE plane_tx_type[3] = {DCT_DCT,DCT_DCT,DCT_DCT};
            int block_skip = 1;

            for (int plane = 0; plane < num_planes; ++plane)
            {
                int block_y_pixel = ((blk_y)>>(plane>0));
                int block_x_pixel = ((blk_x)>>(plane>0));
                unsigned char *pYUV = ccAv1->pRecon_frame->frame[plane];
                unsigned char *pblock = pYUV+block_y_pixel*ccAv1->pRecon_frame->stride[plane]+block_x_pixel;
                dst_stride = ccAv1->pRecon_frame->stride[plane];

                TX_SIZE this_tx = (plane == 0) ? luma_tx_size : uv_tx_size;
                TX_TYPE this_tx_type = (plane == 0) ? best_luma_tx : cc_intra_plane_tx_type(mbmi, plane, this_tx, reduced_tx_set);
                plane_tx[plane] = this_tx;
                plane_tx_type[plane] = this_tx_type;

                const PREDICTION_MODE pred_mode =
                    (plane == 0) ? mbmi_mode : get_uv_mode(mbmi_uv_mode);
                const int angle_delta = mbmi->angle_delta[plane > 0] * ANGLE_STEP;
                av1_predict_intra_block(&xd, sb_size, enable_edge_filter,
                                        xd.plane[plane].width, xd.plane[plane].height,
                                        this_tx, pred_mode, angle_delta,
                                        0, FILTER_INTRA_MODES,
                                        pblock, dst_stride, pblock, dst_stride,
                                        0, 0, plane);

                int16_t src_diff[4096], diff_stride=64;
                const BitDepthInfo bd_info={8,0};
                int tx1d_height = tx_size_high[this_tx];
                int tx1d_width = tx_size_wide[this_tx];
                unsigned char *src = ccAv1->pCur_frame->frame[plane]+block_y_pixel*ccAv1->pCur_frame->stride[plane]+block_x_pixel;
                int src_stride = ccAv1->pCur_frame->stride[plane];
                av1_subtract_block(bd_info, tx1d_height, tx1d_width, src_diff, diff_stride, src, src_stride, pblock, dst_stride);

                tran_low_t tmp_coeff[4096];
                TxfmParam txfm_param;
                QUANT_PARAM quant_param;
                txfm_param.tx_type = this_tx_type;
                txfm_param.tx_size = this_tx;
                txfm_param.lossless = 0;
                txfm_param.tx_set_type = av1_get_ext_tx_set_type(this_tx, 0, reduced_tx_set);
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
                if (eob_v != 0) block_skip = 0;

                TXB_CTX txb_ctx;
                BLOCK_SIZE plane_bsize = get_plane_block_size(bsize, plane>0, plane>0);
                get_txb_ctx(plane_bsize, this_tx, plane,
                            ccAv1->above_contexts.entropy[plane][0]+(block_x>>(2+(plane>0))),
                            &(ccAv1->left_entropy_context[plane][(block_y>>(2+(plane>0)))%(16>>(plane>0))]) , &txb_ctx);
                saved_ent[plane] = (txb_ctx.txb_skip_ctx | txb_ctx.dc_sign_ctx << DC_SIGN_CTX_SHIFT);
            }

            cc_intra_set_block_mi(ccAv1, blk_x, blk_y, bw, bh, bsize, tx_size,
                                  best_y_mode, best_y_angle, best_uv_mode, best_uv_angle, block_skip);
            mbmi->skip_txfm = (int8_t)block_skip;

            cc_write_intra_block_syntax(ccAv1, block_x, block_y, block_size);
            const TX_SIZE max_tx_size_ctx = max_txsize_rect_lookup[bsize];
            const int max_tx_wide_ctx = tx_size_wide[max_tx_size_ctx];
            const int max_tx_high_ctx = tx_size_high[max_tx_size_ctx];
            memset(&ccAv1->above_contexts.txfm[0][(block_x>>2)],max_tx_high_ctx,max_tx_high_ctx>>2);
            memset(&ccAv1->left_txfm_context_buffer[(block_y>>2)%16],max_tx_wide_ctx,max_tx_wide_ctx>>2);

            for (int plane = 0; plane < num_planes; ++plane)
            {
                int pixel_offset = ccAv1->pccAv1_SB->pixel_offset[plane];
                int block_y_pixel = ((blk_y)>>(plane>0));
                int block_x_pixel = ((blk_x)>>(plane>0));
                unsigned char *pYUV = ccAv1->pRecon_frame->frame[plane];
                unsigned char *pblock = pYUV+block_y_pixel*ccAv1->pRecon_frame->stride[plane]+block_x_pixel;
                dst_stride = ccAv1->pRecon_frame->stride[plane];
                TX_SIZE this_tx = plane_tx[plane];
                TX_TYPE this_tx_type = plane_tx_type[plane];
                tran_low_t *const coeff = ccAv1->coeff_buffer_base[sbcounter].tcoeff[plane] + pixel_offset;

                if (!block_skip) {
                    TxfmParam itxfm_param;
                    itxfm_param.tx_type = this_tx_type;
                    itxfm_param.tx_size = this_tx;
                    itxfm_param.eob = saved_eob[plane];
                    itxfm_param.lossless = 0;
                    itxfm_param.bd = 8;
                    itxfm_param.is_hbd = 0;
                    itxfm_param.tx_set_type = av1_get_ext_tx_set_type(itxfm_param.tx_size, false, reduced_tx_set);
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
        }
    }
    return err;
}


#endif /* cc_video_intra_prediction_h */
