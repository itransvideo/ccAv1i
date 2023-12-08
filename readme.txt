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

