#include "replay.h"

#include "words.h"

namespace mc {

void Replay::unreadable() { throw std::runtime_error(phrase("The recording could not be read.", "녹화를 읽을 수 없습니다.")); }

Replay::Replay(const std::filesystem::path& path) try : file(std::make_shared<RecordingFile>(path)) {
    if (!head().playable()) throw std::runtime_error(std::string(phrase("This recording was made with Minecraft ", "이 녹화를 만든 마인크래프트의 버전: ")) + head().game);
    if (file->chunks.empty() || file->chunks.back().lastMs < head().startMs) throw ProtocolError("비어 있음");
    last = std::min(head().ms, file->chunks.back().lastMs);  // 뒤가 잘렸으면 머리보다 짧다
    fetch();
} catch (const ProtocolError&) {
    unreadable();
}

void Replay::fetch() {
    if (chunk < file->chunks.size()) ahead = background([file = file, i = chunk++] { return file->read(i); });
}

bool Replay::await(double seconds) {
    while (next >= now.size() && ahead.valid()) {
        if (ahead.wait_for(std::chrono::duration<double>(std::max(0., seconds))) != std::future_status::ready) return false;
        try {
            now = ahead.get(), next = 0, fetch();
        } catch (const std::exception&) {  // 여기부터 깨졌다. 앞의 것까지만 본다
            now.clear(), next = 0, last = std::max(ticked, double(head().startMs));
        }
    }
    return true;
}

void Replay::rewind() {
    now.clear(), next = chunk = 0, ticked = clock = 0, started = past = false;
    fetch();
}

}  // namespace mc
