/*
 * ccAv1i AV1 encoder wrapper (macOS arm64)
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

/**
 * @file
 * AV1 encoder support via ccAv1i (forward-only, low-latency)
 */

#include <pthread.h>
#include <stdint.h>

#include "ccav1i.h"

#include "libavutil/avutil.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/rational.h"

#include "avcodec.h"
#include "bsf.h"
#include "codec_internal.h"
#include "encode.h"

typedef struct CCav1iContext {
    const AVClass *class;

    ccav1_encoder *enc;
    AVBSFContext *bsf;
    uint8_t *in_buf;
    size_t in_buf_size;
    int frame_count;

    int preset;
    int crf;
    int scene_cut;
} CCav1iContext;

static int ccav1i_matrix_supported(int colorspace)
{
    switch (colorspace) {
    case AVCOL_SPC_UNSPECIFIED:
    case AVCOL_SPC_BT709:
    case AVCOL_SPC_FCC:
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
    case AVCOL_SPC_SMPTE240M:
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_CHROMA_DERIVED_NCL:
        return 1;
    default:
        return 0;
    }
}

static av_cold int ccav1i_open_encoder(AVCodecContext *avctx)
{
    CCav1iContext *s = avctx->priv_data;
    ccav1_config cfg;
    char errbuf[256] = { 0 };
    int fps_num = 30, fps_den = 1;

    if (avctx->width <= 0 || avctx->height <= 0 ||
        (avctx->width % 8) != 0 || (avctx->height % 8) != 0) {
        av_log(avctx, AV_LOG_ERROR,
               "ccAv1i requires width and height to be positive multiples of 8 (got %dx%d); "
               "pad input first, e.g. -vf pad=ceil(iw/8)*8:ceil(ih/8)*8\n",
               avctx->width, avctx->height);
        return AVERROR(EINVAL);
    }
    if (avctx->width > 8192 || avctx->height > 8192) {
        av_log(avctx, AV_LOG_ERROR, "ccAv1i supports dimensions up to 8192x8192 (got %dx%d)\n",
               avctx->width, avctx->height);
        return AVERROR(EINVAL);
    }
    if (!ccav1i_matrix_supported(avctx->colorspace)) {
        av_log(avctx, AV_LOG_ERROR,
               "ccAv1i 4:2:0 profile 0 does not support colorspace/matrix %d; use BT.709, "
               "BT.470BG, SMPTE170M/BT.601, FCC, SMPTE240M, BT2020-NCL or unspecified\n",
               avctx->colorspace);
        return AVERROR(EINVAL);
    }

    ccav1_config_init_default(&cfg, avctx->width, avctx->height);
    cfg.preset = s->preset;
    cfg.kf_interval = avctx->gop_size > 0 ? avctx->gop_size : 100;
    cfg.kf_min_interval = avctx->keyint_min >= 0 ? avctx->keyint_min : 16;
    cfg.scene_cut = s->scene_cut;

    if (avctx->framerate.num > 0 && avctx->framerate.den > 0) {
        av_reduce(&fps_num, &fps_den, avctx->framerate.num, avctx->framerate.den, 1000000);
    } else if (avctx->time_base.num > 0 && avctx->time_base.den > 0) {
        av_reduce(&fps_num, &fps_den, avctx->time_base.den, avctx->time_base.num, 1000000);
    }
    cfg.fps_num = fps_num;
    cfg.fps_den = fps_den;

    if (s->crf >= 0 && avctx->bit_rate > 0) {
        av_log(avctx, AV_LOG_ERROR, "-crf and -b:v cannot be used together with libccav1i; use only one\n");
        return AVERROR(EINVAL);
    }
    if (s->crf >= 0) {
        cfg.rate_mode = CCAV1_RATE_CQ;
        cfg.cq_level = s->crf;
    } else if (avctx->bit_rate > 0) {
        int64_t kbps = (avctx->bit_rate + 500) / 1000;
        if (kbps < 1) kbps = 1;
        if (kbps > 1000000000) kbps = 1000000000;
        cfg.rate_mode = CCAV1_RATE_CBR;
        cfg.target_bitrate_kbps = (int)kbps;
    } else {
        cfg.rate_mode = CCAV1_RATE_CQ;
        cfg.cq_level = 32;
    }

    cfg.color_range = (avctx->color_range == AVCOL_RANGE_JPEG) ? 1 : 0;
    cfg.color_matrix = avctx->colorspace;
    cfg.color_primaries = avctx->color_primaries;
    cfg.color_trc = avctx->color_trc;

    ccav1_encoder_destroy(s->enc);
    s->enc = ccav1_encoder_create(&cfg, errbuf, sizeof(errbuf));
    if (!s->enc) {
        av_log(avctx, AV_LOG_ERROR, "ccav1_encoder_create failed: %s\n", errbuf);
        return AVERROR(EINVAL);
    }

    if (!s->in_buf) {
        s->in_buf_size = (size_t)avctx->width * avctx->height * 3 / 2;
        s->in_buf = av_malloc(s->in_buf_size);
        if (!s->in_buf)
            return AVERROR(ENOMEM);
    }
    return 0;
}

static av_cold int ccav1i_init(AVCodecContext *avctx)
{
    CCav1iContext *s = avctx->priv_data;
    int ret;

    ret = ccav1i_open_encoder(avctx);
    if (ret < 0)
        return ret;

    if (avctx->flags & AV_CODEC_FLAG_GLOBAL_HEADER) {
        const AVBitStreamFilter *filter = av_bsf_get_by_name("extract_extradata");
        if (!filter) {
            av_log(avctx, AV_LOG_ERROR, "extract_extradata bitstream filter not found\n");
            return AVERROR_BUG;
        }
        ret = av_bsf_alloc(filter, &s->bsf);
        if (ret < 0)
            return ret;

        ret = avcodec_parameters_from_context(s->bsf->par_in, avctx);
        if (ret < 0)
            return ret;

        ret = av_bsf_init(s->bsf);
        if (ret < 0)
            return ret;
    }
    return 0;
}

/*
 * ccAv1i partition RDO recursion uses several hundred KB of stack frames,
 * exceeding the default 512 KB pthread stack size on macOS. Run encoding on a
 * thread with an 8 MB stack (same as the macOS main thread used by the CLI).
 */
typedef struct CCav1iEncodeJob {
    ccav1_encoder *enc;
    const uint8_t *in_buf;
    size_t in_size;
    unsigned int flags;
    ccav1_packet pkt;
    int ret;
} CCav1iEncodeJob;

static void *ccav1i_encode_pthread(void *arg)
{
    CCav1iEncodeJob *job = (CCav1iEncodeJob *)arg;
    job->ret = ccav1_encode_frame_flags(job->enc, job->in_buf, job->in_size, job->flags, &job->pkt);
    return NULL;
}

static int ccav1i_encode_on_big_stack(ccav1_encoder *enc, const uint8_t *in_buf,
                                      size_t in_size, unsigned int flags, ccav1_packet *out)
{
    CCav1iEncodeJob job = { enc, in_buf, in_size, flags, { 0 }, CCAV1_ERR_ENCODE };
    pthread_attr_t attr;
    pthread_t tid;
    int ret = pthread_attr_init(&attr);
    if (ret != 0)
        return AVERROR_EXTERNAL;
    ret = pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
    if (ret != 0) {
        pthread_attr_destroy(&attr);
        return AVERROR_EXTERNAL;
    }
    ret = pthread_create(&tid, &attr, ccav1i_encode_pthread, &job);
    pthread_attr_destroy(&attr);
    if (ret != 0)
        return AVERROR_EXTERNAL;
    pthread_join(tid, NULL);
    *out = job.pkt;
    return job.ret;
}

static int ccav1i_encode(AVCodecContext *avctx, AVPacket *pkt,
                         const AVFrame *frame, int *got_packet)
{
    CCav1iContext *s = avctx->priv_data;
    ccav1_packet cpkt;
    int ret, i, j;
    unsigned int flags = CCAV1_FRAME_FLAG_NONE;
    const int w = avctx->width, h = avctx->height;
    const int cw = w / 2, ch = h / 2;

    *got_packet = 0;
    if (!frame)
        return 0;

    if (s->frame_count == 0) {
        int reopen = 0;
        if (frame->colorspace != AVCOL_SPC_UNSPECIFIED && frame->colorspace != avctx->colorspace) {
            avctx->colorspace = frame->colorspace;
            reopen = 1;
        }
        if (frame->color_range != AVCOL_RANGE_UNSPECIFIED && frame->color_range != avctx->color_range) {
            avctx->color_range = frame->color_range;
            reopen = 1;
        }
        if (frame->color_primaries != AVCOL_PRI_UNSPECIFIED && frame->color_primaries != avctx->color_primaries) {
            avctx->color_primaries = frame->color_primaries;
            reopen = 1;
        }
        if (frame->color_trc != AVCOL_TRC_UNSPECIFIED && frame->color_trc != avctx->color_trc) {
            avctx->color_trc = frame->color_trc;
            reopen = 1;
        }
        if (reopen) {
            ret = ccav1i_open_encoder(avctx);
            if (ret < 0)
                return ret;
        }
    }

    if (frame->pict_type == AV_PICTURE_TYPE_I)
        flags |= CCAV1_FRAME_FLAG_KEY;

    for (i = 0; i < h; i++)
        memcpy(s->in_buf + (size_t)i * w, frame->data[0] + (size_t)i * frame->linesize[0], w);
    {
        uint8_t *du = s->in_buf + (size_t)w * h;
        uint8_t *dv = du + (size_t)cw * ch;
        for (j = 0; j < ch; j++) {
            memcpy(du + (size_t)j * cw, frame->data[1] + (size_t)j * frame->linesize[1], cw);
            memcpy(dv + (size_t)j * cw, frame->data[2] + (size_t)j * frame->linesize[2], cw);
        }
    }

    ret = ccav1i_encode_on_big_stack(s->enc, s->in_buf, s->in_buf_size, flags, &cpkt);
    if (ret != CCAV1_OK) {
        av_log(avctx, AV_LOG_ERROR, "ccAv1i encoding failed at frame %d (status %d)\n", s->frame_count, ret);
        return AVERROR_EXTERNAL;
    }
    s->frame_count++;

    if (cpkt.size > INT_MAX)
        return AVERROR(ERANGE);
    ret = av_new_packet(pkt, (int)cpkt.size);
    if (ret < 0)
        return ret;
    memcpy(pkt->data, cpkt.data, cpkt.size);

    if (cpkt.is_keyframe)
        pkt->flags |= AV_PKT_FLAG_KEY;

    if (s->bsf) {
        ret = av_bsf_send_packet(s->bsf, pkt);
        if (ret < 0) {
            av_log(avctx, AV_LOG_ERROR, "extract_extradata failed to send packet\n");
            return ret;
        }
        ret = av_bsf_receive_packet(s->bsf, pkt);
        if (ret < 0) {
            av_log(avctx, AV_LOG_ERROR, "extract_extradata failed to receive packet\n");
            return ret;
        }
    }

    *got_packet = 1;
    return 0;
}

static av_cold int ccav1i_close(AVCodecContext *avctx)
{
    CCav1iContext *s = avctx->priv_data;
    ccav1_encoder_destroy(s->enc);
    s->enc = NULL;
    av_freep(&s->in_buf);
    s->in_buf_size = 0;
    av_bsf_free(&s->bsf);
    return 0;
}

#define OFFSET(x) offsetof(CCav1iContext, x)
#define VE AV_OPT_FLAG_VIDEO_PARAM | AV_OPT_FLAG_ENCODING_PARAM

static const AVOption options[] = {
    { "preset", "Encoding preset tier", OFFSET(preset), AV_OPT_TYPE_INT,
      { .i64 = CCAV1_PRESET_DEFAULT }, CCAV1_PRESET_SLOW, CCAV1_PRESET_DEFAULT, VE, .unit = "preset" },
    { "fast",    "Fastest preset tier",  0, AV_OPT_TYPE_CONST, { .i64 = CCAV1_PRESET_FAST },    0, 0, VE, .unit = "preset" },
    { "default", "Balanced default tier",0, AV_OPT_TYPE_CONST, { .i64 = CCAV1_PRESET_DEFAULT }, 0, 0, VE, .unit = "preset" },
    { "slow",    "Highest compression tier", 0, AV_OPT_TYPE_CONST, { .i64 = CCAV1_PRESET_SLOW }, 0, 0, VE, .unit = "preset" },
    { "crf", "Constant quality level (0-63); set this or -b:v, not both (-1 uses CBR when -b:v > 0, else CQ 32)",
      OFFSET(crf), AV_OPT_TYPE_INT, { .i64 = -1 }, -1, 63, VE },
    { "scene-cut", "Enable automatic scene-cut keyframes", OFFSET(scene_cut),
      AV_OPT_TYPE_BOOL, { .i64 = 1 }, 0, 1, VE },
    { NULL },
};

static const AVClass ccav1i_class = {
    .class_name = "libccav1i",
    .item_name  = av_default_item_name,
    .option     = options,
    .version    = LIBAVUTIL_VERSION_INT,
};

static const FFCodecDefault ccav1i_defaults[] = {
    { "b", "0" },
    { "g", "100" },
    { "keyint_min", "16" },
    { NULL },
};

const FFCodec ff_libccav1i_encoder = {
    .p.name         = "libccav1i",
    CODEC_LONG_NAME("ccAv1i forward-only AV1 encoder"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_AV1,
    .priv_data_size = sizeof(CCav1iContext),
    .init           = ccav1i_init,
    .close          = ccav1i_close,
    FF_CODEC_ENCODE_CB(ccav1i_encode),
    .p.capabilities = 0,
    .caps_internal  = FF_CODEC_CAP_INIT_CLEANUP,
    CODEC_PIXFMTS(AV_PIX_FMT_YUV420P),
    .color_ranges   = AVCOL_RANGE_MPEG | AVCOL_RANGE_JPEG,
    .p.priv_class   = &ccav1i_class,
    .defaults       = ccav1i_defaults,
    .p.wrapper_name = "libccav1i",
};
