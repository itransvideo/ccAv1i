import os,sys,re
import numpy as np
import ccAv1_valid
import matplotlib.pyplot as plt
import bd_comp
import bdrate


ccAv1="/Users/wangkai/Documents/work/Project_ccAv1/ccAv1/build_xcode_c/Debug/aomenc "
ccAv1Bitstream = "/Users/wangkai/Documents/work/temp/myFile.ivf"

refAv1 = "/Users/wangkai/Documents/work/Project_ccAv1/aom/build_xcode_c/Debug/aomenc "
refAv1Bitstream = "/Users/wangkai/Documents/work/temp/refAv1.ivf"

yuvfilepath = "/Users/wangkai/Documents/work/aom/hevc/"
testfilepath = "/Users/wangkai/Documents/work/streams/"
def resize(file,W=384,H=256):
    width = file.split(".")[0].split("_")[2].split("p")[0].split("x")[0]
    height = file.split(".")[0].split("_")[2].split("p")[0].split("x")[1]
    framenumber = file.split(".")[0].split("_")[-1]
    newW = ((int)((int)(width)/64))*64
    newH = ((int)((int)(height)/64))*64
    newW = W
    newH = H
    newfileR = file.split(".")[0].split("_")[1]+'_'+str(newW)+'_'+str(newH)+'_'+framenumber+".yuv"
    newfile = "input.yuv"
    cmd = "ffmpeg -pix_fmt yuv420p -s {}x{} -i {} -s {}x{} {} -y".format(width,height,yuvfilepath+file,newW,newH,testfilepath+newfile)
    os.system(cmd)
    print(cmd)
    return [newfile,newW,newH,framenumber,newfileR]

    # print(file,width,height,framenumber)

def valid_all():
    logfile = open("/Users/wangkai/Documents/work/temp/log.txt","w")
    filelist = os.listdir(yuvfilepath)
    M = 1
    width=384*M
    height=256*M

    for index, file in enumerate(filelist):
        if(file.split(".")[-1]=="yuv"):
            # if index!=7:
            #     continue
            # if file.find("SlideShow")<0:
            #     continue
            # if file.find("SlideEditing")<0:
            #     continue            
            # if file.find("BasketballPass")<0:
            #     continue
            # if file.find("Cactus")<0:
            #     continue

            newfile = resize(file,W=width,H=height)
            logfile.writelines(str(index)+":")
            logfile.writelines(str(newfile)+"\n")
            print(newfile)
            # ret = ccAv1_valid.valid(frameNumber=newfile[3],inputYUV=testfilepath+newfile[0],W=newfile[1],H=newfile[2])
            ret = ccAv1_valid.valid(frameNumber=100,cq_level=15,inputYUV=testfilepath+newfile[0],W=newfile[1],H=newfile[2])
            # print(ret)
            logfile.writelines(ret)
            logfile.writelines("\n")
            logfile.flush()
            # input()
            # ccAv1_valid.play(W=newfile[1],H=newfile[2])
        # break
    
    logfile.close()
    # print(filelist)

    pass


def compbd_all(width=384,height=256,N=100):
    M = 1
    width=width*M
    height=height*M
    
    logfile = open("/Users/wangkai/Documents/work/temp/log.txt","w")
    filelist = os.listdir(yuvfilepath)
    for index, file in enumerate(filelist):
        if(file.split(".")[-1]=="yuv"):
            if index!=1:
                continue
            # if file.find("SlideShow")<0:
            #     continue
            # if file.find("SlideEditing")<0:
            #     continue
            
            newfile = resize(file,width,height)
            logfile.writelines(str(index)+":")
            logfile.writelines(str(newfile)+"\n")
            print(newfile)

            R1,PSNR1 = bd_comp.makeBDaom(frameNumber=N,qplist=[5,15,30,45,63],width=width,height=height)
            R3,PSNR3 = bd_comp.makeBDccAv1(frameNumber=N,qplist=[5,15,30,45,63],width=width,height=height)
            # R1,PSNR1 = bd_comp.makeBD264(frameNumber=N,qplist=[10,20,30,40,45],width=width,height=height)

            bd_psnr = bdrate.BD_PSNR(R1, PSNR1, R3, PSNR3)
            bd_rate = bdrate.BD_RATE(R1, PSNR1, R3, PSNR3)
            print(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr,bd_rate))
            logfile.writelines(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr,bd_rate))
            logfile.writelines("red  R1: {}, PSNR1: {}\n".format(str(R1),str(PSNR1)))
            logfile.writelines("blue R3: {}, PSNR3: {}\n".format(str(R3),str(PSNR3)))
            logfile.writelines("\n")
            logfile.flush()
            if False:
                plt.plot(R1,PSNR1,'r-*')
                plt.plot(R3,PSNR3,'b-x')
                plt.xlabel("Rate/kbps")
                plt.ylabel("PSNR/dB")
                plt.show()
            if False:
                plt.plot(PSNR1,R1,'r-*')
                plt.plot(PSNR3,R3,'b-x')
                plt.ylabel("Rate/kbps")
                plt.xlabel("PSNR/dB")
                plt.show()

            # input()
            # ccAv1_valid.play(W=newfile[1],H=newfile[2])
        # break
    
    logfile.close()
    # print(filelist)

    pass


def aom_study(width=384,height=256,N=100):
    logfile = open("/Users/wangkai/Documents/work/temp/log.txt","w")
    filelist = os.listdir(yuvfilepath)
    bd_psnrs=[]
    bd_rates=[]
    for index, file in enumerate(filelist):
        if(file.split(".")[-1]=="yuv"):
            # if index!=7:
            #     continue
            # if file.find("Slide")<0:
            #     continue
            width = file.split(".")[0].split("_")[2].split("p")[0].split("x")[0]
            height = file.split(".")[0].split("_")[2].split("p")[0].split("x")[1]

            if(int(width)!=416):
                continue
            newfile = resize(file,W=width,H=height)

            logfile.writelines(str(index)+":")
            logfile.writelines(str(file)+"\n")
            print(file)

            paras = "--enable-palette=0 --enable-intrabc=0 --lag-in-frames=0 --max-reference-frames=3 "
            # paras = "--enable-ab-partitions=0 --enable-1to4-partitions=0 --enable-rect-partitions=0 --sb-size=64 --max-partition-size=64 --min-partition-size=8 --enable-palette=0 --enable-intrabc=0 --lag-in-frames=0 --max-reference-frames=3 "
            R1,PSNR1 = bd_comp.makeBDaom(paras=paras, frameNumber=N,qplist=[5,15,30,45,63],width=width,height=height,ENC="/Users/wangkai/Documents/work/Project_ccAv1/aom/build_xcode_c/Debug/aomenc_ori " )
            # paras = "--enable-ab-partitions=1 --enable-1to4-partitions=1 --enable-rect-partitions=1 --sb-size=64 --max-partition-size=64 --min-partition-size=4 --enable-palette=0 --enable-intrabc=0 --lag-in-frames=0 --max-reference-frames=3 "
            R3,PSNR3 = bd_comp.makeBDaom(paras=paras, frameNumber=N,qplist=[5,15,30,45,63],width=width,height=height)

            bd_psnr = bdrate.BD_PSNR(R1, PSNR1, R3, PSNR3)
            bd_rate = bdrate.BD_RATE(R1, PSNR1, R3, PSNR3)
            bd_psnrs.append(bd_psnr)
            bd_rates.append(bd_rate)

            print(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr,bd_rate))
            logfile.writelines(" BD-PSNR {}, BD-RATE {}\n".format(bd_psnr,bd_rate))
            logfile.writelines("red  R1: {}, PSNR1: {}\n".format(str(R1),str(PSNR1)))
            logfile.writelines("blue R3: {}, PSNR3: {}\n".format(str(R3),str(PSNR3)))
            logfile.writelines("\n")
            logfile.flush()
            if False:
                plt.plot(R1,PSNR1,'r-*')
                plt.plot(R3,PSNR3,'b-x')
                plt.xlabel("Rate/kbps")
                plt.ylabel("PSNR/dB")
                plt.show()
            if False:
                plt.plot(PSNR1,R1,'r-*')
                plt.plot(PSNR3,R3,'b-x')
                plt.ylabel("Rate/kbps")
                plt.xlabel("PSNR/dB")
                plt.show()

            # input()
            # ccAv1_valid.play(W=newfile[1],H=newfile[2])
        # break
    
    logfile.writelines("avg BD-PSNR {},avg BD-RATE {}\n".format(np.average(bd_psnrs),np.average(bd_rates)))
    logfile.close()
    # print(filelist)

    pass

if __name__=="__main__":
    valid_all()
    # compbd_all()
    # aom_study()
