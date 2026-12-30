/* Minimal standalone example: encode an 8-bit 4:2:0 raw YUV file to AV1 IVF
 * using only the public ccav1i.h API and libccav1i.a (no internal headers).
 *
 * Build from repository root (after `python3 tests/scripts/build_lib.py`):
 *   clang -O2 -I. examples/encode_yuv.c build/lib/libccav1i.a -Wl,-dead_strip -lm -o build/lib/encode_yuv
 * Usage:
 *   ./build/lib/encode_yuv input.yuv 640 480 out.ivf [cq_level]
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ccav1i.h"

static void put_le16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff);
    p[3] = (uint8_t)((v >> 24) & 0xff);
}

static void write_ivf_file_header(FILE *fp, int width, int height, uint32_t frame_count) {
    uint8_t hdr[32] = {0};
    hdr[0] = 'D'; hdr[1] = 'K'; hdr[2] = 'I'; hdr[3] = 'F';
    put_le16(hdr + 4, 0);          /* IVF version */
    put_le16(hdr + 6, 32);         /* header size */
    put_le32(hdr + 8, 0x31305641); /* fourcc 'AV01' little-endian */
    put_le16(hdr + 12, (unsigned)width);
    put_le16(hdr + 14, (unsigned)height);
    put_le32(hdr + 16, 30);        /* rate (fps numerator) */
    put_le32(hdr + 20, 1);         /* scale (fps denominator) */
    put_le32(hdr + 24, frame_count);
    fwrite(hdr, 1, sizeof(hdr), fp);
}

static void write_ivf_frame_header(FILE *fp, uint32_t frame_size, uint64_t pts) {
    uint8_t hdr[12];
    put_le32(hdr, frame_size);
    put_le32(hdr + 4, (uint32_t)(pts & 0xffffffffu));
    put_le32(hdr + 8, (uint32_t)((pts >> 32) & 0xffffffffu));
    fwrite(hdr, 1, sizeof(hdr), fp);
}

int main(int argc, char **argv) {
    if (argc < 5 || argc > 6) {
        fprintf(stderr, "Usage: %s <input.yuv> <width> <height> <output.ivf> [cq_level=32]\n", argv[0]);
        return 1;
    }

    const char *in_path = argv[1];
    const int width = atoi(argv[2]);
    const int height = atoi(argv[3]);
    const char *out_path = argv[4];
    const int cq_level = (argc == 6) ? atoi(argv[5]) : 32;

    if (width <= 0 || height <= 0 || (width % 8) != 0 || (height % 8) != 0 || cq_level < 0 || cq_level > 63) {
        fprintf(stderr, "Invalid dimensions (must be positive multiples of 8) or CQ (0..63).\n");
        return 1;
    }

    FILE *fin = fopen(in_path, "rb");
    if (!fin) { perror("open input"); return 1; }
    FILE *fout = fopen(out_path, "wb");
    if (!fout) { perror("open output"); fclose(fin); return 1; }

    ccav1_config cfg;
    ccav1_config_init_default(&cfg, width, height);
    cfg.rate_mode = CCAV1_RATE_CQ;
    cfg.cq_level = cq_level;

    char errbuf[256];
    ccav1_encoder *enc = ccav1_encoder_create(&cfg, errbuf, sizeof(errbuf));
    if (!enc) {
        fprintf(stderr, "encoder create failed: %s\n", errbuf);
        fclose(fin);
        fclose(fout);
        remove(out_path);
        return 1;
    }

    const size_t frame_bytes = (size_t)width * (size_t)height * 3 / 2;
    uint8_t *yuv = (uint8_t *)malloc(frame_bytes);
    if (!yuv) { ccav1_encoder_destroy(enc); fclose(fin); fclose(fout); remove(out_path); return 1; }

    write_ivf_file_header(fout, width, height, 0);

    uint32_t frame_count = 0;
    int rc = 0;
    while (fread(yuv, 1, frame_bytes, fin) == frame_bytes) {
        ccav1_packet pkt;
        int status = ccav1_encode_frame(enc, yuv, frame_bytes, &pkt);
        if (status != CCAV1_OK) { rc = 2; break; }
        write_ivf_frame_header(fout, (uint32_t)pkt.size, frame_count);
        if (fwrite(pkt.data, 1, pkt.size, fout) != pkt.size) { rc = 3; break; }
        frame_count++;
    }

    if (rc == 0 && ferror(fin)) rc = 4;
    if (rc == 0 && frame_count == 0) rc = 5;

    if (rc == 0) {
        if (fseek(fout, 0, SEEK_SET) == 0) {
            write_ivf_file_header(fout, width, height, frame_count);
        } else {
            rc = 6;
        }
    }

    free(yuv);
    ccav1_encoder_destroy(enc);
    fclose(fin);
    fclose(fout);

    if (rc != 0) {
        fprintf(stderr, "Encoding failed (code %d, %u complete frames written). Removing partial output.\n", rc, frame_count);
        remove(out_path);
        return 1;
    }

    printf("Encoded %u frame(s) (%dx%d, CQ %d) -> %s\n", frame_count, width, height, cq_level, out_path);
    return 0;
}
