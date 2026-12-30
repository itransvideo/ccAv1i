#include "cc_bitrate_control.h"
#include "cc_libaom_decls.h"
#include <math.h>

static int cc_hier_l0_qindex(int base_q) {
    const double ratio = 0.2 + (1.0 - (double)base_q / 255.0) * 0.2;
    const double target = (double)av1_dc_quant_QTX(base_q, 0, AOM_BITS_8) * ratio;
    for (int q = base_q; q > 0; --q) {
        if ((double)av1_dc_quant_QTX(q, 0, AOM_BITS_8) <= target) return q;
    }
    return 1;
}

static int cc_hier_q_target(int base_q, int pos16) {
    const int m = pos16 & 15;
    const int q0 = cc_hier_l0_qindex(base_q);
    if (m == 0) return q0;
    if (m % 2) return base_q;
    int h = (m == 8) ? 2 : ((m == 4 || m == 12) ? 3 : 4);
    int aq = q0;
    while (h > 1) { aq = (aq + base_q + 1) / 2; --h; }
    return AOMMAX(1, aq);
}

static double cc_frame_luma_mean_dx(const uint8_t *y, int width, int height, int stride)
{
    double sum = 0.0;
    long count = 0;
    int yy, xx;
    for (yy = 0; yy < height; yy += 2) {
        const uint8_t *row = y + (size_t)yy * (size_t)stride;
        for (xx = 0; xx + 1 < width; xx += 2) {
            sum += (double)abs((int)row[xx + 1] - (int)row[xx]);
            count++;
        }
    }
    return count > 0 ? sum / (double)count : 10.0;
}

static double cc_cbr_interp_log_bpp(double bpp, const double pts[][2], int n)
{
    int i;
    if (bpp <= pts[0][0]) return pts[0][1];
    for (i = 1; i < n; ++i) {
        if (bpp <= pts[i][0]) {
            const double t = log(bpp / pts[i - 1][0]) / log(pts[i][0] / pts[i - 1][0]);
            return pts[i - 1][1] + t * (pts[i][1] - pts[i - 1][1]);
        }
    }
    return pts[n - 1][1];
}

static double cc_cbr_initial_inter_q(double bpp)
{
    static const double anchors[7][2] = {
        {0.02, 195.0}, {0.04, 155.0}, {0.08, 125.0}, {0.15, 95.0},
        {0.30, 65.0}, {0.60, 42.0}, {1.20, 22.0}
    };
    return cc_cbr_interp_log_bpp(bpp, anchors, 7);
}

static double cc_cbr_initial_kf_q(double bpp)
{
    static const double anchors[8][2] = {
        {0.06, 215.0}, {0.10, 195.0}, {0.16, 175.0}, {0.25, 150.0},
        {0.45, 115.0}, {1.00, 78.0}, {2.00, 50.0}, {4.00, 28.0}
    };
    return cc_cbr_interp_log_bpp(bpp, anchors, 8);
}

void cc_rc_init(cc_rate_control_t *rc, double target_kbps, double fps_num, double fps_den, int width, int height) {
    rc->avg_frame_bits = (target_kbps * 1000.0) * fps_den / fps_num;
    rc->cum_actual_bits = 0.0;
    rc->qref_inter = cc_cbr_initial_inter_q(rc->avg_frame_bits / ((double)width * (double)height));
    rc->bref_inter = rc->avg_frame_bits;
    rc->qref_kf = cc_cbr_initial_kf_q((3.0 * rc->avg_frame_bits) / ((double)width * (double)height));
    rc->bref_kf = 3.0 * rc->avg_frame_bits;
    rc->slope_inter = 0.020;
    rc->slope_kf = 0.011;
    rc->have_inter = 0;
    rc->have_kf = 0;
    rc->prev_q_inter = 0.0;
    rc->prev_b_inter = 0.0;
    rc->prev_q_kf = 0.0;
    rc->prev_b_kf = 0.0;
    rc->is_key = 0;
}

void cc_rc_select_q(cc_rate_control_t *rc, cc_encoder_state_t *enc, int counter, const uint8_t *cur_yuv, int width, int height) {
    rc->is_key = (enc->current_frame.frame_type == KEY_FRAME) ? 1 : 0;
    const double rem = (double)(counter + 1) * rc->avg_frame_bits - rc->cum_actual_bits;
    const double dmax = (rc->is_key ? 8.0 : 3.5) * rc->avg_frame_bits;
    const double dmin = (rc->is_key ? 0.5 : 0.3) * rc->avg_frame_bits;
    const double want = AOMMAX(dmin, AOMMIN(dmax, rem));
    double q_sel;
    const double mad_x = cc_frame_luma_mean_dx(cur_yuv, width, height, width);
    const double detail_ratio = AOMMAX(0.05, mad_x / 10.0);
    if (rc->is_key) {
        if (!rc->have_kf) {
            const double f_kf = AOMMAX(0.65, AOMMIN(1.5, pow(detail_ratio, 0.22)));
            q_sel = cc_cbr_initial_kf_q(want / ((double)width * (double)height)) * f_kf;
        } else {
            q_sel = rc->qref_kf + log(rc->bref_kf / want) / rc->slope_kf;
            const double mj = AOMMAX(30.0, AOMMIN(90.0, 0.4 * rc->qref_kf));
            q_sel = AOMMAX(rc->qref_kf - mj, AOMMIN(rc->qref_kf + mj, q_sel));
        }
    } else {
        if (!rc->have_inter) {
            const double f_i = AOMMAX(0.70, AOMMIN(1.85, pow(detail_ratio, 0.30)));
            q_sel = cc_cbr_initial_inter_q(want / ((double)width * (double)height)) * f_i;
        } else {
            q_sel = rc->qref_inter + log(rc->bref_inter / want) / rc->slope_inter;
            const double mj = AOMMAX(25.0, AOMMIN(80.0, 0.35 * rc->qref_inter));
            q_sel = AOMMAX(rc->qref_inter - mj, AOMMIN(rc->qref_inter + mj, q_sel));
        }
    }
    const int q_int = (int)lround(AOMMAX(4.0, AOMMIN(252.0, q_sel)));
    enc->quant_params.base_qindex = q_int;
    enc->last_boosted_qindex = q_int;
}

void cc_rc_update_after_frame(cc_rate_control_t *rc, double q_used, int frame_size) {
    const double actual_bits = (double)(frame_size + 2) * 8.0;
    rc->cum_actual_bits += actual_bits;
    if (rc->is_key) {
        if (rc->have_kf && fabs(q_used - rc->prev_q_kf) >= 6.0) {
            const double b_obs = (log(rc->prev_b_kf) - log(actual_bits)) / (q_used - rc->prev_q_kf);
            const double b_cl = AOMMAX(0.004, AOMMIN(0.05, b_obs));
            rc->slope_kf = AOMMAX(0.004, AOMMIN(0.05, 0.7 * rc->slope_kf + 0.3 * b_cl));
        }
        rc->prev_q_kf = q_used;
        rc->prev_b_kf = actual_bits;
        rc->qref_kf = q_used;
        rc->bref_kf = AOMMAX(256.0, actual_bits);
        rc->have_kf = 1;
    } else {
        if (rc->have_inter && fabs(q_used - rc->prev_q_inter) >= 12.0) {
            const double b_obs = (log(rc->prev_b_inter) - log(actual_bits)) / (q_used - rc->prev_q_inter);
            const double b_cl = AOMMAX(0.005, AOMMIN(0.06, b_obs));
            rc->slope_inter = AOMMAX(0.005, AOMMIN(0.06, 0.7 * rc->slope_inter + 0.3 * b_cl));
        }
        rc->prev_q_inter = q_used;
        rc->prev_b_inter = actual_bits;
        rc->qref_inter = q_used;
        rc->bref_inter = AOMMAX(256.0, 0.5 * rc->bref_inter + 0.5 * actual_bits);
        rc->have_inter = 1;
    }
}

void cc_cq_select_q(cc_encoder_state_t *enc, int cq_level) {
    int fix_q = cq_level;
    if (fix_q > 63) fix_q = 63;
    enc->quant_params.base_qindex = AOMMAX(1, quantizer_to_qindex[fix_q]);
    enc->last_boosted_qindex = enc->quant_params.base_qindex;

    const int bq = AOMMAX(1, quantizer_to_qindex[fix_q]);
    const int is_kf_q = (enc->current_frame.frame_type == KEY_FRAME);
    const int qt = cc_hier_q_target(bq, is_kf_q ? 0 : (enc->frame_number & 15));
    const double qbl = 0.8;
    enc->quant_params.base_qindex = (qbl == 1.0) ? qt : AOMMAX(1, (int)round(bq + (qt - bq) * qbl));
    enc->last_boosted_qindex = enc->quant_params.base_qindex;
}
