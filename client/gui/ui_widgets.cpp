// client/gui/ui_widgets.cpp
#include "client/gui/ui_widgets.h"

namespace gui {

bool pointInRect(int x, int y, const SDL_Rect& r) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

void fillRect(SDL_Renderer* r, int x, int y, int w, int h, const SDL_Color& c) {
  SDL_Rect rc{x, y, w, h};
  SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
  SDL_RenderFillRect(r, &rc);
}
void fillRect(SDL_Renderer* r, const SDL_Rect& rect, const SDL_Color& c) {
  fillRect(r, rect.x, rect.y, rect.w, rect.h, c);
}
void drawRect(SDL_Renderer* r, const SDL_Rect& rect, const SDL_Color& c) {
  SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
  SDL_RenderDrawRect(r, &rect);
}

int textWidth(const mtext::Font& f, const std::string& s) {
  int w = 0, h = 0;
  f.measure(s.c_str(), w, h);
  return w;
}

void drawTextCentered(SDL_Renderer* r, const mtext::Font& f, const std::string& s,
                      const SDL_Rect& box, const SDL_Color& c) {
  int w = 0, h = 0;
  f.measure(s.c_str(), w, h);
  int x = box.x + (box.w - w) / 2;
  int y = box.y + (box.h - f.lineHeight()) / 2;
  f.draw(r, s.c_str(), x, y, c.r, c.g, c.b, c.a);
}

void drawTextLeft(SDL_Renderer* r, const mtext::Font& f, const std::string& s, int x, int y,
                  const SDL_Color& c) {
  f.draw(r, s.c_str(), x, y, c.r, c.g, c.b, c.a);
}

// ---------------------------------------------------------------------------
// Button
// ---------------------------------------------------------------------------
void Button::handleEvent(const SDL_Event& e) {
  if (e.type == SDL_MOUSEMOTION) {
    hovered_ = enabled_ && pointInRect(e.motion.x, e.motion.y, rect_);
  } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
    if (enabled_ && pointInRect(e.button.x, e.button.y, rect_)) pressed_ = true;
  } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
    if (pressed_ && enabled_ && pointInRect(e.button.x, e.button.y, rect_)) clicked_ = true;
    pressed_ = false;
  }
}

bool Button::consumedClick() {
  bool c = clicked_;
  clicked_ = false;
  return c;
}

void Button::render(SDL_Renderer* r) const {
  SDL_Color bg = theme_.button;
  if (!enabled_)
    bg = theme_.disabled;
  else if (pressed_)
    bg = theme_.buttonActive;
  else if (hovered_)
    bg = theme_.buttonHover;
  fillRect(r, rect_, bg);
  SDL_Color border = enabled_ ? theme_.border : theme_.disabled;
  drawRect(r, rect_, border);
  SDL_Color fg = enabled_ ? theme_.text : theme_.textDim;
  drawTextCentered(r, *font_, label_, rect_, fg);
}

// ---------------------------------------------------------------------------
// TextInput
// ---------------------------------------------------------------------------
bool TextInput::handleEvent(const SDL_Event& e) {
  if (!focused_) return false;  // 焦点由 AppWindow 统一管理
  if (e.type == SDL_TEXTINPUT) {
    text_ += e.text.text;
    return false;
  }
  if (e.type == SDL_KEYDOWN) {
    switch (e.key.keysym.sym) {
      case SDLK_BACKSPACE:
        if (!text_.empty()) {
          // 删除最后一个 UTF-8 字符
          int i = static_cast<int>(text_.size()) - 1;
          while (i >= 0 && (static_cast<unsigned char>(text_[i]) & 0xC0) == 0x80) --i;
          if (i >= 0) text_.erase(i);
        }
        break;
      case SDLK_RETURN:
      case SDLK_KP_ENTER:
        return true;
      case SDLK_ESCAPE:
        focused_ = false;
        break;
      default:
        break;
    }
  }
  return false;
}

void TextInput::render(SDL_Renderer* r) const {
  fillRect(r, rect_, theme_.inputBg);
  SDL_Color border = focused_ ? theme_.accent : theme_.border;
  drawRect(r, rect_, border);
  if (!text_.empty() && font_) {
    int pad = 8;
    int ty = rect_.y + (rect_.h - font_->lineHeight()) / 2;
    drawTextLeft(r, *font_, text_, rect_.x + pad, ty, theme_.text);
  }
  if (focused_) {
    // 简单光标：文本末尾一条竖线
    int x = rect_.x + 8;
    if (font_ && !text_.empty()) x += textWidth(*font_, text_) + 2;
    int cy = rect_.y + (rect_.h - font_->lineHeight()) / 2;
    fillRect(r, x, cy + 2, 1, font_->lineHeight() - 4, theme_.accent);
  }
}

}  // namespace gui
