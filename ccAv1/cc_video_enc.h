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

//1: read from debugData_spec for bd-rate
//2: read from debugData
//3: autonomous mode

#define DEBUG_MODE 3


typedef struct _ccAv1_SB_s ccAv1_SB_s;
typedef struct _ccAv1_s ccAv1_s;
typedef struct _ccAv1_frame_s ccAv1_frame_s;

struct _ccAv1_s{
    int width,height,framerate;
    int SB_width,SB_height;
    int mi_width,mi_height;
    int kf_interval;
    int fast_mode;  /* preset tier code: 0 = slow (highest compression), 1 = fast (fastest), 2 = default (middle tier, CLI default) */
    void *std_refs_cm;
    void *std_refs_cur_buf;
    void *rdo_scratch;
    RefCntBuffer init_ref_bufs[REF_FRAMES];
    unsigned char *ucp_stream;
    int bit_stream_length;
    int SB_size;
    ccAv1_SB_s *pccAv1_SB;
    ccAv1_frame_s *pRecon_frame,*pCur_frame,*pRef_frame,*pLast_frame;
    ccAv1_frame_s *ref_frame_bufs[REF_FRAMES];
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
    
    int64_t starting_buffer_level;
    int64_t optimal_buffer_level;
    int64_t buffer_level;
    int64_t bits_off_target;
    int target_bandwidth;
    int avg_frame_bandwidth;
    int frames_since_key;
    int under_shoot_pct;
    int over_shoot_pct;
    int this_frame_target;
    int64_t sb64_target_rate;
    double rate_correction_factors[RATE_FACTOR_LEVELS];
    int last_inter_qindex;
    
    int sum_square_error[16][16];
    int sum_error[16][16];
    
    int encoding_stage;
    int full_yuv_eval;
    int partition[16][16];
    uint8_t color_index_map[2][4096];
    TokenExtra color_token[3][4096];
};

struct _ccAv1_SB_s{
    int SB_size,block_size;
    int sb_x,sb_y;
    int block_x,block_y;
    ccAv1_s *pccAv1;
    int pixel_offset[3];
};

struct _ccAv1_frame_s{
    unsigned char *pYUV[3];
    int width[3];
    int stride[3];
    int height[3];
    int padding[3];
    unsigned char * frame[3];
};

typedef struct ccav1_codec_arg_definitions {
    arg_def_t width;
    arg_def_t height;
    arg_def_t target_bitrate;
    arg_def_t framerate;
    arg_def_t outputfile;
    arg_def_t limit;
    arg_def_t cq_level;
}ccav1_codec_arg_definitions_t;

struct ccAv1EncoderConfig {
    int width;
    int height;
    int target_bitrate;
    int target_bitrate_set;
    int cq_level;
    int framerate;
    int fps_den;
    int kf_interval;
    int framelimit;
    int fast_mode;  /* preset tier code: 0 = slow (highest compression), 1 = fast (fastest), 2 = default (middle tier, CLI default) */
    int inputfile_set;
    int cq_level_set;
    int debug_enabled;
    char inputfile[1024];
    char reconfile[1024];
    char outputfile[1000];
    char temppath[1000];
};

typedef struct {
    int block_x, block_y, w, h, plane;
    const void *ref_img;
    int mv_row, mv_col, filter;
} CCPredCacheKey;

typedef struct {
    int block_x, block_y, w, h;
    int rf, mv_row, mv_col, sel_filter, n_out;
    int64_t rdmult;
    const void *ref_img;
    TX_TYPE out_t[3];
} CCShortlistCacheEntry;

typedef struct {
    unsigned int sse, var;
    int mv_row, mv_col;
} CCSmsFeatVal;

typedef struct {
    int valid, block_x, block_y, block_size, is_inter;
    int mv_row, mv_col, ref_mv_idx, mode, uv_mode;
    int chosen_force_skip, chosen_tx_type, chosen_intra_tx, chosen_filter, chosen_ref_frame;
    int mode_ctx, refmv_count;
    CANDIDATE_MV ref_mv_stack[MAX_REF_MV_STACK_SIZE];
    uint16_t ref_mv_weight[MAX_REF_MV_STACK_SIZE];
} CCInterReplayEntry;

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
    CCPredCacheKey pred_key[1024];
    uint8_t pred_data[1024][64 * 64];
    CCShortlistCacheEntry sl_cache[512];
    struct macroblock_plane cand_qparams[3];
    int cand_qparams_key;
    CCInterReplayEntry *replay_cache;
    int replay_cache_cap;
    CCInterReplayEntry replay_none_buf[4][256];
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
} CCRdoScratch;

CCInterReplayEntry *cc_get_replay_cache(ccAv1_s *ccAv1);
void cc_sms_ml_partition_flags(ccAv1_s *ccAv1, int block_x, int block_y, int block_size,
                               int agg_ns, float ns_off, int agg_so, float so_off,
                               int *no_split, int *split_only);

void cc_encode_free(ccAv1_s *ccAv1);
void cc_clear_context(ccAv1_s* pccAv1);

int cc_encode_SB(int block_x,int block_y,int block_size,ccAv1_s *ccAv1);
int cc_palette_tokenize_map(ccAv1_s *ccAv1,int block_x,int block_y,int block_size, int plane);
void cc_set_q_index(const EncQuantDequantParams *enc_quant_dequant_params, int qindex, struct macroblock_plane *plane);
uint32_t cc_write_tile_group_header(uint8_t *const dst, int start_tile, int end_tile, int tiles_log2, int tile_start_and_end_present_flag);
int cc_write_uncompressed_header_obu( ccAv1_s * enc_handle, struct aom_write_bit_buffer *saved_wb, struct aom_write_bit_buffer *wb);

#endif /* cc_video_enc_h */
