#pragma once
// 한 장씩 그린 그림을 소리 없는 mp4(H.264)로 적는다. 윈도우에 든 Media Foundation 이 하고, 적는 일은 제 스레드에서 돈다
//   적는 동안은 <이름>.part<아무 수>.mp4 이고 다 되면 이름을 바꾼다. 끝내지 못한 것은 남지 않는다. 남의 파일은 건드리지 않는다
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mc {

class VideoFile {
public:
    struct Shape { int width, height, fps, bitrate; };  // 너비와 높이는 짝수 · bitrate: 초당 메가비트
    enum Stage { Writing, Saved, Failed };
    using Picture = std::vector<std::uint8_t>;          // RGBA. 맨 아래 줄부터 (gpu::Device::read 가 주는 대로)

    VideoFile(std::filesystem::path file, Shape shape);
    ~VideoFile();
    VideoFile(const VideoFile&) = delete;
    bool room();                 // 한 장 더 받을 수 있다. 아니면 적는 쪽이 밀려 있다
    bool add(Picture rgba);      // 거짓이면 받지 않았다
    void finish();               // 더 넣을 것이 없다. Saved 나 Failed 가 될 때까지 기다리지 않는다
    void drop();                 // 그만둔다. 파일을 남기지 않는다
    Stage stage();
    int written();               // 적은 장
    long error();                // Failed 의 까닭 (HRESULT)

private:
    static constexpr std::size_t kWaiting = 4;
    const std::filesystem::path file, part;
    const Shape shape;
    std::mutex lock;
    std::condition_variable more;
    std::deque<Picture> queue;
    bool closed = false, dropped = false;
    Stage now = Writing;
    int count = 0;
    long why = 0;
    std::thread worker;  // 맨 뒤: 나머지가 다 만들어진 다음에 돈다

    void run();
    long write();        // HRESULT
};

}  // namespace mc
