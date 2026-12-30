//
//  cc_video_inter_prediction.h
//  aom
//
//  Created by wang kai on 2023/2/14.
//

#ifndef cc_video_inter_prediction_h
#define cc_video_inter_prediction_h

#include <stdio.h>

#include "cc_video_enc.h"
#include "av1/common/reconinter.h"

int cc_inter_block_prediction(
                     int block_x,
                     int block_y,
                     int block_size,
                     cc_encoder_state_t *enc);

static INLINE MV_JOINT_TYPE cc_av1_get_mv_joint(const MV *mv) {
  // row:  Z  col:  Z  | MV_JOINT_ZERO   (0)
  // row:  Z  col: NZ  | MV_JOINT_HNZVZ  (1)
  // row: NZ  col:  Z  | MV_JOINT_HZVNZ  (2)
  // row: NZ  col: NZ  | MV_JOINT_HNZVNZ (3)
  return (!!mv->col) | ((!!mv->row) << 1);
}


#endif /* cc_video_inter_prediction_h */
