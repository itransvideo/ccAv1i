import os,sys,re
import numpy as np
import ccAv1_valid
import matplotlib.pyplot as plt
import bd_comp
import bdrate


ccAv1 = ccAv1_valid.ccAv1
ccAv1Bitstream = ccAv1_valid.ccAv1Bitstream

refAv1 = ccAv1_valid.refAv1
refAv1Bitstream = ccAv1_valid.refAv1Bitstream

# The original YUV test set (work/aom/hevc) is no longer present on this machine;
# point CCAV1_YUVDIR at any directory of *.yuv files instead.
yuvfilepath = os.environ.get("CCAV1_YUVDIR", os.path.join(ccAv1_valid.WORKROOT, "streams"))
testfilepath = os.environ.get("CCAV1_TESTDIR", ccAv1_valid.TEMPPATH)
logfile = os.environ.get("CCAV1_LOG", os.path.join(ccAv1_valid.TEMPPATH, "log.txt"))


def parseYuvName(file):
    """Extract (width, height, framenumber) from a YUV filename.

    Understands the standard test-sequence naming (e.g.
    100_BasketballPass_416x240p50_500.yuv -> 416, 240, 500) and also plain
    "<name>_<W>x<H>_<frames>.yuv" / "<name>_<W>x<H>.yuv". When no resolution can
    be parsed, returns None so callers can fall back to the target size.
    """
    base = file.split(".")[0]
    parts = base.split("_")
    width = height = None
    for p in parts:
        if "x" in p and p.split("x", 1)[1][:3].isdigit():
            width, rest = p.split("x", 1)
            height = re.split(r"[^0-9]", rest)[0]
    framenumber = parts[-1] if parts[-1].isdigit() else None
    if width is not None:
        return width, height, framenumber
    return None, None, framenumber


def yuvFrameCount(path, W, H):
    """Number of whole frames available in a raw YUV file."""
    if not os.path.isfile(path):
        return 0
    return int(os.path.getsize(path) // (W * H * 3 // 2))


def resize(file, W=384, H=256):
    width, height, framenumber = parseYuvName(file)
    if width is None:
        print("WARNING: no resolution in '{}', assuming {}x{}".format(file, W, H))
        width, height = W, H
    src = os.path.join(yuvfilepath, file)
    if width == W and height == H:
        # No rescale needed; use the source directly instead of copying it.
        return [src, W, H, framenumber, file]
    newfileR = "{}_{}_{}.yuv".format(os.path.basename(file).split(".")[0], W, H)
    newfile = os.path.join(testfilepath, "input_{}.yuv".format(
        re.sub(r"[^0-9A-Za-z]", "_", file)))
    cmd = "{} -pix_fmt yuv420p -s {}x{} -i {} -s {}x{} {} -y".format(
        ccAv1_valid.FFMPEG, width, height, src, W, H, newfile)
    os.system(cmd)
    print(cmd)
    return [newfile, W, H, framenumber, newfileR]


def valid_all():
    os.makedirs(testfilepath, exist_ok=True)
    logf = open(logfile, "w")

    filelist = sorted(os.listdir(yuvfilepath))
    M = 1
    width = 384 * M
    height = 256 * M

    for index, file in enumerate(filelist):
        if file.split(".")[-1] != "yuv":
            continue
        # if index!=7:
        #     continue
        # if file.find("SlideShow")<0:
        #     continue
        # if file.find("SlideEditing")<0:
        #     continue
        if file.find("BasketballPass") < 0:
            continue
        # if file.find("Cactus")<0:
        #     continue

        newfile = resize(file, W=width, H=height)
        avail = yuvFrameCount(newfile[0], width, height)
        frameNumber = min(100, avail) if avail else 100
        logf.writelines(str(index) + ":")
        logf.writelines(str(newfile) + "\n")
        print(newfile)
        # ret = ccAv1_valid.valid(frameNumber=newfile[3],cq_level=15,inputYUV=newfile[0],W=newfile[1],H=newfile[2])
        ret = ccAv1_valid.valid(frameNumber=frameNumber, cq_level=15,
                                inputYUV=newfile[0],
                                W=newfile[1], H=newfile[2])
        # print(ret)
        logf.writelines(ret)
        logf.writelines("\n")
        logf.flush()
        # input()
        # ccAv1_valid.play(W=newfile[1],H=newfile[2])
    # break

    logf.close()
    pass


def compbd_all(width=384, height=256, N=100):
    M = 1
    width = width * M
    height = height * M
    os.makedirs(testfilepath, exist_ok=True)

    logf = open(logfile, "w")
    filelist = sorted(os.listdir(yuvfilepath))
    for index, file in enumerate(filelist):
        if file.split(".")[-1] != "yuv":
            continue
        # if index!=1:
        #     continue
        # if file.find("SlideShow")<0:
        #     continue
        # if file.find("SlideEditing")<0:
        #     continue

        newfile = resize(file, width, height)
        avail = yuvFrameCount(newfile[0], width, height)
        N = min(N, avail) if avail else N
        if not N:
            print("WARNING: '{}' has no frames, skipping".format(file))
            continue
        logf.writelines(str(index) + ":")
        logf.writelines(str(newfile) + "\n")
        print(newfile)

        qplist = [5, 15, 30, 45, 63]
        R1 = np.zeros([len(qplist)])
        PSNR1 = np.zeros([len(qplist)])
        R3 = np.zeros([len(qplist)])
        PSNR3 = np.zeros([len(qplist)])
        for idx, qp in enumerate(qplist):
            R, PSNR = bd_comp.makeBDaom(frameNumber=N, qplist=[qp], width=width, height=height,
                                        inputYUV=newfile[0])
            R1[idx] = R[0]
            PSNR1[idx] = PSNR[0]
            R, PSNR = bd_comp.makeBDccAv1(frameNumber=N, qplist=[qp], width=width, height=height,
                                          inputYUV=newfile[0])
            # R1,PSNR1 = bd_comp.makeBD264(frameNumber=N,qplist=[10,20,30,40,45],width=width,height=height)
            R3[idx] = R[0]
            PSNR3[idx] = PSNR[0]
        bd_psnr = bdrate.BD_PSNR(R1, PSNR1, R3, PSNR3)
        bd_rate = bdrate.BD_RATE(R1, PSNR1, R3, PSNR3)
        print(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr, bd_rate))
        logf.writelines(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr, bd_rate))
        logf.writelines("red  R1: {}, PSNR1: {}\n".format(str(R1), str(PSNR1)))
        logf.writelines("blue R3: {}, PSNR3: {}\n".format(str(R3), str(PSNR3)))
        logf.writelines("\n")
        logf.flush()
        if False:
            plt.plot(R1, PSNR1, 'r-*')
            plt.plot(R3, PSNR3, 'b-x')
            plt.xlabel("Rate/kbps")
            plt.ylabel("PSNR/dB")
            plt.show()
        if False:
            plt.plot(PSNR1, R1, 'r-*')
            plt.plot(PSNR3, R3, 'b-x')
            plt.ylabel("Rate/kbps")
            plt.xlabel("PSNR/dB")
            plt.show()

        # input()
        # ccAv1_valid.play(W=newfile[1],H=newfile[2])
    # break

    logf.close()
    pass


def aom_study(width=384, height=256, N=100):
    os.makedirs(testfilepath, exist_ok=True)
    logf = open(logfile, "w")
    bd_psnrs = []
    bd_rates = []
    filelist = sorted(os.listdir(yuvfilepath))
    for index, file in enumerate(filelist):
        if file.split(".")[-1] != "yuv":
            continue
        # if index!=7:
        #     continue
        # if file.find("Slide")<0:
        #     continue
        width, height, framenumber = parseYuvName(file)
        if width is None:
            continue

        if int(width) != 416:
            continue
        newfile = resize(file, W=width, H=height)

        logf.writelines(str(index) + ":")
        logf.writelines(str(file) + "\n")
        print(file)

        paras = "--enable-palette=0 --enable-intrabc=0 --lag-in-frames=0 --max-reference-frames=3 "
        # paras = "--enable-ab-partitions=0 --enable-1to4-partitions=0 --enable-rect-partitions=0 --sb-size=64 --max-partition-size=64 --min-partition-size=8 --enable-palette=0 --enable-intrabc=0 --lag-in-frames=0 --max-reference-frames=3 "
        yuv = newfile[0]
        R1, PSNR1 = bd_comp.makeBDaom(paras=paras, frameNumber=N, qplist=[5, 15, 30, 45, 63],
                                      width=width, height=height, inputYUV=yuv,
                                      ENC=os.path.join(ccAv1_valid.PROJROOT, "aom", "build_xcode_c",
                                                       "Debug", "aomenc_ori") + " ")
        # paras = "--enable-ab-partitions=1 --enable-1to4-partitions=1 --enable-rect-partitions=1 --sb-size=64 --max-partition-size=64 --min-partition-size=4 --enable-palette=0 --enable-intrabc=0 --lag-in-frames=0 --max-reference-frames=3 "
        R3, PSNR3 = bd_comp.makeBDaom(paras=paras, frameNumber=N, qplist=[5, 15, 30, 45, 63],
                                      width=width, height=height, inputYUV=yuv)

        bd_psnr = bdrate.BD_PSNR(R1, PSNR1, R3, PSNR3)
        bd_rate = bdrate.BD_RATE(R1, PSNR1, R3, PSNR3)
        bd_psnrs.append(bd_psnr)
        bd_rates.append(bd_rate)

        print(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr, bd_rate))
        logf.writelines(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr, bd_rate))
        logf.writelines("red  R1: {}, PSNR1: {}\n".format(str(R1), str(PSNR1)))
        logf.writelines("blue R3: {}, PSNR3: {}\n".format(str(R3), str(PSNR3)))
        logf.writelines("\n")
        logf.flush()
        if False:
            plt.plot(R1, PSNR1, 'r-*')
            plt.plot(R3, PSNR3, 'b-x')
            plt.xlabel("Rate/kbps")
            plt.ylabel("PSNR/dB")
            plt.show()
        if False:
            plt.plot(PSNR1, R1, 'r-*')
            plt.plot(PSNR3, R3, 'b-x')
            plt.ylabel("Rate/kbps")
            plt.xlabel("PSNR/dB")
            plt.show()

        # input()
        # ccAv1_valid.play(W=newfile[1],H=newfile[2])
    # break

    if bd_psnrs:
        logf.writelines("avg BD-PSNR {},avg BD-RATE {}\n".format(np.average(bd_psnrs), np.average(bd_rates)))
    else:
        logf.writelines("no yuv files matched (need 416-wide sources)\n")
    logf.close()
    pass


if __name__ == "__main__":
    # valid_all()
    compbd_all()
    # aom_study()
