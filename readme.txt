【历史说明，仅供参考】
本文件为改造前的旧记录，其中关于构建产物路径、测试脚本行为（旧脚本曾写 1.txt/2.txt 到当前目录、对比不存在的 av1_rec.yuv）和 DEBUG_MODE=2 的描述属于历史状态或已修正前的旧行为，请以根目录 README.md、docs/reports/baseline_v0.md 和 UPSTREAM.md 为准。

================ 以下为原始旧说明存档 ================
12月10日：
ccAv1i的ccAV1i_main分支，commit: start point 1
aom的main分支，commit: start point 1
测试基本没有问题：#define DEBUG_MODE 2时，测试结果相同。#define DEBUG_MODE 3是，bdrate结果正常，非常接近。

工程目录：/Users/wangkai/Documents/work/Project_ccAv1
包含三个工程：
ccAv1i是独立的av1编码器
ccAv1是在aom上改的
aom是原始的经过改动的，这里改动的较大了
