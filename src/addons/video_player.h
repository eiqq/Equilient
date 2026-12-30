#pragma once
// 유튜브의 임베드 플레이어를 게임 창 위에 띄우거나, 창 없이 그림으로 그린다 (바닐라에는 없다). 윈도우에 든 WebView2 를 쓰고, 쓰지 않을 때는 아무것도 켜 두지 않는다.
// 브라우저를 다루는 호출은 수십 ms 를 기다리기도 해서 따로 둔 스레드가 한다. 여기의 함수들은 시키기만 하고 바로 돌아온다.
// 유튜브의 약관이 허락하는 길은 임베드 플레이어뿐이다. 페이지를 고치거나 광고를 막지 않고, 안 보일 때는 멈춘다
#include "../image.h"

#include <filesystem>
#include <memory>
#include <string>

namespace mc {

class VideoPlayer {
public:
    // window: 게임 창(HWND). loader: WebView2Loader.dll. folder: 브라우저가 쓸 폴더. picture: 0 이 아니면 창에 띄우지 않고 이 높이의 16:9 그림으로 그린다
    VideoPlayer(void* window, std::filesystem::path loader, std::filesystem::path folder, int picture = 0);
    ~VideoPlayer();
    VideoPlayer(const VideoPlayer&) = delete;

    enum class State { Closed, Opening, Playing, Paused, Ended, Failed };
    void play(const std::string& id, int start, int volume, const std::string& captions = {});  // 유튜브의 영상 번호, 시작할 초, 0-100, 자막의 언어 (없으면 유저의 설정대로)
    void seek(double seconds);
    double time() const;                           // 지금 자리(초). 아직 모르면 -1
    void place(int x, int y, int w, int h, bool visible);  // 창 안의 픽셀. 안 보이면 멈춘다. 그림으로 그릴 때는 보이는지만 본다
    bool picture(Image& out);                      // 지난번 뒤로 새 장면이 왔으면 out 과 바꾸고 참
    void setVolume(int percent);                   // 재생하는 중에도. 같은 값이면 아무 일도 하지 않는다
    int heard() const;                             // 플레이어가 그렇게 했다고 답한 음량. 아직이면 -1
    void stop();
    State state() const;
    bool ready() const;
    int error() const;
    std::string takeLink();                        // 플레이어가 열려고 한 다른 페이지. 없으면 빈 글

private:
    struct Impl;
    std::shared_ptr<Impl> d;
};

}  // namespace mc
