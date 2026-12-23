// client/gui/ui_widgets.h
// 轻量自绘控件：主题色、绘图助手、按钮、文本输入框。
#pragma once

#include <SDL.h>

#include "common/text_font.h"

#include <string>

namespace gui {

struct Theme {
  SDL_Color bg{22, 24, 30, 255};
  SDL_Color panel{30, 33, 40, 255};
  SDL_Color panelAlt{38, 42, 50, 255};
  SDL_Color text{226, 229, 236, 255};
  SDL_Color textDim{148, 154, 166, 255};
  SDL_Color accent{64, 156, 255, 255};
  SDL_Color border{58, 63, 74, 255};
  SDL_Color inputBg{18, 20, 25, 255};
  SDL_Color button{50, 56, 68, 255};
  SDL_Color buttonHover{66, 74, 90, 255};
  SDL_Color buttonActive{40, 44, 54, 255};
  SDL_Color disabled{40, 43, 50, 255};
  SDL_Color chatSelf{28, 48, 78, 255};
  SDL_Color chatOther{38, 42, 52, 255};
  SDL_Color videoTile{24, 26, 32, 255};
  SDL_Color danger{214, 84, 84, 255};
  SDL_Color ok{84, 190, 120, 255};
};

bool pointInRect(int x, int y, const SDL_Rect& r);
void fillRect(SDL_Renderer* r, int x, int y, int w, int h, const SDL_Color& c);
void fillRect(SDL_Renderer* r, const SDL_Rect& rect, const SDL_Color& c);
void drawRect(SDL_Renderer* r, const SDL_Rect& rect, const SDL_Color& c);
int textWidth(const mtext::Font& f, const std::string& s);
// 居中绘制文本（给定容器矩形）。
void drawTextCentered(SDL_Renderer* r, const mtext::Font& f, const std::string& s,
                      const SDL_Rect& box, const SDL_Color& c);
// 左对齐绘制（x 为左边界，y 为顶）。
void drawTextLeft(SDL_Renderer* r, const mtext::Font& f, const std::string& s, int x, int y,
                  const SDL_Color& c);

class Button {
public:
  Button() = default;
  void setup(const std::string& label, SDL_Rect rect, mtext::Font* font, const Theme& th) {
    label_ = label;
    rect_ = rect;
    font_ = font;
    theme_ = th;
  }
  void setLabel(const std::string& s) { label_ = s; }
  const std::string& label() const { return label_; }
  const SDL_Rect& rect() const { return rect_; }
  void setRect(const SDL_Rect& r) { rect_ = r; }
  bool enabled() const { return enabled_; }
  void setEnabled(bool e) { enabled_ = e; }
  // 处理事件；调用方在处理后读取 consumedClick()。
  void handleEvent(const SDL_Event& e);
  bool consumedClick();
  void render(SDL_Renderer* r) const;

private:
  std::string label_;
  SDL_Rect rect_{0, 0, 0, 0};
  mtext::Font* font_ = nullptr;
  Theme theme_;
  bool enabled_ = true;
  bool hovered_ = false;
  bool pressed_ = false;
  bool clicked_ = false;
};

class TextInput {
public:
  TextInput() = default;
  void setup(mtext::Font* font, const Theme& th) {
    font_ = font;
    theme_ = th;
  }
  void setRect(const SDL_Rect& r) { rect_ = r; }
  const SDL_Rect& rect() const { return rect_; }
  const std::string& text() const { return text_; }
  void clear() { text_.clear(); }
  void setText(const std::string& s) { text_ = s; }
  bool focused() const { return focused_; }
  void setFocused(bool f) { focused_ = f; }
  // 处理事件；返回 true 表示按下 Enter（提交）。
  bool handleEvent(const SDL_Event& e);
  void render(SDL_Renderer* r) const;

private:
  mtext::Font* font_ = nullptr;
  Theme theme_;
  SDL_Rect rect_{0, 0, 0, 0};
  std::string text_;
  bool focused_ = false;
};

}  // namespace gui
