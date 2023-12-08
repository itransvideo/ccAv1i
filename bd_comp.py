import os,sys,re
# from turtle import onclick
import numpy as np
import matplotlib.pyplot as plt

import bdrate
tempfilepath = "/Users/wangkai/Documents/work/temp/"


def getData(filename,patten):
    with open(filename) as f:
        lines = f.readlines()
    ret=re.search(patten,lines[-1])
    return ret.group().split(":")[-1]
    pass

def makeBDccAv1(frameNumber=10,fps = 25,qplist=[5,15,30,45,63],width=384,height=256):
    yuvfile = "/Users/wangkai/Documents/work/streams/input.yuv"
    # ENC="/Users/wangkai/Documents/work/Project_ccAv1/ccAv1/build_xcode_c/Debug/aomenc "
    ENC="/Users/wangkai/Documents/work/Project_ccAv1/ccAv1i/build/Products/Debug/ccAv1i "
    DEC="/Users/wangkai/Documents/work/aom/aom/build_xcode/Debug/aomdec "
    
    encPara =" --limit={} --width={} --height={}  --cq-level=cqlevel -o /Users/wangkai/Documents/work/temp/test.ivf {}"\
        .format(frameNumber,width,height,yuvfile)
    # encPara =" --limit={} --width=416 --height=240 --fps={}/1 --lag-in-frames=0 --max-reference-frames=3 --passes=1 --end-usage=q --cq-level=cqlevel --auto-alt-ref=0 --gf-min-pyr-height=4 --gf-max-pyr-height=4 --aq-mode=0 --deltaq-mode=0 --use-fixed-qp-offsets=0 --enable-ab-partitions=0 --enable-1to4-partitions=0 --enable-rect-partitions=0 --sb-size=64 --max-partition-size=64 --min-partition-size=8 --cpu-used=8 -o test.ivf {}"\
    #     .format(frameNumber,fps,yuvfile)

    decPara =" --i420 /Users/wangkai/Documents/work/temp/test.ivf -o /Users/wangkai/Documents/work/temp/test.yuv"
    access="ffmpeg -pixel_format yuv420p -video_size {}x{} -i /Users/wangkai/Documents/work/temp/test.yuv -pixel_format yuv420p \
        -video_size {}x{} -i {} -lavfi psnr -vframes {} -f null - 1>1.txt 2>2.txt".format(width,height,width,height,yuvfile,frameNumber)
    rd=[]
    R=[]
    PSNR=[]
    for cq in qplist:
        av1File="test_{}.ivf".format(cq)
        # os.system("del {} test.yuv".format(av1File))
        para1 = encPara.replace("cqlevel",str(cq))
        os.system(ENC+para1.replace("test.ivf",av1File))
        os.system(DEC+decPara.replace("test.ivf",av1File))
        os.system(access)
        psnr = getData("2.txt","average:[0-9\.]*")
        # ret = os.popen(access).readlines
        # print(ret)
        size =os.path.getsize(tempfilepath+av1File)
        print(cq,psnr,size)
        rd.append((cq,psnr,size))
        R.append(float(size*8*fps/frameNumber/1000))
        PSNR.append(float(psnr))
        # break
    print(rd)
    return np.array(R),np.array(PSNR)
    pass


def makeBDaom(paras=" ",frameNumber=10,fps = 25,qplist=[5,15,30,45,63],width=384,height=256,ENC="/Users/wangkai/Documents/work/Project_ccAv1/aom/build_xcode_c/Debug/aomenc "):
    yuvfile = "/Users/wangkai/Documents/work/streams/input.yuv"
    
    # ENC="/Users/wangkai/Documents/work/aom/aom/build_xcode/Debug/aomenc "
    DEC="/Users/wangkai/Documents/work/aom/aom/build_xcode/Debug/aomdec "
    
    # "--tune-content="
    # encPara =paras+" --limit={} --width={} --height={} --fps={}/1 --passes=1 --end-usage=q --cq-level=cqlevel -o /Users/wangkai/Documents/work/temp/test.ivf {}"\
    #     .format(frameNumber,width,height,fps,yuvfile)
    encPara =paras+" --limit={} --width={} --height={} --fps={}/1 --rt --kf-max-dist=60 --end-usage=q --cq-level=cqlevel -o /Users/wangkai/Documents/work/temp/test.ivf {}"\
        .format(frameNumber,width,height,fps,yuvfile)
    # encPara =" --limit={} --width=416 --height=240 --fps={}/1 --lag-in-frames=0 --max-reference-frames=3 --passes=1 --end-usage=q --cq-level=cqlevel --auto-alt-ref=0 --gf-min-pyr-height=4 --gf-max-pyr-height=4 --aq-mode=0 --deltaq-mode=0 --use-fixed-qp-offsets=0 --enable-ab-partitions=0 --enable-1to4-partitions=0 --enable-rect-partitions=0 --sb-size=64 --max-partition-size=64 --min-partition-size=8 --cpu-used=8 -o test.ivf {}"\
    #     .format(frameNumber,fps,yuvfile)

    decPara =" --i420 /Users/wangkai/Documents/work/temp/test.ivf -o /Users/wangkai/Documents/work/temp/test.yuv"
    access="ffmpeg -pixel_format yuv420p -video_size {}x{} -i /Users/wangkai/Documents/work/temp/test.yuv -pixel_format yuv420p \
        -video_size {}x{} -i {} -lavfi psnr -vframes {} -f null - 1>1.txt 2>2.txt".format(width,height,width,height,yuvfile,frameNumber)
    rd=[]
    R=[]
    PSNR=[]
    for cq in qplist:
        av1File="aom_{}.ivf".format(cq)
        # os.system("del {} test.yuv".format(av1File))
        para1 = encPara.replace("cqlevel",str(cq))
        os.system(ENC+para1.replace("test.ivf",av1File))
        os.system(DEC+decPara.replace("test.ivf",av1File))
        os.system(access)
        psnr = getData("2.txt","average:[0-9\.]*")
        # ret = os.popen(access).readlines
        # print(ret)
        size =os.path.getsize(tempfilepath+av1File)
        print(cq,psnr,size)
        rd.append((cq,psnr,size))
        R.append(float(size*8*fps/frameNumber/1000))
        PSNR.append(float(psnr))
        # break
    print(rd)
    return np.array(R),np.array(PSNR)
    pass

def makeBD264(frameNumber=100,fps=25,qplist=[10,20,30,40,50],width=384,height=256):
    yuvfile = "/Users/wangkai/Documents/work/streams/input.yuv"
    ENC="ffmpeg  "
    DEC="ffmpeg  "
    
    
    encPara =" -pixel_format yuv420p -video_size {}x{} -i {} -r {} -c:v libx264 -crf cqlevel -vframes {}  /Users/wangkai/Documents/work/temp/test.mp4 -y"\
        .format(width,height,yuvfile,fps, frameNumber)
    decPara =" -i /Users/wangkai/Documents/work/temp/test.mp4 /Users/wangkai/Documents/work/temp/test.yuv -y "
    access="ffmpeg -pixel_format yuv420p -video_size {}x{} -i /Users/wangkai/Documents/work/temp/test.yuv -pixel_format yuv420p -video_size {}x{} -i {} -lavfi psnr  -vframes {} -f null - 1>1.txt 2>2.txt"\
        .format(width,height,width,height,yuvfile,frameNumber)
    rd=[]
    R=[]
    PSNR=[]
    for cq in qplist:
        av1File="test_{}.mp4".format(cq)
        # os.system("del {} test.yuv".format(av1File))
        para1 = encPara.replace("cqlevel",str(cq))
        os.system(ENC+para1.replace("test.mp4",av1File))
        os.system(DEC+decPara.replace("test.mp4",av1File))
        os.system(access)
        psnr = getData("2.txt","average:[0-9\.]*")
        # ret = os.popen(access).readlines
        # print(ret)
        size =os.path.getsize(tempfilepath+av1File)
        print(cq,psnr)
        rd.append((cq,psnr,size))
        R.append(float(size*8*fps/frameNumber/1000))
        PSNR.append(float(psnr))       
        # break
    print(rd)
    return np.array(R),np.array(PSNR)
    pass

def makeBD265(frameNumber=100,fps=25,qplist=[10,20,30,40,50]):
    yuvfile = "..\\hevc\\100_BasketballPass_416x240p50_500.yuv"
    ENC="ffmpeg.exe "
    DEC="ffmpeg.exe "
    
    
    encPara =" -pixel_format yuv420p -video_size 416x240 -i {} -r {} -c:v libx265 -crf cqlevel -vframes {}  test.mp4 -y"\
        .format(yuvfile,fps, frameNumber)
    decPara =" -i test.mp4 test.yuv -y "
    access="ffmpeg.exe -pixel_format yuv420p -video_size 416x240 -i test.yuv -pixel_format yuv420p -video_size 416x240 -i {} -lavfi psnr  -vframes {} -f null - 1>1.txt 2>2.txt"\
        .format(yuvfile,frameNumber)
    rd=[]
    R=[]
    PSNR=[]
    for cq in qplist:
        av1File="test_{}.mp4".format(cq)
        # os.system("del {} test.yuv".format(av1File))
        para1 = encPara.replace("cqlevel",str(cq))
        os.system(ENC+para1.replace("test.mp4",av1File))
        os.system(DEC+decPara.replace("test.mp4",av1File))
        os.system(access)
        psnr = getData("2.txt","average:[0-9\.]*")
        # ret = os.popen(access).readlines
        # print(ret)
        size =os.path.getsize(av1File)
        print(cq,psnr)
        rd.append((cq,psnr,size))
        R.append(float(size*8*fps/frameNumber/1000))
        PSNR.append(float(psnr))       
        # break
    print(rd)
    return np.array(R),np.array(PSNR)
    pass


if __name__=="__main__":
    fn=100
    # R3,PSNR3 = makeBDaom(frameNumber=fn)
    R3,PSNR3 = makeBDccAv1(frameNumber=fn)
    R1,PSNR1 = makeBD264(frameNumber=fn,qplist=[10,20,30,40,50])
    # R2,PSNR2 = makeBD265(frameNumber=fn,qplist=[10,15,20,25,30])
    print(R3,PSNR3)
    # ret = bdrate.BD_PSNR(R1, PSNR1, R3, PSNR3)
    # ret1 = bdrate.BD_RATE(R1, PSNR1, R3, PSNR3)
    print("264 bdpsnr {} bdrate {}".format(bdrate.BD_PSNR(R1, PSNR1, R3, PSNR3),bdrate.BD_RATE(R1, PSNR1, R3, PSNR3)))
    # print("265 bdpsnr {} bdrate {}".format(bdrate.BD_PSNR(R2, PSNR2, R3, PSNR3),bdrate.BD_RATE(R2, PSNR2, R3, PSNR3)))
    plt.plot(R1,PSNR1,'r-*')
    # plt.plot(R2,PSNR2,'b-+')
    plt.plot(R3,PSNR3,'b-x')
    plt.xlabel("Rate/kbps")
    plt.ylabel("PSNR/dB")
    plt.show()
    

# ENC="D://work//aom//aom//windows//Debug//aomenc.exe"

# para=" --enable-obmc=1 --end-usage=q --cq-level=42 --width=416 --height=240 --fps=25/1 --limit=1000 --kf-max-dist=50 --kf-min-dist=50 --lag-in-frames=0 --max-reference-frames=3 --passes=1 --threads=1 --auto-alt-ref=0 --gf-min-pyr-height=4 --gf-max-pyr-height=4 --aq-mode=0 --deltaq-mode=0 --use-fixed-qp-offsets=0 --enable-ab-partitions=0 --enable-1to4-partitions=0 --enable-rect-partitions=0 --sb-size=64 --max-partition-size=64 --min-partition-size=8 --cpu-used=8 -o test.ivf D://work//aom//hevc//100_BasketballPass_416x240p50_500.yuv"

# para=" --width=416 --height=240 --fps=25/1 --rt -o test.ivf D://work//aom//hevc//100_BasketballPass_416x240p50_500.yuv"

# os.system(ENC+para)

# windows\Debug\aomenc.exe --width=416 --height=240 --rt --end-usage=cq --cq-level=10 --limit=100 -o test_cq10.ivf ..\hevc\100_BasketballPass_416x240p50_500.yuv
