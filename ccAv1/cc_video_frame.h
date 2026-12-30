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

void cc_updata_ref_frame(ccAv1_s *ccAv1);
void cc_frame_padding(ccAv1_frame_s *pframe);
int cc_write_sequence_header(ccAv1_s *ccAv1,uint8_t *dst, int *headerLength);
int cc_encoder_set(ccAv1_s *ccAv1);
int cc_write_frame_header(ccAv1_s *ccAv1,PackBSParams *ppack_bs_params, uint8_t *tile_data_curr, int *headerLength);
int cc_inter_frame_update_refframes(ccAv1_s *ccAv1);
int cc_manage_refframes(ccAv1_s *ccAv1);
int cc_refresh_reference_frames(ccAv1_s *ccAv1);
void cc_assign_cur_frame_new_fb(ccAv1_s *ccAv1);
int cc_av1_get_refresh_frame_flags(ccAv1_s *ccAv1,RefFrameMapPair ref_frame_map_pairs[REF_FRAMES]);
int cc_get_ref_frame_map_idx(ccAv1_s *ccAv1,const MV_REFERENCE_FRAME ref_frame);
int cc_update_fb_of_context_type(ccAv1_s *ccAv1);
int cc_av1_scale_references(ccAv1_s *ccAv1);
int cc_release_scaled_references(ccAv1_s *ccAv1);
void cc_pick_filter_level(ccAv1_s *ccAv1);
void cc_loop_filter_frame(ccAv1_s *ccAv1);
void cc_get_intra_q_and_bounds(const ccAv1_s *ccAv1,int *active_best, int *active_worst, int cq_level);
int cc_analysis_SB(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
PARTITION_TYPE cc_get_partition(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
PARTITION_TYPE cc_get_partition_byVariance(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
PARTITION_TYPE cc_get_partition_bySearch_Breadth_First(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
PARTITION_TYPE cc_get_partition_bySearch_Depth_First(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
int cc_compute_rd_mult_based_on_qindex(ccAv1_s *ccAv1);

int cc_encode_block(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
#endif /* cc_video_frame_h */
