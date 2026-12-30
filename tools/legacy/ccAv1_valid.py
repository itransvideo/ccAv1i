import os,sys,re,shutil,subprocess
# from turtle import onclick
import numpy as np
# import matplotlib.pyplot as plt

# All tool paths are configurable through the environment so the test can run on
# machines with a different layout. Defaults match the original hard-coded paths.
WORKROOT = os.environ.get("CCAV1_WORKROOT", os.path.dirname(os.path.abspath(__file__)))
PROJROOT = os.environ.get("CCAV1_PROJROOT", os.path.dirname(os.path.abspath(__file__)))
TEMPPATH = os.environ.get("CCAV1_TEMPPATH", os.path.join(WORKROOT, "temp"))

# ccAv1i is built by ccAv1i.xcodeproj with SYMROOT=ccAv1i/build, so the products
# land in build/Debug and build/Release (not build/Products/...).
CC_BUILD_DIR = os.environ.get("CCAV1_BUILD_DIR", os.path.join(PROJROOT, "ccAv1i", "build"))
ccAv1 = os.environ.get("CCAV1_ENC", os.path.join(CC_BUILD_DIR, "Debug", "ccAv1i") + " ")
# ccAv1 = os.path.join(CC_BUILD_DIR, "Release", "ccAv1i") + " "

ccAv1Bitstream = os.path.join(TEMPPATH, "myFile.ivf")

refAv1 = os.environ.get("CCAV1_REFENC",
                        os.path.join(PROJROOT, "aom", "build_xcode_c", "Debug", "aomenc") + " ")
refAv1Bitstream = os.path.join(TEMPPATH, "refAv1.ivf")

FFMPEG = os.environ.get("CCAV1_FFMPEG", "ffmpeg")
FFPLAY = os.environ.get("CCAV1_FFPLAY", "ffplay")
AOMDEC = os.environ.get("CCAV1_DEC", "aomdec")

DEC_YUV = os.path.join(TEMPPATH, "dec.yuv")
REFDEC_YUV = os.path.join(TEMPPATH, "refdec.yuv")
CCREC_YUV = os.path.join(TEMPPATH, "ccav1_rec.yuv")
AV1REC_YUV = os.path.join(TEMPPATH, "av1_rec.yuv")


def checkTools():
    """Fail early with a readable message instead of a silent cmp on empty files."""
    missing = []
    for name, path in (("ccAv1i encoder", ccAv1.strip()), ("aomenc reference", refAv1.strip())):
        if not os.path.isfile(path):
            missing.append("{}: {} (set {} / build the project)".format(name, path,
                              "CCAV1_ENC" if "ccAv1i" in name else "CCAV1_REFENC"))
    for tool in (FFMPEG, AOMDEC):
        if shutil.which(tool) is None:
            missing.append("{} not found on PATH (set {} or {})".format(tool, "CCAV1_FFMPEG", "CCAV1_DEC"))
    if missing:
        raise RuntimeError("\n".join(missing))
    return True


def removeAll():
    # os.system("rm "+ccAv1)
    for f in (ccAv1Bitstream, refAv1Bitstream, DEC_YUV, REFDEC_YUV, CCREC_YUV, AV1REC_YUV):
        if os.path.isfile(f):
            os.remove(f)
    pass

def getBitrate(filePath,framenumber, framerate):
    fsize = os.path.getsize(filePath)
    return fsize*8/(int)(framenumber)*framerate/1000;
    pass

def docmd(cmd):
    print(cmd)
    try:
        lines = subprocess.run(cmd, shell=True, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT).stdout.decode("utf-8", "replace")
    except Exception as e:
        lines = "error: {}".format(e)
    print("ret:", lines)
    return lines


def valid(frameNumber=10, cq_level=5, inputYUV=os.path.join(WORKROOT, "streams", "input.yuv"),
          W=384, H=256, bitrate=500):
    ret = []
    framerate = 30
    qplist = [5, 15, 30, 45, 63]

    checkTools()

    if not os.path.isfile(inputYUV):
        raise RuntimeError("input YUV not found: {}".format(inputYUV))
    framesize = W * H * 3 // 2
    avail = int(os.path.getsize(inputYUV) // framesize)
    if int(frameNumber) > avail:
        print("WARNING: {} has only {} frames, clamping limit from {} to {}".format(
            inputYUV, avail, frameNumber, avail))
        frameNumber = avail

    para_refAv1_fixQ = "--width={} --height={} --rt --end-usage=q --limit=frameNumber --kf-max-dist=60 --cq-level={} -v -o refAv1Bitstream inputYUV".format(W, H, cq_level)
    para_refAv1_cbr = "--width={} --height={} --rt --end-usage=q --limit=frameNumber --kf-max-dist=100 --end-usage=cbr --target-bitrate={} -v -o refAv1Bitstream inputYUV".format(W, H, bitrate)
    para_refAv1 = para_refAv1_fixQ
    para_refAv1 = para_refAv1.replace("refAv1Bitstream", refAv1Bitstream)
    para_refAv1 = para_refAv1.replace("inputYUV", inputYUV)
    para_refAv1 = para_refAv1.replace("frameNumber", str(frameNumber))
    docmd(refAv1 + para_refAv1)

    para_ccav1 = "--width={} --height={} --cq-level={} --limit=frameNumber -o ccAv1Bitstream inputYUV ".format(W, H, cq_level)
    para_ccav1 = para_ccav1.replace("inputYUV", inputYUV)
    para_ccav1 = para_ccav1.replace("ccAv1Bitstream", ccAv1Bitstream)
    para_ccav1 = para_ccav1.replace("frameNumber", str(frameNumber))
    # docmd(ccAv1+para_ccav1)
    os.system(ccAv1 + para_ccav1)

    # ccAv1i writes its own reconstruction as <dir of -o>/ccav1_rec.yuv, which is
    # already the path the comparisons and play() below use.
    if not os.path.isfile(CCREC_YUV):
        print("WARNING: {} was not produced by the encoder".format(CCREC_YUV))

    cmd = "{} -i inputfile {} -y 1>1.txt 2>2.txt".format(FFMPEG, DEC_YUV)
    cmd = cmd.replace("inputfile", ccAv1Bitstream)
    docmd(cmd)

    cmd = "{} -i inputfile {} -y 1>1.txt 2>2.txt".format(FFMPEG, REFDEC_YUV)
    cmd = cmd.replace("inputfile", refAv1Bitstream)
    docmd(cmd)

    print("---------------------------")
    compare = "cmp {} {}".format(refAv1Bitstream, ccAv1Bitstream)
    ret.append(docmd(compare))

    compare = "cmp {} {}".format(CCREC_YUV, AV1REC_YUV)
    ret.append(docmd(compare))

    if True:
        compare = "cmp {} {}".format(CCREC_YUV, DEC_YUV)
        # docmd(compare)
        ret.append(docmd(compare))

    compare = "cmp {} {}".format(AV1REC_YUV, REFDEC_YUV)
    # docmd(compare)
    ret.append(docmd(compare))

    # input()
    av1_bitrate = getBitrate(refAv1Bitstream, frameNumber, framerate)
    ccav1_bitrate = getBitrate(ccAv1Bitstream, frameNumber, framerate)
    print("bitrate {}: {} {}".format(bitrate, av1_bitrate, ccav1_bitrate))
    return ret
    pass


def play(W=384, H=256):
    cmd = "{} -pix_fmt yuv420p -s {}x{} -i {} -pix_fmt yuv420p -s {}x{} -i {} -filter_complex \"[0:v]pad=iw*2:ih*1[a];[a][1:v]overlay=w\" -pix_fmt yuv420p {} -y 1>1.txt 2>2.txt".format(
        FFMPEG, W, H, AV1REC_YUV, W, H, CCREC_YUV, os.path.join(TEMPPATH, "rec_aom_cc.yuv"))
    os.system(cmd)
    cmd = "{} -s {}x{} {} -loop -1".format(FFPLAY, W * 2, H, os.path.join(TEMPPATH, "rec_aom_cc.yuv"))
    os.system(cmd)

    cmd = "{} -pix_fmt yuv420p -s {}x{} -i {} -pix_fmt yuv420p -s {}x{} -i {} -filter_complex \"[0:v]pad=iw*2:ih*1[a];[a][1:v]overlay=w\" -pix_fmt yuv420p {} -y 1>1.txt 2>2.txt".format(
        FFMPEG, W, H, DEC_YUV, W, H, CCREC_YUV, os.path.join(TEMPPATH, "cc_dec_rec.yuv"))
    os.system(cmd)
    cmd = "{} -s {}x{} {} -loop -1".format(FFPLAY, W * 2, H, os.path.join(TEMPPATH, "cc_dec_rec.yuv"))
    os.system(cmd)

    pass


def valid_M(frameNumber=10):
    log = open("ccAv1_valid_log.txt", "w")

    for i in range(10):
        ret = valid(frameNumber)
        log.writelines(ret)
        log.flush()

    log.close()
    pass


if __name__ == "__main__":
    removeAll()
    # os.system("xcodebuild ")
    M = 1
    WIDTH = 384 * M
    HEIGHT = 256 * M
    try:
        valid(frameNumber=sys.argv[1], W=WIDTH, H=HEIGHT)
    except Exception as e:
        print("single-file run failed: {}".format(e))
        valid(frameNumber=10, W=WIDTH, H=HEIGHT)

    input()
    play(W=WIDTH, H=HEIGHT)

    # valid_M(sys.argv[1])


