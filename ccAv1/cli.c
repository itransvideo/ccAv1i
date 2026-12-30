#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ccav1i.h"
#include "common/args.h"
#include "common/args_helper.h"
#include "common/ivfenc.h"

typedef struct {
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
    char inputfile[1024];
    char reconfile[1024];
    char outputfile[1000];
} cc_cli_config_t;

static void cc_parse_cli_options(cc_cli_config_t *global, const char ***argv);

static void print_usage(FILE *out)
{
    fprintf(out,
        "Usage: ccAv1i [options] <input.yuv>\n"
        "\n"
        "Compact forward-only AV1 encoder (8-bit yuv420p / I420 input, IVF AV1 output).\n"
        "Long options accept --option=value (or --option value).\n"
        "\n"
        "Required options:\n"
        "  -w, --width=N            Frame width (multiple of 8)\n"
        "  -h, --height=N           Frame height (multiple of 8; note: -h is height, not help)\n"
        "  -o, --output=FILE        Output IVF file path\n"
        "\n"
        "Encoding options:\n"
        "      --preset=NAME        Preset tier: fast | default | slow (default: default)\n"
        "      --fast=N             Legacy numeric preset alias: 0=slow, 1=fast, 2=default\n"
        "      --cq-level=N         Constant quality level 0..63 (default: 32)\n"
        "      --target-bitrate=KBPS Single-pass CBR target bitrate in kbps (mutually exclusive with --cq-level)\n"
        "      --fps=RATE           Frame rate as integer or num/den, e.g. 30 or 30000/1001 (default: 30)\n"
        "      --kf-interval=N      Keyframe interval in frames (default: 100; alias: --kf-max-dist)\n"
        "      --limit=N            Encode at most N frames (default: encode all frames in input)\n"
        "      --recon=FILE         Also write reconstructed YUV to FILE (matches decoded output)\n"
        "\n"
        "Other options:\n"
        "      --help               Print this help message and exit\n"
        "      --version            Print version and exit\n"
        "\n"
        "Example:\n"
        "  ccAv1i --width=640 --height=480 --preset=default --cq-level=32 --fps=30 input.yuv -o out.ivf\n");
}


static const struct arg_def cc_arg_width = ARG_DEF("w", "width", 1, "Frame width");
static const struct arg_def cc_arg_height = ARG_DEF("h", "height", 1, "Frame height");
static const struct arg_def cc_arg_bitrate = ARG_DEF(NULL, "target-bitrate", 1, "Bitrate (kbps)");
static const struct arg_def cc_arg_cq = ARG_DEF(NULL, "cq-level", 1, "Constant Quality level (0-63)");
static const struct arg_def cc_arg_limit = ARG_DEF(NULL, "limit", 1, "Stop encoding after n input frames (default all)");
static const struct arg_def cc_arg_output = ARG_DEF("o", "output", 1, "Output filename");
static const struct arg_def cc_arg_fps = ARG_DEF(NULL, "fps", 1, "Frame rate (e.g. 30 or 30000/1001)");
static const struct arg_def cc_arg_kf = ARG_DEF(NULL, "kf-interval", 1, "Keyframe interval in frames (default 100)");
static const struct arg_def cc_arg_kf2 = ARG_DEF(NULL, "kf-max-dist", 1, "Alias for kf-interval");
static const struct arg_def cc_arg_recon = ARG_DEF(NULL, "recon", 1, "Optional output path for reconstructed YUV");
static const struct arg_def cc_arg_preset = ARG_DEF(NULL, "preset", 1, "Preset tier: fast (fastest), default (balanced middle tier, used when omitted), slow (highest compression)");
static const struct arg_def cc_arg_fast = ARG_DEF(NULL, "fast", 1, "Legacy numeric preset alias (0=slow, 1=fast, 2=default); prefer --preset=fast|slow|default");

static void cc_parse_cli_options(cc_cli_config_t *global, const char ***argv)
{
    char **argi, **argj;
    struct arg arg;
    char **argv_local = (char **)*argv;

    memset(global, 0, sizeof(*global));
    global->cq_level = -1;
    global->kf_interval = 100;
    global->fast_mode = 2;  /* default tier = middle ("default") preset */
    global->framerate = 30;
    global->fps_den = 1;

    for (argi = argj = argv_local; (*argj = *argi); argi += arg.argv_step) {
        arg.argv_step = 1;
        if (arg_match(&arg, &cc_arg_width, argi)) {
            global->width = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &cc_arg_height, argi)) {
            global->height = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &cc_arg_bitrate, argi)) {
            global->target_bitrate_set = 1;
            global->target_bitrate = arg_parse_uint(&arg);
        } else if (arg_match(&arg, &cc_arg_cq, argi)) {
            global->cq_level_set = 1;
            global->cq_level = arg_parse_int(&arg);
        } else if (arg_match(&arg, &cc_arg_fps, argi)) {
            const char *s = arg.val;
            char *endp = NULL;
            long num = strtol(s, &endp, 10);
            long den = 1;
            if (endp && *endp == '/') {
                den = strtol(endp + 1, &endp, 10);
                if (!endp || *endp != '\0' || num <= 0 || den <= 0) {
                    fprintf(stderr, "Invalid fps value: %s\n", s);
                    exit(1);
                }
            } else if (endp && *endp == '.') {
                double v = strtod(s, &endp);
                if (!endp || *endp != '\0' || v <= 0.0 || v > 10000.0) {
                    fprintf(stderr, "Invalid fps value: %s\n", s);
                    exit(1);
                }
                long scaled = lround(v * 1000.0);
                long a = scaled, c = 1000;
                while (c != 0) { long t = a % c; a = c; c = t; }
                long g = a > 0 ? a : 1;
                num = scaled / g;
                den = 1000 / g;
            } else if (!endp || *endp != '\0' || num <= 0) {
                fprintf(stderr, "Invalid fps value: %s\n", s);
                exit(1);
            }
            global->framerate = (int)num;
            global->fps_den = (int)den;
        } else if (arg_match(&arg, &cc_arg_kf, argi) || arg_match(&arg, &cc_arg_kf2, argi)) {
            global->kf_interval = arg_parse_int(&arg);
        } else if (arg_match(&arg, &cc_arg_recon, argi)) {
            snprintf(global->reconfile, sizeof(global->reconfile), "%s", arg.val);
        } else if (arg_match(&arg, &cc_arg_preset, argi)) {
            if (strcmp(arg.val, "fast") == 0) global->fast_mode = 1;
            else if (strcmp(arg.val, "slow") == 0) global->fast_mode = 0;
            else if (strcmp(arg.val, "default") == 0) global->fast_mode = 2;
            else {
                fprintf(stderr, "Invalid preset value: %s (expected fast, slow or default)\n", arg.val);
                exit(1);
            }
        } else if (arg_match(&arg, &cc_arg_fast, argi)) {
            global->fast_mode = arg_parse_int(&arg);
        } else if (arg_match(&arg, &cc_arg_output, argi)) {
            snprintf(global->outputfile, sizeof(global->outputfile), "%s", arg.val);
        } else if (arg_match(&arg, &cc_arg_limit, argi)) {
            global->framelimit = arg_parse_uint(&arg);
        } else if (argi != argv_local && argi[0] && strncmp(argi[0], "-o=", 3) == 0) {
            const char *v = argi[0] + 3;
            snprintf(global->outputfile, sizeof(global->outputfile), "%s", v);
        } else {
            if (argi != argv_local && argi[0][0] != '-' && !global->inputfile_set) {
                snprintf(global->inputfile, sizeof(global->inputfile), "%s", argi[0]);
                global->inputfile_set = 1;
            }
            argj++;
        }
    }
    *argj = NULL;
}


int main(int argc, const char * argv[]) {
    cc_cli_config_t global;
    if (argc <= 1) {
        fprintf(stderr, "Error: missing arguments. Run 'ccAv1i --help' for usage.\n");
        return 1;
    }
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--help") == 0) {
            print_usage(stdout);
            return 0;
        }
        if (strcmp(argv[i], "--version") == 0) {
            printf("ccAv1i %s\n", CCAV1I_VERSION_STRING);
            return 0;
        }
    }
    cc_parse_cli_options(&global, (const char ***)&argv);

    int ret = 1;
    int ivf_opened = 0;
    FILE *fp_input_yuv = NULL;
    FILE *fp_output_yuv = NULL;
    FILE *output_file = NULL;
    uint8_t *input_yuv = NULL;

    if (global.width <= 0 || global.height <= 0 || (global.width % 8) != 0 || (global.height % 8) != 0) {
        fprintf(stderr, "Error: --width and --height must be positive multiples of 8 (yuv420p).\n");
        return 1;
    }
    if (global.kf_interval <= 0) {
        fprintf(stderr, "Error: --kf-interval must be a positive integer.\n");
        return 1;
    }
    if (!global.inputfile_set) {
        fprintf(stderr, "Error: missing input YUV file path.\n");
        return 1;
    }
    if (global.outputfile[0] == '\0') {
        fprintf(stderr, "Error: missing output file (-o/--output).\n");
        return 1;
    }
    if (strcmp(global.inputfile, global.outputfile) == 0) {
        fprintf(stderr, "Error: input and output file paths must be different.\n");
        return 1;
    }
    if (global.cq_level_set && global.target_bitrate_set) {
        fprintf(stderr, "Error: --cq-level and --target-bitrate cannot be used together.\n");
        return 1;
    }

    ccav1_config cfg;
    ccav1_config_init_default(&cfg, global.width, global.height);
    cfg.kf_interval = global.kf_interval;
    cfg.preset = global.fast_mode;
    cfg.fps_num = global.framerate > 0 ? global.framerate : 30;
    cfg.fps_den = global.fps_den > 0 ? global.fps_den : 1;
    cfg.target_bitrate_kbps = global.target_bitrate;
    if (global.cq_level_set) {
        if (global.cq_level < 0 || global.cq_level > 63) {
            fprintf(stderr, "Error: --cq-level must be an integer in [0, 63].\n");
            return 1;
        }
        cfg.rate_mode = CCAV1_RATE_CQ;
        cfg.cq_level = global.cq_level;
    } else if (global.target_bitrate_set || global.target_bitrate > 0) {
        if (global.target_bitrate <= 0) {
            fprintf(stderr, "Error: --target-bitrate must be a positive integer in kbps.\n");
            return 1;
        }
        cfg.rate_mode = CCAV1_RATE_CBR;
    } else {
        cfg.rate_mode = CCAV1_RATE_CQ;
        cfg.cq_level = 32;
    }

    char errbuf[256];
    ccav1_encoder *enc = ccav1_encoder_create(&cfg, errbuf, sizeof(errbuf));
    if (enc == NULL) {
        if (errbuf[0]) fprintf(stderr, "%s\n", errbuf);
        return 1;
    }

    const int width = global.width;
    const int height = global.height;
    const size_t yuv_size = (size_t)width * (size_t)height * 3 / 2;
    int counter = 0;

    fp_input_yuv = fopen(global.inputfile, "rb");
    if (fp_input_yuv == NULL) {
        fprintf(stderr, "Error: cannot open input file: %s\n", global.inputfile);
        goto cleanup;
    }
    if (global.reconfile[0] != '\0') {
        fp_output_yuv = fopen(global.reconfile, "wb");
        if (fp_output_yuv == NULL) {
            fprintf(stderr, "Error: cannot open recon file: %s\n", global.reconfile);
            goto cleanup;
        }
    }
    output_file = fopen(global.outputfile, "wb");
    if (output_file != NULL) ivf_opened = 1;
    if (output_file == NULL) {
        fprintf(stderr, "Error: cannot open output file: %s\n", global.outputfile);
        goto cleanup;
    }

    struct aom_codec_enc_cfg ivf_cfg;
    memset(&ivf_cfg, 0, sizeof(ivf_cfg));
    ivf_cfg.g_h = height;
    ivf_cfg.g_w = width;
    ivf_cfg.g_timebase.den = cfg.fps_num > 0 ? cfg.fps_num : 30;
    ivf_cfg.g_timebase.num = cfg.fps_den > 0 ? cfg.fps_den : 1;
    ivf_write_file_header(output_file, &ivf_cfg, 0x31305641u, 0);

    input_yuv = (uint8_t *)malloc(yuv_size);
    if (input_yuv == NULL) goto cleanup;

    while (yuv_size == fread(input_yuv, 1, yuv_size, fp_input_yuv)) {
        ccav1_packet pkt;
        if (ccav1_encode_frame(enc, input_yuv, yuv_size, &pkt) != 0) goto cleanup;
        ivf_write_frame_header(output_file, counter, pkt.size);
        fwrite(pkt.data, 1, pkt.size, output_file);

        if (fp_output_yuv) {
            for (int plane = 0; plane < 3; plane++) {
                const uint8_t *pdata = NULL;
                int pstride = 0, pw = 0, ph = 0;
                if (ccav1_get_recon_plane(enc, plane, &pdata, &pstride, &pw, &ph) == 0) {
                    for (int j = 0; j < ph; j++) {
                        fwrite(pdata + (size_t)j * (size_t)pstride, 1, (size_t)pw, fp_output_yuv);
                    }
                }
            }
        }

        counter++;
        if (global.framelimit > 0 && counter >= global.framelimit) break;
    }
    if (ferror(fp_input_yuv)) {
        fprintf(stderr, "Error: failed while reading input YUV.\n");
        goto cleanup;
    }

    if (counter == 0) {
        fprintf(stderr, "Error: input YUV contains no complete frame of size %d x %d.\n", width, height);
        goto cleanup;
    }

    fseek(output_file, 0, SEEK_SET);
    ivf_write_file_header(output_file, &ivf_cfg, 0x31305641u, counter);
    ret = 0;

cleanup:
    if (output_file) fclose(output_file);
    if (ret != 0 && ivf_opened) remove(global.outputfile);
    if (fp_output_yuv) fclose(fp_output_yuv);
    if (fp_input_yuv) fclose(fp_input_yuv);
    free(input_yuv);
    ccav1_encoder_destroy(enc);
    return ret;
}
