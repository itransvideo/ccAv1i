//
//  cc_bitrate_control.c
//  aom
//
//  Created by wang kai on 2023/3/28.
//

#include "cc_bitrate_control.h"
#include "cc_libaom_decls.h"
#define MIN_BPB_FACTOR 0.005
#define MAX_BPB_FACTOR 50
#define BPER_MB_NORMBITS 9
#define FRAME_OVERHEAD_BITS 200


void cc_calc_target_frame_size_one_pass_cbr(ccAv1_s *ccAv1)
{
    int64_t target;
    if (ccAv1->frame_number == 0) {
        ccAv1->avg_frame_bandwidth =
            (int)round(ccAv1->target_bandwidth / ccAv1->framerate);

      target = (ccAv1->starting_buffer_level / 2);
    }
    else if(ccAv1->current_frame.frame_type==KEY_FRAME)
    {
        int kf_boost = 32;
        int framerate = (int)round(ccAv1->framerate);

        kf_boost = AOMMAX(kf_boost, (int)(2 * framerate - 16));
        if (ccAv1->frames_since_key < framerate / 2) {
          kf_boost = (int)(kf_boost * ccAv1->frames_since_key / (framerate / 2));
        }
        target = ((16 + kf_boost) * ccAv1->avg_frame_bandwidth) >> 4;

        
        return;
    }
    else
    {
        const int64_t one_pct_bits = 1 + ccAv1->optimal_buffer_level / 100;
        const int64_t diff = ccAv1->optimal_buffer_level - ccAv1->buffer_level;
        target = ccAv1->avg_frame_bandwidth;
        if (diff > 0) {
          // Lower the target bandwidth for this frame.
          const int pct_low =
              (int)AOMMIN(diff / one_pct_bits, ccAv1->under_shoot_pct);
          target -= (target * pct_low) / 200;
        } else if (diff < 0) {
          // Increase the target bandwidth for this frame.
          const int pct_high =
              (int)AOMMIN(-diff / one_pct_bits, ccAv1->over_shoot_pct);
          target += (target * pct_high) / 200;
        }
    }
    ccAv1->this_frame_target = target;
    ccAv1->sb64_target_rate =
        (int)(((int64_t)ccAv1->this_frame_target << 12) / (ccAv1->width * ccAv1->height));

}

void cc_update_buffer_level(ccAv1_s *ccAv1,int encoded_frame_size)
{
    ccAv1->bits_off_target += ccAv1->avg_frame_bandwidth - encoded_frame_size*8;
    ccAv1->buffer_level = ccAv1->bits_off_target;
}
int cc_estimate_bits_at_q(const ccAv1_s *ccAv1, int q,
                           double correction_factor) {
  const FRAME_TYPE frame_type = ccAv1->current_frame.frame_type;
  const int mbs = av1_get_MBs(ccAv1->width, ccAv1->height);
  const int bpm =
      (int)(cc_rc_bits_per_mb(ccAv1, frame_type, q, correction_factor));
  return AOMMAX(FRAME_OVERHEAD_BITS,
                (int)((uint64_t)bpm * mbs) >> BPER_MB_NORMBITS);
}
void set_rate_correction_factor(ccAv1_s *ccAv1, double factor) {

  factor = fclamp(factor, MIN_BPB_FACTOR, MAX_BPB_FACTOR);

  if (ccAv1->current_frame.frame_type == KEY_FRAME) {
      ccAv1->rate_correction_factors[KF_STD] = factor;
  } else {
      ccAv1->rate_correction_factors[INTER_NORMAL] = factor;
  }
}
void cc_update_rate_correction_factors(ccAv1_s *ccAv1,int frame_size)
{
    int is_screen_content_type=0;
    double adjustment_limit=0;
    double correction_factor = 1.0;
    double rate_correction_factor = cc_get_rate_correction_factor(ccAv1);

    int projected_size_based_on_q = cc_estimate_bits_at_q(ccAv1, ccAv1->quant_params.base_qindex, rate_correction_factor);

    if (projected_size_based_on_q > FRAME_OVERHEAD_BITS)
      correction_factor = (double)frame_size*8 /
                          (double)projected_size_based_on_q;

    // Clamp correction factor to prevent anything too extreme
    correction_factor = AOMMAX(correction_factor, 0.25);
    if (correction_factor > 0.0) {
      if (is_screen_content_type) {
        adjustment_limit =
            0.25 + 0.5 * AOMMIN(0.5, fabs(log10(correction_factor)));
      } else {
        adjustment_limit =
            0.25 + 0.75 * AOMMIN(0.5, fabs(log10(correction_factor)));
      }
    } else {
      adjustment_limit = 0.75;
    }
    
    if (correction_factor > 1.01) {
      // We are not already at the worst allowable quality
      correction_factor = (1.0 + ((correction_factor - 1.0) * adjustment_limit));
      rate_correction_factor = rate_correction_factor * correction_factor;
      // Keep rate_correction_factor within limits
      if (rate_correction_factor > MAX_BPB_FACTOR)
        rate_correction_factor = MAX_BPB_FACTOR;
    } else if (correction_factor < 0.99) {
      // We are not already at the best allowable quality
      correction_factor = 1.0 / correction_factor;
      correction_factor = (1.0 + ((correction_factor - 1.0) * adjustment_limit));
      correction_factor = 1.0 / correction_factor;

      rate_correction_factor = rate_correction_factor * correction_factor;

      // Keep rate_correction_factor within limits
      if (rate_correction_factor < MIN_BPB_FACTOR)
        rate_correction_factor = MIN_BPB_FACTOR;
    }
    set_rate_correction_factor(ccAv1, rate_correction_factor);
}
double cc_get_rate_correction_factor(ccAv1_s *ccAv1) {
  double rcf;
  double rate_correction_factors_kfstd;
  double rate_correction_factors_gfarfstd;
  double rate_correction_factors_internormal;

  rate_correction_factors_kfstd         = ccAv1->rate_correction_factors[KF_STD];
  rate_correction_factors_gfarfstd      = ccAv1->rate_correction_factors[GF_ARF_STD];
  rate_correction_factors_internormal   = ccAv1->rate_correction_factors[INTER_NORMAL];

  if (ccAv1->current_frame.frame_type == KEY_FRAME) {
      rcf = rate_correction_factors_kfstd;
  } else{
      rcf = rate_correction_factors_internormal;
  }
  return fclamp(rcf, MIN_BPB_FACTOR, MAX_BPB_FACTOR);
}
int cc_rc_bits_per_mb(const ccAv1_s *ccAv1, FRAME_TYPE frame_type, int qindex,
                       double correction_factor) {
  const int is_screen_content_type = 0;
  const aom_bit_depth_t bit_depth = AOM_BITS_8;
  const double q = av1_convert_qindex_to_q(qindex, bit_depth);
  int enumerator = av1_get_bpmb_enumerator(frame_type, is_screen_content_type);

  assert(correction_factor <= MAX_BPB_FACTOR &&
         correction_factor >= MIN_BPB_FACTOR);

  // q based adjustment to baseline enumerator
  return (int)(enumerator * correction_factor / q);
}
int cc_find_closest_qindex_by_rate(int desired_bits_per_mb,
                                       const ccAv1_s *ccAv1,
                                       double correction_factor,
                                       int worst_qindex,int best_qindex) {
  // Find 'qindex' based on 'desired_bits_per_mb'.
  assert(best_qindex <= worst_qindex);
  int low = best_qindex;
  int high = worst_qindex;
  while (low < high) {
    const int mid = (low + high) >> 1;
    const int mid_bits_per_mb =
      cc_rc_bits_per_mb(ccAv1, ccAv1->current_frame.frame_type,mid, correction_factor);
    if (mid_bits_per_mb > desired_bits_per_mb) {
      low = mid + 1;
    } else {
      high = mid;
    }
  }
  assert(low == high);

  // Calculate rate difference of this q index from the desired rate.
  const int curr_q = low;
  const int curr_bits_per_mb =
    cc_rc_bits_per_mb(ccAv1, ccAv1->current_frame.frame_type, curr_q,correction_factor );
  const int curr_bit_diff = (curr_bits_per_mb <= desired_bits_per_mb)
                                ? desired_bits_per_mb - curr_bits_per_mb
                                : INT_MAX;
  assert((curr_bit_diff != INT_MAX && curr_bit_diff >= 0) ||
         curr_q == worst_qindex);

  // Calculate rate difference for previous q index too.
  const int prev_q = curr_q - 1;
  int prev_bit_diff;
  if (curr_bit_diff == INT_MAX || curr_q == best_qindex) {
    prev_bit_diff = INT_MAX;
  } else {
    const int prev_bits_per_mb =
      cc_rc_bits_per_mb(ccAv1, ccAv1->current_frame.frame_type, prev_q, correction_factor);
    assert(prev_bits_per_mb > desired_bits_per_mb);
    prev_bit_diff = prev_bits_per_mb - desired_bits_per_mb;
  }

  // Pick one of the two q indices, depending on which one has rate closer to
  // the desired rate.
  return (curr_bit_diff <= prev_bit_diff) ? curr_q : prev_q;
}
int cc_rc_regulate_q(ccAv1_s *ccAv1,int active_worst_quality,int active_best_quality) {
  const int MBs = av1_get_MBs(ccAv1->width, ccAv1->height);
  const double correction_factor = cc_get_rate_correction_factor(ccAv1);
  const int target_bits_per_mb =
      (int)(((uint64_t)ccAv1->this_frame_target << BPER_MB_NORMBITS) / MBs);

  int q =
      cc_find_closest_qindex_by_rate(target_bits_per_mb, ccAv1, correction_factor,active_worst_quality,active_best_quality);
    
//  if (cpi->oxcf.rc_cfg.mode == AOM_CBR && has_no_stats_stage(cpi))
//    return adjust_q_cbr(cpi, q, active_worst_quality, width, height);

  return q;
}
void cc_pick_q_and_bounds_no_stats_cbr(ccAv1_s *ccAv1)
{
    int active_worst_quality = 250;
    int active_best_quality = 10;
    
    if(ccAv1->last_inter_qindex!=0)
    {
        active_worst_quality = AOMMIN(250,ccAv1->last_inter_qindex+20);
        active_best_quality  = AOMMAX(1,ccAv1->last_inter_qindex-20);
    }
    
    int q = cc_rc_regulate_q(ccAv1,active_worst_quality,active_best_quality);
    ccAv1->quant_params.base_qindex=q;
    
    if(ccAv1->current_frame.frame_type==INTER_FRAME)
    {
        ccAv1->last_inter_qindex=q;
    }
    
}
