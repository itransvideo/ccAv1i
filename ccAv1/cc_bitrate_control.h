//
//  cc_bitrate_control.h
//  aom
//
//  Created by wang kai on 2023/3/28.
//

#ifndef cc_bitrate_control_h
#define cc_bitrate_control_h

#include <stdio.h>
#include "cc_video_enc.h"

void cc_calc_target_frame_size_one_pass_cbr(ccAv1_s *ccAv1);
void cc_update_buffer_level(ccAv1_s *ccAv1,int encoded_frame_size);
void cc_update_rate_correction_factors(ccAv1_s *ccAv1,int frame_size);
void cc_pick_q_and_bounds_no_stats_cbr(ccAv1_s *ccAv1);
double cc_get_rate_correction_factor(ccAv1_s *ccAv1);
int cc_rc_bits_per_mb(const ccAv1_s *ccAv1, FRAME_TYPE frame_type, int qindex, double correction_factor);
#endif /* cc_bitrate_control_h */
