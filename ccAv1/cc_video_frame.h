//
//  cc_video_frame.h
//  aom
//
//  Created by wang kai on 2023/2/14.
//

#ifndef cc_video_frame_h
#define cc_video_frame_h

#include <stdio.h>
#include "cc_video_enc.h"

void cc_frame_padding(cc_frame_buf_t *pframe);
int cc_write_sequence_header(cc_encoder_state_t *enc,uint8_t *dst, int *header_len);
int cc_encoder_set(cc_encoder_state_t *enc);
int cc_write_frame_header(cc_encoder_state_t *enc,PackBSParams *ppack_bs_params, uint8_t *tile_data_curr, int *header_len);
int cc_inter_frame_update_refframes(cc_encoder_state_t *enc);
int cc_manage_refframes(cc_encoder_state_t *enc);
int cc_refresh_reference_frames(cc_encoder_state_t *enc);
void cc_assign_cur_frame_new_fb(cc_encoder_state_t *enc);
int cc_get_ref_frame_map_idx(cc_encoder_state_t *enc,const MV_REFERENCE_FRAME ref_frame);
int cc_update_fb_of_context_type(cc_encoder_state_t *enc);
int cc_av1_scale_references(cc_encoder_state_t *enc);
int cc_release_scaled_references(cc_encoder_state_t *enc);
void cc_pick_filter_level(cc_encoder_state_t *enc);
void cc_loop_filter_frame(cc_encoder_state_t *enc);
int cc_analysis_sb(int block_x,int block_y,int block_size,cc_encoder_state_t *enc);
PARTITION_TYPE cc_get_partition_depth_first(int block_x,int block_y,int block_size,cc_encoder_state_t *enc);

int cc_encode_block(int block_x,int block_y,int block_size,cc_encoder_state_t *enc);
#endif /* cc_video_frame_h */
