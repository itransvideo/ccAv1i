#ifndef cc_bitrate_control_h
#define cc_bitrate_control_h

#include "cc_video_enc.h"

typedef struct cc_rate_control_t {
    double avg_frame_bits;
    double cum_actual_bits;
    double qref_inter;
    double bref_inter;
    double qref_kf;
    double bref_kf;
    double slope_inter;
    double slope_kf;
    int have_inter;
    int have_kf;
    double prev_q_inter;
    double prev_b_inter;
    double prev_q_kf;
    double prev_b_kf;
    int is_key;
} cc_rate_control_t;

void cc_rc_init(cc_rate_control_t *rc, double target_kbps, double fps_num, double fps_den, int width, int height);
void cc_rc_select_q(cc_rate_control_t *rc, cc_encoder_state_t *enc, int counter, const uint8_t *cur_yuv, int width, int height);
void cc_rc_update_after_frame(cc_rate_control_t *rc, double q_used, int frame_size);
void cc_cq_select_q(cc_encoder_state_t *enc, int cq_level);

#endif /* cc_bitrate_control_h */
