// common/video_layout.h
// 视频网格/聚焦布局（纯函数，可单测，供 GUI 渲染与无显示环境验证）。
//  · 网格模式（focusIndex<0）：n 路均分，排成近似方形网格。
//  · 聚焦模式（focusIndex>=0）：被聚焦一路占左侧约 2/3（大窗），其余排右侧 1/3 竖条。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mlayout {

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
};

// 计算 n 个视频块的布局矩形（顺序对应 userIds）。
// focusIndex<0：网格；>=0：聚焦该块（其余缩到侧栏）。
// n<=1 时铺满；n 很大时网格自动多行多列。
inline std::vector<Rect> computeVideoLayout(int n, int focusIndex, int winW, int winH) {
  std::vector<Rect> out;
  if (n <= 0 || winW <= 0 || winH <= 0) return out;
  out.resize(static_cast<std::size_t>(n));
  if (n == 1) {
    out[0] = {0, 0, winW, winH};
    return out;
  }
  if (focusIndex >= 0 && focusIndex < n) {
    // 聚焦模式：被聚焦块占左侧 2/3，其余在右侧 1/3 竖排
    const int focusW = winW * 2 / 3;
    const int sideX = focusW;
    const int sideW = winW - focusW;
    int i = 0;
    for (int t = 0; t < n; ++t) {
      if (t == focusIndex) {
        out[i++] = {0, 0, focusW, winH};  // 大窗
      } else {
        // 其余 (n-1) 块在右侧竖条均分
        const int others = n - 1;
        const int idx = (t < focusIndex) ? t : (t - 1);  // 右侧槽位序号
        const int sh = winH / others;
        out[i++] = {sideX, idx * sh, sideW, sh + (idx == others - 1 ? (winH % others) : 0)};
      }
    }
    return out;
  }
  // 网格模式：cols=ceil(sqrt(n))，rows=ceil(n/cols)
  int cols = 1;
  while (cols * cols < n) ++cols;
  int rows = (n + cols - 1) / cols;
  const int tw = winW / cols;
  const int th = winH / rows;
  for (int t = 0; t < n; ++t) {
    const int c = t % cols;
    const int r = t / cols;
    out[t] = {c * tw, r * th, tw + (c == cols - 1 ? (winW % cols) : 0),
              th + (r == rows - 1 ? (winH % rows) : 0)};
  }
  return out;
}

}  // namespace mlayout
