//
//  cc_video_enc.h
//  aom
//
//  Created by wang kai on 2022/12/21.
//

#ifndef cc_video_enc_h
#define cc_video_enc_h


#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "av1/common/blockd.h"
#include "av1/encoder/encoder.h"
#include "aom_dsp/bitwriter.h"




typedef struct cc_sb_info cc_sb_info_t;
typedef struct cc_encoder_state cc_encoder_state_t;
typedef struct cc_frame_buf cc_frame_buf_t;

struct cc_encoder_state{
    int width,height,framerate;
    int sb_width,sb_height;
    int mi_width,mi_height;
    int kf_interval;
    int fast_mode;  /* preset tier code: 0 = slow (highest compression), 1 = fast (fastest), 2 = default (middle tier, CLI default) */
    void *std_refs_cm;
    void *std_refs_cur_buf;
    void *rdo_scratch;
    RefCntBuffer init_ref_bufs[REF_FRAMES];
    unsigned char *yuv_stream;
    int bit_stream_length;
    int sb_size;
    cc_sb_info_t *sb_info;
    cc_frame_buf_t *recon_yuv,*cur_yuv,*ref_yuv,*last_yuv;
    cc_frame_buf_t *ref_frame_bufs[REF_FRAMES];
    MB_MODE_INFO **mi_grid_base;
    int mi_grid_base_stride;
    CoeffBufferPool coeff_buffer_pool;
    CB_COEFF_BUFFER *coeff_buffer_base;
    int total_frame_counter;
    bool this_key_frame_forced;
    int last_boosted_qindex;
    
    
    int show_existing_frame;
    int show_frame;
    int current_frame_id;
    int render_width,render_height;
    int superres_scale_denominator;
    int superres_upscaled_width,superres_upscaled_height;
    
    EncQuantDequantParams enc_quant_dequant_params;
    SequenceHeader seq_params;
    CommonQuantParams quant_params;
    CurrentFrame current_frame;
    FeatureFlags features;
    DeltaQInfo delta_q_info;
    
    int current_base_qindex;
    loop_filter_info_n lf_info; /*!< Loop filter info */
    struct loopfilter lf;       /*!< Loop filter parameters */
    CdefInfo cdef_info;
    
    aom_writer *w;
    FRAME_CONTEXT *tile_ctx;
    FRAME_CONTEXT *fc;
    FRAME_CONTEXT *default_frame_context;
    
    CommonContexts above_contexts;
    
    int ref_frame_flags;
    int remapped_ref_idx[REF_FRAMES];
    int refresh[REF_FRAMES];
    RefCntBuffer *scaled_ref_buf[INTER_REFS_PER_FRAME];
    FRAME_UPDATE_TYPE update_type[MAX_STATIC_GF_GROUP_LENGTH];
    unsigned char arf_src_offset[MAX_STATIC_GF_GROUP_LENGTH];
    RefCntBuffer *ref_frame_map[REF_FRAMES],*cur_frame;
    int frame_parallel_level[MAX_STATIC_GF_GROUP_LENGTH];
    int fb_of_context_type[REF_FRAMES];
    BufferPool *buffer_pool;
    
    unsigned int gf_frame_index,frame_number;
    uint8_t neighbors_ref_counts[REF_FRAMES];
    
    PARTITION_CONTEXT left_partition_context[MAX_MIB_SIZE];
    ENTROPY_CONTEXT left_entropy_context[MAX_MB_PLANE][MAX_MIB_SIZE];
    TXFM_CONTEXT left_txfm_context_buffer[MAX_MIB_SIZE];
    
    uint8_t refmv_count;
    uint16_t ref_mv_weight[MAX_REF_MV_STACK_SIZE];
    CANDIDATE_MV ref_mv_stack[MAX_REF_MV_STACK_SIZE];
    
    int frames_since_key;
    
    int sum_square_error[16][16];
    int sum_error[16][16];
    
    int encoding_stage;
    int full_yuv_eval;
    int tree_depth;
    int partition[16][16];
    uint8_t color_index_map[2][4096];
    TokenExtra color_token[3][4096];
};

struct cc_sb_info{
    int sb_size,block_size;
    int sb_x,sb_y;
    int block_x,block_y;
    cc_encoder_state_t *owner_ctx;
    int pixel_offset[3];
};

struct cc_frame_buf{
    unsigned char *yuv[3];
    int width[3];
    int stride[3];
    int height[3];
    int padding[3];
    unsigned char * frame[3];
};

typedef struct {
    int block_x, block_y, w, h, plane;
    const void *ref_img;
    int mv_row, mv_col, filter;
} cc_pred_cache_key_t;

typedef struct {
    int block_x, block_y, w, h;
    int rf, mv_row, mv_col, sel_filter, n_out;
    int64_t rdmult;
    const void *ref_img;
    TX_TYPE out_t[3];
} cc_shortlist_cache_entry_t;

typedef struct {
    unsigned int sse, var;
    int mv_row, mv_col;
} cc_sms_feat_val_t;

typedef struct {
    int valid, block_x, block_y, block_size, is_inter;
    int mv_row, mv_col, ref_mv_idx, mode, uv_mode;
    int chosen_force_skip, chosen_tx_type, chosen_intra_tx, chosen_filter, chosen_ref_frame;
    int mode_ctx, refmv_count;
    CANDIDATE_MV ref_mv_stack[MAX_REF_MV_STACK_SIZE];
    uint16_t ref_mv_weight[MAX_REF_MV_STACK_SIZE];
} cc_inter_replay_entry_t;

typedef struct {
    tran_low_t qcoeff[3][4096];
    tran_low_t dqcoeff[3][4096];
    tran_low_t pre_qcoeff[3][4096];
    tran_low_t pre_dqcoeff[3][4096];
    FRAME_CONTEXT fc_backup;
    MACROBLOCKD filter_ctx_xd;
    MACROBLOCKD mvrefs_xd;
    MACROBLOCKD if_xd_ring[4];
    unsigned int if_xd_idx;
    void *ec_buf;
    uint32_t ec_storage;
    cc_pred_cache_key_t pred_key[1024];
    uint8_t pred_data[1024][64 * 64];
    cc_shortlist_cache_entry_t sl_cache[512];
    struct macroblock_plane cand_qparams[3];
    int cand_qparams_key;
    cc_inter_replay_entry_t *replay_cache;
    int replay_cache_cap;
    cc_inter_replay_entry_t replay_none_buf[4][256];
    int replay_none_idx[4][256];
    int replay_none_n[4];
    struct {
        int valid, block_x, block_y, bs;
        unsigned int sse, var;
        int mv_row, mv_col;
    } sms_me_cache[2048];
    uint8_t eval_pred_tmp[64 * 64];
    uint8_t eval_recon_tmp[64 * 64];
    int16_t eval_src_diff[4096];
    tran_low_t eval_tmp_coeff[4096];
} cc_rdo_scratch_t;

cc_inter_replay_entry_t *cc_get_replay_cache(cc_encoder_state_t *enc);
void cc_sms_ml_partition_flags(cc_encoder_state_t *enc, int block_x, int block_y, int block_size,
                               int agg_ns, float ns_off, int agg_so, float so_off,
                               int *no_split, int *split_only);

void cc_encode_free(cc_encoder_state_t *enc);

int cc_palette_tokenize_map(cc_encoder_state_t *enc,int block_x,int block_y,int block_size, int plane);
void cc_set_q_index(const EncQuantDequantParams *enc_quant_dequant_params, int qindex, struct macroblock_plane *plane);
uint32_t cc_write_tile_group_header(uint8_t *const dst, int start_tile, int end_tile, int tiles_log2, int tile_start_and_end_present_flag);
int cc_write_uncompressed_header_obu( cc_encoder_state_t * enc_handle, struct aom_write_bit_buffer *saved_wb, struct aom_write_bit_buffer *wb);

void* cc_encode_init(
    int width,
    int height,
    unsigned char *yuv_stream
);
int cc_encode_frame(
    cc_encoder_state_t *enc,
    uint8_t *output_frame_data
);
void cc_set_cur_frame(
    unsigned char *input_yuv_buf,
    cc_encoder_state_t * enc_handle
);

#endif /* cc_video_enc_h */
