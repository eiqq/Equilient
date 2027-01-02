#pragma once
// 새 판을 확인하고 갈아 끼운다. GitHub 의 릴리스에 올린 exe 의 SHA-256 을 지금 exe 의 것과 견주므로, 버전을 올리지 않고 파일만 바꿔 올려도 알아챈다
#include "bytes.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace mc::update {

struct Release {
    std::string tag, url, sha256;
    std::int64_t size = 0, published = 0;  // published: 올린 때 (1970년부터 초)
};
std::optional<Release> parse(const std::string& answer, const std::string& asset);  // GitHub 의 답(JSON)에서 이 이름의 파일. 없으면 빈 것
std::int64_t builtAt(const std::filesystem::path& exe);                              // 링크한 때 (exe 에 적혀 있다)
bool newer(const Release& release, const std::filesystem::path& exe);                // 파일이 다르고, 지금 것을 만든 뒤에 올라왔다. 손수 만든 더 새것을 옛것으로 되돌리지 않는다
void replace(const std::filesystem::path& exe, const Release& release, const Bytes& fresh);  // 맞는 파일인지 보고 바꾼다. 틀리거나 못 바꾸면 던지고, 쓰던 것은 그대로 남는다
void swap(const std::filesystem::path& exe, const Bytes& fresh);                      // 켜져 있어도 바꾼다. 없으면 만든다. 안 되면 옛것을 그대로 두고 예외
void refresh(const std::string& question, const std::string& asset, const std::filesystem::path& file);  // 이 파일이 그 릴리스의 것과 다르면 바꾼다. 없으면 (지웠으면) 그대로 둔다. 안 되면 예외
void sweep(const std::filesystem::path& exe);                                        // 지난번에 바꾸고 남은 옛 파일을 지운다

// 화면이 들여다보는 것. 묻고 받는 일은 뒤에서 하고, 그사이 꺼도 기다리지 않는다
class Updater {
public:
    enum State { Idle, Checking, Current, Available, Downloading, Done, Offline, Failed };  // Done: 갈아 끼웠으니 다시 켜면 된다. Offline: 묻지 못했다
    Updater(std::filesystem::path exe, std::string question, std::string asset);            // question: 물어볼 주소
    void check();
    void install();
    State state() const { return shared->state; }
    int percent() const { return shared->percent; }

private:
    struct Shared {
        std::atomic<State> state{Idle};
        std::atomic<int> percent{0};
        std::filesystem::path exe;
        std::string question, asset;
        Release release;  // Available 이 된 뒤에는 바뀌지 않는다
    };
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
};

}  // namespace mc::update
