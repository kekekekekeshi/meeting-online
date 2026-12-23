// tools/layout_test.cpp
// 单元测试：视频网格/聚焦布局（common/video_layout.h）。
// 验证：单块铺满、4 路 2x2 网格、聚焦模式大窗+侧栏。
// 用法: layout_test
#include <cstdio>
#include <vector>

#include "common/video_layout.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)
}  // namespace

int main() {
  const int W = 1200, H = 800;

  // ---- 1) 单块铺满 ----
  {
    auto r = mlayout::computeVideoLayout(1, -1, W, H);
    CHECK(r.size() == 1);
    CHECK(r[0].x == 0 && r[0].y == 0 && r[0].w == W && r[0].h == H);
  }
  // ---- 2) 4 路 2x2 网格 ----
  {
    auto r = mlayout::computeVideoLayout(4, -1, W, H);
    CHECK(r.size() == 4);
    const int tw = W / 2, th = H / 2;
    // 2x2：(0,0),(1,0),(0,1),(1,1)
    CHECK(r[0].x == 0 && r[0].y == 0);
    CHECK(r[1].x == tw && r[1].y == 0);
    CHECK(r[2].x == 0 && r[2].y == th);
    CHECK(r[3].x == tw && r[3].y == th);
    // 每块约半屏
    for (auto& rc : r) {
      CHECK(rc.w >= tw - 1 && rc.w <= tw + 1);
      CHECK(rc.h >= th - 1 && rc.h <= th + 1);
    }
  }
  // ---- 3) 聚焦模式（focus=0）：0 为大窗，其余在右侧 ----
  {
    auto r = mlayout::computeVideoLayout(4, 0, W, H);
    CHECK(r.size() == 4);
    const int focusW = W * 2 / 3;
    // 被聚焦块（第一个）应是大窗：占左 2/3、满高
    bool bigFound = false;
    for (auto& rc : r)
      if (rc.x == 0 && rc.y == 0 && rc.w == focusW && rc.h == H) bigFound = true;
    CHECK(bigFound);
    // 其余块应在右侧（x == focusW）
    int side = 0;
    for (auto& rc : r)
      if (rc.x == focusW) ++side;
    CHECK(side == 3);  // 3 个非聚焦块在侧栏
  }
  // ---- 4) 9 路网格（3x3）----
  {
    auto r = mlayout::computeVideoLayout(9, -1, W, H);
    CHECK(r.size() == 9);
    const int tw = W / 3, th = H / 3;
    CHECK(r[0].x == 0 && r[0].y == 0);
    CHECK(r[8].x == 2 * tw && r[8].y == 2 * th);  // 右下角
    // 每块约 1/3 屏；末行/末列吸收整除余数（最多 cols/rows-1 像素）
    for (auto& rc : r) {
      CHECK(rc.w >= tw && rc.w <= tw + 3);
      CHECK(rc.h >= th && rc.h <= th + 3);
    }
  }

  if (g_fail == 0) {
    std::printf("RESULT: OK (video grid/focus layout)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
