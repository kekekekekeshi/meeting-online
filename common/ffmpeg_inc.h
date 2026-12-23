// common/ffmpeg_inc.h
// FFmpeg 是 C 库。本分发的头文件缺少 extern "C" 守卫，若从 C++ 直接包含，
// 其函数会被 C++ 名称修饰，与动态库导出的 C 符号不匹配导致链接失败。
// 因此统一在此用 extern "C" 包裹包含所有用到的 FFmpeg 头；
// 项目内需要 FFmpeg 时一律包含本头，不要直接包含 libav* 头。
#pragma once

// C++ 默认不定义标准 C 常量宏（UINT32_C 等），FFmpeg 的 common.h 需要它。
#ifndef __STDC_CONSTANT_MACROS
#define __STDC_CONSTANT_MACROS
#endif

extern "C" {
#include <libavutil/avutil.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
#include <libavutil/dict.h>
#include <libavutil/rational.h>
#include <libavutil/imgutils.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavdevice/avdevice.h>
#include <libswscale/swscale.h>
}
