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



extern size_t av1_obu_memmove(size_t obu_header_size, size_t obu_payload_size,uint8_t *data);

extern int cc_write_uncompressed_header_obu(
                                            ccAv1_s * enc_handle,
                                            struct aom_write_bit_buffer *saved_wb,
                                            struct aom_write_bit_buffer *wb);

extern uint32_t cc_write_tile_group_header(uint8_t *const dst, int start_tile,
                                           int end_tile, int tiles_log2,
                                           int tile_start_and_end_present_flag);

extern int get_refresh_idx(RefFrameMapPair ref_frame_map_pairs[REF_FRAMES],
                                  int update_arf,
                                  int cur_frame_disp);

extern  const int16_t ac_qlookup_QTX[QINDEX_RANGE];
extern void update_sharpness(loop_filter_info_n *lfi, int sharpness_lvl);

extern const SEG_LVL_FEATURES seg_lvl_lf_lut[MAX_MB_PLANE][2];

extern int kf_low_motion_minq_8[QINDEX_RANGE];
extern int kf_high_motion_minq_8[QINDEX_RANGE];

extern int cc_encode_SB(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
extern BLOCK_SIZE getBsize(int block_size);

#if DUMP_DATA
extern FILE *dumpData;
#endif
#if (DEBUG_MODE==2)
extern FILE *debugData;
#endif

void cc_updata_ref_frame(ccAv1_s *ccAv1)
{
    for(int i=0;i<3;i++)
    {
        memcpy(ccAv1->pRef_frame->pYUV[i],ccAv1->pRecon_frame->pYUV[i],ccAv1->pRecon_frame->stride[i]*(ccAv1->pRecon_frame->height[i]+2*ccAv1->pRecon_frame->padding[i]));
    }
//    for(int i=0;i<3;i++)
//    {
//        ccAv1->pRef_frame->pYUV[i]=ccAv1->pRecon_frame->pYUV[i];
//        ccAv1->pRef_frame->frame[i]=ccAv1->pRecon_frame->frame[i];
//        ccAv1->pRef_frame->width[i]=ccAv1->pRecon_frame->width[i];
//        ccAv1->pRef_frame->height[i]=ccAv1->pRecon_frame->height[i];
//        ccAv1->pRef_frame->stride[i]=ccAv1->pRecon_frame->width[i];
//        ccAv1->pRef_frame->padding[i]=ccAv1->pRecon_frame->padding[i];
//    }
}
void cc_frame_padding(ccAv1_frame_s *pframe)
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

int cc_write_sequence_header(ccAv1_s *ccAv1,uint8_t *dst, int *headerLength)
{
    int ret = 0;
    AV1LevelParams level_params;
    level_params.keep_level_stats = 0;
    int frame_header_count=0;

    int obu_header_size = av1_write_obu_header(
        &level_params, &frame_header_count, OBU_SEQUENCE_HEADER, 0, dst);

    int obu_payload_size = av1_write_sequence_header_obu(&(ccAv1->seq_params),dst+obu_header_size);
    size_t length_field_size =
        av1_obu_memmove(obu_header_size, obu_payload_size, dst);
    av1_write_uleb_obu_size(obu_header_size, obu_payload_size, dst);
    *headerLength =(int)(obu_header_size + obu_payload_size + length_field_size);

    return ret;
}

int cc_encoder_set(ccAv1_s *ccAv1)
{
//    ccAv1->quant_params.base_qindex = 32;
    ccAv1->starting_buffer_level = ccAv1->target_bandwidth*4;
    ccAv1->optimal_buffer_level = ccAv1->target_bandwidth*5;
    ccAv1->bits_off_target = ccAv1->starting_buffer_level;
    ccAv1->features.allow_screen_content_tools = true;

    ccAv1->show_frame = 1;
    ccAv1->superres_scale_denominator = SCALE_NUMERATOR;
    ccAv1->superres_upscaled_width = ccAv1->render_width =  ccAv1->width;
    ccAv1->superres_upscaled_height = ccAv1->render_height =  ccAv1->height;
    ccAv1->features.refresh_frame_context = REFRESH_FRAME_CONTEXT_BACKWARD;
    ccAv1->features.disable_cdf_update = false;
    ccAv1->features.primary_ref_frame = 0;
    ccAv1->features.switchable_motion_mode = false;
    ccAv1->features.allow_warped_motion = false;
    ccAv1->features.interp_filter = SWITCHABLE;
    ccAv1->features.allow_high_precision_mv = true;
    
    
    ccAv1->lf.filter_level[0] = 1;
    ccAv1->lf.filter_level[1] = 1;
    ccAv1->lf.filter_level_u = 1;
    ccAv1->lf.filter_level_v = 1;
    ccAv1->lf.mode_ref_delta_enabled = 1;
    
    ccAv1->cdef_info.cdef_damping = 3;
    ccAv1->cdef_info.cdef_bits = 1;
    ccAv1->cdef_info.nb_cdef_strengths = 2;
    ccAv1->cdef_info.cdef_strengths[0] = 0;
    ccAv1->cdef_info.cdef_uv_strengths[0] = 2;
    ccAv1->cdef_info.cdef_strengths[1] = 2;
    ccAv1->cdef_info.cdef_uv_strengths[1] = 0;

    ccAv1->features.tx_mode =TX_MODE_LARGEST;
    
    for (int ref_frame = 0; ref_frame < REF_FRAMES; ref_frame++) {
        ccAv1->ref_frame_map[ref_frame]=NULL;
    }

    
    return 0;
}

int cc_write_frame_header(ccAv1_s *ccAv1,PackBSParams *ppack_bs_params, uint8_t *tile_data_curr, int *headerLength)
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

    ppack_bs_params->curr_tg_hdr_size += cc_write_uncompressed_header_obu(ccAv1, ppack_bs_params->saved_wb, &wb);
    ppack_bs_params->curr_tg_hdr_size += cc_write_tile_group_header(
        wb.bit_buffer + *ppack_bs_params->total_size, 0,0,0, 0);

    if(ppack_bs_params->curr_tg_hdr_size>0){
        memcpy(ppack_bs_params->dst,ppack_bs_params->tile_data_curr,ppack_bs_params->curr_tg_hdr_size);
        *headerLength = ppack_bs_params->curr_tg_hdr_size;
        ppack_bs_params->dst += ppack_bs_params->curr_tg_hdr_size;
    }
    return *headerLength;
}
int cc_get_ref_frame_map_idx(ccAv1_s *ccAv1,
                                        const MV_REFERENCE_FRAME ref_frame) {
  return (ref_frame >= LAST_FRAME && ref_frame <= EXTREF_FRAME)
             ? ccAv1->remapped_ref_idx[ref_frame - LAST_FRAME]
             : INVALID_IDX;
}
RefCntBuffer *cc_get_ref_frame_buf(
            ccAv1_s *ccAv1, const MV_REFERENCE_FRAME ref_frame) {
  const int map_idx = cc_get_ref_frame_map_idx(ccAv1, ref_frame);
  return (map_idx != INVALID_IDX) ? ccAv1->ref_frame_map[map_idx] : NULL;
}

int cc_inter_frame_update_refframes(ccAv1_s *ccAv1)
{
    int wanted_fb = ccAv1->fb_of_context_type[0];
    (void)wanted_fb;
    if(ccAv1->current_frame.frame_type == KEY_FRAME)
    {
        ccAv1->features.primary_ref_frame=PRIMARY_REF_NONE;
        return 0;
    }

    int primary_ref_frame = PRIMARY_REF_NONE;
    for (int ref_frame = LAST_FRAME; ref_frame <= ALTREF_FRAME; ref_frame++) {
      if (cc_get_ref_frame_map_idx(ccAv1, ref_frame) == wanted_fb) {
        primary_ref_frame = ref_frame - LAST_FRAME;
      }
    }
#if DUMP_DATA
    fprintf(dumpData,"remapped_ref_idx:\n" );
    for(int i=0;i<REF_FRAMES;i++)
        fprintf(dumpData,"%4d,", ccAv1->remapped_ref_idx[i]);
    fprintf(dumpData,"\n primary_ref_frame %d,wanted_fb %d\n", primary_ref_frame,wanted_fb);
    fflush(dumpData);
#endif
    ccAv1->features.primary_ref_frame=primary_ref_frame;
    return 0;
}
void cc_init_ref_map_pair(
  ccAv1_s *ccAv1, RefFrameMapPair ref_frame_map_pairs[REF_FRAMES]) {
  if (ccAv1->update_type[ccAv1->gf_frame_index] == KF_UPDATE) {
    memset(ref_frame_map_pairs, -1, sizeof(*ref_frame_map_pairs) * REF_FRAMES);
    return;
  }
#if DUMP_DATA
    if(1)
    {
        fprintf(dumpData,"ref_frame_map :\n");
        for (int map_idx = 0; map_idx < REF_FRAMES; map_idx++)
        {
            if(ccAv1->ref_frame_map[map_idx]!=NULL)
                fprintf(dumpData,"%4d, ",ccAv1->ref_frame_map[map_idx]->ref_count);
        }
        fprintf(dumpData,"\n");
        fflush(dumpData);
    }
#endif
  memset(ref_frame_map_pairs, 0, sizeof(*ref_frame_map_pairs) * REF_FRAMES);
  for (int map_idx = 0; map_idx < REF_FRAMES; map_idx++) {
    // Get reference frame buffer.
    const RefCntBuffer *const buf = ccAv1->ref_frame_map[map_idx];
    if (ref_frame_map_pairs[map_idx].disp_order == -1) continue;
    if (buf == NULL) {
      ref_frame_map_pairs[map_idx].disp_order = -1;
      ref_frame_map_pairs[map_idx].pyr_level = -1;
      continue;
    } else if (buf->ref_count > 1) {
      // Once the keyframe is coded, the slots in ref_frame_map will all
      // point to the same frame. In that case, all subsequent pointers
      // matching the current are considered "free" slots. This will find
      // the next occurrence of the current pointer if ref_count indicates
      // there are multiple instances of it and mark it as free.
      for (int idx2 = map_idx + 1; idx2 < REF_FRAMES; ++idx2) {
        const RefCntBuffer *const buf2 = ccAv1->ref_frame_map[idx2];
        if (buf2 == buf) {
          ref_frame_map_pairs[idx2].disp_order = -1;
          ref_frame_map_pairs[idx2].pyr_level = -1;
        }
      }
    }
    ref_frame_map_pairs[map_idx].disp_order = (int)buf->display_order_hint;
    ref_frame_map_pairs[map_idx].pyr_level = buf->pyramid_level;
  }
    
}
extern void av1_get_ref_frames(RefFrameMapPair ref_frame_map_pairs[REF_FRAMES],
                               int cur_frame_disp,
                               int remapped_ref_idx[REF_FRAMES]);
const MV_REFERENCE_FRAME
    cc_ref_frame_priority_order[INTER_REFS_PER_FRAME] = {
      LAST_FRAME,    ALTREF_FRAME, BWDREF_FRAME, GOLDEN_FRAME,
      ALTREF2_FRAME, LAST2_FRAME,  LAST3_FRAME,
    };

int cc_get_ref_frame_flags(ccAv1_s *ccAv1,const YV12_BUFFER_CONFIG *ref_frames[INTER_REFS_PER_FRAME])
{
    int flags = 73;
    (void)ccAv1;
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

int cc_manage_refframes(ccAv1_s *ccAv1)
{
    const RefCntBuffer *ref_frames[INTER_REFS_PER_FRAME];
    const YV12_BUFFER_CONFIG *ref_frame_buf[INTER_REFS_PER_FRAME];

    for (int i = 0; i < REF_FRAMES; i++) {
        ccAv1->remapped_ref_idx[i] = 0;
        ccAv1->refresh[i] = 0;
    }
    ccAv1->remapped_ref_idx[LAST_FRAME - LAST_FRAME] = 0;
    ccAv1->remapped_ref_idx[GOLDEN_FRAME - LAST_FRAME] = 1;

    for (int i = 0; i < INTER_REFS_PER_FRAME; ++i) {
      ref_frames[i] = cc_get_ref_frame_buf(ccAv1, ref_frame_priority_order[i]);
      ref_frame_buf[i] = ref_frames[i] != NULL ? &ref_frames[i]->buf : NULL;
    }
    ccAv1->ref_frame_flags = cc_get_ref_frame_flags(ccAv1, ref_frame_buf);

    if (ccAv1->current_frame.frame_type == KEY_FRAME) {
        ccAv1->current_frame.refresh_frame_flags = SELECT_ALL_BUF_SLOTS;
    } else {
        int rmask = (1 << 0);
        if (ccAv1->frame_number > 0 && (ccAv1->frame_number % 16) == 0)
            rmask |= (1 << 1);
        ccAv1->current_frame.refresh_frame_flags = rmask;
    }

    return 0;
}
void cc_assign_frame_buffer_p(RefCntBuffer **lhs_ptr,
                                         RefCntBuffer *rhs_ptr) {
  RefCntBuffer *const old_ptr = *lhs_ptr;
  if (old_ptr != NULL) {
    assert(old_ptr->ref_count > 0);
    // One less reference to the buffer at 'old_ptr', so decrease ref count.
    --old_ptr->ref_count;
#if DUMP_DATA
      if(1)
      {
      fprintf(dumpData,"assign_frame_buffer_p: old_ptr->ref_count %d :\n",old_ptr->ref_count);
      }
#endif
  }

  *lhs_ptr = rhs_ptr;
  // One more reference to the buffer at 'rhs_ptr', so increase ref count.
  ++rhs_ptr->ref_count;
}
int cc_refresh_reference_frames(ccAv1_s *ccAv1)
{
    for (int ref_frame = 0; ref_frame < REF_FRAMES; ref_frame++) {
      if (((ccAv1->current_frame.refresh_frame_flags >> ref_frame) & 1) == 1) {
          cc_assign_frame_buffer_p(&ccAv1->ref_frame_map[ref_frame], ccAv1->cur_frame);
      }
    }
    return 0;
}
int cc_get_free_fb(ccAv1_s *ccAv1) {
  RefCntBuffer *const frame_bufs = ccAv1->buffer_pool->frame_bufs;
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
int cc_assign_cur_frame_new_fb(ccAv1_s *ccAv1)
{
    if (ccAv1->cur_frame != NULL) {
      --ccAv1->cur_frame->ref_count;
#if DUMP_DATA
        if(1)
        {
        fprintf(dumpData,"assign_cur_frame_new_fb: cur_frame->ref_count %d :\n",ccAv1->cur_frame->ref_count);
        }
#endif
        ccAv1->cur_frame = NULL;
    }

    // Assign a new framebuffer
    const int new_fb_idx = cc_get_free_fb(ccAv1);
    if (new_fb_idx == INVALID_IDX) return NULL;

    ccAv1->cur_frame = &ccAv1->buffer_pool->frame_bufs[new_fb_idx];
//    ccAv1->cur_frame->buf.buf_8bit_valid = 0;
    av1_zero(ccAv1->cur_frame->interp_filter_selected);
    return ccAv1->cur_frame;
}
int cc_get_free_ref_map_index(RefFrameMapPair ref_map_pairs[REF_FRAMES]) {
  for (int idx = 0; idx < REF_FRAMES; ++idx)
    if (ref_map_pairs[idx].disp_order == -1) return idx;
  return INVALID_IDX;
}

int cc_av1_get_refresh_frame_flags(ccAv1_s *ccAv1,RefFrameMapPair ref_frame_map_pairs[REF_FRAMES])
{
    int refresh_mask = 0;
#if DUMP_DATA
    if(0)
    {
        fprintf(dumpData,"av1_get_refresh_frame_flags: ref_map_pairs");
        for (int idx = 0; idx < REF_FRAMES; ++idx)
          fprintf(dumpData,"%4d, ",ref_frame_map_pairs[idx].disp_order);
        fprintf(dumpData,"\n");

    }
#endif
    if (ccAv1->update_type[ccAv1->gf_frame_index] == KF_UPDATE)
    {
        ccAv1->current_frame.refresh_frame_flags  = SELECT_ALL_BUF_SLOTS;
    }
    else
    {
        for (unsigned int i = 0; i < INTER_REFS_PER_FRAME; i++) {
          int ref_frame_map_idx = ccAv1->remapped_ref_idx[i];
          refresh_mask |= ccAv1->refresh[ref_frame_map_idx]
                          << ref_frame_map_idx;
        }
        ccAv1->current_frame.refresh_frame_flags =refresh_mask;
//        int free_fb_index = cc_get_free_ref_map_index(ref_frame_map_pairs);
//        if (free_fb_index != INVALID_IDX) {
//          refresh_mask = 1 << free_fb_index;
//            ccAv1->current_frame.refresh_frame_flags  =  refresh_mask;
//        }
//        else{
//            int refresh_idx =
//            get_refresh_idx(ref_frame_map_pairs, 0,ccAv1->frame_number);
//            ccAv1->current_frame.refresh_frame_flags  = (1 << refresh_idx);
//        }
    }
    return 0;
}
int cc_update_fb_of_context_type(ccAv1_s *ccAv1)
{
    const int current_frame_ref_type = 0;

    if(ccAv1->current_frame.frame_type == KEY_FRAME) {
      for (int i = 0; i < REF_FRAMES; i++) {
          ccAv1->fb_of_context_type[i] = -1;
      }
        ccAv1->fb_of_context_type[current_frame_ref_type] = cc_get_ref_frame_map_idx(ccAv1, GOLDEN_FRAME);
    }

    if (1) {
      // Refresh fb_of_context_type[]: see encoder.h for explanation
      if (ccAv1->current_frame.frame_type  == KEY_FRAME) {
        // All ref frames are refreshed, pick one that will live long enough
        ccAv1->fb_of_context_type[current_frame_ref_type] = 0;
      } else {
        // If more than one frame is refreshed, it doesn't matter which one we
        // pick so pick the first.  LST sometimes doesn't refresh any: this is ok

        for (int i = 0; i < REF_FRAMES; i++) {
          if (ccAv1->current_frame.refresh_frame_flags & (1 << i)) {
            ccAv1->fb_of_context_type[current_frame_ref_type] = i;
            break;
          }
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
int cc_av1_scale_references(ccAv1_s *ccAv1)
{
    MV_REFERENCE_FRAME ref_frame;
    for (ref_frame = LAST_FRAME; ref_frame <= ALTREF_FRAME; ++ref_frame)
    {
        if (ccAv1->ref_frame_flags & cc_av1_ref_frame_flag_list[ref_frame]) {
            RefCntBuffer *buf = cc_get_ref_frame_buf(ccAv1, ref_frame);
            if(buf==NULL)
                continue;
            ccAv1->scaled_ref_buf[ref_frame - 1] = buf;
            ++buf->ref_count;

        }
        else{
            
        }
    }
    return 0;
}

int cc_release_scaled_references(ccAv1_s *ccAv1)
{
    for (int i = 0; i < INTER_REFS_PER_FRAME; ++i) {
      RefCntBuffer *const buf = ccAv1->scaled_ref_buf[i];
      if (buf != NULL) {
        --buf->ref_count;
#if DUMP_DATA
          if(1)
          {
          fprintf(dumpData,"cc_release_scaled_references: buf->ref_count %d :\n",buf->ref_count);
          }
#endif
        ccAv1->scaled_ref_buf[i] = NULL;
      }
    }
    return 0;
}
void cc_pick_filter_level(ccAv1_s *ccAv1)
{
    struct loopfilter *const lf = &ccAv1->lf;
    const int num_planes = 3;
    LPF_PICK_METHOD method = LPF_PICK_FROM_Q;
    
    lf->sharpness_level = 0;
    
    if (method >= LPF_PICK_FROM_Q) {
        const int min_filter_level = 0;
        const int max_filter_level = MAX_LOOP_FILTER;
        
        int q_clamped = clamp(ccAv1->quant_params.base_qindex, 0, MAXQ);
        int q = ac_qlookup_QTX[q_clamped];
        int inter_frame_multiplier = 12034;
        
        int  filt_guess = (ccAv1->current_frame.frame_type == KEY_FRAME)
            ? ROUND_POWER_OF_TWO(q * 17563 - 421574, 18)
            : ROUND_POWER_OF_TWO(q * inter_frame_multiplier + 650707, 18);
        
        lf->filter_level[0] = clamp(filt_guess, min_filter_level, max_filter_level);
        lf->filter_level[1] = clamp(filt_guess, min_filter_level, max_filter_level);
        lf->filter_level_u = clamp((filt_guess*75+50)/100, min_filter_level, max_filter_level);
        lf->filter_level_v = clamp((filt_guess*75+50)/100, min_filter_level, max_filter_level);

    }
}
void cc_loop_filter_frame_init(ccAv1_s *ccAv1,int plane_start,int plane_end)
{
    int filt_lvl[MAX_MB_PLANE], filt_lvl_r[MAX_MB_PLANE];
    int plane;
    int seg_id;
    // n_shift is the multiplier for lf_deltas
    // the multiplier is 1 for when filter_lvl is between 0 and 31;
    // 2 when filter_lvl is between 32 and 63
    loop_filter_info_n *const lfi = &ccAv1->lf_info;
    struct loopfilter *const lf = &ccAv1->lf;

    // update sharpness limits
    update_sharpness(lfi, lf->sharpness_level);

    filt_lvl[0] = ccAv1->lf.filter_level[0];
    filt_lvl[1] = ccAv1->lf.filter_level_u;
    filt_lvl[2] = ccAv1->lf.filter_level_v;

    filt_lvl_r[0] = ccAv1->lf.filter_level[1];
    filt_lvl_r[1] = ccAv1->lf.filter_level_u;
    filt_lvl_r[2] = ccAv1->lf.filter_level_v;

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
          const int seg_lf_feature_id = seg_lvl_lf_lut[plane][dir];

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
extern const int mode_lf_lut[];
extern const uint32_t vert_filter_length_luma[TX_SIZES_ALL][TX_SIZES_ALL];
extern const uint32_t vert_filter_length_chroma[TX_SIZES_ALL][TX_SIZES_ALL];
extern const uint32_t horz_filter_length_luma[TX_SIZES_ALL][TX_SIZES_ALL];
extern const uint32_t horz_filter_length_chroma[TX_SIZES_ALL][TX_SIZES_ALL];

void cc_filter_vert(ccAv1_s*ccAv1,uint8_t *dst, int dst_stride, AV1_DEBLOCKING_PARAMETERS *params)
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
void cc_filter_horz(ccAv1_s*ccAv1,uint8_t *dst, int dst_stride, AV1_DEBLOCKING_PARAMETERS *params)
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
static TX_SIZE cc_lf_exact_ts(ccAv1_s *ccAv1, const MB_MODE_INFO *mbmi, int mi_row, int mi_col, int plane,
                              int ss_x, int ss_y) {
    (void)mi_row; (void)mi_col;
    return (plane == AOM_PLANE_Y) ? mbmi->tx_size : av1_get_max_uv_txsize(mbmi->bsize, ss_x, ss_y);
}

static TX_SIZE cc_lf_exact_lpf(ccAv1_s *ccAv1, AV1_DEBLOCKING_PARAMETERS *params,
                               ptrdiff_t mode_step, int edge_dir,
                               uint32_t x, uint32_t y, int plane) {
    static const int tx_dim_to_filter_length[TX_SIZES] = { 4, 8, 14, 14, 14 };
    params->filter_length = 0;
    const int scale_horz = (plane > 0);
    const int scale_vert = (plane > 0);
    const uint32_t width = (uint32_t)ccAv1->pRecon_frame->width[plane];
    const uint32_t height = (uint32_t)ccAv1->pRecon_frame->height[plane];
    if ((width <= x) || (height <= y)) return TX_4X4;

    const int mi_row = scale_vert | ((y << scale_vert) >> MI_SIZE_LOG2);
    const int mi_col = scale_horz | ((x << scale_horz) >> MI_SIZE_LOG2);
    if (mi_row >= ccAv1->mi_height || mi_col >= ccAv1->mi_width) return TX_INVALID;
    const int grid_idx = mi_row * ccAv1->mi_grid_base_stride + mi_col;
    MB_MODE_INFO *mbmi = ccAv1->mi_grid_base[grid_idx];
    if (mbmi == NULL) return TX_INVALID;

    const TX_SIZE ts = cc_lf_exact_ts(ccAv1, mbmi, mi_row, mi_col, plane, scale_horz, scale_vert);
    const uint32_t coord = (VERT_EDGE == edge_dir) ? x : y;
    const uint32_t transform_masks = (edge_dir == VERT_EDGE) ? (tx_size_wide[ts] - 1)
                                                             : (tx_size_high[ts] - 1);
    if (coord & transform_masks) return ts;

    const uint32_t curr_level = ccAv1->lf_info.lvl[plane][0][edge_dir][mbmi->ref_frame[0]][mode_lf_lut[mbmi->mode]];
    const int curr_skipped = mbmi->skip_txfm && is_inter_block(mbmi);
    uint32_t level = curr_level;
    const ptrdiff_t prev_idx = (ptrdiff_t)grid_idx - mode_step;
    if (coord && prev_idx >= 0) {
        MB_MODE_INFO *mi_prev = ccAv1->mi_grid_base[prev_idx];
        if (mi_prev == NULL) return TX_INVALID;
        const int pv_row = (VERT_EDGE == edge_dir) ? mi_row : (mi_row - (1 << scale_vert));
        const int pv_col = (VERT_EDGE == edge_dir) ? (mi_col - (1 << scale_horz)) : mi_col;
        const TX_SIZE pv_ts = cc_lf_exact_ts(ccAv1, mi_prev, pv_row, pv_col, plane, scale_horz, scale_vert);
        const uint32_t pv_lvl = ccAv1->lf_info.lvl[plane][0][edge_dir][mi_prev->ref_frame[0]][mode_lf_lut[mi_prev->mode]];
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
    if (params->filter_length) params->lfthr = ccAv1->lf_info.lfthr + level;
    return ts;
}

static void cc_loop_filter_frame_exact_impl(ccAv1_s *ccAv1) {
    cc_loop_filter_frame_init(ccAv1, 0, 3);
    for (int plane = 0; plane < 3; ++plane) {
        if (plane == 0 && !ccAv1->lf.filter_level[0] && !ccAv1->lf.filter_level[1]) continue;
        if (plane == 1 && !ccAv1->lf.filter_level_u) continue;
        if (plane == 2 && !ccAv1->lf.filter_level_v) continue;
        const int ss = (plane > 0);
        const int dst_stride = ccAv1->pRecon_frame->stride[plane];
        const int plane_mi_rows = (ccAv1->mi_height + (1 << ss) - 1) >> ss;
        const int plane_mi_cols = (ccAv1->mi_width + (1 << ss) - 1) >> ss;
        const ptrdiff_t mode_step_v = (ptrdiff_t)(1 << ss);
        const ptrdiff_t mode_step_h = (ptrdiff_t)ccAv1->mi_grid_base_stride << ss;

        for (uint32_t pmi_row = 0; pmi_row < (uint32_t)plane_mi_rows; ++pmi_row) {
            const uint32_t curr_y = pmi_row * MI_SIZE;
            for (uint32_t x = 0; x < (uint32_t)plane_mi_cols;) {
                const uint32_t curr_x = x * MI_SIZE;
                AV1_DEBLOCKING_PARAMETERS params;
                memset(&params, 0, sizeof(params));
                TX_SIZE ts = cc_lf_exact_lpf(ccAv1, &params, mode_step_v, VERT_EDGE, curr_x, curr_y, plane);
                if (ts == TX_INVALID) { params.filter_length = 0; ts = TX_4X4; }
                uint8_t *pblock = ccAv1->pRecon_frame->frame[plane] + curr_y * dst_stride + curr_x;
                cc_filter_vert(ccAv1, pblock, dst_stride, &params);
                x += tx_size_wide_unit[ts];
            }
        }

        for (uint32_t pmi_col = 0; pmi_col < (uint32_t)plane_mi_cols; ++pmi_col) {
            const uint32_t curr_x = pmi_col * MI_SIZE;
            for (uint32_t y = 0; y < (uint32_t)plane_mi_rows;) {
                const uint32_t curr_y = y * MI_SIZE;
                AV1_DEBLOCKING_PARAMETERS params;
                memset(&params, 0, sizeof(params));
                TX_SIZE ts = cc_lf_exact_lpf(ccAv1, &params, mode_step_h, HORZ_EDGE, curr_x, curr_y, plane);
                if (ts == TX_INVALID) { params.filter_length = 0; ts = TX_4X4; }
                uint8_t *pblock = ccAv1->pRecon_frame->frame[plane] + curr_y * dst_stride + curr_x;
                cc_filter_horz(ccAv1, pblock, dst_stride, &params);
                y += tx_size_high_unit[ts];
            }
        }
    }
}

void cc_loop_filter_frame(ccAv1_s *ccAv1)
{
    cc_loop_filter_frame_exact_impl(ccAv1);
}
void cc_get_intra_q_and_bounds(const ccAv1_s *ccAv1,
                                   int *active_best, int *active_worst,
                                   int cq_level)
{
    int active_best_quality = 1;
    int active_worst_quality = *active_worst;
    const int bit_depth = 8;

    if(ccAv1->this_key_frame_forced ==false)
    {
        double q_adj_factor = 1.0;
        double q_val;
        
        int high = 5000,low = 400,gfu_boost=2300;
        
        const int gap = high - low;
        const int offset = high - gfu_boost;
        const int qdiff = kf_high_motion_minq_8[active_worst_quality] - kf_low_motion_minq_8[active_worst_quality];
        const int adjustment = ((offset * qdiff) + (gap >> 1)) / gap;
        active_best_quality = kf_low_motion_minq_8[active_worst_quality] + adjustment;
        
        if ((ccAv1->width * ccAv1->height) <= (352 * 288)) {
          q_adj_factor -= 0.25;
        }
        q_val = av1_convert_qindex_to_q(active_best_quality, 8);
        const int start_index = av1_find_qindex(q_val, 8, 1, 255);
        const int target_index = av1_find_qindex(q_val * q_adj_factor, 8, 1, 255);
        active_best_quality += target_index - start_index;
    }
    else{
        int last_boosted_qindex = ccAv1->last_boosted_qindex;
        double last_boosted_q = av1_convert_qindex_to_q(last_boosted_qindex, 8);
        const int start_index = av1_find_qindex(last_boosted_q, 8, 1, 255);
        const int target_index = av1_find_qindex(last_boosted_q * 0.5, 8, 1, 255);
        int delta_qindex = target_index - start_index;
        
        active_best_quality =last_boosted_qindex+delta_qindex;
    }
    *active_best = active_best_quality;
}
int cc_analysis_SB(
int block_x,
int block_y,
int block_size,
ccAv1_s *ccAv1)
{
    int ret=0,plane=0;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;
    int block_y_pixel =((block_y)>>(plane>0));
    int block_x_pixel =((block_x)>>(plane>0));

    unsigned char *pYUV =ccAv1->pCur_frame->frame[plane];
    unsigned char *pblock =pYUV+block_y_pixel*ccAv1->pCur_frame->stride[plane]+block_x_pixel;
    int src_stride =ccAv1->pCur_frame->stride[plane];

    if(ccAv1->current_frame.frame_type==KEY_FRAME)
    {
        int dst_avg = 128;
        for(int j=0;j<16;j++)
        {
            for(int i=0;i<16;i++)
            {
                int src_avg = aom_avg_4x4(pblock + j*4 * src_stride + i*4, src_stride);
                
                int sum = src_avg - dst_avg;
                
                ccAv1->sum_square_error[j][i]=sum * sum;
                ccAv1->sum_error[j][i]=sum;
            }
        }
    }
    else
    {
        unsigned char *pYUV_ref =ccAv1->pLast_frame->frame[plane];
        unsigned char *pblock_ref =pYUV_ref+block_y_pixel*ccAv1->pLast_frame->stride[plane]+block_x_pixel;
        int ref_stride =ccAv1->pLast_frame->stride[plane];

        for(int j=0;j<16;j++)
        {
            for(int i=0;i<16;i++)
            {
                int src_avg = aom_avg_4x4(pblock + j*4 * src_stride + i*4, src_stride);
                int dst_avg = aom_avg_4x4(pblock_ref + j*4 * ref_stride + i*4, ref_stride);
                
                int sum = src_avg - dst_avg;
                
                ccAv1->sum_square_error[j][i]=sum * sum;
                ccAv1->sum_error[j][i]=sum;
            }
        }
    }
    
    return ret;
}
int cc_encode_block(
int block_x,
int block_y,
int block_size,
ccAv1_s *ccAv1)
{
    int err = 0;
    int q_index = 128;
//    int p4x4=((block_x+ccAv1->pccAv1_SB->sb_x)>>2)+((block_y+ccAv1->pccAv1_SB->sb_y)>>2)*ccAv1->mi_grid_base_stride;
    int p4x4=((block_x)>>2)+((block_y)>>2)*ccAv1->mi_grid_base_stride;

    q_index = AOMMAX(1, ccAv1->quant_params.base_qindex);
    
    
    
    for(int j=0;j<block_size>>2;j++)
        for(int i=0;i<block_size>>2;i++)
        {
//            ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->bsize =subsize_lookup[0][(int)(log2(block_size>>2))];
            ccAv1->mi_grid_base[p4x4+i+j*ccAv1->mi_grid_base_stride]->current_qindex=q_index;
        }
    if(ccAv1->current_frame.frame_type==KEY_FRAME)
    {
        err = intra_prediction(block_x,block_y,block_size,ccAv1);
    }
    else
    {
//        err = intra_prediction(block_x,block_y,block_size,ccAv1);
        err = inter_prediction(block_x,block_y,block_size,ccAv1);
    }

    return err;
}

PARTITION_TYPE cc_get_partition(
                  int block_x,
                  int block_y,
                  int block_size,
                  ccAv1_s *ccAv1)
{
    int s = rand();
    PARTITION_TYPE partition = PARTITION_NONE;
    
    if(ccAv1->current_frame.frame_type==KEY_FRAME)
    {
        if(block_size<=8)
            partition= 0;
        else if(block_size>=16)
            partition= PARTITION_SPLIT;
        else{
        
            if((s&2)>0)
                partition =PARTITION_SPLIT;
        }
    }
    else{
        if(block_size<=16)
            partition= 0;
        else if(block_size>=16)
            partition= PARTITION_SPLIT;
        else{
        
            if((s&2)>0)
                partition =PARTITION_SPLIT;
        }

    }
    if(ccAv1->encoding_stage == 1)
    {
#if (DEBUG_MODE==2)
        if(debugData!=NULL){
            fread(&partition,1,sizeof(PARTITION_TYPE),debugData);
        }
#endif
    }
    return partition;
}
PARTITION_TYPE cc_get_partition_byVariance(
                  int block_x,
                  int block_y,
                  int block_size,
                  ccAv1_s *ccAv1)
{
    PARTITION_TYPE partition = PARTITION_NONE;
    
        if(block_size<=8)
            return PARTITION_NONE;
        
        if((ccAv1->current_frame.frame_type!=KEY_FRAME)&&(block_size==64))
            return PARTITION_SPLIT;

        float variance_big=0,variance_small[4]={0,0,0,0},variance_small_avg=0;
        float s2_big=0,s2_small[4]={0,0,0,0};
        float s_big=0,s_small[4]={0,0,0,0};
        int number =block_size>>2;
        for(int j=0;j<number;j++)
        {
            for(int i=0;i<number;i++)
            {
                int start_y = ((block_y>>2)%16);
                int start_x = ((block_x>>2)%16);
                s2_big += ccAv1->sum_square_error[start_y+j][start_x+i];
                s_big  += ccAv1->sum_error[start_y+j][start_x+i];
                int idx = (j>=(block_size>>3))+2*(i>=(block_size>>3));
                s2_small[idx]+=ccAv1->sum_square_error[start_y+j][start_x+i];
                s_small[idx]+=ccAv1->sum_error[start_y+j][start_x+i];
            }
        }
        variance_big = (s2_big-s_big*s_big/(number*number))/(number*number);
        variance_big = sqrt(variance_big);
        
        if(ccAv1->current_frame.frame_type==KEY_FRAME)
        {
            if(variance_big<10)
                return PARTITION_NONE;
            if(variance_big>30)
                return PARTITION_SPLIT;
        }
        else{
            printf("");
        }

        number>>=1;
        float s2=0,s=0;
        int count=0;
        for(int i=0;i<4;i++)
        {
            variance_small[i] = (s2_small[i]-s_small[i]*s_small[i]/(number*number))/(number*number);
            variance_small[i] = sqrt(variance_small[i]);
            variance_small_avg+=variance_small[i];
            
            s +=variance_small[i];
            s2+=variance_small[i]*variance_small[i];
            
            if(variance_small[i]<variance_big*0.5)
                count++;
        }
        variance_small_avg/=4;
        
        float v = sqrt((s2-s*s/4)/4);

        if(block_size==64)
            printf("");
        
        if(ccAv1->current_frame.frame_type==KEY_FRAME)
        {
            if(v>5)
                return PARTITION_SPLIT;
            
            if(fabs(variance_big-variance_small_avg)<10)
                return PARTITION_NONE;

        }
        else{
            if(v>0.5)
                return PARTITION_SPLIT;
            else
                return PARTITION_NONE;
        }
        
//        if(variance_big>variance_small_avg)
//        if(qv/variance_small_avg>0.3)
//        if(count>=2)
//        {
//            partition= PARTITION_SPLIT;
//        }
        return partition;
    

}
int cc_encode_calc_sad(
                       int block_x,
                       int block_y,
                       int block_size,
                       ccAv1_s *ccAv1)
{
    int sum = 0,plane=0;
    uint8_t *pCur = ccAv1->pCur_frame->frame[plane]+block_y*ccAv1->pCur_frame->stride[plane]+block_x;
    uint8_t *pRec = ccAv1->pRecon_frame->frame[plane]+block_y*ccAv1->pRecon_frame->stride[plane]+block_x;
    for(int j=0;j<block_size;j++)
        for(int i=0;i<block_size;i++)
        {
            sum += abs(pCur[j*ccAv1->pCur_frame->stride[plane]+i]-pRec[j*ccAv1->pRecon_frame->stride[plane]+i]);
        }
    return sum;
}
static uint64_t cc_encode_calc_ssd(int block_x, int block_y, int block_size, ccAv1_s *ccAv1)
{
    uint64_t sum = 0;
    for (int plane = 0; plane < 3; ++plane) {
        const int ss = (plane > 0);
        const int stride = ccAv1->pRecon_frame->stride[plane];
        const int src_stride = ccAv1->pCur_frame->stride[plane];
        uint8_t *pCur = ccAv1->pCur_frame->frame[plane] + (block_y >> ss) * src_stride + (block_x >> ss);
        uint8_t *pRec = ccAv1->pRecon_frame->frame[plane] + (block_y >> ss) * stride + (block_x >> ss);
        const int w = block_size >> ss, h = block_size >> ss;
        sum += (uint64_t)aom_sse(pCur, src_stride, pRec, stride, w, h);
    }
    return sum;
}

int cc_compute_rd_mult_based_on_qindex(ccAv1_s *ccAv1)
{
    const int q = av1_dc_quant_QTX(ccAv1->quant_params.base_qindex, 0, 8);
    int64_t rdmult = q * q;
    double def_rd_q_mult;
    if(ccAv1->current_frame.frame_type==KEY_FRAME)
    {
        def_rd_q_mult = 3.3 + (0.0015 * (double)q);
    }
    else{
        def_rd_q_mult = 3.2 + (0.0015 * (double)q);
    }
    rdmult = (int64_t)((double)rdmult * def_rd_q_mult) * 20;
    return rdmult > 0 ? (int)AOMMIN(rdmult, INT_MAX) : 1;
}
void cc_copy_context(PARTITION_CONTEXT* dst_part,ENTROPY_CONTEXT* dst_entropy0,ENTROPY_CONTEXT* dst_entropy1,ENTROPY_CONTEXT* dst_entropy2,TXFM_CONTEXT* dst_txfm,PARTITION_CONTEXT* src_part,ENTROPY_CONTEXT *src_entropy0,ENTROPY_CONTEXT *src_entropy1,ENTROPY_CONTEXT *src_entropy2,TXFM_CONTEXT* src_txfm,int length)
{
    memcpy(dst_part,src_part,sizeof(PARTITION_CONTEXT)*length);
    memcpy(dst_entropy0,src_entropy0,sizeof(ENTROPY_CONTEXT)*length);
    memcpy(dst_entropy1,src_entropy1,sizeof(ENTROPY_CONTEXT)*(length>>1));
    memcpy(dst_entropy2,src_entropy2,sizeof(ENTROPY_CONTEXT)*(length>>1));
    memcpy(dst_txfm,src_txfm,sizeof(TXFM_CONTEXT)*length);
}
PARTITION_TYPE cc_get_partition_bySearch_Breadth_First(
                  int block_x,
                  int block_y,
                  int block_size,
                  ccAv1_s *ccAv1)
{
    int off_o = ccAv1->w->ec.offs;
    int none_split_bits,split_bits;
    int none_split_sad,split_sad;
    int none_split_rd,split_rd;
    PARTITION_CONTEXT left_partition_context[MAX_MIB_SIZE],top_partition_context[MAX_MIB_SIZE];
    ENTROPY_CONTEXT left_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE], top_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE];
    TXFM_CONTEXT left_txfm_context_buffer[MAX_MIB_SIZE],top_txfm_context_buffer[MAX_MIB_SIZE];
    MB_MODE_INFO mi_grid_base_mb[16][16];
    int x_pos_mb=(block_x>>6)*16;
    int p4x4=(block_x>>6)*16+(block_y>>6)*16*ccAv1->mi_grid_base_stride;
    

    // save current context
    od_ec_enc dst;
    od_ec_enc_checkpoint(&dst,&(ccAv1->w->ec));
    FRAME_CONTEXT fc_search_save;
    memcpy(&fc_search_save, ccAv1->fc, sizeof(FRAME_CONTEXT));
    cc_copy_context(left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,
        ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,32);
    cc_copy_context(top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer, &ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb],16);
    for(int j=0;j<16;j++)
        for(int i=0;i<16;i++){
            int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
            if (((block_x>>6)*16 + i) < ccAv1->mi_width && ((block_y>>6)*16 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(&mi_grid_base_mb[j][i],ccAv1->mi_grid_base[idx],sizeof(MB_MODE_INFO)); }
        }
    
    ccAv1->encoding_stage = 0;
//    encoding_stage = ccAv1->encoding_stage;
    
//    cc_write_partition(ccAv1,PARTITION_NONE,block_x,block_y,getBsize(block_size));
    cc_encode_block(block_x,block_y,block_size,ccAv1);
    none_split_sad = cc_encode_calc_sad(block_x,block_y,block_size,ccAv1);
    none_split_bits = ccAv1->w->ec.offs - off_o;
    
    // restore current context
    od_ec_enc_rollback(&(ccAv1->w->ec),&dst);
    memcpy(ccAv1->fc, &fc_search_save, sizeof(FRAME_CONTEXT));
    cc_copy_context(ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,32);
    cc_copy_context(&ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb], top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer,16);
    for(int j=0;j<16;j++)
        for(int i=0;i<16;i++){
            int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
            if (((block_x>>6)*16 + i) < ccAv1->mi_width && ((block_y>>6)*16 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(ccAv1->mi_grid_base[idx],&mi_grid_base_mb[j][i],sizeof(MB_MODE_INFO)); }
        }


//    return PARTITION_NONE;
    
    block_size>>=1;
    for(int j=0;j<2;j++){
        for(int i=0;i<2;i++){

            cc_encode_block(block_x+i*block_size,block_y+j*block_size,block_size,ccAv1);
            cc_updata_partition_context(ccAv1, (block_y+j*block_size)>>2,(block_x+i*block_size)>>2, getBsize(block_size));
        }
    }

    split_sad = cc_encode_calc_sad(block_x,block_y,block_size<<1,ccAv1);
    split_bits = ccAv1->w->ec.offs - off_o;
    
    // restore current context
    od_ec_enc_rollback(&(ccAv1->w->ec),&dst);
    memcpy(ccAv1->fc, &fc_search_save, sizeof(FRAME_CONTEXT));
    cc_copy_context(ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,32);
    cc_copy_context(&ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb], top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer,16);
    for(int j=0;j<16;j++)
        for(int i=0;i<16;i++){
            int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
            if (((block_x>>6)*16 + i) < ccAv1->mi_width && ((block_y>>6)*16 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(ccAv1->mi_grid_base[idx],&mi_grid_base_mb[j][i],sizeof(MB_MODE_INFO)); }
        }

    ccAv1->encoding_stage = 1;
//    encoding_stage = ccAv1->encoding_stage;

    int rdmult = cc_compute_rd_mult_based_on_qindex(ccAv1);
    
    none_split_rd = RDCOST(rdmult, none_split_bits, none_split_sad);
    split_rd = RDCOST(rdmult, split_bits, split_sad);
    if(none_split_rd<split_rd)
//    if(none_split_bits<split_bits)
        return PARTITION_NONE;
    else
        return PARTITION_SPLIT;

}

typedef struct {
    od_ec_enc ec_ckpt;
    PARTITION_CONTEXT lp[MAX_MIB_SIZE], tp[MAX_MIB_SIZE];
    ENTROPY_CONTEXT le[3][MAX_MIB_SIZE], te[3][MAX_MIB_SIZE];
    TXFM_CONTEXT lt[MAX_MIB_SIZE], tt[MAX_MIB_SIZE];
    MB_MODE_INFO mi[16][16];
    uint8_t rec[3][64 * 64];
    unsigned char ref_stack[sizeof(((ccAv1_s *)0)->ref_mv_stack)];
    unsigned char ref_weight[sizeof(((ccAv1_s *)0)->ref_mv_weight)];
    unsigned char ref_counts[sizeof(((ccAv1_s *)0)->neighbors_ref_counts)];
    int refmv_count;
} CCPartPostSnap;

static void cc_save_post_snap(CCPartPostSnap *s, ccAv1_s *ccAv1, int block_x, int block_y, int mi_w, int mi_h) {
    od_ec_enc_checkpoint(&s->ec_ckpt, &ccAv1->w->ec);
    cc_copy_context(s->lp, s->le[0], s->le[1], s->le[2], s->lt,
        ccAv1->left_partition_context, ccAv1->left_entropy_context[0], ccAv1->left_entropy_context[1], ccAv1->left_entropy_context[2], ccAv1->left_txfm_context_buffer, 32);
    int x_pos_mb = (block_x >> 6) * 16;
    cc_copy_context(s->tp, s->te[0], s->te[1], s->te[2], s->tt,
        &ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb >> 1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb >> 1], &ccAv1->above_contexts.txfm[0][x_pos_mb], 16);
    const int mi_x0 = block_x >> 2, mi_y0 = block_y >> 2;
    for (int j = 0; j < mi_h; j++)
        for (int i = 0; i < mi_w; i++) {
            int idx = (mi_x0 + i) + (mi_y0 + j) * ccAv1->mi_grid_base_stride;
            if ((mi_x0 + i) < ccAv1->mi_width && (mi_y0 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width * ccAv1->mi_height)
                memcpy(&s->mi[j][i], ccAv1->mi_grid_base[idx], sizeof(MB_MODE_INFO));
        }
    for (int p = 0; p < 3; ++p) {
        const int ss = (p > 0) ? 1 : 0;
        const int wpx = (mi_w * 4) >> ss;
        const int hpx = (mi_h * 4) >> ss;
        const int st = ccAv1->pRecon_frame->stride[p];
        const uint8_t *src = ccAv1->pRecon_frame->frame[p] + (block_y >> ss) * st + (block_x >> ss);
        for (int r = 0; r < hpx; ++r) memcpy(&s->rec[p][r * (wpx > 0 ? wpx : 1)], src + r * st, (size_t)wpx);
    }
    memcpy(s->ref_stack, ccAv1->ref_mv_stack, sizeof(s->ref_stack));
    memcpy(s->ref_weight, ccAv1->ref_mv_weight, sizeof(s->ref_weight));
    memcpy(s->ref_counts, ccAv1->neighbors_ref_counts, sizeof(s->ref_counts));
    s->refmv_count = ccAv1->refmv_count;
}

static void cc_restore_post_snap(CCPartPostSnap *s, ccAv1_s *ccAv1, int block_x, int block_y, int mi_w, int mi_h) {
    od_ec_enc_rollback(&ccAv1->w->ec, &s->ec_ckpt);
    cc_copy_context(ccAv1->left_partition_context, ccAv1->left_entropy_context[0], ccAv1->left_entropy_context[1], ccAv1->left_entropy_context[2], ccAv1->left_txfm_context_buffer,
        s->lp, s->le[0], s->le[1], s->le[2], s->lt, 32);
    int x_pos_mb = (block_x >> 6) * 16;
    cc_copy_context(&ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb >> 1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb >> 1], &ccAv1->above_contexts.txfm[0][x_pos_mb],
        s->tp, s->te[0], s->te[1], s->te[2], s->tt, 16);
    const int mi_x0 = block_x >> 2, mi_y0 = block_y >> 2;
    for (int j = 0; j < mi_h; j++)
        for (int i = 0; i < mi_w; i++) {
            int idx = (mi_x0 + i) + (mi_y0 + j) * ccAv1->mi_grid_base_stride;
            if ((mi_x0 + i) < ccAv1->mi_width && (mi_y0 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width * ccAv1->mi_height)
                memcpy(ccAv1->mi_grid_base[idx], &s->mi[j][i], sizeof(MB_MODE_INFO));
        }
    for (int p = 0; p < 3; ++p) {
        const int ss = (p > 0) ? 1 : 0;
        const int wpx = (mi_w * 4) >> ss;
        const int hpx = (mi_h * 4) >> ss;
        const int st = ccAv1->pRecon_frame->stride[p];
        uint8_t *dst = ccAv1->pRecon_frame->frame[p] + (block_y >> ss) * st + (block_x >> ss);
        for (int r = 0; r < hpx; ++r) memcpy(dst + r * st, &s->rec[p][r * (wpx > 0 ? wpx : 1)], (size_t)wpx);
    }
    memcpy(ccAv1->ref_mv_stack, s->ref_stack, sizeof(s->ref_stack));
    memcpy(ccAv1->ref_mv_weight, s->ref_weight, sizeof(s->ref_weight));
    memcpy(ccAv1->neighbors_ref_counts, s->ref_counts, sizeof(s->ref_counts));
    ccAv1->refmv_count = s->refmv_count;
}

CCInterReplayEntry *cc_get_replay_cache(ccAv1_s *ccAv1) {
    CCRdoScratch *rs = (CCRdoScratch *)ccAv1->rdo_scratch;
    int need = ccAv1->mi_grid_base_stride * ccAv1->mi_height;
    if (rs->replay_cache_cap < need) {
        aom_free(rs->replay_cache);
        rs->replay_cache = (CCInterReplayEntry *)aom_calloc((size_t)need, sizeof(CCInterReplayEntry));
        rs->replay_cache_cap = rs->replay_cache ? need : 0;
    }
    return rs->replay_cache;
}

static uint64_t cc_trial_block_ssd(int bx, int by, int bs, ccAv1_s *ccAv1, int luma_only) {
    if (!luma_only) return cc_encode_calc_ssd(bx, by, bs, ccAv1);
    const int st = ccAv1->pCur_frame->stride[0];
    const uint8_t *src = ccAv1->pCur_frame->frame[0] + by * st + bx;
    const int rst = ccAv1->pRecon_frame->stride[0];
    const uint8_t *rec = ccAv1->pRecon_frame->frame[0] + by * rst + bx;
    return (uint64_t)((double)aom_sse(src, st, rec, rst, bs, bs) * 2.0);
}

int try_encode_for_partition_search(
int block_x,
int block_y,
int block_size,
ccAv1_s *ccAv1)
{
    static int cc_tree_depth = 0;
    const int _d_idx = cc_tree_depth++;
    const uint32_t start_tell = od_ec_enc_tell(&ccAv1->w->ec);
    extern unsigned long long cc_fast_rate_acc;
    extern int cc_fast_rate_on;
    const int fm_trial = (ccAv1->fast_mode && ccAv1->encoding_stage == 0);
    if (fm_trial) cc_init_rate_cost_lut();
    const unsigned long long fr_base = cc_fast_rate_acc;
    int none_split_bits,split_bits;
    uint64_t none_split_ssd,split_ssd;
    int64_t none_split_rd,split_rd;
    PARTITION_CONTEXT left_partition_context[MAX_MIB_SIZE],top_partition_context[MAX_MIB_SIZE];
    ENTROPY_CONTEXT left_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE], top_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE];
    TXFM_CONTEXT left_txfm_context_buffer[MAX_MIB_SIZE],top_txfm_context_buffer[MAX_MIB_SIZE];
    MB_MODE_INFO mi_grid_base_mb[16][16];
    CCPartPostSnap post_s;
    const int mi_x0 = block_x >> 2, mi_y0 = block_y >> 2;
    const int mi_w = block_size >> 2, mi_h = block_size >> 2;
    int x_pos_mb=(block_x>>6)*16;
    int p4x4=mi_x0+mi_y0*ccAv1->mi_grid_base_stride;

    const int ml_ns_agg = 2, ml_so_agg = 3;
    const float ml_ns_off = ccAv1->fast_mode ? 0.0f : -0.4f, ml_so_off = 2.0f;
    int ml_no_split = 0, ml_skip_none = 0;
    if (ccAv1->current_frame.frame_type != KEY_FRAME &&
        block_size >= 16 &&
        block_x + block_size <= ccAv1->width && block_y + block_size <= ccAv1->height) {
        cc_sms_ml_partition_flags(ccAv1, block_x, block_y, block_size,
                                  ml_ns_agg, ml_ns_off, ml_so_agg, ml_so_off,
                                  &ml_no_split, &ml_skip_none);
    }
    const int do_prune = ml_no_split;

    od_ec_enc dst;
    od_ec_enc_checkpoint(&dst,&(ccAv1->w->ec));
    FRAME_CONTEXT fc_search_save;
    if (!fm_trial) memcpy(&fc_search_save, ccAv1->fc, sizeof(FRAME_CONTEXT));
    cc_copy_context(left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,
        ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,32);
    cc_copy_context(top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer, &ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb],16);
    if (!ml_skip_none) {
        for(int j=0;j<mi_h;j++)
            for(int i=0;i<mi_w;i++){
                int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
                if ((mi_x0 + i) < ccAv1->mi_width && (mi_y0 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(&mi_grid_base_mb[j][i],ccAv1->mi_grid_base[idx],sizeof(MB_MODE_INFO)); }
            }
    }

    CCRdoScratch *rrs = (CCRdoScratch *)ccAv1->rdo_scratch;
    CCInterReplayEntry *rcache = (ccAv1->encoding_stage == 0 && _d_idx < 4 && !ml_skip_none) ? cc_get_replay_cache(ccAv1) : NULL;
    if (!ml_skip_none) {
        if (fm_trial) cc_fast_rate_on = 1;
        cc_encode_block(block_x,block_y,block_size,ccAv1);
        if (fm_trial) cc_fast_rate_on = 0;
        if (rcache) {
            int nn = 0;
            for (int j = 0; j < mi_h; j++)
                for (int i = 0; i < mi_w; i++) {
                    int idx = (mi_x0 + i) + (mi_y0 + j) * ccAv1->mi_grid_base_stride;
                    if (nn < 256 && (mi_x0 + i) < ccAv1->mi_width && (mi_y0 + j) < ccAv1->mi_height) {
                        rrs->replay_none_idx[_d_idx][nn] = idx;
                        rrs->replay_none_buf[_d_idx][nn] = rcache[idx];
                        nn++;
                    }
                }
            rrs->replay_none_n[_d_idx] = nn;
        }
        none_split_ssd = cc_trial_block_ssd(block_x, block_y, block_size, ccAv1, fm_trial);
        none_split_bits = fm_trial ? (int)((cc_fast_rate_acc - fr_base + 128) >> 8)
                                   : (int)((int)od_ec_enc_tell(&ccAv1->w->ec) - (int)start_tell);
        cc_save_post_snap(&post_s, ccAv1, block_x, block_y, mi_w, mi_h);
    } else {
        none_split_ssd = 0;
        none_split_bits = 0;
    }

    // restore current context
    od_ec_enc_rollback(&(ccAv1->w->ec),&dst);
    if (!fm_trial) memcpy(ccAv1->fc, &fc_search_save, sizeof(FRAME_CONTEXT));
    cc_copy_context(ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,32);
    cc_copy_context(&ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb], top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer,16);
    if (!ml_skip_none) {
        for(int j=0;j<mi_h;j++)
            for(int i=0;i<mi_w;i++){
                int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
                if ((mi_x0 + i) < ccAv1->mi_width && (mi_y0 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(ccAv1->mi_grid_base[idx],&mi_grid_base_mb[j][i],sizeof(MB_MODE_INFO)); }
            }
    }

    const unsigned long long fr_after_none = cc_fast_rate_acc;
    const int q = av1_dc_quant_QTX(ccAv1->quant_params.base_qindex, 0, 8);
    const double mult = (ccAv1->current_frame.frame_type == KEY_FRAME) ? (3.3 + 0.0015 * q) : (3.2 + 0.0015 * q);
    const double rdmult = 0.06 * (double)q * (double)q * mult;
    none_split_rd = (int64_t)((double)none_split_bits * rdmult + (double)none_split_ssd * 128.0);

    int split_aborted = 0;
    block_size>>=1;
    if (!do_prune) {
        uint64_t part_ssd = 0;
        for(int j=0;j<2 && !split_aborted;j++){
            for(int i=0;i<2;i++){
                if(block_size>8){
                    try_encode_for_partition_search(block_x+i*block_size,block_y+j*block_size,block_size,ccAv1);
                }
                else{
                    if (fm_trial) cc_fast_rate_on = 1;
                    cc_encode_block(block_x+i*block_size,block_y+j*block_size,block_size,ccAv1);
                    if (fm_trial) cc_fast_rate_on = 0;
                    cc_updata_partition_context(ccAv1, (block_y+j*block_size)>>2,(block_x+i*block_size)>>2, getBsize(block_size));
                }
                if (!ml_skip_none) {
                    part_ssd += cc_trial_block_ssd(block_x+i*block_size, block_y+j*block_size, block_size, ccAv1, fm_trial);
                    const int part_bits = fm_trial ? (int)((cc_fast_rate_acc - fr_after_none + 128) >> 8)
                                               : (int)((int)od_ec_enc_tell(&ccAv1->w->ec) - (int)start_tell);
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
        split_ssd = cc_trial_block_ssd(block_x, block_y, block_size, ccAv1, fm_trial);
        split_bits = fm_trial ? (int)((cc_fast_rate_acc - fr_after_none + 128) >> 8)
                                   : (int)((int)od_ec_enc_tell(&ccAv1->w->ec) - (int)start_tell);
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
                    ccAv1->partition[((block_y>>2)%16)+j][((block_x>>2)%16)+i]=size;
                }
        }

    }
    else{
        cc_restore_post_snap(&post_s, ccAv1, block_x, block_y, mi_w, mi_h);
        if (rcache) {
            for (int k = 0; k < rrs->replay_none_n[_d_idx]; ++k)
                rcache[rrs->replay_none_idx[_d_idx][k]] = rrs->replay_none_buf[_d_idx][k];
        }
        cc_updata_partition_context(ccAv1, (block_y)>>2,(block_x)>>2, getBsize(block_size));

        size = block_size;
        for(int j=0;j<block_size>>2;j++)
            for(int i=0;i<block_size>>2;i++){
                ccAv1->partition[((block_y>>2)%16)+j][((block_x>>2)%16)+i]=size;
            }
    }
    if (!fm_trial) memcpy(ccAv1->fc, &fc_search_save, sizeof(FRAME_CONTEXT));
    cc_tree_depth--;
    return 0;
}

PARTITION_TYPE cc_get_partition_bySearch_Depth_First(
                  int block_x,
                  int block_y,
                  int block_size,
                  ccAv1_s *ccAv1)
{
    PARTITION_TYPE partition = PARTITION_NONE;
    
    if(block_size==64){
        int off_o = ccAv1->w->ec.offs;
        int none_split_bits,split_bits;
        int none_split_sad,split_sad;
        int none_split_rd,split_rd;
        PARTITION_CONTEXT left_partition_context[MAX_MIB_SIZE],top_partition_context[MAX_MIB_SIZE];
        ENTROPY_CONTEXT left_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE], top_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE];
        TXFM_CONTEXT left_txfm_context_buffer[MAX_MIB_SIZE],top_txfm_context_buffer[MAX_MIB_SIZE];
        MB_MODE_INFO mi_grid_base_mb[16][16];
        int x_pos_mb=(block_x>>6)*16;
        int p4x4=(block_x>>6)*16+(block_y>>6)*16*ccAv1->mi_grid_base_stride;
        

        // save current context
        od_ec_enc dst;
        od_ec_enc_checkpoint(&dst,&(ccAv1->w->ec));
    FRAME_CONTEXT fc_search_save;
    memcpy(&fc_search_save, ccAv1->fc, sizeof(FRAME_CONTEXT));
        cc_copy_context(left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,
            ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,32);
        cc_copy_context(top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer, &ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb],16);
        for(int j=0;j<16;j++)
            for(int i=0;i<16;i++){
                int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
                if (((block_x>>6)*16 + i) < ccAv1->mi_width && ((block_y>>6)*16 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(&mi_grid_base_mb[j][i],ccAv1->mi_grid_base[idx],sizeof(MB_MODE_INFO)); }
            }
        

        ccAv1->encoding_stage = 0;
        try_encode_for_partition_search(block_x,block_y,block_size,ccAv1);
        
        // restore current context
        od_ec_enc_rollback(&(ccAv1->w->ec),&dst);
        memcpy(ccAv1->fc, &fc_search_save, sizeof(FRAME_CONTEXT));
        cc_copy_context(ccAv1->left_partition_context,ccAv1->left_entropy_context[0],ccAv1->left_entropy_context[1],ccAv1->left_entropy_context[2],ccAv1->left_txfm_context_buffer,left_partition_context,left_entropy_context[0],left_entropy_context[1],left_entropy_context[2],left_txfm_context_buffer,32);
        cc_copy_context(&ccAv1->above_contexts.partition[0][x_pos_mb], &ccAv1->above_contexts.entropy[0][0][x_pos_mb], &ccAv1->above_contexts.entropy[1][0][x_pos_mb>>1], &ccAv1->above_contexts.entropy[2][0][x_pos_mb>>1], &ccAv1->above_contexts.txfm[0][x_pos_mb], top_partition_context,top_entropy_context[0],top_entropy_context[1],top_entropy_context[2],top_txfm_context_buffer,16);
        for(int j=0;j<16;j++)
            for(int i=0;i<16;i++){
                int idx =p4x4+i+j*ccAv1->mi_grid_base_stride;
                if (((block_x>>6)*16 + i) < ccAv1->mi_width && ((block_y>>6)*16 + j) < ccAv1->mi_height && idx >= 0 && idx < ccAv1->mi_width*ccAv1->mi_height) { memcpy(ccAv1->mi_grid_base[idx],&mi_grid_base_mb[j][i],sizeof(MB_MODE_INFO)); }
            }
        ccAv1->encoding_stage = 1;
    }
    if(ccAv1->partition[((block_y>>2)%16)][((block_x>>2)%16)]!=block_size)
        partition=PARTITION_SPLIT;
    return partition;
}
