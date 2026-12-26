// client/gui/app_window.cpp
#include "client/gui/app_window.h"

#include <SDL.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "common/video_layout.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#ifdef PLATFORM_WINDOWS
#include <io.h>
#define access _access
#else
#include <unistd.h>
#endif

namespace gui {

namespace {
bool fileExists(const std::string& p) { return ::access(p.c_str(), F_OK) == 0; }

// 校验字体文件是否真的包含中文字形：某些系统会提供同名但 CJK 字形缺失（全部映射到
// .notdef 方块）的字体文件。做法：渲染一个常用汉字与一个未分配码位（必然落到 .notdef），
// 若两者位图完全一致则判定该字体无 CJK 字形。
bool fontCoversCJK(const std::string& path) {
  FT_Library ft;
  if (FT_Init_FreeType(&ft) != 0) return false;
  FT_Face face;
  if (FT_New_Face(ft, path.c_str(), 0, &face) != 0) {
    FT_Done_FreeType(ft);
    return false;
  }
  if (FT_Set_Pixel_Sizes(face, 0, 16) != 0) {
    FT_Done_Face(face);
    FT_Done_FreeType(ft);
    return false;
  }
  auto bitmapOf = [&](uint32_t cp, std::vector<uint8_t>* out) {
    out->clear();
    const FT_UInt gidx = FT_Get_Char_Index(face, cp);
    if (gidx == 0 || FT_Load_Glyph(face, gidx, FT_LOAD_RENDER) != 0) return false;
    const FT_Bitmap& b = face->glyph->bitmap;
    if (b.pixel_mode != FT_PIXEL_MODE_GRAY || b.width == 0 || b.rows == 0) return false;
    out->reserve(static_cast<size_t>(b.width) * b.rows);
    for (int row = 0; row < b.rows; ++row) {
      const unsigned char* src = b.buffer + static_cast<size_t>(row) * b.pitch;
      out->insert(out->end(), src, src + b.width);
    }
    return true;
  };
  bool ok = false;
  std::vector<uint8_t> cjkBmp, notdefBmp;
  // U+4E2D(中) 为常用汉字；U+10FF 未分配，必映射 .notdef
  if (bitmapOf(0x4E2D, &cjkBmp) && bitmapOf(0x10FF, &notdefBmp))
    ok = !cjkBmp.empty() && cjkBmp != notdefBmp;
  FT_Done_Face(face);
  FT_Done_FreeType(ft);
  return ok;
}

std::string pickFontPath() {
  // 显式指定（--font / MEETING_FONT）不做校验，尊重用户选择。
  if (const char* env = std::getenv("MEETING_FONT"))
    if (*env && fileExists(env)) return env;
  static const char* const kCandidates[] = {
      "/System/Library/Fonts/PingFang.ttc",
      "/Library/Fonts/Arial Unicode.ttf",
      "/System/Library/Fonts/STHeiti Medium.ttc",
      "/System/Library/Fonts/STHeiti Light.ttc",
      "/System/Library/Fonts/Hiragino Sans GB.ttc",
      "/System/Library/Fonts/Supplemental/Songti.ttc",
      "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
      "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
      "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
      "C:/Windows/Fonts/msyh.ttc",
      "C:/Windows/Fonts/simhei.ttf",
  };
  for (auto c : kCandidates)
    if (fileExists(c) && fontCoversCJK(c)) return c;
  // 兜底：找不到含 CJK 的字体时退回第一个存在的字体（Latin 仍可显示，中文缺失时
  // 界面会提示 no CJK font）。
  for (auto c : kCandidates)
    if (fileExists(c)) return c;
  return std::string();
}
}  // namespace

AppWindow::~AppWindow() {
  media_.stop();
  for (auto& kv : videoTex_)
    if (kv.second) SDL_DestroyTexture(kv.second);
  videoTex_.clear();
  if (renderer_) SDL_DestroyRenderer(renderer_);
  if (window_) SDL_DestroyWindow(window_);
}

bool AppWindow::init(const std::string& title, int w, int h) {
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return false;
  }
  window_ = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                             SDL_WINDOW_SHOWN);
  if (!window_) {
    std::fprintf(stderr, "CreateWindow failed: %s\n", SDL_GetError());
    return false;
  }
  renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!renderer_) renderer_ = SDL_CreateRenderer(window_, -1, 0);
  if (!renderer_) {
    std::fprintf(stderr, "CreateRenderer failed: %s\n", SDL_GetError());
    return false;
  }

  // 字体（FreeType + 系统中文字体）
  std::string fp = pickFontPath();
  fontOk_ = false;
  if (!fp.empty()) {
    fontOk_ = fontBig_.load(fp, 22, renderer_) && font_.load(fp, 16, renderer_) &&
              fontSmall_.load(fp, 13, renderer_);
    std::printf("[client] font = %s\n", fp.c_str());
  }
  if (!fontOk_) std::fprintf(stderr, "[client] no CJK font found; text may be missing\n");

  mtext::Font* fb = fontOk_ ? &fontBig_ : nullptr;
  mtext::Font* fm = fontOk_ ? &font_ : nullptr;
  mtext::Font* fs = fontOk_ ? &fontSmall_ : nullptr;

  // ---- 布局 ----
  const int W = w, H = h;
  const int TOP = 46, LEFTW = 340, PAD = 16;
  // 左面板
  inputRoom_.setRect({PAD, H - 158, 208, 30});
  btnCreate_.setup("创建", {PAD + 212, H - 158, 92, 30}, fm, theme_);
  btnRefresh_.setup("刷新列表", {PAD, H - 118, 150, 30}, fm, theme_);
  btnJoin_.setup("加入选中", {PAD + 154, H - 118, 154, 30}, fm, theme_);
  btnLeave_.setup("离开房间", {PAD, H - 78, LEFTW - 2 * PAD, 32}, fm, theme_);
  // 右区底部
  const int RX = LEFTW + PAD;
  inputChat_.setRect({RX, H - 64, 460, 32});
  btnSend_.setup("发送", {RX + 464, H - 64, 76, 32}, fm, theme_);
  btnMute_.setup("静音", {RX + 556, TOP + 10, 130, 34}, fm, theme_);
  btnCam_.setup("开摄像头", {RX + 556, TOP + 50, 130, 34}, fm, theme_);

  inputRoom_.setup(fm, theme_);
  inputChat_.setup(fm, theme_);
  btnMute_.setEnabled(false);
  btnCam_.setEnabled(false);
  btnJoin_.setEnabled(false);
  btnLeave_.setEnabled(false);

  // 生成本端媒体 SSRC（非零随机）。
  std::mt19937 rng(std::random_device{}());
  auto rnd32 = [&] {
    uint32_t v = 0;
    do {
      v = rng();
    } while (v == 0);
    return v;
  };
  audioSsrc_ = rnd32();
  videoSsrc_ = rnd32();
  return true;
}

// ---------------------------------------------------------------------------
// 信令
// ---------------------------------------------------------------------------
void AppWindow::connectToServer() {
  client_.onStatus([this](const std::string& s) {
    mproto::json j;
    j["type"] = "__status";
    j["text"] = s;
    std::lock_guard<std::mutex> lk(sigMu_);
    sigQueue_.push_back(std::move(j));
  });
  client_.onMessage([this](const mproto::json& m) {
    std::lock_guard<std::mutex> lk(sigMu_);
    sigQueue_.push_back(m);
  });
  // Phase 5 体验：断线自动重连（信令层自动重入房间；媒体由 syncMedia() 自动恢复）。
  client_.enableAutoReconnect(true);
  statusText_ = "连接中 " + host_ + ":" + std::to_string(port_) + " ...";
  const bool ok = client_.connect(host_, port_, userId_, name_, audioSsrc_, videoSsrc_);
  connected_ = ok;
  statusText_ = ok ? ("已连接 " + host_ + ":" + std::to_string(port_))
                   : ("连接失败（将自动重试） " + host_ + ":" + std::to_string(port_));
  if (ok) {
    startMediaNow();  // 启动媒体（上行到 SFU 分配的上行端口）
    client_.sendListRooms();
  }
}

void AppWindow::startMediaNow() {
  std::string mediaIp;
  int uplinkPort = 0;
  if (!client_.helloInfo(mediaIp, uplinkPort) || uplinkPort <= 0) {
    std::printf("[client] 未获得媒体上行端口，暂不启动媒体\n");
    return;
  }
  // Phase 5 体验：设备热插拔事件 → 系统聊天消息
  media_.setDeviceCallback([this](const std::string& info) {
    mproto::json j;
    j["type"] = "__device";
    j["text"] = info;
    std::lock_guard<std::mutex> lk(sigMu_);
    sigQueue_.push_back(std::move(j));
  });
  if (media_.start(mediaIp, uplinkPort, audioSsrc_, videoSsrc_)) {
    mediaUp_ = true;
    // 默认 videoMode="off"（语音优先）；若用户此前已开启摄像头，重连重启媒体后恢复
    if (!camOff_) media_.setCamOn(true);
  }
}

void AppWindow::syncMedia() {
  const long long now = SDL_GetTicks();
  const bool conn = client_.connected();
  if (connected_ != conn) {
    connected_ = conn;  // 后台重连成功/再次断线时同步 UI 状态
    if (conn) {
      statusText_ = "已连接 " + host_ + ":" + std::to_string(port_);
      client_.sendListRooms();  // 重连后刷新房间列表
    }
  }
  if (conn) {
    if (disconnectedSinceMs_ >= 0) {  // 断线→重连：上行端口可能已变，重启媒体
      disconnectedSinceMs_ = -1;
      if (mediaUp_ && media_.active()) media_.stop();
      mediaUp_ = false;
    }
    if (!mediaUp_ && !media_.active()) startMediaNow();
  } else {
    if (disconnectedSinceMs_ < 0) {
      disconnectedSinceMs_ = now;
    } else if (mediaUp_ && now - disconnectedSinceMs_ > 1500) {
      // 断线较久（重连未立即恢复）：先停媒体，重连成功后再恢复
      media_.stop();
      mediaUp_ = false;
    }
  }
}

void AppWindow::drainSignaling() {
  std::deque<mproto::json> local;
  {
    std::lock_guard<std::mutex> lk(sigMu_);
    local.swap(sigQueue_);
  }
  for (auto& m : local) handleSignaling(m);
}

mproto::Participant* AppWindow::findMemberPtr(const std::string& uid) {
  for (auto& m : members_)
    if (m.userId == uid) return &m;
  return nullptr;
}

void AppWindow::handleSignaling(const mproto::json& j) {
  const std::string t = mproto::msgType(j);
  if (t == "__status") {
    statusText_ = j.value("text", std::string());
    return;
  }
  if (t == "__device") {
    // Phase 5 体验：设备热插拔事件（麦克风/相机断开或恢复）
    ChatMsg m;
    m.isSystem = true;
    m.sender = "系统";
    m.text = j.value("text", std::string());
    chat_.push_back(std::move(m));
    return;
  }
  if (t == mproto::type::kRoomList) {
    rooms_.clear();
    if (j.contains("rooms"))
      for (auto& r : j["rooms"]) rooms_.push_back(mproto::RoomInfo::from_json(r));
    if (selectedRoom_ >= static_cast<int>(rooms_.size()))
      selectedRoom_ = rooms_.empty() ? -1 : 0;
    btnJoin_.setEnabled(connected_ && !rooms_.empty());
  } else if (t == mproto::type::kCreateRoomAck) {
    if (j.value("ok", false)) {
      const std::string id = j.value("roomId", std::string());
      client_.sendListRooms();
      client_.sendJoin(id);
    } else {
      statusText_ = "创建失败: " + j.value("msg", std::string());
    }
  } else if (t == mproto::type::kJoined) {
    if (j.value("ok", false)) {
      inRoom_ = true;
      roomId_ = j.value("roomId", std::string());
      roomName_ = "会议室 " + roomId_;
      for (auto& r : rooms_)
        if (r.roomId == roomId_) {
          roomName_ = r.name;
          break;
        }
      members_.clear();
      if (j.contains("participants"))
        for (auto& p : j["participants"]) members_.push_back(mproto::Participant::from_json(p));
      // 登记远端媒体源（按 SSRC 去复用下行流）。
      for (auto& m : members_)
        if (m.userId != userId_ && m.audioSsrc != 0) media_.setSource(m.userId, m.audioSsrc, m.videoSsrc);
      chat_.clear();
      muted_ = false;
      // 语音优先：入会不再强制开相机；把当前（默认关）的摄像头状态同步给房间
      client_.sendSetCam(camOff_);
      speakerLv_.clear();  // 新房间/重连重入：重置活跃说话人状态
      media_.setMuted(false);
      btnMute_.setEnabled(true);
      btnCam_.setEnabled(true);
      btnLeave_.setEnabled(true);
      ChatMsg m;
      m.isSystem = true;
      m.sender = "系统";
      m.text = "你已加入 " + roomName_;
      chat_.push_back(m);
    } else {
      statusText_ = "加入失败: " + j.value("msg", std::string());
    }
  } else if (t == mproto::type::kPartJoined) {
    if (j.value("roomId", std::string()) != roomId_) return;
    auto p = mproto::Participant::from_json(j["participant"]);
    if (!findMemberPtr(p.userId)) members_.push_back(p);
    if (p.userId != userId_ && p.audioSsrc != 0) media_.setSource(p.userId, p.audioSsrc, p.videoSsrc);
    ChatMsg m;
    m.isSystem = true;
    m.sender = "系统";
    m.text = p.displayName + " 加入了会议";
    chat_.push_back(m);
  } else if (t == mproto::type::kPartLeft) {
    if (j.value("roomId", std::string()) != roomId_) return;
    const std::string uid = j.value("userId", std::string());
    auto* it = findMemberPtr(uid);
    const std::string nm = it ? it->displayName : uid;
    for (auto i = 0u; i < members_.size(); ++i)
      if (members_[i].userId == uid) {
        members_.erase(members_.begin() + i);
        break;
      }
    if (uid != userId_) {
      media_.removeSource(uid);
      speakerLv_.erase(uid);
      auto vt = videoTex_.find(uid);
      if (vt != videoTex_.end()) {
        SDL_DestroyTexture(vt->second);
        videoTex_.erase(vt);
      }
    }
    ChatMsg m;
    m.isSystem = true;
    m.sender = "系统";
    m.text = nm + " 离开了会议";
    chat_.push_back(m);
  } else if (t == mproto::type::kChat) {
    if (j.value("roomId", std::string()) != roomId_) return;
    ChatMsg m;
    m.sender = j.value("displayName", j.value("userId", std::string()));
    m.text = j.value("text", std::string());
    m.isSelf = j.value("userId", std::string()) == userId_;
    chat_.push_back(std::move(m));
  } else if (t == mproto::type::kState) {
    if (j.value("roomId", std::string()) != roomId_) return;
    auto* it = findMemberPtr(j.value("userId", std::string()));
    if (it) {
      it->muted = j.value("muted", false);
      it->camOff = j.value("off", false);
    }
  } else if (t == mproto::type::kSpeakerLevel) {
    // Phase 5 体验：某成员音频电平 → 活跃说话人标识
    const std::string uid = j.value("userId", std::string());
    if (uid.empty() || uid == userId_) return;
    speakerLv_[uid] = {j.value("level", 0), static_cast<long long>(SDL_GetTicks())};
  } else if (t == mproto::type::kLeft) {
    inRoom_ = false;
    roomId_.clear();
    roomName_.clear();
    speakerLv_.clear();
    for (auto& m : members_)
      if (m.userId != userId_) media_.removeSource(m.userId);
    members_.clear();
    chat_.clear();
    btnMute_.setEnabled(false);
    btnCam_.setEnabled(false);
    btnLeave_.setEnabled(false);
    statusText_ = "已离开房间";
  } else if (t == mproto::type::kError) {
    statusText_ = "错误: " + j.value("message", std::string());
  }
}

// ---------------------------------------------------------------------------
// 事件 / 动作
// ---------------------------------------------------------------------------
void AppWindow::onEvent(SDL_Event& e) {
  Button* buttons[] = {&btnRefresh_, &btnCreate_, &btnJoin_, &btnLeave_, &btnMute_, &btnCam_,
                       &btnSend_};
  for (auto* b : buttons)
    if (b) b->handleEvent(e);

  if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
    if (pointInRect(e.button.x, e.button.y, inputChat_.rect())) {
      activeInput_ = &inputChat_;
      inputChat_.setFocused(true);
      inputRoom_.setFocused(false);
    } else if (pointInRect(e.button.x, e.button.y, inputRoom_.rect())) {
      activeInput_ = &inputRoom_;
      inputRoom_.setFocused(true);
      inputChat_.setFocused(false);
    } else {
      activeInput_ = nullptr;
      inputChat_.setFocused(false);
      inputRoom_.setFocused(false);
    }
    // 点击房间列表选中
    if (e.button.x < 340) {
      const int listY = 88, rowH = 38;
      int idx = (e.button.y - listY) / rowH;
      if (e.button.y >= listY && idx >= 0 && idx < static_cast<int>(rooms_.size()))
        selectedRoom_ = idx;
    }
  }

  // Phase 5 体验：F 键切换 聚焦/网格 布局（输入框聚焦时不拦截按键）
  if (e.type == SDL_KEYDOWN && !activeInput_ && inRoom_ &&
      e.key.keysym.sym == SDLK_f) {
    focusMode_ = !focusMode_;
    ChatMsg m;
    m.isSystem = true;
    m.sender = "系统";
    m.text = focusMode_ ? "布局切换：聚焦（活跃说话人大窗）" : "布局切换：网格";
    chat_.push_back(std::move(m));
  }

  if (activeInput_ && (e.type == SDL_TEXTINPUT || e.type == SDL_KEYDOWN)) {
    const bool enter = activeInput_->handleEvent(e);
    if (enter) {
      if (activeInput_ == &inputChat_)
        submitChat();
      else
        createRoom();
    }
  }
  if (e.type == SDL_MOUSEWHEEL) {
    chatScroll_ += e.wheel.y;
    if (chatScroll_ < 0) chatScroll_ = 0;
  }
}

void AppWindow::applyButtonActions() {
  if (btnRefresh_.consumedClick() && connected_) client_.sendListRooms();
  if (btnCreate_.consumedClick()) createRoom();
  if (btnJoin_.consumedClick()) {
    if (connected_ && selectedRoom_ >= 0 && selectedRoom_ < static_cast<int>(rooms_.size()))
      client_.sendJoin(rooms_[selectedRoom_].roomId);
  }
  if (btnLeave_.consumedClick() && inRoom_) client_.sendLeave(roomId_);
  if (btnMute_.consumedClick() && inRoom_) {
    muted_ = !muted_;
    client_.sendSetMuted(muted_);
    media_.setMuted(muted_);
    btnMute_.setLabel(muted_ ? "取消静音" : "静音");
  }
  if (btnCam_.consumedClick() && inRoom_) {
    camOff_ = !camOff_;
    client_.sendSetCam(camOff_);
    if (mediaUp_) media_.setCamOn(!camOff_);  // 实际开关本地相机（无相机时仅提示）
    btnCam_.setLabel(camOff_ ? "开摄像头" : "关摄像头");
  }
  if (btnSend_.consumedClick()) submitChat();
}

void AppWindow::submitChat() {
  if (!inRoom_) return;
  const std::string t = inputChat_.text();
  if (t.empty()) return;
  client_.sendChat(roomId_, t);
  inputChat_.clear();
}
void AppWindow::createRoom() {
  if (!connected_) return;
  std::string name = inputRoom_.text();
  if (name.empty()) name = name_ + "的房间";
  client_.sendCreateRoom(name, 9);
  inputRoom_.clear();
  activeInput_ = nullptr;
  inputRoom_.setFocused(false);
}

// ---------------------------------------------------------------------------
// 渲染
// ---------------------------------------------------------------------------
void AppWindow::render() {
  SDL_SetRenderDrawColor(renderer_, theme_.bg.r, theme_.bg.g, theme_.bg.b, theme_.bg.a);
  SDL_RenderClear(renderer_);
  renderTopBar();
  renderLeftPanel();
  renderRightArea();
  // 控件（绘制在最上层）
  inputRoom_.render(renderer_);
  btnCreate_.render(renderer_);
  btnRefresh_.render(renderer_);
  btnJoin_.render(renderer_);
  btnLeave_.render(renderer_);
  if (inRoom_) {
    inputChat_.render(renderer_);
    btnSend_.render(renderer_);
    btnMute_.render(renderer_);
    btnCam_.render(renderer_);
  }
  SDL_RenderPresent(renderer_);
}

void AppWindow::renderTopBar() {
  fillRect(renderer_, 0, 0, 1180, 46, theme_.panel);
  fillRect(renderer_, 0, 46, 1180, 1, theme_.border);
  if (!fontOk_) return;
  drawTextLeft(renderer_, fontBig_, "meeting-online", 16, 12, theme_.text);
  // 状态
  std::string st = (connected_ ? "● " : "○ ") + statusText_;
  drawTextLeft(renderer_, fontSmall_, st, 210, 16,
               connected_ ? theme_.ok : theme_.danger);
  // 用户
  std::string u = "用户: " + name_;
  int uw = textWidth(fontSmall_, u);
  drawTextLeft(renderer_, fontSmall_, u, 1180 - uw - 16, 16, theme_.textDim);
}

void AppWindow::renderLeftPanel() {
  fillRect(renderer_, 0, 46, 340, 720 - 46, theme_.panel);
  fillRect(renderer_, 340, 46, 1, 720 - 46, theme_.border);
  if (!fontOk_) return;
  drawTextLeft(renderer_, fontBig_, "会议室", 16, 56, theme_.text);
  drawTextLeft(renderer_, fontSmall_,
               connected_ ? "在线" : "离线", 340 - textWidth(fontSmall_, "在线") - 16, 60,
               connected_ ? theme_.ok : theme_.danger);

  const int listY = 88, rowH = 38, rowW = 340 - 32;
  for (size_t i = 0; i < rooms_.size() && i < 10; ++i) {
    const int y = listY + static_cast<int>(i) * rowH;
    SDL_Rect rc{16, y, rowW, rowH - 4};
    if (static_cast<int>(i) == selectedRoom_) {
      fillRect(renderer_, rc, theme_.buttonHover);
      drawRect(renderer_, rc, theme_.accent);
    } else {
      fillRect(renderer_, rc, i % 2 ? theme_.panelAlt : theme_.panel);
    }
    const auto& r = rooms_[i];
    std::string line = r.name + "   " + std::to_string(r.count) + "/" +
                       std::to_string(r.maxUsers);
    drawTextLeft(renderer_, font_, line, 24, y + 8, theme_.text);
  }
  if (rooms_.empty())
    drawTextLeft(renderer_, fontSmall_, "（暂无房间，点“创建”新建）", 24, listY + 8,
                 theme_.textDim);
}

void AppWindow::renderRightArea() {
  const int RX = 356, RW = 1180 - 356 - 16;
  if (!inRoom_) {
    if (fontOk_) {
      std::string s = connected_ ? "选择或创建一个会议室加入" : "正在等待连接服务器...";
      int w = textWidth(fontBig_, s);
      drawTextLeft(renderer_, fontBig_, s, 340 + (840 - w) / 2, 360, theme_.textDim);
    }
    return;
  }
  if (!fontOk_) return;
  // 房间头
  std::string head = "房间: " + roomName_;
  drawTextLeft(renderer_, fontBig_, head, RX, 52, theme_.text);
  std::string cnt = "成员: " + std::to_string(members_.size());
  drawTextLeft(renderer_, fontSmall_, cnt, 1180 - 16 - textWidth(fontSmall_, cnt), 56,
               theme_.textDim);
  // 成员 chips
  int cx = RX;
  const int cy = 88;
  for (auto& m : members_) {
    if (cx > 1120) break;
    std::string lbl = m.displayName;
    if (m.userId == userId_) lbl += "(我)";
    if (m.muted) lbl += "[静]";
    if (m.camOff) lbl += "[视关]";
    int w = textWidth(fontSmall_, lbl) + 18;
    SDL_Rect rc{cx, cy, w, 26};
    fillRect(renderer_, rc, theme_.button);
    drawRect(renderer_, rc, theme_.border);
    drawTextLeft(renderer_, fontSmall_, lbl, cx + 9, cy + 5,
                 m.muted ? theme_.textDim : theme_.text);
    cx += w + 8;
  }
  // 视频网格（Phase 1 占位；Phase 3 替换为真实视频纹理）
  renderVideoGrid(RX, 124, RW, 312);
  // 聊天
  renderChat(RX, 444, 540, 720 - 444 - 70);
}

SDL_Texture* AppWindow::videoTextureFor(const std::string& userId, int w, int h) {
  auto it = videoTex_.find(userId);
  if (it != videoTex_.end() && it->second) {
    Uint32 tfmt = 0;
    int tw = 0, th = 0;
    SDL_QueryTexture(it->second, &tfmt, nullptr, &tw, &th);
    if (tw == w && th == h) return it->second;
    SDL_DestroyTexture(it->second);
    videoTex_.erase(it);
  }
  SDL_Texture* tex =
      SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, w, h);
  videoTex_[userId] = tex;
  return tex;
}

SDL_Rect AppWindow::fitRect(const SDL_Rect& tile, int srcW, int srcH) {
  if (srcW <= 0 || srcH <= 0) return tile;
  const double s = std::min(static_cast<double>(tile.w) / srcW,
                            static_cast<double>(tile.h) / srcH);
  const int dw = static_cast<int>(srcW * s), dh = static_cast<int>(srcH * s);
  const int dx = tile.x + (tile.w - dw) / 2, dy = tile.y + (tile.h - dh) / 2;
  return SDL_Rect{dx, dy, dw, dh};
}

std::string AppWindow::computeActiveSpeaker(long long nowMs) const {
  std::string best;
  int bestLv = 150;  // 阈值：低于此视为未说话（与 av_cli 一致）
  for (auto& kv : speakerLv_) {
    if (nowMs - kv.second.second > 1000) continue;  // 只算最近 1 秒
    if (kv.second.first > bestLv) {
      bestLv = kv.second.first;
      best = kv.first;
    }
  }
  return best;
}

void AppWindow::renderVideoGrid(int areaX, int areaY, int areaW, int areaH) {
  const int n = static_cast<int>(std::min<size_t>(members_.size(), 9));
  if (n <= 0) {
    if (fontOk_)
      drawTextLeft(renderer_, fontSmall_, "（等待其他成员加入）", areaX + 12, areaY + 12,
                   theme_.textDim);
    return;
  }
  // Phase 5 体验：聚焦模式 → 活跃说话人大窗；否则网格
  const std::string active = focusMode_ ? computeActiveSpeaker(SDL_GetTicks()) : std::string();
  int focusIdx = -1;
  if (!active.empty()) {
    for (int i = 0; i < n; ++i)
      if (members_[i].userId == active) {
        focusIdx = i;
        break;
      }
  }
  const auto rects = mlayout::computeVideoLayout(n, focusIdx, areaW, areaH);
  for (int i = 0; i < n; ++i) {
    const SDL_Rect rc{areaX + rects[i].x, areaY + rects[i].y, rects[i].w, rects[i].h};
    fillRect(renderer_, rc, theme_.videoTile);
    const auto& m = members_[i];
    bool hasVideo = false;
    if (!m.camOff) {
      const uint8_t *yp, *up, *vp;
      int ypitch, upitch, vpitch, vw, vh;
      if (media_.latestVideo(m.userId, yp, up, vp, ypitch, upitch, vpitch, vw, vh) && vw > 0) {
        SDL_Texture* tex = videoTextureFor(m.userId, vw, vh);
        if (tex &&
            SDL_UpdateYUVTexture(tex, nullptr, yp, ypitch, up, upitch, vp, vpitch) == 0) {
          const SDL_Rect dst = fitRect(rc, vw, vh);
          SDL_RenderCopy(renderer_, tex, nullptr, &dst);
          hasVideo = true;
        }
      }
    }
    const bool isSpeaker = !active.empty() && m.userId == active;
    drawRect(renderer_, rc, isSpeaker ? theme_.accent : theme_.border);
    if (!fontOk_) continue;
    // 名字标签（左下，半透明底）；活跃说话人加 ● 标记
    std::string nm = (isSpeaker ? "● " : "") + m.displayName + (m.userId == userId_ ? " (我)" : "");
    if (m.muted) nm += " [静]";
    const int nw = textWidth(fontSmall_, nm) + 12;
    const SDL_Rect nameBg{rc.x + 6, rc.y + rc.h - 24, nw, 20};
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 140);
    SDL_RenderFillRect(renderer_, &nameBg);
    drawTextLeft(renderer_, fontSmall_, nm, nameBg.x + 6, nameBg.y + 3,
                 hasVideo ? theme_.text : theme_.textDim);
    if (!hasVideo) {
      const std::string st = m.camOff ? "摄像头已关闭" : "等待视频信号...";
      const int sw = textWidth(fontSmall_, st);
      drawTextLeft(renderer_, fontSmall_, st, rc.x + (rc.w - sw) / 2, rc.y + rc.h / 2 - 8,
                   theme_.textDim);
    }
  }
  // 布局提示（网格区右下角）
  if (fontOk_) {
    std::string hint = focusMode_ ? "聚焦模式（按 F 切网格）" : "网格布局（按 F 切聚焦）";
    const int hw = textWidth(fontSmall_, hint) + 14;
    const SDL_Rect hb{areaX + areaW - hw - 4, areaY + areaH - 26, hw, 22};
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 140);
    SDL_RenderFillRect(renderer_, &hb);
    drawTextLeft(renderer_, fontSmall_, hint, hb.x + 7, hb.y + 4, theme_.textDim);
  }
}

void AppWindow::renderChat(int x, int y, int w, int h) {
  // 背景
  SDL_Rect box{x, y, w, h};
  fillRect(renderer_, box, theme_.panelAlt);
  drawRect(renderer_, box, theme_.border);
  if (!fontOk_) return;
  // 消息：显示底部最靠近的 visible 条；chatScroll_ 向上翻阅更早的消息。
  const int lineH = 20;
  const int visible = std::max(1, h / lineH);
  const int total = static_cast<int>(chat_.size());
  int endIdx = total - 1 - std::max(0, chatScroll_);
  int start = std::max(0, endIdx - visible + 1);
  int yy = y + 8 + (visible - std::min(visible, endIdx - start + 1)) * lineH;
  for (int i = start; i <= endIdx && i < total; ++i) {
    const auto& m = chat_[i];
    std::string line =
        m.isSystem ? ("· " + m.text) : ((m.isSelf ? std::string("[我] ") : m.sender + ": ") + m.text);
    while (textWidth(fontSmall_, line) > w - 20 && line.size() > 1) line.pop_back();
    SDL_Color c = m.isSystem ? theme_.textDim
                             : (m.isSelf ? SDL_Color{120, 190, 255, 255} : theme_.text);
    drawTextLeft(renderer_, fontSmall_, line, x + 10, yy, c);
    yy += lineH;
  }
}

// ---------------------------------------------------------------------------
// 主循环
// ---------------------------------------------------------------------------
int AppWindow::run() {
  connectToServer();
  bool running = true;
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT)
        running = false;
      else
        onEvent(e);
    }
    syncMedia();  // Phase 5 体验：断线重连后自动恢复媒体（须在 drainSignaling 前，
    // 让重入房间的 setSource 落在重启后的媒体管道上）
    drainSignaling();
    // Phase 5 体验：每 ~200ms 上送一次本端音频电平（活跃说话人标识）
    if (inRoom_ && client_.connected() && SDL_GetTicks() % 200 < 20)
      client_.sendSpeakerLevel(media_.audioLevel());
    applyButtonActions();
    render();
    SDL_Delay(16);  // ~60 FPS
  }
  client_.disconnect();
  return 0;
}

}  // namespace gui
