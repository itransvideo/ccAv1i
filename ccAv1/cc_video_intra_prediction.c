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
        
        printf("");
    }
    return 1;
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
    int ref_stride;
    int dst_stride;
    int n_top_px=0;
    int n_left_px=0;
    BLOCK_SIZE bsize =subsize_lookup[0][(int)(log2(block_size>>2))];
    TX_SIZE tx_size = AOMMIN(TX_64X64, max_txsize_lookup[bsize]);
    const int txwpx = tx_size_wide[tx_size];
    const int txhpx = tx_size_high[tx_size];
    int sbcounter =ccAv1->pccAv1_SB->sb_y*ccAv1->SB_width+ccAv1->pccAv1_SB->sb_x;

    if((block_x==0)&&(block_y==24))
        printf("");
    if((block_x==40*4)&&(block_y==46*4))
        printf("");

//    int p4x4=((block_x+ccAv1->pccAv1_SB->sb_x)>>2)+((block_y+ccAv1->pccAv1_SB->sb_y)>>2)*ccAv1->mi_grid_base_stride;
    for(int j1=0;j1<block_size;j1+=txhpx){
        for(int i1=0;i1<block_size;i1+=txwpx){
            
            int p4x4=((block_x+i1)>>2)+((block_y+j1)>>2)*ccAv1->mi_grid_base_stride;
            MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[p4x4];
            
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
            
            
            PREDICTION_MODE mbmi_mode=DC_PRED;
            UV_PREDICTION_MODE mbmi_uv_mode=UV_DC_PRED;
            memset(mbmi->palette_mode_info.palette_colors,0, sizeof(uint16_t)*3*PALETTE_MAX_SIZE);
            PALETTE_MODE_INFO palette_mode_info_t={0};
            mbmi->filter_intra_mode_info.filter_intra_mode = FILTER_INTRA_MODES;

#if (DEBUG_MODE==3)
//            findIntraPredictMode(ccAv1,block_x,block_y,block_size,&mbmi_mode,&mbmi_uv_mode,&palette_mode_info_t);
#endif

            if(ccAv1->encoding_stage == 1)
            {
#if (DEBUG_MODE==2)
                if(debugData!=NULL){
                    read_intra_encode_info(ccAv1,block_size,&mbmi_mode, &mbmi_uv_mode,
                        &palette_mode_info_t,debugData,debugData_colormap);
                    fread(&(mbmi->filter_intra_mode_info.use_filter_intra),1,1,debugData);
                    fread(&(mbmi->filter_intra_mode_info.filter_intra_mode),1,1,debugData);
                    if(mbmi->filter_intra_mode_info.use_filter_intra==0)
                        mbmi->filter_intra_mode_info.filter_intra_mode = FILTER_INTRA_MODES;
                }
#endif
            }
            for(int i=0;i<2;i++){
                if(palette_mode_info_t.palette_size[i]>0)
                {
                    mbmi->palette_mode_info = palette_mode_info_t;
                    cc_palette_tokenize_map(ccAv1,block_x,block_y,(block_size>>(i>0)), i);
                }
            }

            for(int j=0;j<txhpx>>2;j++)
                for(int i=0;i<txwpx>>2;i++)
                {
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->mode =mbmi_mode;
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->uv_mode =mbmi_uv_mode;
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->skip_txfm =0;
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->bsize =bsize;
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->tx_size =tx_size;
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->ref_frame[0]=INTRA_FRAME;
                    ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->palette_mode_info =  palette_mode_info_t;
                }

            cc_write_skip(ccAv1,block_x,block_y);
//            cc_write_cdef(ccAv1,block_x,block_y);
            cc_write_delta_q_params(ccAv1,block_x,block_y);
            cc_write_intra_prediction_modes(ccAv1,block_x,block_y,block_size);
            if((ccAv1->mi_grid_base[p4x4]->mode==DC_PRED)&&(ccAv1->seq_params.enable_filter_intra))
            {
                cc_write_filter_intra_mode_info(ccAv1,block_x,block_y,block_size);
            }
//            continue;
            for (int plane = 0; plane < 2; ++plane)
            {
                int pixel_offset =ccAv1->pccAv1_SB->pixel_offset[plane];
                int block_y_pixel =((block_y+j1)>>(plane>0));
                int block_x_pixel =((block_x+i1)>>(plane>0));
                unsigned char *pYUV =ccAv1->pRecon_frame->frame[plane];
                unsigned char *pblock =pYUV+block_y_pixel*ccAv1->pRecon_frame->stride[plane]+block_x_pixel;
                dst_stride = ref_stride =ccAv1->pRecon_frame->stride[plane];
                

                if(mbmi->palette_mode_info.palette_size[plane>0]>0){
                    MapCdf map_pb_cdf = plane ? ccAv1->tile_ctx->palette_uv_color_index_cdf
                                              : ccAv1->tile_ctx->palette_y_color_index_cdf;
                    TokenExtra *tok = ccAv1->color_token[plane];
                    
                    pack_map_tokens(ccAv1->w, &tok, mbmi->palette_mode_info.palette_size[plane>0],(block_size>>(plane>0)) * (block_size>>(plane>0)), map_pb_cdf);

                }
            }
            for (int plane = 0; plane < num_planes; ++plane)
            {
                int pixel_offset =ccAv1->pccAv1_SB->pixel_offset[plane];
                int block_y_pixel =((block_y+j1)>>(plane>0));
                int block_x_pixel =((block_x+i1)>>(plane>0));
                unsigned char *pYUV =ccAv1->pRecon_frame->frame[plane];
                unsigned char *pblock =pYUV+block_y_pixel*ccAv1->pRecon_frame->stride[plane]+block_x_pixel;
                dst_stride = ref_stride =ccAv1->pRecon_frame->stride[plane];
                
                if (plane>0){
                    tx_size = max_txsize_rect_lookup[ss_size_lookup[bsize][plane>0][plane>0]];
                }

                if(mbmi->palette_mode_info.palette_size[plane>0]>0){
                    intra_palette_prediction(ccAv1,block_x,block_y,block_size>>(plane>0),plane,pblock,dst_stride);

                }
                else{
                    build_intra_predictors(pblock,ref_stride,pblock,dst_stride,
                                           DC_PRED,0,mbmi->filter_intra_mode_info.filter_intra_mode,tx_size,1,n_top_px>>(plane>0),-1,n_left_px>>(plane>0),-1,0);
                }
                int16_t src_diff[4096],diff_stride=64;
                const BitDepthInfo bd_info={8,0};
                int tx1d_height = txhpx>>(plane>0);
                int tx1d_width = txwpx>>(plane>0);
                unsigned char *src =ccAv1->pCur_frame->frame[plane]+block_y_pixel*ccAv1->pCur_frame->stride[plane]+block_x_pixel;
                int src_stride =ccAv1->pCur_frame->stride[plane];
                
                av1_subtract_block(bd_info, tx1d_height, tx1d_width, src_diff, diff_stride,
                                   src, src_stride, pblock, dst_stride);
#if DUMP_DATA
                if(0)
                {
                    const int txw = tx1d_width;
                    const int txh = tx1d_height;

                    for(int j=0;j<txh;j++)
                    {
                        for(int i=0;i<txw;i++)
                        {
                            fprintf(dumpData,"%5d-%5d=%5d,",src[j*src_stride+i],pblock[j*dst_stride+i], src_diff[j*diff_stride+i]);
                        }
                        fprintf(dumpData,"\n");
                    }
                    fflush(dumpData);
                }
#endif
                TX_TYPE tx_type = DCT_DCT;
                TxfmParam txfm_param;
                QUANT_PARAM quant_param;
                
                txfm_param.tx_type = tx_type;
                txfm_param.tx_size = tx_size;
                txfm_param.lossless = 0;
                txfm_param.tx_set_type =   av1_get_ext_tx_set_type(tx_size, 0, false);
                txfm_param.bd = 8;
                txfm_param.is_hbd = 0;

                av1_setup_quant(tx_size, 0, 1,0, &quant_param);

                tran_low_t *const coeff = ccAv1->coeff_buffer_base[sbcounter].tcoeff[plane] + pixel_offset;

                
                if(plane == 0)
                {
                    cc_write_selected_tx_size(ccAv1,block_x,block_y,block_size);
                    const TX_SIZE max_tx_size = max_txsize_rect_lookup[bsize];
                    const int max_tx_wide = tx_size_wide[max_tx_size];
                    const int max_tx_high = tx_size_high[max_tx_size];


                    {
                        memset(&ccAv1->above_contexts.txfm[0][(block_x>>2)],max_tx_high,max_tx_high>>2);
                        memset(&ccAv1->left_txfm_context_buffer[(block_y>>2)%16],max_tx_wide,max_tx_wide>>2);
                    }
                }
                av1_fwd_txfm(src_diff, coeff, diff_stride, &txfm_param);
                
                const SCAN_ORDER *const scan_order =
                    get_scan(txfm_param.tx_size, txfm_param.tx_type);

                tran_low_t qcoeff[4096];
                tran_low_t dqcoeff[4096];
                uint16_t *const eob = ccAv1->coeff_buffer_base[sbcounter].eobs[plane] + (int)(pixel_offset/16);
                const int n_coeffs = av1_get_max_eob(txfm_param.tx_size);
                struct macroblock_plane p[3];
                int qindex = mbmi->current_qindex;

                cc_set_q_index(&(ccAv1->enc_quant_dequant_params),qindex,p);
                
                quant_func_list[quant_param.xform_quant_idx](
                    coeff, n_coeffs, p, qcoeff, dqcoeff, eob, scan_order, &quant_param);
#if DUMP_DATA
                if(0)
                {
                    const int txw = tx_size_wide[tx_size];
                    const int txh = tx_size_high[tx_size];

                    for(int j=0;j<txh;j++)
                    {
                        for(int i=0;i<txw;i++)
                        {
                            fprintf(dumpData,"%5d,",coeff[j*txw+i]);
                        }
                        fprintf(dumpData,"\n");
                    }
                    fflush(dumpData);
                }
#endif
                memcpy(coeff,qcoeff,sizeof(tran_low_t)*4096);
                

                TxfmParam itxfm_param;
                itxfm_param.tx_type = tx_type;
                itxfm_param.tx_size = tx_size;
                itxfm_param.eob = eob;
                itxfm_param.lossless = 0;
                itxfm_param.bd = 8;
                itxfm_param.is_hbd = 0;
                itxfm_param.tx_set_type = av1_get_ext_tx_set_type(itxfm_param.tx_size, false, 0);

                av1_inv_txfm_add(dqcoeff, pblock,dst_stride, &itxfm_param);
                
        //        p->eobs[block] = eob;
//                ccAv1->coeff_buffer_base[sbcounter].entropy_ctx[plane][(int)(pixel_offset/16)] = av1_get_txb_entropy_context(qcoeff, scan_order, *eob);
                TXB_CTX txb_ctx;
                BLOCK_SIZE plane_bsize = get_plane_block_size(bsize, plane>0, plane>0);
                get_txb_ctx(plane_bsize, tx_size, plane,
                            ccAv1->above_contexts.entropy[plane][0]+(block_x>>(2+(plane>0))),
                            &(ccAv1->left_entropy_context[plane][(block_y>>(2+(plane>0)))%(16>>(plane>0))]) , &txb_ctx);
                ccAv1->coeff_buffer_base[sbcounter].entropy_ctx[plane][(int)(pixel_offset/16)] =(txb_ctx.txb_skip_ctx|txb_ctx.dc_sign_ctx << DC_SIGN_CTX_SHIFT);
                
//                TX_SIZE txsize_ctx = get_txsize_entropy_ctx(tx_size);
//                update_cdf(ccAv1->tile_ctx->txb_skip_cdf[txsize_ctx][txb_ctx.txb_skip_ctx],
//                           *eob == 0, 2);

                if(1)
                {
                    int start = aom_tell_size(ccAv1->w);
                    
                    cc_write_coeffs_txb(ccAv1, i1, j1, plane,
                                       0, tx_size);
                }

                if(0){
                    for(int j=0;j<tx1d_height;j++){
                        for(int i=0;i<tx1d_width;i++){
                            pblock[j*dst_stride+i]=src[j*src_stride+i];
                        }
                    }
                }

                {
                    uint8_t cul_level = av1_get_txb_entropy_context(qcoeff, scan_order, *eob);
                    memset(ccAv1->above_contexts.entropy[plane][0]+(block_x>>(2+(plane>0))),cul_level,tx_size_wide_unit[tx_size]);
                    memset(&(ccAv1->left_entropy_context[plane][(block_y>>(2+(plane>0)))%(16>>(plane>0))]),cul_level,tx_size_high_unit[tx_size]);

                }
            }
//            pixel_offset+=txwpx*txhpx;
        }
    }
    return err;
}


#endif /* cc_video_intra_prediction_h */
