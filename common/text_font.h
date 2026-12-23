// common/text_font.h
// 基于 FreeType 的文本渲染器：加载一个 TTF/TTC 字体（可含中文等 CJK），
// 将 UTF-8 字符串光栅化为字形纹理并绘制到 SDL_Renderer。零额外第三方依赖
// （FreeType 为系统已装库）。
#pragma once

#include <SDL.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace mtext {

class Font {
public:
  Font() = default;
  ~Font();
  Font(const Font&) = delete;
  Font& operator=(const Font&) = delete;

  // 加载字体。renderer 用于创建字形纹理（须为已创建的 SDL_Renderer）。
  // pixelSize 为字形设计像素高度（越大字越大）。
  bool load(const std::string& fontPath, int pixelSize, SDL_Renderer* renderer);
  bool isLoaded() const { return loaded_; }

  // 以 (x, y) 为文本行左上角绘制 UTF-8 文本，返回文本宽度(px)。
  int draw(SDL_Renderer* r, const char* utf8, int x, int y, Uint8 cr, Uint8 cg, Uint8 cb,
           Uint8 a = 255) const;
  // 以 (x, y) 为基线位置绘制（更精确控制竖排）。返回宽度(px)。
  int drawBaseline(SDL_Renderer* r, const char* utf8, int x, int baselineY, Uint8 cr, Uint8 cg,
                   Uint8 cb, Uint8 a = 255) const;
  // 测量 UTF-8 文本像素宽高。
  void measure(const char* utf8, int& w, int& h) const;
  // 单个字形（行）高度，约等于 pixelSize。
  int lineHeight() const { return size_; }
  int ascent() const { return ascent_; }

private:
  struct Glyph {
    SDL_Texture* tex = nullptr;
    int w = 0, h = 0;
    int bearingX = 0, bearingY = 0;  // bearingY == bitmap_top
    int advance = 0;
  };
  const Glyph* glyphFor(uint32_t cp) const;  // 内部建缓存（glyphs_ 为 mutable）
  // 将 UTF-8 解码：对每个 codepoint 调 fn(cp)。
  static void forEachCodepoint(const char* s, const std::function<void(uint32_t)>& fn);

  bool loaded_ = false;
  FT_Library ft_ = nullptr;
  FT_Face face_ = nullptr;
  int size_ = 16;
  int ascent_ = 0;
  SDL_Renderer* renderer_ = nullptr;
  mutable std::map<uint32_t, Glyph> glyphs_;
};

}  // namespace mtext
