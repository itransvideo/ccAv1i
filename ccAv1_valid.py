import os,sys,re
# from turtle import onclick
import numpy as np
# import matplotlib.pyplot as plt

# ccAv1="/Users/wangkai/Documents/work/Project_ccAv1/ccAv1/build_xcode_c/Debug/aomenc "
ccAv1="/Users/wangkai/Documents/work/Project_ccAv1/ccAv1i/build/Products/Debug/ccAv1i "
# ccAv1="/Users/wangkai/Documents/work/Project_ccAv1/ccAv1i/build/Release/ccAv1i "
ccAv1Bitstream = "/Users/wangkai/Documents/work/temp/myFile.ivf"

refAv1 = "/Users/wangkai/Documents/work/Project_ccAv1/aom/build_xcode_c/Debug/aomenc "
refAv1Bitstream = "/Users/wangkai/Documents/work/temp/refAv1.ivf"

def removeAll():
    # os.system("rm "+ccAv1)
    os.system("rm "+ccAv1Bitstream)
    os.system("rm "+refAv1Bitstream)
    os.system("rm "+"/Users/wangkai/Documents/work/temp/dec.yuv")
    os.system("rm "+"/Users/wangkai/Documents/work/temp/refdec.yuv")
    pass

def getBitrate(filePath,framenumber, framerate):
    fsize = os.path.getsize(filePath)
    return fsize*8/(int)(framenumber)*framerate/1000;
    pass

def docmd(cmd):
    print(cmd)
    ret = os.popen(cmd)
    lines = ret.read()
    print("ret:",lines)
    ret.close()
    return lines


def valid(frameNumber=10,cq_level=5,inputYUV="/Users/wangkai/Documents/work/streams/input.yuv",W=384,H=256,bitrate=500):
    ret = []
    framerate = 30
    qplist=[5,15,30,45,63]
    
    # frameNumber = argv[1]
    # inputYUV = "/Users/wangkai/Documents/work/streams/BasketballPass1.yuv"
    # return

    para_refAv1_fixQ="--width={} --height={} --rt --end-usage=q --limit=frameNumber --kf-max-dist=60 --cq-level={} -v -o refAv1Bitstream inputYUV".format(W,H,cq_level)
    para_refAv1_cbr="--width={} --height={} --rt --end-usage=q --limit=frameNumber --kf-max-dist=100 --end-usage=cbr --target-bitrate={} -v -o refAv1Bitstream inputYUV".format(W,H,bitrate)
    para_refAv1 = para_refAv1_fixQ
    para_refAv1 = para_refAv1.replace("refAv1Bitstream",refAv1Bitstream)
    para_refAv1 = para_refAv1.replace("inputYUV",inputYUV)
    para_refAv1 = para_refAv1.replace("frameNumber",str(frameNumber))
    docmd(refAv1+para_refAv1)

    para_ccav1 = "--width={} --height={} --cq-level={} --limit=frameNumber -o ccAv1Bitstream inputYUV ".format(W,H,cq_level)
    para_ccav1 = para_ccav1.replace("inputYUV",inputYUV)
    para_ccav1 = para_ccav1.replace("ccAv1Bitstream",ccAv1Bitstream)
    para_ccav1 = para_ccav1.replace("frameNumber",str(frameNumber))
    # docmd(ccAv1+para_ccav1)
    os.system(ccAv1+para_ccav1)

    cmd = "ffmpeg -i inputfile /Users/wangkai/Documents/work/temp/dec.yuv -y 1>1.txt 2>2.txt"
    cmd = cmd.replace("inputfile",ccAv1Bitstream)
    docmd(cmd)

    cmd = "ffmpeg -i inputfile /Users/wangkai/Documents/work/temp/refdec.yuv -y 1>1.txt 2>2.txt"
    cmd = cmd.replace("inputfile",refAv1Bitstream)
    docmd(cmd)

    print("---------------------------")
    compare="cmp {} {}".format(refAv1Bitstream,ccAv1Bitstream)
    ret.append(docmd(compare))

    compare="cmp {} {}".format("/Users/wangkai/Documents/work/temp/ccav1_rec.yuv","/Users/wangkai/Documents/work/temp/av1_rec.yuv")
    ret.append(docmd(compare))

    if True:
        compare="cmp {} {}".format("/Users/wangkai/Documents/work/temp/ccav1_rec.yuv","/Users/wangkai/Documents/work/temp/dec.yuv")
        # docmd(compare)
        ret.append(docmd(compare))

    compare="cmp {} {}".format("/Users/wangkai/Documents/work/temp/av1_rec.yuv","/Users/wangkai/Documents/work/temp/refdec.yuv")
    # docmd(compare)
    ret.append(docmd(compare))

    # input()
    av1_bitrate = getBitrate(refAv1Bitstream,frameNumber,framerate)
    ccav1_bitrate = getBitrate(ccAv1Bitstream,frameNumber,framerate)
    print("bitrate {}: {} {}".format(bitrate,av1_bitrate,ccav1_bitrate))
    return ret
    pass


def play(W=384,H=256):
    cmd = "ffmpeg -pix_fmt yuv420p -s {}x{} -i /Users/wangkai/Documents/work/temp/av1_rec.yuv  -pix_fmt yuv420p -s {}x{} -i /Users/wangkai/Documents/work/temp/ccav1_rec.yuv  -filter_complex \"[0:v]pad=iw*2:ih*1[a];[a][1:v]overlay=w\"   -pix_fmt yuv420p /Users/wangkai/Documents/work/temp/rec_aom_cc.yuv -y 1>1.txt 2>2.txt".format(W,H,W,H)
    os.system(cmd)
    cmd = "ffplay -s {}x{} /Users/wangkai/Documents/work/temp/rec_aom_cc.yuv -loop -1".format(str((int(W))*2),H)
    os.system(cmd)

    cmd = "ffmpeg -pix_fmt yuv420p -s {}x{} -i /Users/wangkai/Documents/work/temp/dec.yuv  -pix_fmt yuv420p -s {}x{} -i /Users/wangkai/Documents/work/temp/ccav1_rec.yuv  -filter_complex \"[0:v]pad=iw*2:ih*1[a];[a][1:v]overlay=w\"   -pix_fmt yuv420p /Users/wangkai/Documents/work/temp/cc_dec_rec.yuv -y 1>1.txt 2>2.txt".format(W,H,W,H)
    os.system(cmd)
    cmd = "ffplay -s {}x{} /Users/wangkai/Documents/work/temp/cc_dec_rec.yuv -loop -1".format(str((int(W))*2),H)
    os.system(cmd)

    pass

def valid_M(frameNumber=10):
    log = open("ccAv1_valid_log.txt","w")

    for i in range(10):
        ret = valid(frameNumber)
        log.writelines(ret)
        log.flush()

    log.close()
    pass

if __name__=="__main__":
    removeAll()
    # os.system("xcodebuild ")
    M=1
    WIDTH=384*M
    HEIGHT=256*M
    try:
        valid(frameNumber=sys.argv[1],W=WIDTH,H=HEIGHT)
    except Exception as e:
        valid(frameNumber=10,W=WIDTH,H=HEIGHT)

    input()
    play(W=WIDTH,H=HEIGHT)

    # valid_M(sys.argv[1])


