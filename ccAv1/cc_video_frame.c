#include <stdlib.h>
//
//  cc_video_frame.c
//  aom
//
//  Created by wang kai on 2023/2/14.
//

#include "cc_video_frame.h"
#include "aom_dsp/bitwriter_buffer.h"
#include "config/aom_dsp_rtcd.h"

#include "cc_video_intra_prediction.h"
#include "cc_video_inter_prediction.h"
#include "cc_write_bitstream.h"
#include "cc_libaom_decls.h"

static int cc_trial_partition_search( int block_x, int block_y, int block_size, cc_encoder_state_t *enc_ctx);
static void cc_copy_context(PARTITION_CONTEXT* dst_part,ENTROPY_CONTEXT* dst_entropy0,ENTROPY_CONTEXT* dst_entropy1,ENTROPY_CONTEXT* dst_entropy2,TXFM_CONTEXT* dst_txfm,PARTITION_CONTEXT* src_part,ENTROPY_CONTEXT *src_entropy0,ENTROPY_CONTEXT *src_entropy1,ENTROPY_CONTEXT *src_entropy2,TXFM_CONTEXT* src_txfm,int length);
static void cc_filter_horz(cc_encoder_state_t*enc_ctx,uint8_t *dst, int dst_stride, AV1_DEBLOCKING_PARAMETERS *params);
static void cc_filter_vert(cc_encoder_state_t*enc_ctx,uint8_t *dst, int dst_stride, AV1_DEBLOCKING_PARAMETERS *params);
static void cc_loop_filter_frame_init(cc_encoder_state_t *enc_ctx,int plane_start,int plane_end);
static int cc_get_free_fb(cc_encoder_state_t *enc_ctx);
static void cc_assign_frame_buffer_p(RefCntBuffer **lhs_ptr, RefCntBuffer *rhs_ptr);
static int cc_get_ref_frame_flags(cc_encoder_state_t *enc_ctx,const YV12_BUFFER_CONFIG *ref_frames[INTER_REFS_PER_FRAME]);
static RefCntBuffer *cc_get_ref_frame_buf( cc_encoder_state_t *enc_ctx, const MV_REFERENCE_FRAME ref_frame);












void cc_frame_padding(cc_frame_buf_t *pframe)
{
    for(int plane=0;plane<3;plane++)
    {
        // left and right
        for(int j=0;j<pframe->height[plane];j++)
        {
            for(int i=0;i<pframe->padding[plane];i++)
            {
                pframe->frame[plane][j*pframe->stride[plane]-1-i]=pframe->frame[plane][j*pframe->stride[plane]];
                pframe->frame[plane][j*pframe->stride[plane]+pframe->width[plane]+i]=pframe->frame[plane][j*pframe->stride[plane]+pframe->width[plane]-1];
            }
        }
        // top and bottom
        for(int j=0;j<pframe->padding[plane];j++)
        {
            memcpy(&pframe->frame[plane][-pframe->padding[plane]-j*pframe->stride[plane]],&pframe->frame[plane][-pframe->padding[plane]],pframe->stride[plane]);
            memcpy(&pframe->frame[plane][-pframe->padding[plane]+pframe->stride[plane]*(pframe->height[plane]+j)],&pframe->frame[plane][-pframe->padding[plane]+pframe->stride[plane]*(pframe->height[plane]-1)],pframe->stride[plane]);
        }
    }
}

int cc_write_sequence_header(cc_encoder_state_t *enc_ctx,uint8_t *dst, int *header_len)
{
    int ret = 0;
    AV1LevelParams level_params;
    level_params.keep_level_stats = 0;
    int frame_header_count=0;

    int obu_header_size = av1_write_obu_header(
        &level_params, &frame_header_count, OBU_SEQUENCE_HEADER, 0, dst);

    int obu_payload_size = av1_write_sequence_header_obu(&(enc_ctx->seq_params),dst+obu_header_size);
    size_t length_field_size =
        av1_obu_memmove(obu_header_size, obu_payload_size, dst);
    av1_write_uleb_obu_size(obu_header_size, obu_payload_size, dst);
    *header_len =(int)(obu_header_size + obu_payload_size + length_field_size);

    return ret;
}

int cc_encoder_set(cc_encoder_state_t *enc_ctx)
{
    enc_ctx->features.allow_screen_content_tools = true;

    enc_ctx->show_frame = 1;
    enc_ctx->superres_scale_denominator = SCALE_NUMERATOR;
    enc_ctx->superres_upscaled_width = enc_ctx->render_width =  enc_ctx->width;
    enc_ctx->superres_upscaled_height = enc_ctx->render_height =  enc_ctx->height;
    enc_ctx->features.refresh_frame_context = REFRESH_FRAME_CONTEXT_BACKWARD;
    enc_ctx->features.disable_cdf_update = false;
    enc_ctx->features.primary_ref_frame = 0;
    enc_ctx->features.switchable_motion_mode = false;
    enc_ctx->features.allow_warped_motion = false;
    enc_ctx->features.interp_filter = SWITCHABLE;
    enc_ctx->features.allow_high_precision_mv = true;
    
    
    enc_ctx->lf.filter_level[0] = 1;
    enc_ctx->lf.filter_level[1] = 1;
    enc_ctx->lf.filter_level_u = 1;
    enc_ctx->lf.filter_level_v = 1;
    enc_ctx->lf.mode_ref_delta_enabled = 1;
    
    enc_ctx->cdef_info.cdef_damping = 3;
    enc_ctx->cdef_info.cdef_bits = 1;
    enc_ctx->cdef_info.nb_cdef_strengths = 2;
    enc_ctx->cdef_info.cdef_strengths[0] = 0;
    enc_ctx->cdef_info.cdef_uv_strengths[0] = 2;
    enc_ctx->cdef_info.cdef_strengths[1] = 2;
    enc_ctx->cdef_info.cdef_uv_strengths[1] = 0;

    enc_ctx->features.tx_mode =TX_MODE_LARGEST;
    
    for (int ref_frame = 0; ref_frame < REF_FRAMES; ref_frame++) {
        enc_ctx->ref_frame_map[ref_frame]=NULL;
    }

    
    return 0;
}

int cc_write_frame_header(cc_encoder_state_t *enc_ctx,PackBSParams *ppack_bs_params, uint8_t *tile_data_curr, int *header_len)
{
    (void)tile_data_curr;
    int frame_header_count=0;
    AV1LevelParams level_params;
    level_params.keep_level_stats = 0;

    
//        cc_write_obu_tg_tile_headers(enc_handle, &pack_bs_params, 0);
    ppack_bs_params->curr_tg_hdr_size = av1_write_obu_header(
        &level_params, &frame_header_count, OBU_FRAME, ppack_bs_params->obu_extn_header, ppack_bs_params->tile_data_curr);
    ppack_bs_params->obu_header_size = ppack_bs_params->curr_tg_hdr_size;
    
    struct aom_write_bit_buffer wb = { ppack_bs_params->tile_data_curr +ppack_bs_params->curr_tg_hdr_size, 0 };

    ppack_bs_params->curr_tg_hdr_size += cc_write_uncompressed_header_obu(enc_ctx, ppack_bs_params->saved_wb, &wb);
    ppack_bs_params->curr_tg_hdr_size += cc_write_tile_group_header(
        wb.bit_buffer + *ppack_bs_params->total_size, 0,0,0, 0);

    if(ppack_bs_params->curr_tg_hdr_size>0){
        memcpy(ppack_bs_params->dst,ppack_bs_params->tile_data_curr,ppack_bs_params->curr_tg_hdr_size);
        *header_len = ppack_bs_params->curr_tg_hdr_size;
        ppack_bs_params->dst += ppack_bs_params->curr_tg_hdr_size;
    }
    return *header_len;
}
int cc_get_ref_frame_map_idx(cc_encoder_state_t *enc_ctx,
                                        const MV_REFERENCE_FRAME ref_frame) {
  return (ref_frame >= LAST_FRAME && ref_frame <= EXTREF_FRAME)
             ? enc_ctx->remapped_ref_idx[ref_frame - LAST_FRAME]
             : INVALID_IDX;
}
static RefCntBuffer *cc_get_ref_frame_buf(
            cc_encoder_state_t *enc_ctx, const MV_REFERENCE_FRAME ref_frame) {
  const int map_idx = cc_get_ref_frame_map_idx(enc_ctx, ref_frame);
  return (map_idx != INVALID_IDX) ? enc_ctx->ref_frame_map[map_idx] : NULL;
}

int cc_inter_frame_update_refframes(cc_encoder_state_t *enc_ctx)
{
    int wanted_fb = enc_ctx->fb_of_context_type[0];
    (void)wanted_fb;
    if(enc_ctx->current_frame.frame_type == KEY_FRAME)
    {
        enc_ctx->features.primary_ref_frame=PRIMARY_REF_NONE;
        return 0;
    }

    int primary_ref_frame = PRIMARY_REF_NONE;
    for (int ref_frame = LAST_FRAME; ref_frame <= ALTREF_FRAME; ref_frame++) {
      if (cc_get_ref_frame_map_idx(enc_ctx, ref_frame) == wanted_fb) {
        primary_ref_frame = ref_frame - LAST_FRAME;
      }
    }
    enc_ctx->features.primary_ref_frame=primary_ref_frame;
    return 0;
}
const MV_REFERENCE_FRAME
    cc_ref_frame_priority_order[INTER_REFS_PER_FRAME] = {
      LAST_FRAME,    ALTREF_FRAME, BWDREF_FRAME, GOLDEN_FRAME,
      ALTREF2_FRAME, LAST2_FRAME,  LAST3_FRAME,
    };

static int cc_get_ref_frame_flags(cc_encoder_state_t *enc_ctx,const YV12_BUFFER_CONFIG *ref_frames[INTER_REFS_PER_FRAME])
{
    int flags = 73;
    (void)enc_ctx;
    for (int i = 1; i < INTER_REFS_PER_FRAME; ++i) {
      const YV12_BUFFER_CONFIG *const this_ref = ref_frames[i];
      // If this_ref has appeared before, mark the corresponding ref frame as
      // invalid. For one_pass_rt mode, only disable GOLDEN_FRAME if it's the
      // same as LAST_FRAME or ALTREF_FRAME (if ALTREF is being used in nonrd).
      int index =
          (cc_ref_frame_priority_order[i] == GOLDEN_FRAME)
              ? (1)
              : i;
      for (int j = 0; j < index; ++j) {
        // If this_ref has appeared before (same as the reference corresponding
        // to lower index j), remove it as a reference only if that reference
        // (for index j) is actually used as a reference.
        if (this_ref == ref_frames[j] &&
            (flags & (1 << (cc_ref_frame_priority_order[j] - 1)))) {
          flags &= ~(1 << (cc_ref_frame_priority_order[i] - 1));
          break;
        }
      }
    }
    return flags;
}

int cc_manage_refframes(cc_encoder_state_t *enc_ctx)
{
    const RefCntBuffer *ref_frames[INTER_REFS_PER_FRAME];
    const YV12_BUFFER_CONFIG *ref_frame_buf[INTER_REFS_PER_FRAME];

    for (int i = 0; i < REF_FRAMES; i++) {
        enc_ctx->remapped_ref_idx[i] = 0;
        enc_ctx->refresh[i] = 0;
    }
    enc_ctx->remapped_ref_idx[LAST_FRAME - LAST_FRAME] = 0;
    enc_ctx->remapped_ref_idx[GOLDEN_FRAME - LAST_FRAME] = 1;

    for (int i = 0; i < INTER_REFS_PER_FRAME; ++i) {
      ref_frames[i] = cc_get_ref_frame_buf(enc_ctx, ref_frame_priority_order[i]);
      ref_frame_buf[i] = ref_frames[i] != NULL ? &ref_frames[i]->buf : NULL;
    }
    enc_ctx->ref_frame_flags = cc_get_ref_frame_flags(enc_ctx, ref_frame_buf);

    if (enc_ctx->current_frame.frame_type == KEY_FRAME) {
        enc_ctx->current_frame.refresh_frame_flags = SELECT_ALL_BUF_SLOTS;
    } else {
        int rmask = (1 << 0);
        if (enc_ctx->frame_number > 0 && (enc_ctx->frame_number % 16) == 0)
            rmask |= (1 << 1);
        enc_ctx->current_frame.refresh_frame_flags = rmask;
    }

    return 0;
}
static void cc_assign_frame_buffer_p(RefCntBuffer **lhs_ptr,
                                         RefCntBuffer *rhs_ptr) {
  RefCntBuffer *const old_ptr = *lhs_ptr;
  if (old_ptr != NULL) {
    assert(old_ptr->ref_count > 0);
    // One less reference to the buffer at 'old_ptr', so decrease ref count.
    --old_ptr->ref_count;
  }

  *lhs_ptr = rhs_ptr;
  // One more reference to the buffer at 'rhs_ptr', so increase ref count.
  ++rhs_ptr->ref_count;
}
int cc_refresh_reference_frames(cc_encoder_state_t *enc_ctx)
{
    for (int ref_frame = 0; ref_frame < REF_FRAMES; ref_frame++) {
      if (((enc_ctx->current_frame.refresh_frame_flags >> ref_frame) & 1) == 1) {
          cc_assign_frame_buffer_p(&enc_ctx->ref_frame_map[ref_frame], enc_ctx->cur_frame);
      }
    }
    return 0;
}
static int cc_get_free_fb(cc_encoder_state_t *enc_ctx) {
  RefCntBuffer *const frame_bufs = enc_ctx->buffer_pool->frame_bufs;
  int i;

  for (i = 0; i < FRAME_BUFFERS; ++i)
    if (frame_bufs[i].ref_count == 0) break;

  if (i != FRAME_BUFFERS) {
    frame_bufs[i].ref_count = 1;
  } else {
    // We should never run out of free buffers. If this assertion fails, there
    // is a reference leak.
    assert(0 && "Ran out of free frame buffers. Likely a reference leak.");
    // Reset i to be INVALID_IDX to indicate no free buffer found.
    i = INVALID_IDX;
  }

  return i;
}
void cc_assign_cur_frame_new_fb(cc_encoder_state_t *enc_ctx)
{
    if (enc_ctx->cur_frame != NULL) {
      --enc_ctx->cur_frame->ref_count;
        enc_ctx->cur_frame = NULL;
    }

    // Assign a new framebuffer
    const int new_fb_idx = cc_get_free_fb(enc_ctx);
    if (new_fb_idx == INVALID_IDX) return;

    enc_ctx->cur_frame = &enc_ctx->buffer_pool->frame_bufs[new_fb_idx];
    av1_zero(enc_ctx->cur_frame->interp_filter_selected);
}

int cc_update_fb_of_context_type(cc_encoder_state_t *enc_ctx)
{
    const int current_frame_ref_type = 0;

    if(enc_ctx->current_frame.frame_type == KEY_FRAME) {
      for (int i = 0; i < REF_FRAMES; i++) {
          enc_ctx->fb_of_context_type[i] = -1;
      }
        enc_ctx->fb_of_context_type[current_frame_ref_type] = cc_get_ref_frame_map_idx(enc_ctx, GOLDEN_FRAME);
    }

    // Refresh fb_of_context_type[]: see encoder.h for explanation
    if (enc_ctx->current_frame.frame_type  == KEY_FRAME) {
      // All ref frames are refreshed, pick one that will live long enough
      enc_ctx->fb_of_context_type[current_frame_ref_type] = 0;
    } else {
      // If more than one frame is refreshed, it doesn't matter which one we
      // pick so pick the first.  LST sometimes doesn't refresh any: this is ok

      for (int i = 0; i < REF_FRAMES; i++) {
        if (enc_ctx->current_frame.refresh_frame_flags & (1 << i)) {
          enc_ctx->fb_of_context_type[current_frame_ref_type] = i;
          break;
        }
      }
    }
    return 0;
}
static const uint8_t cc_av1_ref_frame_flag_list[REF_FRAMES] = { 0,
                                                             AOM_LAST_FLAG,
                                                             AOM_LAST2_FLAG,
                                                             AOM_LAST3_FLAG,
                                                             AOM_GOLD_FLAG,
                                                             AOM_BWD_FLAG,
                                                             AOM_ALT2_FLAG,
                                                             AOM_ALT_FLAG };
int cc_av1_scale_references(cc_encoder_state_t *enc_ctx)
{
    MV_REFERENCE_FRAME ref_frame;
    for (ref_frame = LAST_FRAME; ref_frame <= ALTREF_FRAME; ++ref_frame)
    {
        if (enc_ctx->ref_frame_flags & cc_av1_ref_frame_flag_list[ref_frame]) {
            RefCntBuffer *buf = cc_get_ref_frame_buf(enc_ctx, ref_frame);
            if(buf==NULL)
                continue;
            enc_ctx->scaled_ref_buf[ref_frame - 1] = buf;
            ++buf->ref_count;

        }
        else{
            
        }
    }
    return 0;
}

int cc_release_scaled_references(cc_encoder_state_t *enc_ctx)
{
    for (int i = 0; i < INTER_REFS_PER_FRAME; ++i) {
      RefCntBuffer *const buf = enc_ctx->scaled_ref_buf[i];
      if (buf != NULL) {
        --buf->ref_count;
        enc_ctx->scaled_ref_buf[i] = NULL;
      }
    }
    return 0;
}
void cc_pick_filter_level(cc_encoder_state_t *enc_ctx)
{
    struct loopfilter *const lf = &enc_ctx->lf;
    LPF_PICK_METHOD method = LPF_PICK_FROM_Q;
    
    lf->sharpness_level = 0;
    
    if (method >= LPF_PICK_FROM_Q) {
        const int min_filter_level = 0;
        const int max_filter_level = MAX_LOOP_FILTER;
        
        int q_clamped = clamp(enc_ctx->quant_params.base_qindex, 0, MAXQ);
        int q = ac_qlookup_QTX[q_clamped];
        int inter_frame_multiplier = 12034;
        
        int  filt_guess = (enc_ctx->current_frame.frame_type == KEY_FRAME)
            ? ROUND_POWER_OF_TWO(q * 17563 - 421574, 18)
            : ROUND_POWER_OF_TWO(q * inter_frame_multiplier + 650707, 18);
        
        lf->filter_level[0] = clamp(filt_guess, min_filter_level, max_filter_level);
        lf->filter_level[1] = clamp(filt_guess, min_filter_level, max_filter_level);
        lf->filter_level_u = clamp((filt_guess*75+50)/100, min_filter_level, max_filter_level);
        lf->filter_level_v = clamp((filt_guess*75+50)/100, min_filter_level, max_filter_level);

    }
}
static void cc_loop_filter_frame_init(cc_encoder_state_t *enc_ctx,int plane_start,int plane_end)
{
    int filt_lvl[MAX_MB_PLANE], filt_lvl_r[MAX_MB_PLANE];
    int plane;
    int seg_id;
    // n_shift is the multiplier for lf_deltas
    // the multiplier is 1 for when filter_lvl is between 0 and 31;
    // 2 when filter_lvl is between 32 and 63
    loop_filter_info_n *const lfi = &enc_ctx->lf_info;
    struct loopfilter *const lf = &enc_ctx->lf;

    // update sharpness limits
    update_sharpness(lfi, lf->sharpness_level);

    filt_lvl[0] = enc_ctx->lf.filter_level[0];
    filt_lvl[1] = enc_ctx->lf.filter_level_u;
    filt_lvl[2] = enc_ctx->lf.filter_level_v;

    filt_lvl_r[0] = enc_ctx->lf.filter_level[1];
    filt_lvl_r[1] = enc_ctx->lf.filter_level_u;
    filt_lvl_r[2] = enc_ctx->lf.filter_level_v;

    assert(plane_start >= AOM_PLANE_Y);
    assert(plane_end <= MAX_MB_PLANE);

    for (plane = plane_start; plane < plane_end; plane++) {
      if (plane == 0 && !filt_lvl[0] && !filt_lvl_r[0])
        break;
      else if (plane == 1 && !filt_lvl[1])
        continue;
      else if (plane == 2 && !filt_lvl[2])
        continue;

      for (seg_id = 0; seg_id < MAX_SEGMENTS; seg_id++) {
        for (int dir = 0; dir < 2; ++dir) {
          int lvl_seg = (dir == 0) ? filt_lvl[plane] : filt_lvl_r[plane];

          if (!lf->mode_ref_delta_enabled) {
            // we could get rid of this if we assume that deltas are set to
            // zero when not in use; encoder always uses deltas
            memset(lfi->lvl[plane][seg_id][dir], lvl_seg,
                   sizeof(lfi->lvl[plane][seg_id][dir]));
          } else {
            int ref, mode;
            const int scale = 1 << (lvl_seg >> 5);
            const int intra_lvl = lvl_seg + lf->ref_deltas[INTRA_FRAME] * scale;
            lfi->lvl[plane][seg_id][dir][INTRA_FRAME][0] =
                clamp(intra_lvl, 0, MAX_LOOP_FILTER);

            for (ref = LAST_FRAME; ref < REF_FRAMES; ++ref) {
              for (mode = 0; mode < MAX_MODE_LF_DELTAS; ++mode) {
                const int inter_lvl = lvl_seg + lf->ref_deltas[ref] * scale +
                                      lf->mode_deltas[mode] * scale;
                lfi->lvl[plane][seg_id][dir][ref][mode] =
                    clamp(inter_lvl, 0, MAX_LOOP_FILTER);
              }
            }
          }
        }
      }
    }
}

static void cc_filter_vert(cc_encoder_state_t*enc_ctx,uint8_t *dst, int dst_stride, AV1_DEBLOCKING_PARAMETERS *params)
{
    const loop_filter_thresh *limits = params->lfthr;
    switch (params->filter_length) {
      // apply 4-tap filtering
      case 4:
        aom_lpf_vertical_4(dst, dst_stride, limits->mblim, limits->lim,
                           limits->hev_thr);
        break;
      case 6:  // apply 6-tap filter for chroma plane only
        aom_lpf_vertical_6(dst, dst_stride, limits->mblim, limits->lim,
                           limits->hev_thr);
        break;
      // apply 8-tap filtering
      case 8:
        aom_lpf_vertical_8(dst, dst_stride, limits->mblim, limits->lim,
                           limits->hev_thr);
        break;
      // apply 14-tap filtering
      case 14:
        aom_lpf_vertical_14(dst, dst_stride, limits->mblim, limits->lim,
                            limits->hev_thr);
        break;
      // no filtering
      default: break;
    }
}
static void cc_filter_horz(cc_encoder_state_t*enc_ctx,uint8_t *dst, int dst_stride, AV1_DEBLOCKING_PARAMETERS *params)
{
    const loop_filter_thresh *limits = params->lfthr;
    switch (params->filter_length) {
      // apply 4-tap filtering
      case 4:
        aom_lpf_horizontal_4(dst, dst_stride, limits->mblim, limits->lim,
                             limits->hev_thr);
        break;
      case 6:  // apply 6-tap filter for chroma plane only
        aom_lpf_horizontal_6(dst, dst_stride, limits->mblim, limits->lim,
                             limits->hev_thr);
        break;
      // apply 8-tap filtering
      case 8:
        aom_lpf_horizontal_8(dst, dst_stride, limits->mblim, limits->lim,
                             limits->hev_thr);
        break;
      // apply 14-tap filtering
      case 14:
        aom_lpf_horizontal_14(dst, dst_stride, limits->mblim, limits->lim,
                              limits->hev_thr);
        break;
      // no filtering
      default: break;
    }
}
static TX_SIZE cc_lf_exact_ts(cc_encoder_state_t *enc_ctx, const MB_MODE_INFO *mbmi, int mi_row, int mi_col, int plane,
                              int ss_x, int ss_y) {
    (void)mi_row; (void)mi_col;
    return (plane == AOM_PLANE_Y) ? mbmi->tx_size : av1_get_max_uv_txsize(mbmi->bsize, ss_x, ss_y);
}

static TX_SIZE cc_lf_exact_lpf(cc_encoder_state_t *enc_ctx, AV1_DEBLOCKING_PARAMETERS *params,
                               ptrdiff_t mode_step, int edge_dir,
                               uint32_t x, uint32_t y, int plane) {
    static const int tx_dim_to_filter_length[TX_SIZES] = { 4, 8, 14, 14, 14 };
    params->filter_length = 0;
    const int scale_horz = (plane > 0);
    const int scale_vert = (plane > 0);
    const uint32_t width = (uint32_t)enc_ctx->recon_yuv->width[plane];
    const uint32_t height = (uint32_t)enc_ctx->recon_yuv->height[plane];
    if ((width <= x) || (height <= y)) return TX_4X4;

    const int mi_row = scale_vert | ((y << scale_vert) >> MI_SIZE_LOG2);
    const int mi_col = scale_horz | ((x << scale_horz) >> MI_SIZE_LOG2);
    if (mi_row >= enc_ctx->mi_height || mi_col >= enc_ctx->mi_width) return TX_INVALID;
    const int grid_idx = mi_row * enc_ctx->mi_grid_base_stride + mi_col;
    MB_MODE_INFO *mbmi = enc_ctx->mi_grid_base[grid_idx];
    if (mbmi == NULL) return TX_INVALID;

    const TX_SIZE ts = cc_lf_exact_ts(enc_ctx, mbmi, mi_row, mi_col, plane, scale_horz, scale_vert);
    const uint32_t coord = (VERT_EDGE == edge_dir) ? x : y;
    const uint32_t transform_masks = (edge_dir == VERT_EDGE) ? (tx_size_wide[ts] - 1)
                                                             : (tx_size_high[ts] - 1);
    if (coord & transform_masks) return ts;

    const uint32_t curr_level = enc_ctx->lf_info.lvl[plane][0][edge_dir][mbmi->ref_frame[0]][mode_lf_lut[mbmi->mode]];
    const int curr_skipped = mbmi->skip_txfm && is_inter_block(mbmi);
    uint32_t level = curr_level;
    const ptrdiff_t prev_idx = (ptrdiff_t)grid_idx - mode_step;
    if (coord && prev_idx >= 0) {
        MB_MODE_INFO *mi_prev = enc_ctx->mi_grid_base[prev_idx];
        if (mi_prev == NULL) return TX_INVALID;
        const int pv_row = (VERT_EDGE == edge_dir) ? mi_row : (mi_row - (1 << scale_vert));
        const int pv_col = (VERT_EDGE == edge_dir) ? (mi_col - (1 << scale_horz)) : mi_col;
        const TX_SIZE pv_ts = cc_lf_exact_ts(enc_ctx, mi_prev, pv_row, pv_col, plane, scale_horz, scale_vert);
        const uint32_t pv_lvl = enc_ctx->lf_info.lvl[plane][0][edge_dir][mi_prev->ref_frame[0]][mode_lf_lut[mi_prev->mode]];
        const int pv_skip_txfm = mi_prev->skip_txfm && is_inter_block(mi_prev);
        const BLOCK_SIZE pb = get_plane_block_size(mbmi->bsize, scale_horz, scale_vert);
        const int prediction_masks = (edge_dir == VERT_EDGE) ? (block_size_wide[pb] - 1)
                                                             : (block_size_high[pb] - 1);
        const int pu_edge = !(coord & prediction_masks);
        if ((curr_level || pv_lvl) && (!pv_skip_txfm || !curr_skipped || pu_edge)) {
            const int dim = (VERT_EDGE == edge_dir)
                                ? AOMMIN(tx_size_wide_unit_log2[ts], tx_size_wide_unit_log2[pv_ts])
                                : AOMMIN(tx_size_high_unit_log2[ts], tx_size_high_unit_log2[pv_ts]);
            if (plane) {
                params->filter_length = (dim == 0) ? 4 : 6;
            } else {
                params->filter_length = tx_dim_to_filter_length[dim];
            }
            level = curr_level ? curr_level : pv_lvl;
        }
    }
    if (params->filter_length) params->lfthr = enc_ctx->lf_info.lfthr + level;
    return ts;
}

static void cc_loop_filter_frame_exact_impl(cc_encoder_state_t *enc_ctx) {
    cc_loop_filter_frame_init(enc_ctx, 0, 3);
    for (int plane = 0; plane < 3; ++plane) {
        if (plane == 0 && !enc_ctx->lf.filter_level[0] && !enc_ctx->lf.filter_level[1]) continue;
        if (plane == 1 && !enc_ctx->lf.filter_level_u) continue;
        if (plane == 2 && !enc_ctx->lf.filter_level_v) continue;
        const int ss = (plane > 0);
        const int dst_stride = enc_ctx->recon_yuv->stride[plane];
        const int plane_mi_rows = (enc_ctx->mi_height + (1 << ss) - 1) >> ss;
        const int plane_mi_cols = (enc_ctx->mi_width + (1 << ss) - 1) >> ss;
        const ptrdiff_t mode_step_v = (ptrdiff_t)(1 << ss);
        const ptrdiff_t mode_step_h = (ptrdiff_t)enc_ctx->mi_grid_base_stride << ss;

        for (uint32_t pmi_row = 0; pmi_row < (uint32_t)plane_mi_rows; ++pmi_row) {
            const uint32_t curr_y = pmi_row * MI_SIZE;
            for (uint32_t x = 0; x < (uint32_t)plane_mi_cols;) {
                const uint32_t curr_x = x * MI_SIZE;
                AV1_DEBLOCKING_PARAMETERS params;
                memset(&params, 0, sizeof(params));
                TX_SIZE ts = cc_lf_exact_lpf(enc_ctx, &params, mode_step_v, VERT_EDGE, curr_x, curr_y, plane);
                if (ts == TX_INVALID) { params.filter_length = 0; ts = TX_4X4; }
                uint8_t *pblock = enc_ctx->recon_yuv->frame[plane] + curr_y * dst_stride + curr_x;
                cc_filter_vert(enc_ctx, pblock, dst_stride, &params);
                x += tx_size_wide_unit[ts];
            }
        }

        for (uint32_t pmi_col = 0; pmi_col < (uint32_t)plane_mi_cols; ++pmi_col) {
            const uint32_t curr_x = pmi_col * MI_SIZE;
            for (uint32_t y = 0; y < (uint32_t)plane_mi_rows;) {
                const uint32_t curr_y = y * MI_SIZE;
                AV1_DEBLOCKING_PARAMETERS params;
                memset(&params, 0, sizeof(params));
                TX_SIZE ts = cc_lf_exact_lpf(enc_ctx, &params, mode_step_h, HORZ_EDGE, curr_x, curr_y, plane);
                if (ts == TX_INVALID) { params.filter_length = 0; ts = TX_4X4; }
                uint8_t *pblock = enc_ctx->recon_yuv->frame[plane] + curr_y * dst_stride + curr_x;
                cc_filter_horz(enc_ctx, pblock, dst_stride, &params);
                y += tx_size_high_unit[ts];
            }
        }
    }
}

void cc_loop_filter_frame(cc_encoder_state_t *enc_ctx)
{
    cc_loop_filter_frame_exact_impl(enc_ctx);
}
int cc_analysis_sb(
int block_x,
int block_y,
int block_size,
cc_encoder_state_t *enc_ctx)
{
    int ret=0,plane=0;
    int block_y_pixel =((block_y)>>(plane>0));
    int block_x_pixel =((block_x)>>(plane>0));

    unsigned char *yuv =enc_ctx->cur_yuv->frame[plane];
    unsigned char *pblock =yuv+block_y_pixel*enc_ctx->cur_yuv->stride[plane]+block_x_pixel;
    int src_stride =enc_ctx->cur_yuv->stride[plane];

    if(enc_ctx->current_frame.frame_type==KEY_FRAME)
    {
        int dst_avg = 128;
        for(int j=0;j<16;j++)
        {
            for(int i=0;i<16;i++)
            {
                int src_avg = aom_avg_4x4(pblock + j*4 * src_stride + i*4, src_stride);
                
                int sum = src_avg - dst_avg;
                
                enc_ctx->sum_square_error[j][i]=sum * sum;
                enc_ctx->sum_error[j][i]=sum;
            }
        }
    }
    else
    {
        unsigned char *yuv_ref =enc_ctx->last_yuv->frame[plane];
        unsigned char *pblock_ref =yuv_ref+block_y_pixel*enc_ctx->last_yuv->stride[plane]+block_x_pixel;
        int ref_stride =enc_ctx->last_yuv->stride[plane];

        for(int j=0;j<16;j++)
        {
            for(int i=0;i<16;i++)
            {
                int src_avg = aom_avg_4x4(pblock + j*4 * src_stride + i*4, src_stride);
                int dst_avg = aom_avg_4x4(pblock_ref + j*4 * ref_stride + i*4, ref_stride);
                
                int sum = src_avg - dst_avg;
                
                enc_ctx->sum_square_error[j][i]=sum * sum;
                enc_ctx->sum_error[j][i]=sum;
            }
        }
    }
    
    return ret;
}
int cc_encode_block(
int block_x,
int block_y,
int block_size,
cc_encoder_state_t *enc_ctx)
{
    int err = 0;
    int q_index = 128;
//    int p4x4=((block_x+ccAv1->pccAv1_SB->sb_x)>>2)+((block_y+ccAv1->pccAv1_SB->sb_y)>>2)*ccAv1->mi_grid_base_stride;
    int p4x4=((block_x)>>2)+((block_y)>>2)*enc_ctx->mi_grid_base_stride;

    q_index = AOMMAX(1, enc_ctx->quant_params.base_qindex);
    
    
    
    for(int j=0;j<block_size>>2;j++)
        for(int i=0;i<block_size>>2;i++)
        {
//            ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->bsize =subsize_lookup[0][(int)(log2(block_size>>2))];
            enc_ctx->mi_grid_base[p4x4+i+j*enc_ctx->mi_grid_base_stride]->current_qindex=q_index;
        }
    if(enc_ctx->current_frame.frame_type==KEY_FRAME)
    {
        err = cc_intra_block_prediction(block_x,block_y,block_size,enc_ctx);
    }
    else
    {
//        err = intra_prediction(block_x,block_y,block_size,ccAv1);
        err = cc_inter_block_prediction(block_x,block_y,block_size,enc_ctx);
    }

    return err;
}

static uint64_t cc_encode_calc_ssd(int block_x, int block_y, int block_size, cc_encoder_state_t *enc_ctx)
{
    uint64_t sum = 0;
    for (int plane = 0; plane < 3; ++plane) {
        const int ss = (plane > 0);
        const int stride = enc_ctx->recon_yuv->stride[plane];
        const int src_stride = enc_ctx->cur_yuv->stride[plane];
        uint8_t *cur_byte_ptr = enc_ctx->cur_yuv->frame[plane] + (block_y >> ss) * src_stride + (block_x >> ss);
        uint8_t *rec_byte_ptr = enc_ctx->recon_yuv->frame[plane] + (block_y >> ss) * stride + (block_x >> ss);
        const int w = block_size >> ss, h = block_size >> ss;
        sum += (uint64_t)aom_sse(cur_byte_ptr, src_stride, rec_byte_ptr, stride, w, h);
    }
    return sum;
}

static void cc_copy_context(PARTITION_CONTEXT* dst_part,ENTROPY_CONTEXT* dst_entropy0,ENTROPY_CONTEXT* dst_entropy1,ENTROPY_CONTEXT* dst_entropy2,TXFM_CONTEXT* dst_txfm,PARTITION_CONTEXT* src_part,ENTROPY_CONTEXT *src_entropy0,ENTROPY_CONTEXT *src_entropy1,ENTROPY_CONTEXT *src_entropy2,TXFM_CONTEXT* src_txfm,int length)
{
    memcpy(dst_part,src_part,sizeof(PARTITION_CONTEXT)*length);
    memcpy(dst_entropy0,src_entropy0,sizeof(ENTROPY_CONTEXT)*length);
    memcpy(dst_entropy1,src_entropy1,sizeof(ENTROPY_CONTEXT)*(length>>1));
    memcpy(dst_entropy2,src_entropy2,sizeof(ENTROPY_CONTEXT)*(length>>1));
    memcpy(dst_txfm,src_txfm,sizeof(TXFM_CONTEXT)*length);
}

typedef struct {
    od_ec_enc ec_ckpt;
    FRAME_CONTEXT fc;
    PARTITION_CONTEXT lp[MAX_MIB_SIZE], tp[MAX_MIB_SIZE];
    ENTROPY_CONTEXT le[MAX_MB_PLANE][MAX_MIB_SIZE], te[MAX_MB_PLANE][MAX_MIB_SIZE];
    TXFM_CONTEXT lt[MAX_MIB_SIZE], tt[MAX_MIB_SIZE];
    MB_MODE_INFO mi[16][16];
    int block_x, block_y, mi_cols, mi_rows;
    int save_fc, copy_mi, check_bounds;
} cc_context_guard_t;

static void cc_context_guard_save(cc_context_guard_t *g, cc_encoder_state_t *enc_ctx, int block_x, int block_y,
                                  int mi_cols, int mi_rows, int save_fc, int copy_mi, int check_bounds) {
    g->block_x = block_x; g->block_y = block_y;
    g->mi_cols = mi_cols; g->mi_rows = mi_rows;
    g->save_fc = save_fc; g->copy_mi = copy_mi; g->check_bounds = check_bounds;
    od_ec_enc_checkpoint(&g->ec_ckpt, &enc_ctx->w->ec);
    if (save_fc) memcpy(&g->fc, enc_ctx->fc, sizeof(FRAME_CONTEXT));
    cc_copy_context(g->lp, g->le[0], g->le[1], g->le[2], g->lt,
        enc_ctx->left_partition_context, enc_ctx->left_entropy_context[0], enc_ctx->left_entropy_context[1],
        enc_ctx->left_entropy_context[2], enc_ctx->left_txfm_context_buffer, 32);
    const int x_pos_mb = (block_x >> 6) * 16;
    cc_copy_context(g->tp, g->te[0], g->te[1], g->te[2], g->tt,
        &enc_ctx->above_contexts.partition[0][x_pos_mb], &enc_ctx->above_contexts.entropy[0][0][x_pos_mb],
        &enc_ctx->above_contexts.entropy[1][0][x_pos_mb >> 1], &enc_ctx->above_contexts.entropy[2][0][x_pos_mb >> 1],
        &enc_ctx->above_contexts.txfm[0][x_pos_mb], 16);
    if (copy_mi) {
        const int p4x4 = (block_x >> 2) + (block_y >> 2) * enc_ctx->mi_grid_base_stride;
        for (int j = 0; j < mi_rows; j++) {
            for (int i = 0; i < mi_cols; i++) {
                const int idx = p4x4 + i + j * enc_ctx->mi_grid_base_stride;
                if (!check_bounds || (((block_x >> 6) * 16 + i) < enc_ctx->mi_width &&
                                      ((block_y >> 6) * 16 + j) < enc_ctx->mi_height &&
                                      idx >= 0 && idx < enc_ctx->mi_width * enc_ctx->mi_height)) {
                    memcpy(&g->mi[j][i], enc_ctx->mi_grid_base[idx], sizeof(MB_MODE_INFO));
                }
            }
        }
    }
}

static void cc_context_guard_restore(cc_context_guard_t *g, cc_encoder_state_t *enc_ctx) {
    od_ec_enc_rollback(&enc_ctx->w->ec, &g->ec_ckpt);
    if (g->save_fc) memcpy(enc_ctx->fc, &g->fc, sizeof(FRAME_CONTEXT));
    cc_copy_context(enc_ctx->left_partition_context, enc_ctx->left_entropy_context[0],
        enc_ctx->left_entropy_context[1], enc_ctx->left_entropy_context[2], enc_ctx->left_txfm_context_buffer,
        g->lp, g->le[0], g->le[1], g->le[2], g->lt, 32);
    const int block_x = g->block_x, block_y = g->block_y;
    const int x_pos_mb = (block_x >> 6) * 16;
    cc_copy_context(&enc_ctx->above_contexts.partition[0][x_pos_mb], &enc_ctx->above_contexts.entropy[0][0][x_pos_mb],
        &enc_ctx->above_contexts.entropy[1][0][x_pos_mb >> 1], &enc_ctx->above_contexts.entropy[2][0][x_pos_mb >> 1],
        &enc_ctx->above_contexts.txfm[0][x_pos_mb], g->tp, g->te[0], g->te[1], g->te[2], g->tt, 16);
    if (g->copy_mi) {
        const int p4x4 = (block_x >> 2) + (block_y >> 2) * enc_ctx->mi_grid_base_stride;
        for (int j = 0; j < g->mi_rows; j++) {
            for (int i = 0; i < g->mi_cols; i++) {
                const int idx = p4x4 + i + j * enc_ctx->mi_grid_base_stride;
                if (!g->check_bounds || (((block_x >> 6) * 16 + i) < enc_ctx->mi_width &&
                                          ((block_y >> 6) * 16 + j) < enc_ctx->mi_height &&
                                          idx >= 0 && idx < enc_ctx->mi_width * enc_ctx->mi_height)) {
                    memcpy(enc_ctx->mi_grid_base[idx], &g->mi[j][i], sizeof(MB_MODE_INFO));
                }
            }
        }
    }
}

typedef struct {
    od_ec_enc ec_ckpt;
    PARTITION_CONTEXT lp[MAX_MIB_SIZE], tp[MAX_MIB_SIZE];
    ENTROPY_CONTEXT le[3][MAX_MIB_SIZE], te[3][MAX_MIB_SIZE];
    TXFM_CONTEXT lt[MAX_MIB_SIZE], tt[MAX_MIB_SIZE];
    MB_MODE_INFO mi[16][16];
    uint8_t rec[3][64 * 64];
    unsigned char ref_stack[sizeof(((cc_encoder_state_t *)0)->ref_mv_stack)];
    unsigned char ref_weight[sizeof(((cc_encoder_state_t *)0)->ref_mv_weight)];
    unsigned char ref_counts[sizeof(((cc_encoder_state_t *)0)->neighbors_ref_counts)];
    int refmv_count;
} cc_part_post_snap_t;

static void cc_save_post_snap(cc_part_post_snap_t *s, cc_encoder_state_t *enc_ctx, int block_x, int block_y, int mi_w, int mi_h) {
    od_ec_enc_checkpoint(&s->ec_ckpt, &enc_ctx->w->ec);
    cc_copy_context(s->lp, s->le[0], s->le[1], s->le[2], s->lt,
        enc_ctx->left_partition_context, enc_ctx->left_entropy_context[0], enc_ctx->left_entropy_context[1], enc_ctx->left_entropy_context[2], enc_ctx->left_txfm_context_buffer, 32);
    int x_pos_mb = (block_x >> 6) * 16;
    cc_copy_context(s->tp, s->te[0], s->te[1], s->te[2], s->tt,
        &enc_ctx->above_contexts.partition[0][x_pos_mb], &enc_ctx->above_contexts.entropy[0][0][x_pos_mb], &enc_ctx->above_contexts.entropy[1][0][x_pos_mb >> 1], &enc_ctx->above_contexts.entropy[2][0][x_pos_mb >> 1], &enc_ctx->above_contexts.txfm[0][x_pos_mb], 16);
    const int mi_x0 = block_x >> 2, mi_y0 = block_y >> 2;
    const int mi_mx = AOMMIN(mi_w, enc_ctx->mi_width - mi_x0), mi_my = AOMMIN(mi_h, enc_ctx->mi_height - mi_y0);
    for (int j = 0; j < mi_my; j++)
        for (int i = 0; i < mi_mx; i++) {
            int idx = (mi_x0 + i) + (mi_y0 + j) * enc_ctx->mi_grid_base_stride;
            memcpy(&s->mi[j][i], enc_ctx->mi_grid_base[idx], sizeof(MB_MODE_INFO));
        }
    for (int p = 0; p < 3; ++p) {
        const int ss = (p > 0) ? 1 : 0;
        const int wpx = (mi_w * 4) >> ss;
        const int hpx = (mi_h * 4) >> ss;
        const int st = enc_ctx->recon_yuv->stride[p];
        const uint8_t *src = enc_ctx->recon_yuv->frame[p] + (block_y >> ss) * st + (block_x >> ss);
        for (int r = 0; r < hpx; ++r) memcpy(&s->rec[p][r * (wpx > 0 ? wpx : 1)], src + r * st, (size_t)wpx);
    }
    memcpy(s->ref_stack, enc_ctx->ref_mv_stack, sizeof(s->ref_stack));
    memcpy(s->ref_weight, enc_ctx->ref_mv_weight, sizeof(s->ref_weight));
    memcpy(s->ref_counts, enc_ctx->neighbors_ref_counts, sizeof(s->ref_counts));
    s->refmv_count = enc_ctx->refmv_count;
}

static void cc_restore_post_snap(cc_part_post_snap_t *s, cc_encoder_state_t *enc_ctx, int block_x, int block_y, int mi_w, int mi_h) {
    od_ec_enc_rollback(&enc_ctx->w->ec, &s->ec_ckpt);
    cc_copy_context(enc_ctx->left_partition_context, enc_ctx->left_entropy_context[0], enc_ctx->left_entropy_context[1], enc_ctx->left_entropy_context[2], enc_ctx->left_txfm_context_buffer,
        s->lp, s->le[0], s->le[1], s->le[2], s->lt, 32);
    int x_pos_mb = (block_x >> 6) * 16;
    cc_copy_context(&enc_ctx->above_contexts.partition[0][x_pos_mb], &enc_ctx->above_contexts.entropy[0][0][x_pos_mb], &enc_ctx->above_contexts.entropy[1][0][x_pos_mb >> 1], &enc_ctx->above_contexts.entropy[2][0][x_pos_mb >> 1], &enc_ctx->above_contexts.txfm[0][x_pos_mb],
        s->tp, s->te[0], s->te[1], s->te[2], s->tt, 16);
    const int mi_x0 = block_x >> 2, mi_y0 = block_y >> 2;
    const int mi_mx = AOMMIN(mi_w, enc_ctx->mi_width - mi_x0), mi_my = AOMMIN(mi_h, enc_ctx->mi_height - mi_y0);
    for (int j = 0; j < mi_my; j++)
        for (int i = 0; i < mi_mx; i++) {
            int idx = (mi_x0 + i) + (mi_y0 + j) * enc_ctx->mi_grid_base_stride;
            memcpy(enc_ctx->mi_grid_base[idx], &s->mi[j][i], sizeof(MB_MODE_INFO));
        }
    for (int p = 0; p < 3; ++p) {
        const int ss = (p > 0) ? 1 : 0;
        const int wpx = (mi_w * 4) >> ss;
        const int hpx = (mi_h * 4) >> ss;
        const int st = enc_ctx->recon_yuv->stride[p];
        uint8_t *dst = enc_ctx->recon_yuv->frame[p] + (block_y >> ss) * st + (block_x >> ss);
        for (int r = 0; r < hpx; ++r) memcpy(dst + r * st, &s->rec[p][r * (wpx > 0 ? wpx : 1)], (size_t)wpx);
    }
    memcpy(enc_ctx->ref_mv_stack, s->ref_stack, sizeof(s->ref_stack));
    memcpy(enc_ctx->ref_mv_weight, s->ref_weight, sizeof(s->ref_weight));
    memcpy(enc_ctx->neighbors_ref_counts, s->ref_counts, sizeof(s->ref_counts));
    enc_ctx->refmv_count = s->refmv_count;
}

cc_inter_replay_entry_t *cc_get_replay_cache(cc_encoder_state_t *enc_ctx) {
    cc_rdo_scratch_t *rs = (cc_rdo_scratch_t *)enc_ctx->rdo_scratch;
    int need = enc_ctx->mi_grid_base_stride * enc_ctx->mi_height;
    if (rs->replay_cache_cap < need) {
        aom_free(rs->replay_cache);
        rs->replay_cache = (cc_inter_replay_entry_t *)aom_calloc((size_t)need, sizeof(cc_inter_replay_entry_t));
        rs->replay_cache_cap = rs->replay_cache ? need : 0;
    }
    return rs->replay_cache;
}

static uint64_t cc_trial_block_ssd(int bx, int by, int bs, cc_encoder_state_t *enc_ctx, int luma_only) {
    if (!luma_only) return cc_encode_calc_ssd(bx, by, bs, enc_ctx);
    const int st = enc_ctx->cur_yuv->stride[0];
    const uint8_t *src = enc_ctx->cur_yuv->frame[0] + by * st + bx;
    const int rst = enc_ctx->recon_yuv->stride[0];
    const uint8_t *rec = enc_ctx->recon_yuv->frame[0] + by * rst + bx;
    return (uint64_t)((double)aom_sse(src, st, rec, rst, bs, bs) * 2.0);
}

static int cc_trial_partition_search(
int block_x,
int block_y,
int block_size,
cc_encoder_state_t *enc_ctx)
{
    const int depth_idx = enc_ctx->tree_depth++;
    const uint32_t start_tell = od_ec_enc_tell(&enc_ctx->w->ec);
    const int fm_trial = (enc_ctx->fast_mode && enc_ctx->encoding_stage == 0);
    if (fm_trial) cc_init_rate_cost_lut();
    const unsigned long long fr_base = enc_ctx->w->rate_acc;
    int none_split_bits,split_bits;
    uint64_t none_split_ssd,split_ssd;
    int64_t none_split_rd,split_rd;
    cc_context_guard_t guard;
    cc_part_post_snap_t post_s;
    const int mi_x0 = block_x >> 2, mi_y0 = block_y >> 2;
    const int mi_w = block_size >> 2, mi_h = block_size >> 2;
    const int tmx = AOMMIN(mi_w, enc_ctx->mi_width - mi_x0), tmy = AOMMIN(mi_h, enc_ctx->mi_height - mi_y0);
    const int ml_ns_agg = 2, ml_so_agg = 3;
    const float ml_ns_off = (enc_ctx->fast_mode == 1) ? 1.2f : ((enc_ctx->fast_mode == 2) ? 0.5f : 0.0f);
    const float ml_so_off = (enc_ctx->fast_mode == 1) ? 0.3f : ((enc_ctx->fast_mode == 2) ? 0.6f : 0.5f);
    int ml_no_split = 0, ml_skip_none = 0;
    if (enc_ctx->current_frame.frame_type != KEY_FRAME &&
        block_size >= 16 &&
        block_x + block_size <= enc_ctx->width && block_y + block_size <= enc_ctx->height) {
        cc_sms_ml_partition_flags(enc_ctx, block_x, block_y, block_size,
                                  ml_ns_agg, ml_ns_off, ml_so_agg, ml_so_off,
                                  &ml_no_split, &ml_skip_none);
    }
    const int do_prune = ml_no_split;

    cc_context_guard_save(&guard, enc_ctx, block_x, block_y, tmx, tmy, !fm_trial, !ml_skip_none, 0);

    cc_rdo_scratch_t *rrs = (cc_rdo_scratch_t *)enc_ctx->rdo_scratch;
    cc_inter_replay_entry_t *rcache = (enc_ctx->encoding_stage == 0 && depth_idx < 4 && !ml_skip_none) ? cc_get_replay_cache(enc_ctx) : NULL;
    if (!ml_skip_none) {
        if (fm_trial) enc_ctx->w->rate_on = 1;
        cc_encode_block(block_x,block_y,block_size,enc_ctx);
        if (fm_trial) enc_ctx->w->rate_on = 0;
        if (rcache) {
            int nn = 0;
            for (int j = 0; j < mi_h; j++)
                for (int i = 0; i < mi_w; i++) {
                    int idx = (mi_x0 + i) + (mi_y0 + j) * enc_ctx->mi_grid_base_stride;
                    if (nn < 256 && (mi_x0 + i) < enc_ctx->mi_width && (mi_y0 + j) < enc_ctx->mi_height) {
                        rrs->replay_none_idx[depth_idx][nn] = idx;
                        rrs->replay_none_buf[depth_idx][nn] = rcache[idx];
                        nn++;
                    }
                }
            rrs->replay_none_n[depth_idx] = nn;
        }
        none_split_ssd = cc_trial_block_ssd(block_x, block_y, block_size, enc_ctx, fm_trial);
        none_split_bits = fm_trial ? (int)((enc_ctx->w->rate_acc - fr_base + 128) >> 8)
                                   : (int)((int)od_ec_enc_tell(&enc_ctx->w->ec) - (int)start_tell);
        cc_save_post_snap(&post_s, enc_ctx, block_x, block_y, mi_w, mi_h);
    } else {
        none_split_ssd = 0;
        none_split_bits = 0;
    }

    cc_context_guard_restore(&guard, enc_ctx);

    const unsigned long long fr_after_none = enc_ctx->w->rate_acc;
    const int q = av1_dc_quant_QTX(enc_ctx->quant_params.base_qindex, 0, 8);
    const double mult = (enc_ctx->current_frame.frame_type == KEY_FRAME) ? (3.3 + 0.0015 * q) : (3.2 + 0.0015 * q);
    const double rdmult = 0.06 * (double)q * (double)q * mult;
    none_split_rd = (int64_t)((double)none_split_bits * rdmult + (double)none_split_ssd * 128.0);

    int split_aborted = 0;
    block_size>>=1;
    if (!do_prune) {
        uint64_t part_ssd = 0;
        for(int j=0;j<2 && !split_aborted;j++){
            for(int i=0;i<2;i++){
                if(block_size>8){
                    cc_trial_partition_search(block_x+i*block_size,block_y+j*block_size,block_size,enc_ctx);
                }
                else{
                    if (fm_trial) enc_ctx->w->rate_on = 1;
                    cc_encode_block(block_x+i*block_size,block_y+j*block_size,block_size,enc_ctx);
                    if (fm_trial) enc_ctx->w->rate_on = 0;
                    cc_update_partition_context(enc_ctx, (block_y+j*block_size)>>2,(block_x+i*block_size)>>2, cc_get_bsize(block_size));
                }
                if (!ml_skip_none) {
                    part_ssd += cc_trial_block_ssd(block_x+i*block_size, block_y+j*block_size, block_size, enc_ctx, fm_trial);
                    const int part_bits = fm_trial ? (int)((enc_ctx->w->rate_acc - fr_after_none + 128) >> 8)
                                               : (int)((int)od_ec_enc_tell(&enc_ctx->w->ec) - (int)start_tell);
                    const int64_t part_rd = (int64_t)((double)part_bits * rdmult + (double)part_ssd * 128.0);
                    if (part_rd >= none_split_rd) { split_aborted = 1; break; }
                }
            }
        }
    }
    block_size<<=1;
    if (split_aborted) {
        split_ssd = 0;
        split_bits = 0;
        split_rd = INT64_MAX;
    } else {
        split_ssd = cc_trial_block_ssd(block_x, block_y, block_size, enc_ctx, fm_trial);
        split_bits = fm_trial ? (int)((enc_ctx->w->rate_acc - fr_after_none + 128) >> 8)
                                   : (int)((int)od_ec_enc_tell(&enc_ctx->w->ec) - (int)start_tell);
        split_rd = (int64_t)((double)split_bits * rdmult + (double)split_ssd * 128.0);
    }
    if (do_prune) split_rd = INT64_MAX;
    if (ml_skip_none) none_split_rd = INT64_MAX;

    int size;
    if(split_rd<none_split_rd){
        size = (block_size>>1);
        if(block_size<=16){
            for(int j=0;j<block_size>>2;j++)
                for(int i=0;i<block_size>>2;i++){
                    enc_ctx->partition[((block_y>>2)%16)+j][((block_x>>2)%16)+i]=size;
                }
        }

    }
    else{
        cc_restore_post_snap(&post_s, enc_ctx, block_x, block_y, mi_w, mi_h);
        if (rcache) {
            for (int k = 0; k < rrs->replay_none_n[depth_idx]; ++k)
                rcache[rrs->replay_none_idx[depth_idx][k]] = rrs->replay_none_buf[depth_idx][k];
        }
        cc_update_partition_context(enc_ctx, (block_y)>>2,(block_x)>>2, cc_get_bsize(block_size));

        size = block_size;
        for(int j=0;j<block_size>>2;j++)
            for(int i=0;i<block_size>>2;i++){
                enc_ctx->partition[((block_y>>2)%16)+j][((block_x>>2)%16)+i]=size;
            }
    }
    if (!fm_trial) memcpy(enc_ctx->fc, &guard.fc, sizeof(FRAME_CONTEXT));
    enc_ctx->tree_depth--;
    return 0;
}

PARTITION_TYPE cc_get_partition_depth_first(
                  int block_x,
                  int block_y,
                  int block_size,
                  cc_encoder_state_t *enc_ctx)
{
    PARTITION_TYPE partition = PARTITION_NONE;
    
    if(block_size==64){
        cc_context_guard_t guard;
        cc_context_guard_save(&guard, enc_ctx, block_x, block_y, 16, 16, 1, 1, 1);

        enc_ctx->encoding_stage = 0;
        enc_ctx->w->ec.count_only = 1;
        cc_trial_partition_search(block_x, block_y, block_size, enc_ctx);

        cc_context_guard_restore(&guard, enc_ctx);
        enc_ctx->encoding_stage = 1;
        enc_ctx->w->ec.count_only = 0;
    }
    if(enc_ctx->partition[((block_y>>2)%16)][((block_x>>2)%16)]!=block_size)
        partition=PARTITION_SPLIT;
    return partition;
}
