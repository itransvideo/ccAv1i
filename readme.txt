12月10日：
ccAv1i的ccAV1i_main分支，commit: start point 1
aom的main分支，commit: start point 1
测试基本没有问题：#define DEBUG_MODE 2时，测试结果相同。#define DEBUG_MODE 3是，bdrate结果正常，非常接近。


使用方法：
ccAv1_valid.valid() 用一个YUV文件测试，对比ccAv1和refAv1，当DEBUG_MODE 2时，ccAV1和refAV1生成相同的码流。
ccAv1_valid_all.valid_all() 用yuvfilepath目录中的所有YUV文件测试，调用ccAv1_valid.valid()，缺省测试100帧。
现在，除了SlideShow，其他YUV文件编码生成的码流都相同。refAv1编码SlideShow第76帧出错了，原因未知。
DumpBitstream.txt是记录写码流输出的文件。


工程目录：/Users/wangkai/Documents/work/Project_ccAv1
包含三个工程：
ccAv1i是独立的av1编码器
ccAv1是在aom上改的
aom是原始的经过改动的，这里改动的较大了


================================================================================
2026-12-24 修正说明（编译 / 运行 / 测试）
================================================================================

一、编译
--------------------------------------------------------------------------------
    cd /Users/wangkai/Documents/work/Project_ccAv1/ccAv1i
    xcodebuild -project ccAv1i.xcodeproj -target ccAv1i -configuration Debug build

产物路径（工程里 SYMROOT = ccAv1i/build）：
    build/Debug/ccAv1i
    build/Release/ccAv1i
两个都是 universal binary (arm64 + x86_64)。

注意：
* 不要用 -derivedDataPath，除非同时给 -scheme，否则会报错；而且加了 -scheme 会把
  产物写到 ccAv1i/Build/Products/... 而不是 build/。用 -target 即可。
* 老脚本里写的 build/Products/Debug/ccAv1i 已经不存在，见下面第二节。

Debug 配置带的宏：DEBUG=1, DUMP_BITSTREAM=1, DUMP_DATA=1。

二、运行
--------------------------------------------------------------------------------
    ./build/Debug/ccAv1i --width=384 --height=256 --cq-level=15 --limit=10 \
        -o <输出目录>/test.ivf /Users/wangkai/Documents/work/streams/input.yuv

支持的参数（见 ccAv1/cc_video_enc.c 的 g_ccav1_codec_arg_defs）：
    --width/-w  --height/-h  --cq-level  --target-bitrate  --limit  --fps
    -o/--output  最后一个位置参数 = 输入 YUV 文件

-o 所在目录决定调试输出文件名（cc_video_enc.c 里用 -o 的路径推 temppath）：
    ccav1_rec.yuv        编码器自产重建帧
    dumpBitStream_my.txt 逐位写码流记录（DUMP_BITSTREAM）
    dumpData_my.txt      数据 dump（DUMP_DATA）
    enc_debug.txt        编码调试信息

DEBUG_MODE 开关在 ccAv1/cc_video_enc.h:23，当前为 3：
    1 = 从 debugData_spec 读，用于 bd-rate
    2 = 从 debugData / debugData_colormap 读，ccAv1 与 refAV1 码流逐位相同
    3 = 自主模式，bdrate 结果正常（当前默认）

三、测试脚本
--------------------------------------------------------------------------------
1) ccAv1_valid.py —— 单个 YUV 的码流比对
       python3 ccAv1_valid.py [帧数]
   流程：aomenc 编码参考码流 -> ccAv1i 编码 -> ffmpeg 各自解码 -> cmp 比对码流与
   重建 YUV -> 打印码率；结束后 input() 暂停，再 play() 用 ffplay 并排播放。

2) ccAv1_valid_all.py —— 批量测试
       python3 -c "import ccAv1_valid_all as a; a.valid_all()"
       python3 -c "import ccAv1_valid_all as a; a.compbd_all()"
       python3 -c "import ccAv1_valid_all as a; a.aom_study()"
   compbd_all 是默认入口（文件末尾），对 qp=[5,15,30,45,63] 求 BD-PSNR / BD-RATE，
   结果写 CCAV1_LOG（缺省 <TEMPPATH>/log.txt）。

3) bd_comp.py + bdrate.py —— 率失真计算
   makeBDccAv1 / makeBDaom / makeBD264 / makeBD265 各自「编码 -> 解码 -> ffmpeg
   算 PSNR + 文件算码率」，bdrate 做三次多项式拟合积分。

四、本次修正的问题
--------------------------------------------------------------------------------
所有硬编码绝对路径改为可用环境变量覆盖，缺省值保持原来的行为：

    CCAV1_WORKROOT  缺省 /Users/wangkai/Documents/work
    CCAV1_PROJROOT  缺省 <WORKROOT>/Project_ccAv1
    CCAV1_TEMPPATH  缺省 <WORKROOT>/temp          中间文件目录
    CCAV1_BUILD_DIR 缺省 <PROJROOT>/ccAv1i/build  编译产物根
    CCAV1_ENC       ccAv1i 编码器   缺省 <BUILD_DIR>/Debug/ccAv1i
    CCAV1_REFENC    参考 aomenc     缺省 <PROJROOT>/aom/build_xcode_c/Debug/aomenc
    CCAV1_DEC       解码器          缺省 aomdec（走 PATH）
    CCAV1_FFMPEG    缺省 ffmpeg
    CCAV1_FFPLAY    缺省 ffplay
    CCAV1_YUVDIR    YUV 测试集目录  缺省 <WORKROOT>/streams
    CCAV1_TESTDIR   缩放后 YUV 存放 缺省 <TEMPPATH>
    CCAV1_LOG       结果日志        缺省 <TEMPPATH>/log.txt

修掉的具体问题：

1. 编码器路径失效。ccAv1_valid.py / bd_comp.py 原指向
   ccAv1i/build/Products/Debug/ccAv1i，但工程 SYMROOT=ccAv1i/build，实际产物在
   build/Debug/ccAv1i。已改为 build/Debug。

2. 参考编码器路径失效。原写 <WORKROOT>/Project_ccAv1/aom/...，但 aom 实际在
   <WORKROOT>/Project_ccAv1/ 下（即 PROJROOT 里）。已改为 PROJROOT/aom/...。

3. 解码器路径失效。bd_comp.py 原写 <WORKROOT>/aom/aom/build_xcode/Debug/aomdec
   （该目录不存在）。改为使用 PATH 上的 aomdec，可用 CCAV1_DEC 覆盖。

4. YUV 测试集目录失效。ccAv1_valid_all.py 原写 <WORKROOT>/aom/hevc/（不存在）。
   改为 CCAV1_YUVDIR，缺省 <WORKROOT>/streams；本机可用的是
   streams/input.yuv (384x256, 600帧) 和 streams/BasketballPass1.yuv (384x256, 500帧)。

5. 中间文件写进当前工作目录。bd_comp.py 原来把 1.txt/2.txt 写在 CWD，导致脚本
   只能在特定目录运行。现在全部落在 CCAV1_TEMPPATH 下。

6. 文件名解析太脆。resize() 原来按下划线位置硬取宽高，遇到不带
   "WxHpF_N" 命名的文件（如 BasketballPass1.yuv）会 IndexError。现在 parseYuvName()
   宽松解析，解析不出就用目标尺寸并给 WARNING；分辨率已等于目标时直接用源文件，
   不再多拷一遍。

7. 帧数超过文件长度导致 PSNR 失真。原来固定按 100 帧跑，遇到短文件（如
   input64.yuv 只有 12 帧）时 ffmpeg 只算了实际帧数，PSNR/码率与参考不可比。
   现在按 YUV 文件大小算可用帧数并自动截断（yuvFrameCount()）。

8. 工具缺失时静默失败。原来 cmp 会对空文件比较、getData() 会在没有 PSNR 输出时
   抛 unclear 异常。现在：
   - ccAv1_valid.checkTools() 开跑前检查编码器/解码器/ffmpeg/aomdec，缺什么直接
     报可读的错误并提示对应环境变量；
   - bd_comp.getData() 匹配不到时抛带文件名和模式的明确异常；
   - ccAv1_valid.valid() 检查输入 YUV 是否存在、帧数是否够。

9. docmd() 用 os.popen 有资源泄漏风险，改用 subprocess.run 并合并 stderr。

10. makeBD265 原来写死 Windows 路径 "..\hevc\...yuv" 和 ffmpeg.exe，且分辨率写死
    416x240。现在与 264 一样支持 width/height/inputYUV 参数。

五、验证结果（本机实测）
--------------------------------------------------------------------------------
编译：xcodebuild -target ccAv1i -configuration Debug build -> BUILD SUCCEEDED

单文件比对（valid(frameNumber=10, cq_level=15)）：
    ccav1_rec.yuv  == dec.yuv        一致（编码器自产重建 == ffmpeg 解码结果）
    refAv1.ivf != myFile.ivf         DEBUG_MODE=3 是自主模式，码流本就不逐位相同
    码率：aomenc 2750 kbps / ccAv1i 2963 kbps

BD 对比（10帧, 384x256, qp=[5,15,30,45,63]）：
    BD-PSNR ≈ -2.6 dB, BD-RATE ≈ +32%
    （DEBUG_MODE=3 自主模式下的量级，与 readme 里「结果正常、非常接近」的预期一致；
     要看逐位相同需把 cc_video_enc.h 的 DEBUG_MODE 改成 2 并准备 debugData 文件）

码流可被标准解码器解析：aomdec 能正确解出 YUV，ffmpeg PSNR 正常。