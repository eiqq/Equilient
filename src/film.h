#pragma once
// 다시 보기를 한 장씩 그려 mp4 로 (애드온의 s:export). 주 순환이 한 바퀴에 한 장을 그리고, 그 장이 다 됐을 때만 시계(view_clock.h)가 간다
//   그래서 그리는 데 얼마가 걸려도 영상은 고르다. 무엇을 언제 찍을지는 애드온이 정한다 (FilmOrder::frame)
#include "addons/addon_api.h"
#include "gpu.h"
#include "video_file.h"

#include <memory>

namespace mc {

class Film {
public:
    static std::unique_ptr<Film> begin(gpu::Device& device, const std::shared_ptr<addons::FilmOrder>& order, const addons::Reel& reel);  // 못 하면 까닭을 order 에 적고 빈 것을 준다
    ~Film();

    const std::shared_ptr<addons::FilmOrder> order;
    gpu::TexturePtr color, depth;  // 여기에 그린다
    std::function<VideoFile::Sound(int frames)> ears;  // 다음 이만큼의 소리 (SoundEngine::render). order->sound 일 때만 부른다

    void hold(bool on);                          // 시계를 쥔다. 팩을 다시 읽는 동안에는 놓는다: 덮는 화면이 제 시간으로 움직여야 한다
    void next(const addons::Reel& reel);         // 한 바퀴의 처음: 앞 장을 적었으면 시계를 한 장만큼 올리고 다음 장의 시각을 정한다
    bool room();                                 // 적는 쪽이 한 장 더 받는다. 아니면 그릴 것도 없다
    void drawn(bool there, bool complete);       // 다 그렸다. there: 세계가 그 시각이다 · complete: 지형까지 다 있다
    void stop();                                 // 그만 찍는다. 다 찍지 못했으면 그만둔 것이다. 시계를 놓고 적는 일만 남는다
    bool shot() const { return last; }           // 마지막 장까지 찍었다
    bool developed();                            // 적는 일까지 끝났다
    const gpu::TexturePtr* peek();               // 창에 보여 줄 때가 됐으면 방금 그린 것. 그리는 시간을 뺏지 않게 가끔만

private:
    Film(gpu::Device& device, std::shared_ptr<addons::FilmOrder> order, double at);
    gpu::Device& device;
    gpu::TexturePtr picture;  // 창에 보이는 것 (위에서부터)
    VideoFile video;
    bool ready = true, last = false, held = false;
    double at, asked = 0, arrived = 0, peeked = 0;  // arrived: 세계가 이 장의 시각이 된 때. 0 이면 아직이다
    double begun = 0, choked = 0, waited = 0, fetched = 0;  // 로그에: 적는 쪽을 기다린 시간, 지형과 시각을 기다린 시간, 그림을 가져온 시간 (초)
};

}  // namespace mc
