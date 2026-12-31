#ifndef CCAV1I_PUBLIC_H_
#define CCAV1I_PUBLIC_H_

#define CCAV1I_VERSION_STRING "1.1.0"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Preset values match internal encoder tiers; CCAV1_PRESET_DEFAULT is the balanced default. */
typedef enum ccav1_preset {
    CCAV1_PRESET_SLOW = 0,    /* highest compression */
    CCAV1_PRESET_FAST = 1,    /* fastest */
    CCAV1_PRESET_DEFAULT = 2  /* balanced middle tier (used by default) */
} ccav1_preset;

typedef enum ccav1_rate_mode {
    CCAV1_RATE_CQ = 0,   /* constant quality via cq_level */
    CCAV1_RATE_CBR = 1   /* single-pass CBR via target_bitrate_kbps */
} ccav1_rate_mode;

typedef struct ccav1_config {
    int width;               /* positive multiple of 8 (8-bit 4:2:0 I420/yuv420p input) */
    int height;              /* positive multiple of 8 */
    int fps_num;             /* frame rate numerator (default 30 when <= 0) */
    int fps_den;             /* frame rate denominator (default 1 when <= 0) */
    int kf_interval;         /* keyframe interval in frames, must be > 0 (default 100) */
    int preset;              /* ccav1_preset value */
    int rate_mode;           /* ccav1_rate_mode value */
    int cq_level;            /* used when rate_mode == CCAV1_RATE_CQ: integer in [0, 63] */
    int target_bitrate_kbps; /* used when rate_mode == CCAV1_RATE_CBR: positive kbps */
    int kf_min_interval;         /* min frames between automatic scene-cut keyframes (>= 0, default 16); forced keyframes ignore it */
    int scene_cut;               /* automatic scene-cut keyframes: 0 = off, 1 = on (default 1); periodic kf_interval keyframes are unaffected */
    int color_range;             /* 0 = limited/studio [16,235] (default), 1 = full [0,255] */
    int color_primaries;         /* CICP color primaries: 1=BT.709, 6=BT.601, 5=BT.470BG, 9=BT.2020, 2=unspecified (default 2) */
    int color_trc;               /* CICP transfer characteristics: 1=BT.709, 6=BT.601, 13=sRGB, 2=unspecified (default 2) */
    int color_matrix;            /* CICP matrix coefficients for 4:2:0: 1=BT.709, 6=BT.601, 5=BT.470BG, 4=FCC, 7=SMPTE240M, 9=BT.2020-NCL, 12=chroma-derived-NCL, 2=unspecified (default 2); identity 0 not allowed */
    int chroma_sample_position;  /* 0=unknown (default), 1=vertical, 2=colocated */
} ccav1_config;

/* Bit flags for ccav1_encode_frame_flags(). Values match standard CICP numbering above. */
typedef enum ccav1_frame_flag {
    CCAV1_FRAME_FLAG_NONE = 0,
    CCAV1_FRAME_FLAG_KEY = 1  /* force this frame to be a keyframe */
} ccav1_frame_flag;

typedef enum ccav1_status {
    CCAV1_OK = 0,               /* success */
    CCAV1_ERR_INVALID_ARG = -1, /* invalid argument or invalid handle state */
    CCAV1_ERR_ENCODE = -2       /* internal frame encoding failure */
} ccav1_status;

/* Opaque encoder handle. Each handle owns its own state and is independent of other handles. */
typedef struct ccav1_encoder ccav1_encoder;

typedef struct ccav1_packet {
    const uint8_t *data;  /* coded AV1 OBU payload for one frame (without 12-byte IVF frame header); valid until next encode/destroy on this handle */
    size_t size;          /* byte length of data */
    int is_keyframe;      /* 1 if this frame is a keyframe, else 0 */
    int frame_index;      /* zero-based index of this encoded frame on this handle */
} ccav1_packet;

/* Fill cfg with defaults: fps 30/1, kf_interval 100, preset DEFAULT, rate_mode CQ, cq_level 32. */
void ccav1_config_init_default(ccav1_config *cfg, int width, int height);

/* Create encoder handle. Returns NULL on invalid config or allocation failure and writes a message to errbuf (optional). */
ccav1_encoder *ccav1_encoder_create(const ccav1_config *cfg, char *errbuf, size_t errbuf_size);

/*
 * Encode one frame of 8-bit 4:2:0 YUV (yuv_size >= width * height * 3 / 2).
 * Returns CCAV1_OK (0) on success, CCAV1_ERR_INVALID_ARG (-1) on invalid arguments, or CCAV1_ERR_ENCODE (-2) on internal encode failure.
 */
int ccav1_encode_frame(ccav1_encoder *enc, const uint8_t *yuv_i420, size_t yuv_size, ccav1_packet *pkt);

/*
 * Like ccav1_encode_frame(), with per-frame flags (CCAV1_FRAME_FLAG_*).
 * CCAV1_FRAME_FLAG_KEY forces a keyframe at any position (overriding kf_interval and kf_min_interval).
 * flags = 0 is byte-identical to ccav1_encode_frame(). Returns CCAV1_ERR_INVALID_ARG on unknown flags.
 */
int ccav1_encode_frame_flags(ccav1_encoder *enc, const uint8_t *yuv_i420, size_t yuv_size, unsigned int flags, ccav1_packet *pkt);

/* Returns CCAV1_OK (0) on success or CCAV1_ERR_INVALID_ARG (-1) on invalid handle/plane. */
int ccav1_get_recon_plane(const ccav1_encoder *enc, int plane,
                          const uint8_t **data, int *stride, int *width, int *height);

void ccav1_encoder_destroy(ccav1_encoder *enc);

#ifdef __cplusplus
}
#endif

#endif /* CCAV1I_PUBLIC_H_ */
