#ifndef CC_VIDEO_INTRA_PREDICTION_H_
#define CC_VIDEO_INTRA_PREDICTION_H_

#include "cc_video_enc.h"

int cc_intra_block_prediction(int block_x, int block_y, int block_size, cc_encoder_state_t *enc);

#endif /* CC_VIDEO_INTRA_PREDICTION_H_ */
