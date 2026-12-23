// client/gui/app_window.h
// 会议客户端主窗口：SDL 窗口 + 房间面板 + 成员/视频占位 + 聊天 + 控制，
// 并通过线程安全队列把信令线程收到的消息转交主循环处理。
#pragma once

#include <SDL.h>

#include "client/gui/ui_widgets.h"
#include "client/media/media_client.h"
#include "client/signaling_client.h"
#include "common/protocol.h"
#include "common/text_font.h"

#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace gui {

struct ChatMsg {
  std::string sender;
  std::string text;
  bool isSelf = false;
  bool isSystem = false;
};

class AppWindow {
public:
  AppWindow() = default;
  ~AppWindow();

  bool init(const std::string& title, int w, int h);
  int run();

  void setServer(const std::string& host, int port) {
    host_ = host;
    port_ = port;
  }
  void setIdentity(const std::string& userId, const std::string& name) {
    userId_ = userId;
    name_ = name;
  }

private:
  void connectToServer();
  void drainSignaling();
  void handleSignaling(const mproto::json& msg);
  void onEvent(SDL_Event& e);
  void applyButtonActions();
  void submitChat();
  void createRoom();
  void joinSelected();
  void leaveRoom();

  void render();
  void renderTopBar();
  void renderLeftPanel();
  void renderRightArea();
  void renderVideoGrid(int areaX, int areaY, int areaW, int areaH);
  void renderChat(int x, int y, int w, int h);
  mproto::Participant* findMemberPtr(const std::string& uid);
  // 某成员视频 YUV 纹理（按需创建/重建）。
  SDL_Texture* videoTextureFor(const std::string& userId, int w, int h);
  // 等比缩放到 tile 内的目标矩形（letterbox）。
  static SDL_Rect fitRect(const SDL_Rect& tile, int srcW, int srcH);

  // 配置
  std::string host_;
  int port_ = 8000;
  std::string userId_, name_;

  // SDL / 字体
  SDL_Window* window_ = nullptr;
  SDL_Renderer* renderer_ = nullptr;
  mtext::Font fontBig_, font_, fontSmall_;
  bool fontOk_ = false;

  // 信令 + 媒体
  mclient::SignalingClient client_;
  mmedia::MediaClient media_;
  uint32_t audioSsrc_ = 0, videoSsrc_ = 0;
  bool connected_ = false;
  std::string statusText_ = "未连接";
  std::mutex sigMu_;
  std::deque<mproto::json> sigQueue_;

  // 房间 / 会议状态
  std::vector<mproto::RoomInfo> rooms_;
  int selectedRoom_ = -1;
  bool inRoom_ = false;
  std::string roomId_, roomName_;
  std::vector<mproto::Participant> members_;
  std::map<std::string, SDL_Texture*> videoTex_;  // userId -> 视频 YUV 纹理
  std::vector<ChatMsg> chat_;
  bool muted_ = false, camOff_ = false;
  int chatScroll_ = 0;

  // 控件
  Theme theme_;
  gui::Button btnRefresh_, btnCreate_, btnJoin_, btnLeave_, btnMute_, btnCam_, btnSend_;
  gui::TextInput inputRoom_, inputChat_;
  gui::TextInput* activeInput_ = nullptr;
};

}  // namespace gui
