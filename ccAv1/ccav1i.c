#include "ccav1i.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cc_video_enc.h"
#include "cc_video_frame.h"
#include "cc_bitrate_control.h"
#include "cc_libaom_decls.h"
#include "av1/encoder/bitstream.h"
#include "aom_dsp/bitwriter_buffer.h"
#include "av1/aom/aom_integer.h"

struct ccav1_encoder {
    cc_encoder_state_t *cc;
    cc_rate_control_t rc;
    int cq_level;
    int cbr_enabled;
    int kf_min_interval;
    int scene_cut;
    int width, height;
    size_t yuv_size;
    uint8_t *dst;
    uint8_t *tile_head;
    uint8_t *yuv_buf;
    AV1LevelParams level_params;
    int frame_header_count;
    int counter;
};

static uint8_t cc_get_frame_type_default(const cc_encoder_state_t *enc_handle, int counter) {
    FRAME_TYPE frame_type = INTER_FRAME;
    const int kf_int = (enc_handle->kf_interval > 0) ? enc_handle->kf_interval : 100;
    if (counter % kf_int == 0) frame_type = KEY_FRAME;
    return frame_type;
}

static void cc_set_err(char *errbuf, size_t errbuf_size, const char *msg) {
    if (errbuf != NULL && errbuf_size > 0) {
        snprintf(errbuf, errbuf_size, "%s", msg);
    }
}

void ccav1_config_init_default(ccav1_config *cfg, int width, int height) {
    if (cfg == NULL) return;
    cfg->width = width;
    cfg->height = height;
    cfg->fps_num = 30;
    cfg->fps_den = 1;
    cfg->kf_interval = 100;
    cfg->preset = CCAV1_PRESET_DEFAULT;
    cfg->rate_mode = CCAV1_RATE_CQ;
    cfg->cq_level = 32;
    cfg->target_bitrate_kbps = 0;
    cfg->kf_min_interval = 16;
    cfg->scene_cut = 1;
    cfg->color_range = 0;
    cfg->color_primaries = AOM_CICP_CP_UNSPECIFIED;
    cfg->color_trc = AOM_CICP_TC_UNSPECIFIED;
    cfg->color_matrix = AOM_CICP_MC_UNSPECIFIED;
    cfg->chroma_sample_position = AOM_CSP_UNKNOWN;
}

static int cc_color_primaries_valid(int v) {
    switch (v) {
        case AOM_CICP_CP_UNSPECIFIED:
        case AOM_CICP_CP_BT_709:
        case AOM_CICP_CP_BT_470_M:
        case AOM_CICP_CP_BT_470_B_G:
        case AOM_CICP_CP_BT_601:
        case AOM_CICP_CP_SMPTE_240:
        case AOM_CICP_CP_GENERIC_FILM:
        case AOM_CICP_CP_BT_2020:
        case AOM_CICP_CP_XYZ:
        case AOM_CICP_CP_SMPTE_431:
        case AOM_CICP_CP_SMPTE_432:
        case AOM_CICP_CP_EBU_3213:
            return 1;
        default:
            return 0;
    }
}

static int cc_color_trc_valid(int v) {
    switch (v) {
        case AOM_CICP_TC_UNSPECIFIED:
        case AOM_CICP_TC_BT_709:
        case AOM_CICP_TC_BT_470_M:
        case AOM_CICP_TC_BT_470_B_G:
        case AOM_CICP_TC_BT_601:
        case AOM_CICP_TC_SMPTE_240:
        case AOM_CICP_TC_LINEAR:
        case AOM_CICP_TC_LOG_100:
        case AOM_CICP_TC_LOG_100_SQRT10:
        case AOM_CICP_TC_IEC_61966:
        case AOM_CICP_TC_BT_1361:
        case AOM_CICP_TC_SRGB:
        case AOM_CICP_TC_BT_2020_10_BIT:
        case AOM_CICP_TC_BT_2020_12_BIT:
        case AOM_CICP_TC_SMPTE_2084:
        case AOM_CICP_TC_SMPTE_428:
        case AOM_CICP_TC_HLG:
            return 1;
        default:
            return 0;
    }
}

static int cc_color_matrix_valid(int v) {
    switch (v) {
        case AOM_CICP_MC_UNSPECIFIED:
        case AOM_CICP_MC_BT_709:
        case AOM_CICP_MC_FCC:
        case AOM_CICP_MC_BT_470_B_G:
        case AOM_CICP_MC_BT_601:
        case AOM_CICP_MC_SMPTE_240:
        case AOM_CICP_MC_BT_2020_NCL:
        case AOM_CICP_MC_CHROMAT_NCL:
            return 1;
        default:
            return 0;
    }
}

ccav1_encoder *ccav1_encoder_create(const ccav1_config *cfg, char *errbuf, size_t errbuf_size) {
    if (errbuf != NULL && errbuf_size > 0) errbuf[0] = '\0';
    if (cfg == NULL) {
        cc_set_err(errbuf, errbuf_size, "Error: ccav1_config is NULL.");
        return NULL;
    }
    const int width = cfg->width;
    const int height = cfg->height;
    if (width <= 0 || height <= 0 || (width % 8) != 0 || (height % 8) != 0) {
        cc_set_err(errbuf, errbuf_size, "Error: --width and --height must be positive multiples of 8 (yuv420p).\n");
        return NULL;
    }
    if (cfg->kf_interval <= 0) {
        cc_set_err(errbuf, errbuf_size, "Error: --kf-interval must be a positive integer.\n");
        return NULL;
    }
    if (cfg->preset != CCAV1_PRESET_SLOW && cfg->preset != CCAV1_PRESET_FAST && cfg->preset != CCAV1_PRESET_DEFAULT) {
        cc_set_err(errbuf, errbuf_size, "Error: preset must be CCAV1_PRESET_FAST, CCAV1_PRESET_DEFAULT or CCAV1_PRESET_SLOW.\n");
        return NULL;
    }
    if (cfg->rate_mode == CCAV1_RATE_CQ) {
        if (cfg->cq_level < 0 || cfg->cq_level > 63) {
            cc_set_err(errbuf, errbuf_size, "Error: --cq-level must be an integer in [0, 63].\n");
            return NULL;
        }
    } else if (cfg->rate_mode == CCAV1_RATE_CBR) {
        if (cfg->target_bitrate_kbps <= 0) {
            cc_set_err(errbuf, errbuf_size, "Error: --target-bitrate must be a positive integer in kbps.\n");
            return NULL;
        }
    } else {
        cc_set_err(errbuf, errbuf_size, "Error: invalid rate_mode.\n");
        return NULL;
    }
    if (cfg->kf_min_interval < 0 || (cfg->scene_cut != 0 && cfg->scene_cut != 1)) {
        cc_set_err(errbuf, errbuf_size, "Error: kf_min_interval must be >= 0 and scene_cut must be 0 or 1.\n");
        return NULL;
    }
    if ((cfg->color_range != 0 && cfg->color_range != 1) ||
        !cc_color_primaries_valid(cfg->color_primaries) ||
        !cc_color_trc_valid(cfg->color_trc) ||
        !cc_color_matrix_valid(cfg->color_matrix) ||
        (cfg->chroma_sample_position < 0 || cfg->chroma_sample_position > 2)) {
        cc_set_err(errbuf, errbuf_size, "Error: invalid color configuration (color_range 0/1, valid CICP ids, color_matrix non-identity for 4:2:0, chroma_sample_position 0..2).\n");
        return NULL;
    }

    ccav1_encoder *e = (ccav1_encoder *)calloc(1, sizeof(ccav1_encoder));
    if (e == NULL) {
        cc_set_err(errbuf, errbuf_size, "Error: out of memory allocating encoder context.\n");
        return NULL;
    }
    e->width = width;
    e->height = height;
    e->yuv_size = (size_t)(width * height * 3 / 2);
    e->cq_level = (cfg->rate_mode == CCAV1_RATE_CQ) ? cfg->cq_level : -1;
    e->cbr_enabled = (cfg->rate_mode == CCAV1_RATE_CBR);
    const int fps_num = cfg->fps_num > 0 ? cfg->fps_num : 30;
    const int fps_den = cfg->fps_den > 0 ? cfg->fps_den : 1;

    e->cc = (cc_encoder_state_t *)cc_encode_init(width, height, NULL);
    if (e->cc == NULL) goto fail;
    e->kf_min_interval = cfg->kf_min_interval;
    e->scene_cut = cfg->scene_cut;
    e->cc->kf_interval = cfg->kf_interval;
    e->cc->fast_mode = cfg->preset;

    cc_encoder_set(e->cc);
    e->cc->seq_params.color_primaries = (aom_color_primaries_t)cfg->color_primaries;
    e->cc->seq_params.transfer_characteristics = (aom_transfer_characteristics_t)cfg->color_trc;
    e->cc->seq_params.matrix_coefficients = (aom_matrix_coefficients_t)cfg->color_matrix;
    e->cc->seq_params.color_range = cfg->color_range;
    e->cc->seq_params.chroma_sample_position = (aom_chroma_sample_position_t)cfg->chroma_sample_position;
    av1_rc_init_minq_luts();

    size_t dst_cap = (size_t)width * (size_t)height * 4u;
    if (dst_cap < 4u * 1024u * 1024u) dst_cap = 4u * 1024u * 1024u;
    e->dst = (uint8_t *)malloc(dst_cap);
    e->tile_head = (uint8_t *)malloc(65536u);
    e->yuv_buf = (uint8_t *)malloc(e->yuv_size);
    if (e->dst == NULL || e->tile_head == NULL || e->yuv_buf == NULL) goto fail;

    memset(&e->level_params, 0, sizeof(e->level_params));
    e->level_params.keep_level_stats = 0;
    cc_rc_init(&e->rc, cfg->target_bitrate_kbps, (double)fps_num, (double)fps_den, width, height);
    return e;

fail:
    cc_set_err(errbuf, errbuf_size, "Error: failed to initialize encoder resources.\n");
    ccav1_encoder_destroy(e);
    return NULL;
}

int ccav1_encode_frame(ccav1_encoder *e, const uint8_t *yuv_i420, size_t yuv_size, ccav1_packet *pkt) {
    return ccav1_encode_frame_flags(e, yuv_i420, yuv_size, CCAV1_FRAME_FLAG_NONE, pkt);
}

int ccav1_encode_frame_flags(ccav1_encoder *e, const uint8_t *yuv_i420, size_t yuv_size, unsigned int flags, ccav1_packet *pkt) {
    if (e == NULL || e->cc == NULL || yuv_i420 == NULL || pkt == NULL || yuv_size < e->yuv_size ||
        (flags & ~(unsigned int)CCAV1_FRAME_FLAG_KEY) != 0u) {
        return CCAV1_ERR_INVALID_ARG;
    }
    memcpy(e->yuv_buf, yuv_i420, e->yuv_size);

    cc_encoder_state_t *enc_handle = e->cc;
    unsigned char *input_yuv_buf = e->yuv_buf;
    uint8_t *dst = e->dst;
    const int width = e->width;
    const int height = e->height;
    const int counter = e->counter;
    const int fix_q = e->cq_level;
    const int cbr_enabled = e->cbr_enabled;
    int sequence_head_len = 0;
    uint32_t total_size = 0;
    int err = 0;
    int frame_head_len = 0;
    cc_rate_control_t *rc = &e->rc;
    AV1LevelParams *level_params = &e->level_params;
    int *frame_header_count = &e->frame_header_count;
    uint8_t *tile_data_curr = e->tile_head;

    int cc_want_kf = (cc_get_frame_type_default(enc_handle, counter) == KEY_FRAME);
    if (!cc_want_kf && (flags & CCAV1_FRAME_FLAG_KEY)) {
        cc_want_kf = 1;
    } else if (!cc_want_kf && e->scene_cut && e->kf_min_interval >= 0 &&
               counter >= e->kf_min_interval && enc_handle->frames_since_key >= e->kf_min_interval) {
        const int pw = enc_handle->width, ph = enc_handle->height;
        const unsigned char *cur_y = input_yuv_buf;
        const unsigned char *prev_y = enc_handle->last_yuv->frame[0];
        const int prev_st = enc_handle->last_yuv->stride[0];
        unsigned long sad_sum = 0;
        int cnt_px = 0;
        for (int yy = 0; yy < ph; yy += 4) {
            for (int xx = 0; xx < pw; xx += 4) {
                sad_sum += (unsigned long)abs((int)cur_y[yy * pw + xx] - (int)prev_y[yy * prev_st + xx]);
                cnt_px++;
            }
        }
        const double mad_in = cnt_px > 0 ? (double)sad_sum / (double)cnt_px : 0.0;
        if (mad_in >= 45.0) cc_want_kf = 1;
    }
    if (cc_want_kf) {
        enc_handle->current_frame.frame_type = KEY_FRAME;
        enc_handle->this_key_frame_forced = true;
        if (counter == 0) enc_handle->this_key_frame_forced = false;
    } else {
        enc_handle->current_frame.frame_type = INTER_FRAME;
    }

    if (cbr_enabled) {
        cc_rc_select_q(rc, enc_handle, counter, input_yuv_buf, width, height);
    } else if (fix_q != -1) {
        cc_cq_select_q(enc_handle, fix_q);
    }

    if (enc_handle->current_frame.frame_type == KEY_FRAME) {
        cc_write_sequence_header(enc_handle, dst, &sequence_head_len);
        enc_handle->update_type[enc_handle->gf_frame_index] = KF_UPDATE;
        enc_handle->gf_frame_index = 0;
        enc_handle->frame_number = 0;
    }
    if (enc_handle->current_frame.frame_type == INTER_FRAME) {
        enc_handle->update_type[enc_handle->gf_frame_index] = LF_UPDATE;
        enc_handle->frames_since_key++;
    }
    enc_handle->current_frame.frame_number = enc_handle->frame_number;

    cc_pick_filter_level(enc_handle);
    cc_assign_cur_frame_new_fb(enc_handle);
    cc_manage_refframes(enc_handle);
    enc_handle->ref_yuv = enc_handle->ref_frame_bufs[enc_handle->remapped_ref_idx[LAST_FRAME - LAST_FRAME]];
    cc_inter_frame_update_refframes(enc_handle);

    PackBSParams pack_bs_params;
    memset(&pack_bs_params, 0, sizeof(pack_bs_params));
    struct aom_write_bit_buffer saved_wb;
    memset(&saved_wb, 0, sizeof(saved_wb));

    pack_bs_params.dst = dst + sequence_head_len;
    pack_bs_params.curr_tg_hdr_size = 0;
    pack_bs_params.is_last_tile_in_tg = 1;
    pack_bs_params.new_tg = 1;
    pack_bs_params.obu_extn_header = '\0';
    pack_bs_params.obu_header_size = 0;
    pack_bs_params.saved_wb = &saved_wb;
    pack_bs_params.tile_col = 0;
    pack_bs_params.tile_row = 0;
    pack_bs_params.tile_data_curr = tile_data_curr;
    pack_bs_params.total_size = &total_size;

    cc_write_frame_header(enc_handle, &pack_bs_params, tile_data_curr, &frame_head_len);

    cc_set_cur_frame(input_yuv_buf, enc_handle);
    err = cc_encode_frame(enc_handle, pack_bs_params.dst);
    if (err) return CCAV1_ERR_ENCODE;

    size_t length_field_size =
        av1_obu_memmove(sequence_head_len + 1, pack_bs_params.curr_tg_hdr_size + enc_handle->w->pos - 1, dst);
    av1_write_uleb_obu_size(sequence_head_len + 1, pack_bs_params.curr_tg_hdr_size + enc_handle->w->pos - 1, dst);

    int frame_size = (int)(sequence_head_len + pack_bs_params.curr_tg_hdr_size + enc_handle->w->pos + length_field_size);
    {
        uint32_t obu_header_size = 1;
        const uint32_t obu_payload_size = 0;
        length_field_size = aom_uleb_size_in_bytes(0);
        const size_t move_offset = obu_header_size + length_field_size;
        memmove(dst + move_offset, dst, frame_size);
        obu_header_size = av1_write_obu_header(level_params, frame_header_count,
                                               OBU_TEMPORAL_DELIMITER, 0, dst);
        av1_write_uleb_obu_size(obu_header_size, obu_payload_size, dst);
    }

    pkt->data = dst;
    pkt->size = (size_t)(frame_size + 2);
    pkt->is_keyframe = (enc_handle->current_frame.frame_type == KEY_FRAME) ? 1 : 0;
    pkt->frame_index = counter;

    if (cbr_enabled) {
        cc_rc_update_after_frame(rc, (double)enc_handle->quant_params.base_qindex, frame_size);
    }

    enc_handle->gf_frame_index++;
    enc_handle->frame_number++;
    if (enc_handle->current_frame.frame_type == KEY_FRAME) {
        enc_handle->frames_since_key = 0;
    }
    e->counter++;
    enc_handle->total_frame_counter++;
    return CCAV1_OK;
}

int ccav1_get_recon_plane(const ccav1_encoder *enc, int plane,
                          const uint8_t **data, int *stride, int *width, int *height) {
    if (enc == NULL || enc->cc == NULL || plane < 0 || plane > 2) return CCAV1_ERR_INVALID_ARG;
    if (enc->cc->recon_yuv == NULL) return CCAV1_ERR_INVALID_ARG;
    if (data) *data = enc->cc->recon_yuv->frame[plane];
    if (stride) *stride = enc->cc->recon_yuv->stride[plane];
    if (width) *width = enc->cc->recon_yuv->width[plane];
    if (height) *height = enc->cc->recon_yuv->height[plane];
    return CCAV1_OK;
}

void ccav1_encoder_destroy(ccav1_encoder *enc) {
    if (enc == NULL) return;
    cc_encode_free(enc->cc);
    free(enc->dst);
    free(enc->tile_head);
    free(enc->yuv_buf);
    free(enc);
}
