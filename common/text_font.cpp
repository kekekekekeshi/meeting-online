// common/text_font.cpp
#include "common/text_font.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H

#include <SDL.h>

#include <vector>

namespace mtext {

namespace {
constexpr uint32_t kReplacement = 0xFFFD;

// 极简 UTF-8 解码器：对每个 codepoint 调 fn。
void utf8Iterate(const char* s, const std::function<void(uint32_t)>& fn) {
  const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
  while (*p) {
    uint32_t cp = 0;
    int len = 1;
    unsigned char c = *p;
    if (c < 0x80) {
      cp = c;
    } else if ((c >> 5) == 0b110) {
      cp = c & 0x1f;
      len = 2;
    } else if ((c >> 4) == 0b1110) {
      cp = c & 0x0f;
      len = 3;
    } else if ((c >> 3) == 0b11110) {
      cp = c & 0x07;
      len = 4;
    } else {
      fn(kReplacement);
      p += 1;
      continue;
    }
    bool bad = false;
    for (int i = 1; i < len; ++i) {
      if (p[i] == 0 || (p[i] >> 6) != 0b10) {
        bad = true;
        break;
      }
      cp = (cp << 6) | (p[i] & 0x3f);
    }
    if (bad) cp = kReplacement;
    fn(cp);
    p += len;
  }
}
}  // namespace

void Font::forEachCodepoint(const char* s, const std::function<void(uint32_t)>& fn) {
  utf8Iterate(s, fn);
}

Font::~Font() {
  if (loaded_) {
    for (auto& kv : glyphs_) {
      if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
    }
    glyphs_.clear();
    if (face_) FT_Done_Face(face_);
    if (ft_) FT_Done_FreeType(ft_);
  }
}

bool Font::load(const std::string& fontPath, int pixelSize, SDL_Renderer* renderer) {
  if (loaded_) return true;
  if (!renderer) return false;
  FT_Library ft = nullptr;
  if (FT_Init_FreeType(&ft) != 0) return false;
  FT_Face face = nullptr;
  if (FT_New_Face(ft, fontPath.c_str(), 0, &face) != 0) {
    FT_Done_FreeType(ft);
    return false;
  }
  if (FT_Set_Pixel_Sizes(face, 0, pixelSize) != 0) {
    FT_Done_Face(face);
    FT_Done_FreeType(ft);
    return false;
  }
  ft_ = ft;
  face_ = face;
  size_ = pixelSize;
  ascent_ = face->size->metrics.ascender / 64;
  renderer_ = renderer;
  loaded_ = true;
  return true;
}

const Font::Glyph* Font::glyphFor(uint32_t cp) const {
  auto it = glyphs_.find(cp);
  if (it != glyphs_.end()) return &it->second;

  Glyph g;
  if (face_) {
    const FT_UInt gidx = FT_Get_Char_Index(face_, cp);
    if (FT_Load_Glyph(face_, gidx, FT_LOAD_RENDER) == 0) {
      g.advance = face_->glyph->advance.x / 64;
      g.bearingX = face_->glyph->bitmap_left;
      g.bearingY = face_->glyph->bitmap_top;
      FT_Bitmap& bmp = face_->glyph->bitmap;
      g.w = static_cast<int>(bmp.width);
      g.h = static_cast<int>(bmp.rows);
      if (g.w > 0 && g.h > 0 && renderer_) {
        std::vector<Uint32> px(static_cast<size_t>(g.w) * g.h);
        for (int row = 0; row < g.h; ++row) {
          const unsigned char* src = bmp.buffer + static_cast<size_t>(row) * bmp.pitch;
          for (int col = 0; col < g.w; ++col) {
            Uint32 a = src[col];
            px[static_cast<size_t>(row) * g.w + col] = (a << 24) | (0xffu << 16) | (0xffu << 8) |
                                                       0xffu;  // 白色 + 字形 alpha
          }
        }
        g.tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, g.w, g.h);
        if (g.tex) SDL_UpdateTexture(g.tex, nullptr, px.data(), g.w * 4);
      }
    }
  }
  auto ins = glyphs_.emplace(cp, g);
  return &ins.first->second;
}

int Font::drawBaseline(SDL_Renderer* r, const char* utf8, int x, int baselineY, Uint8 cr,
                       Uint8 cg, Uint8 cb, Uint8 a) const {
  if (!loaded_) return 0;
  int pen = 0;
  forEachCodepoint(utf8, [&](uint32_t cp) {
    const Glyph* g = glyphFor(cp);
    int adv = g ? g->advance : 0;
    if (g && g->tex) {
      SDL_SetTextureColorMod(g->tex, cr, cg, cb);
      SDL_SetTextureAlphaMod(g->tex, a);
      SDL_Rect dst{x + pen + g->bearingX, baselineY - g->bearingY, g->w, g->h};
      SDL_RenderCopy(r, g->tex, nullptr, &dst);
    }
    pen += adv;
  });
  return pen;
}

int Font::draw(SDL_Renderer* r, const char* utf8, int x, int y, Uint8 cr, Uint8 cg, Uint8 cb,
              Uint8 a) const {
  return drawBaseline(r, utf8, x, y + ascent_, cr, cg, cb, a);
}

void Font::measure(const char* utf8, int& w, int& h) const {
  if (!loaded_ || !face_) {
    w = 0;
    h = size_;
    return;
  }
  int pen = 0;
  forEachCodepoint(utf8, [&](uint32_t cp) {
    const FT_UInt gidx = FT_Get_Char_Index(face_, cp);
    if (FT_Load_Glyph(face_, gidx, FT_LOAD_DEFAULT) == 0)
      pen += face_->glyph->advance.x / 64;
  });
  w = pen;
  h = size_;
}

}  // namespace mtext
