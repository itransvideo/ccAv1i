//
//  cc_write_bitstream.h
//  aom
//
//  Created by wang kai on 2023/1/23.
//

#ifndef cc_write_bitstream_h
#define cc_write_bitstream_h

#include <stdio.h>
#include "av1/common/blockd.h"
#include "cc_video_enc.h"

void cc_write_partition(cc_encoder_state_t *enc,PARTITION_TYPE p,int block_x,int block_y,int block_size);
int cc_write_skip(cc_encoder_state_t *enc, int block_x,int block_y);
void cc_write_intra_prediction_modes(cc_encoder_state_t *enc, int block_x,int block_y,int block_size);
void cc_write_delta_q_params(cc_encoder_state_t *enc, int block_x,int block_y);
void cc_write_filter_intra_mode_info(cc_encoder_state_t *enc, int block_x,int block_y,int block_size);
void cc_write_selected_tx_size(cc_encoder_state_t *enc, int block_x,int block_y,int block_size);
void cc_write_coeffs_txb(cc_encoder_state_t *enc, int blk_row, int blk_col, int plane,
                         int block, TX_SIZE tx_size, TX_TYPE tx_type);
void cc_init_rate_cost_lut(void);
void cc_cost_coeffs_txb_direct(cc_encoder_state_t *enc, const tran_low_t *tcoeff, int eob, int ent,
                               int plane, TX_SIZE tx_size, TX_TYPE tx_type,
                               int is_inter, PREDICTION_MODE intra_mode,
                               unsigned long long *rate_acc);
int cc_update_partition_context(const cc_encoder_state_t *enc, int mi_row,
                                int mi_col, BLOCK_SIZE bsize) ;
void cc_update_partition_context_part(cc_encoder_state_t *enc, int mi_row, int mi_col, BLOCK_SIZE bsize, PARTITION_TYPE partition);

int cc_write_skip_mode(cc_encoder_state_t *enc, int block_x,int block_y);
int cc_write_is_inter(cc_encoder_state_t *enc, int block_x,int block_y,int is_inter);
void cc_write_ref_frames(cc_encoder_state_t *enc,int block_x,int block_y,int bsize);
void cc_write_inter_mode(cc_encoder_state_t *enc,int block_x,int block_y,int bsize,int16_t mode_ctx);
void cc_write_tx_size_vartx(cc_encoder_state_t *enc, int block_x,int block_y,int block_size);
void cc_write_palette_mode_info(cc_encoder_state_t *enc, int block_x,int block_y,int block_size);
void pack_map_tokens(aom_writer *w, const TokenExtra **tp,int n, int num, MapCdf map_pb_cdf) ;
#endif /* cc_write_bitstream_h */
