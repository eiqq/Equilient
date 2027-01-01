#include "recording.h"

#include "addons/addons.h"
#include "encode.h"
#include "game.h"
#include "gen/packet_ids.h"
#include "interaction.h"
#include "log.h"
#include "pack.h"
#include "physics.h"
#include "server_list.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <thread>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mc {
namespace fs = std::filesystem;
namespace {

namespace config = packets::configuration_in;
namespace in_ = packets::play_in;

// ---- 무엇을 적나 ----
// 설정 단계에서는 여기에 있는 것만 적는다. 새 패킷은 개인의 것이 드는지 본 다음에 넣는다. 로그인 단계는 통째로 적지 않는다
constexpr int kSetup[] = {config::FINISH_CONFIGURATION, config::RESET_CHAT, config::REGISTRY_DATA, config::RESOURCE_PACK_POP, config::UPDATE_ENABLED_FEATURES, config::UPDATE_TAGS, config::SELECT_KNOWN_PACKS,
#if MC >= 260400
    config::COMMANDS,
#endif
};
// 게임 단계에서는 이것만 뺀다
constexpr int kNever[] = {
    in_::COOKIE_REQUEST, in_::STORE_COOKIE, in_::TRANSFER,                             // 서버가 나를 알아보는 표와 다음 서버의 주소
    in_::SHOW_DIALOG, in_::CLEAR_DIALOG, in_::SERVER_LINKS, in_::CUSTOM_REPORT_DETAILS, in_::DISCONNECT,  // 나에게만 온 글과 주소가 들 수 있고, 월드의 모습과는 상관없다
    in_::COMMAND_SUGGESTIONS,                                                          // 내가 치던 글에 대한 답
    in_::SERVER_DATA,                                                                  // 서버 목록의 줄을 고칠 뿐이다
    in_::KEEP_ALIVE, in_::PING, in_::PONG_RESPONSE};                                   // 이어져 있는지 묻는 것
static_assert(std::size(in_::kNames) == (MC >= 260400 ? 145 : 144), "새 패킷에 개인의 것이 드는지 보고 위의 표를 고친다");
// 녹화를 켜기 전의 것이면 뺀다. 그때의 모습을 만드는 데 쓰이지 않고, 켜기 전의 대화가 파일에 남으면 안 된다
constexpr int kFleeting[] = {in_::PLAYER_CHAT, in_::SYSTEM_CHAT, in_::DISGUISED_CHAT, in_::DELETE_CHAT, in_::SET_ACTION_BAR_TEXT, in_::SET_TITLE_TEXT, in_::SET_SUBTITLE_TEXT,
                             in_::SOUND, in_::SOUND_ENTITY, in_::STOP_SOUND, in_::LEVEL_PARTICLES, in_::LEVEL_EVENT};

template <class List> bool among(const List& list, int id) { return std::find(std::begin(list), std::end(list), id) != std::end(list); }

bool drawn(const Bytes& payload, bool armed) {  // 서버의 이름과, 켜 둔 애드온이 그림을 그리는 데 쓴다고 적어 둔 채널
    Reader r(payload);
    const std::string channel = fullId(r.utf());
    if (channel == "minecraft:brand") return true;
    for (const addons::Addon* a : addons::active()) if (const auto it = a->channels.find(channel); it != a->channels.end()) return !armed || it->second.empty() || r.utf().rfind(it->second, 0) != 0;
    return false;
}

// ---- 파일 ----
constexpr std::uint16_t kFormat = 3;  // 1 과 2 는 내보낸 적이 없다
constexpr std::size_t kChunk = 1u << 20, kPacks = 64;
constexpr int kEvery = 1000, kRow = 28, kItems = 43;  // 덩어리 하나의 ms · 덩어리 머리의 크기 · 가방의 칸
constexpr std::int64_t kIndexAt = 8;                  // 머리에서 차례표의 자리를 적는 곳

constexpr wchar_t kTemporary[] = L"equilient-", kPart[] = L".part";  // 켜기 전의 파일: equilient-<프로세스>-<번호>.part
bool leftover(const std::wstring& name) {  // 정전으로 남은 우리 파일의 이름인가
    const std::size_t top = std::size(kTemporary) - 1, tail = std::size(kPart) - 1;
    if (name.size() < top + 3 + tail || name.compare(0, top, kTemporary) != 0 || name.compare(name.size() - tail, tail, kPart) != 0) return false;
    const std::wstring middle = name.substr(top, name.size() - top - tail);
    const std::size_t dash = middle.find(L'-');
    return dash != middle.npos && dash > 0 && dash + 1 < middle.size() && middle.find_first_not_of(L"0123456789") == dash && middle.find_first_not_of(L"0123456789", dash + 1) == middle.npos;
}

bool link(const fs::path& p) {  // 연결점이면 인스턴스 밖일 수 있다
    const DWORD kind = GetFileAttributesW(p.c_str());
    return kind != INVALID_FILE_ATTRIBUTES && (kind & FILE_ATTRIBUTE_REPARSE_POINT);
}

void mark(Writer& w, const RecordingChunk& c) { w.i32(c.tick).i32(c.ms).i32(c.lastTick).i32(c.lastMs); }
void mark(Reader& r, RecordingChunk& c) { c.tick = r.i32(), c.ms = r.i32(), c.lastTick = r.i32(), c.lastMs = r.i32(); }
bool starts(Reader& r, std::string_view with) { return std::memcmp(r.take(with.size()), with.data(), with.size()) == 0; }

Bytes take(std::ifstream& in, std::int64_t at, std::size_t n) {
    Bytes out(n);
    in.clear(), in.seekg(at);
    if (!in.read(reinterpret_cast<char*>(out.data()), std::streamsize(n))) throw ProtocolError("녹화가 짧음");
    return out;
}

// 게임을 끌 때, 쓰던 녹화를 마저 쓰도록 잠깐 기다린다
struct Crew { std::mutex lock; std::condition_variable gone; int count = 0; std::set<std::wstring> names; };  // names: 켰지만 아직 그 이름의 파일이 없는 녹화들
const std::shared_ptr<Crew>& crew() {
    static const struct Last {
        std::shared_ptr<Crew> crew = std::make_shared<Crew>();
        ~Last() {
            std::unique_lock guard(crew->lock);
            crew->gone.wait_for(guard, std::chrono::seconds(5), [this] { return !crew->count; });
        }
    } last;
    return last.crew;
}

}  // namespace

bool (*Recording::write)(void*, const void*, unsigned) = [](void* file, const void* data, unsigned size) {
    DWORD done = 0;
    return WriteFile(file, data, size, &done, nullptr) && done == size;
};

bool RecordingHead::playable() const {
    const auto kind = [](int p) { return p == 779 ? 778 : p; };  // 26.4.1 이 26.4 와 다른 것은 보내는 패킷뿐이고 등록부의 번호표도 같다
    return kind(protocol) == kind(packets::kProtocolVersion);
}

Bytes RecordingHead::bytes() const {
    Writer w;
    w.raw("EQRP", 4).u16(kFormat).u16(0).i64(index).utf(game).varint(protocol).i64(date).utf(server).i32(startTick).i32(startMs).i32(ticks).i32(ms).varint(int(packs.size()));
    for (const Pack& p : packs) w.uuid(p.id).utf(p.hash);
    w.data.resize(kSize);
    return std::move(w.data);
}

std::string RecordingHead::hash(std::string text) {
    for (char& c : text) if (c >= 'A' && c <= 'F') c += 'a' - 'A';
    return text.size() == 40 && text.find_first_not_of("0123456789abcdef") == text.npos ? text : std::string();
}

RecordingHead RecordingHead::read(const fs::path& file) {
    std::ifstream in;
    if (!link(file) && !link(file.parent_path())) in.open(file, std::ios::binary);
    const Bytes all = take(in, 0, kSize);
    Reader r(all);
    if (!starts(r, "EQRP") || r.u16() != kFormat) throw ProtocolError("녹화가 아님");
    r.u16();
    RecordingHead h;
    h.index = r.i64(), h.game = r.utf(), h.protocol = r.varint(), h.date = r.i64(), h.server = r.utf();
    h.startTick = r.i32(), h.startMs = r.i32(), h.ticks = r.i32(), h.ms = r.i32();
    for (int n = r.varint(); n > 0; n--) h.packs.push_back({r.uuid(), hash(r.utf(40))});
    return h;
}

RecordingFile::RecordingFile(const fs::path& file) : head(RecordingHead::read(file)), in(file, std::ios::binary | std::ios::ate), size(in.tellg()) {
    try {
        if (!head.index) throw ProtocolError("차례표가 없음");
        const Bytes top = take(in, head.index, 8);
        Reader r(top);
        const std::int64_t n = starts(r, "EQIX") ? r.i32() : -1;
        if (n <= 0 || n * 24 > size - head.index - 8) throw ProtocolError("차례표가 깨짐");
        const Bytes rows = take(in, head.index + 8, std::size_t(n * 24));
        for (Reader row(rows); row.remaining();) chunks.emplace_back().at = row.i64(), mark(row, chunks.back());
    } catch (const ProtocolError&) {  // 쓰는 도중에 꺼졌다. 온전한 데까지 훑는다
        chunks.clear();
        for (std::int64_t at = RecordingHead::kSize; size - at > kRow;) {
            const Bytes top = take(in, at, kRow);
            Reader r(top);
            const std::int64_t packed = starts(r, "EQCH") ? r.i32() : 0;
            if (packed <= 0 || packed > size - at - kRow || r.i32() <= 0) break;
            chunks.emplace_back().at = at, mark(r, chunks.back());
            at += kRow + packed;
        }
    }
}

std::vector<Captured> RecordingFile::read(std::size_t chunk) {
    const std::int64_t at = chunks.at(chunk).at;
    std::unique_lock guard(lock);
    const Bytes top = take(in, at, kRow);
    Reader r(top);
    const std::int64_t packed = starts(r, "EQCH") ? r.i32() : 0, raw = r.i32();
    if (packed <= 0 || packed > size - at - kRow || raw <= 0 || raw > 64 << 20) throw ProtocolError("녹화가 깨짐");
    const Bytes body = take(in, at + kRow, std::size_t(packed));
    guard.unlock();
    const auto all = decompress(Packing::Gzip, body.data(), body.size(), std::size_t(raw));
    if (!all || std::int64_t(all->size()) != raw) throw ProtocolError("녹화가 깨짐");
    return parseCapture(*all);
}

// ---- 적는 스레드 ----
struct Recording::Disk {
    struct Job { Bytes head, raw; RecordingChunk span; int length; fs::path name; std::shared_ptr<void> claim; };  // length: 여기까지의 길이 (ms) · name: 이제부터 이 이름으로 남는다 · claim: 그때까지 맡아 둔 이름
    const std::shared_ptr<Progress> progress;
    const fs::path folder;
    std::mutex lock;  // 아래의 것을 지킨다
    std::condition_variable wake;
    std::deque<Job> jobs;
    std::size_t waiting = 0;
    bool closing = false, broken = false;  // broken: 더 적지 못한다
    static void launch(const std::shared_ptr<Disk>& disk);  // 게임은 끝나기를 기다리지 않는다

    Disk(std::shared_ptr<Progress> p, fs::path f) : progress(std::move(p)), folder(std::move(f)) {}
    ~Disk() { close(); }
    void run();

private:
    HANDLE file = INVALID_HANDLE_VALUE;
    void close() { if (file != INVALID_HANDLE_VALUE) CloseHandle(std::exchange(file, INVALID_HANDLE_VALUE)); }
    bool put(std::int64_t at, const Bytes& data) {
        LARGE_INTEGER to;
        to.QuadPart = at;
        return SetFilePointerEx(file, to, nullptr, FILE_BEGIN) && write(file, data.data(), unsigned(data.size()));
    }
    void open(const fs::path& at, DWORD access, DWORD how) {  // 백신이나 색인이 방금 생긴 것을 보고 있으면 잠깐 막힌다
        for (int i = 0; i < 200; i++) {
            if (file = CreateFileW(at.c_str(), access, FILE_SHARE_READ, nullptr, how, FILE_FLAG_OPEN_REPARSE_POINT, nullptr); file != INVALID_HANDLE_VALUE) return;
            const DWORD why = GetLastError();
            Sleep(20), SetLastError(why);
        }
    }
    bool doom(bool on) {  // 손을 놓으면 윈도우가 지운다. 게임이 갑자기 꺼져도 남지 않는다
        FILE_DISPOSITION_INFO info{BOOLEAN(on)};
        return SetFileInformationByHandle(file, FileDispositionInfo, &info, sizeof info) != 0;
    }
    bool rename(const fs::path& to) {
        const std::wstring& name = to.native();
        Bytes room(sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t));
        auto* info = reinterpret_cast<FILE_RENAME_INFO*>(room.data());
        info->FileNameLength = DWORD(name.size() * sizeof(wchar_t));
        std::memcpy(info->FileName, name.data(), info->FileNameLength);
        const auto moved = [&] {
            for (int i = 0; i < 200; i++) {
                if (SetFileInformationByHandle(file, FileRenameInfo, info, DWORD(room.size()))) return true;
                const DWORD why = GetLastError();
                if (why == ERROR_ALREADY_EXISTS) break;
                Sleep(20), SetLastError(why);
            }
            return false;
        };
        if (!doom(false) || !moved()) return logWarn("A recording could not get its name: error %lu", GetLastError()), doom(true), false;
        close();  // 지울 수 있게 연 손으로 쥐고 있으면 다른 곳에서 읽지도 못한다
        open(to, GENERIC_WRITE, OPEN_EXISTING);
        return true;
    }
};

void Recording::Disk::run() {
    static std::atomic<int> made{0};
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const fs::path at = folder / (kTemporary + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++made) + kPart);
    std::error_code none;
    for (int i = 0; i < 100 && !fs::is_directory(folder, none); i++) if (!fs::create_directories(folder, none)) Sleep(20);  // 방금 지운 폴더는 손이 다 떨어질 때까지 다시 만들지 못한다
    if (!link(folder)) {
        for (fs::directory_iterator it(folder, none), end; !none && it != end; it.increment(none)) if (leftover(it->path().filename().native())) DeleteFileW(it->path().c_str());  // 다른 창이 쓰는 것은 지워지지 않는다
        open(at, GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES, CREATE_NEW);
    }
    const auto failure = [] { const DWORD e = GetLastError(); logWarn("A recording could not be written: error %lu", e); return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL ? Progress::Full : Progress::Broken; };
    std::optional<Progress::Stage> why;
    const bool mine = file != INVALID_HANDLE_VALUE;
    if (!mine) why = failure();
    else doom(true);
    std::vector<RecordingChunk> index;
    std::int64_t end = RecordingHead::kSize;
    bool kept = false;
    int length = 0;  // 적은 데까지
    while (!why) {
        Job job;
        {
            std::unique_lock guard(lock);
            wake.wait(guard, [this] { return closing || !jobs.empty(); });
            if (jobs.empty()) break;
            job = std::move(jobs.front()), jobs.pop_front();
        }
        if (!job.raw.empty()) {
            const Bytes packed = compress(Packing::Gzip, job.raw.data(), job.raw.size());
            Writer w;
            w.raw("EQCH", 4).i32(int(packed.size())).i32(int(job.raw.size())), mark(w, job.span), w.raw(packed.data(), packed.size());
            if (std::uint64_t(end) + w.data.size() + 8 + 24 * (index.size() + 1) > largest) why = Progress::Large;  // 끝에 차례표가 붙는다
            else if (packed.empty()) why = Progress::Broken;
            else if (!put(end, w.data)) why = failure();
            else job.span.at = end, index.push_back(job.span), end += std::int64_t(w.data.size());
        }
        if (!why && !put(0, job.head)) why = failure();
        if (!why && !job.name.empty()) {
            kept = rename(job.name);
            if (!kept || file == INVALID_HANDLE_VALUE) why = Progress::Broken;
        }
        if (!why && kept) length = job.length;
        progress->bytes = end;
        const std::lock_guard guard(lock);
        waiting -= job.raw.size();
    }
    if (why) {
        const std::lock_guard guard(lock);
        broken = true, jobs.clear(), waiting = 0, progress->last = length;
        progress->turn(*why);
    }
    if (kept) {  // 여기서부터는 안 되어도 앞의 것이 그대로 읽힌다
        LARGE_INTEGER to;
        to.QuadPart = end;
        if (SetFilePointerEx(file, to, nullptr, FILE_BEGIN)) SetEndOfFile(file);  // 쓰다 만 덩어리
        Writer w;
        w.raw("EQIX", 4).i32(int(index.size()));
        for (const RecordingChunk& c : index) w.i64(c.at), mark(w, c);
        if (put(end, w.data) && put(kIndexAt, Writer().i64(end).data)) progress->bytes = end + std::int64_t(w.data.size());
    }
    close();
    if (mine && !kept) DeleteFileW(at.c_str());  // doom 을 모르는 디스크에서
    progress->turn(Progress::Saved);
}

// ---- 게임 스레드 ----
void RecordingProgress::turn(Stage to) {
    for (int now = stage; now < Saved && !stage.compare_exchange_weak(now, to);) {}
}
double RecordingProgress::seconds() const {
    if (begun == std::chrono::steady_clock::time_point()) return 0;
    return stage == Running ? std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count() : last / 1000.0;
}

std::string Recording::shownName(const ServerData& s, const std::string& host, bool hideAddress) {
    const auto lower = [](std::string text) {
        for (char& c : text) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        return text;
    };
    if (hideAddress) for (const std::string& address : {host, s.ip}) if (!address.empty() && lower(s.name).find(lower(address)) != std::string::npos) return {};  // 주소로 바로 들어온 서버는 이름이 곧 주소다
    std::size_t most = 256;
    if (s.name.size() <= most) return s.name;
    while (most && (s.name[most] & 0xc0) == 0x80) most--;
    return s.name.substr(0, most);
}

Recording::Recording(const Game& g, const fs::path& at, const std::string& server) : game(g), folder(fs::absolute(at)), disk(std::make_shared<Disk>(progress, folder)) {
    head.game = packets::kVersionName, head.protocol = packets::kProtocolVersion, head.server = server;
    head.date = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    Disk::launch(disk);
}

void Recording::Disk::launch(const std::shared_ptr<Disk>& disk) {
    const auto all = crew();
    { const std::lock_guard guard(all->lock); all->count++; }
    std::thread([disk, all] {
        try { disk->run(); } catch (const std::exception& e) {
            logWarn("A recording could not be written: %s", e.what()), disk->progress->turn(Progress::Broken);
            const std::lock_guard guard(disk->lock);
            disk->broken = true, disk->jobs.clear(), disk->waiting = 0;  // 자리가 나기를 기다리는 쪽이 있다
        }
        const std::lock_guard guard(all->lock);
        all->count--, all->gone.notify_all();
    }).detach();
}

bool Recording::keeps(State state, int id) {
    if (state == State::Configuration) return among(kSetup, id) || id == config::RESOURCE_PACK_PUSH || id == config::CUSTOM_PAYLOAD;
    return state == State::Play && !among(kNever, id) && std::size_t(id) < std::size(in_::kNames);
}

void Recording::packet(State state, const Packet& p) try {
    if (state == State::Login || !live()) return;
    if (!std::exchange(introduced, true)) add(State::Own, Own::Me, Writer().uuid(game.myUuid).utf(game.myName).data);
    const bool setup = state == State::Configuration;
    if (!setup && (p.id == in_::LOGIN || p.id == in_::RESPAWN)) hands = nullptr, self = nullptr;  // 새 몸은 아직 자리가 없다
    if (p.id == (setup ? int(config::RESOURCE_PACK_PUSH) : int(in_::RESOURCE_PACK_PUSH))) return pack(state, p);
    if (p.id == (setup ? int(config::CUSTOM_PAYLOAD) : int(in_::CUSTOM_PAYLOAD))) {
        if (!drawn(p.body, progress->stage == Progress::Armed)) return;
    } else if (!keeps(state, p.id) || (!setup && progress->stage == Progress::Armed && among(kFleeting, p.id))) return;
    add(state, p.id, p.body);
} catch (const ProtocolError&) {}  // 깨진 패킷은 처리하는 쪽이 알린다

void Recording::pack(State state, const Packet& p) {  // 주소에는 개인의 표가, 묻는 글에는 무엇이든 들 수 있다. 해시만 남긴다
    Reader r(p.body);
    const Uuid id = r.uuid();
    r.utf();
    const std::string hash = RecordingHead::hash(r.utf(40));
    const bool required = r.boolean();
    const auto same = [&](const RecordingHead::Pack& one) { return one.id == id && one.hash == hash; };
    if (head.packs.size() < kPacks && std::none_of(head.packs.begin(), head.packs.end(), same)) head.packs.push_back({id, hash});
    awaited.insert(id);
    add(state, p.id, Writer().uuid(id).utf("").utf(hash).boolean(required).boolean(false).data);
}

void Recording::stored(const Uuid& id, const std::string& hash) {
    if (!live() || !awaited.erase(id)) return;  // 이미 쓰던 것도 다시 읽을 때마다 알려 온다
    for (auto& one : head.packs) if (one.id == id && one.hash.empty()) one.hash = hash;
    add(State::Own, Own::Pack, Writer().uuid(id).utf(hash).data);
}

void Recording::event(const InteractionEvent& e) {
    using E = InteractionEvent;
    if (progress->stage != Progress::Running || e.kind == E::EditBlock || e.kind == E::EditMinecart) return;  // 뒤의 둘은 화면을 여는 것이다
    Writer w;
    w.varint(e.kind).i32(e.pos.x).i32(e.pos.y).i32(e.pos.z).varint(e.state).varint(e.face).varint(e.hand).varint(e.stage).utf(e.animation).varint(e.duration).varint(e.entity).varint(int(e.use)).varint(e.sound).f32(e.strength);
    if (e.transform) { const std::string rule = snbt(*e.transform); w.raw(rule.data(), rule.size()); }
    add(State::Own, Own::Act, w.data);
}

void Recording::tick(bool loaded) {
    if (!loaded) lastBody.clear(), hands = nullptr, self = nullptr;  // 다시 움직일 때의 몸은 같아도 적는다
    if (live()) add(State::Tick, ticks + 1, Writer().i32(now()).u8(loaded).data), ticks++;
}

void Recording::body(const Interaction& play, const PlayerPhysics& p) {
    hands = &play, self = &p;
    if (!asked.empty()) start();
    const Entity* me = progress->stage == Progress::Running ? game.entities.find(game.playerId) : nullptr;
    if (!me) return;
    const bool flags[] = {me->onGround, p.shiftDown(), p.sprinting, p.crouching, p.swimming, p.fallFlying, p.autoSpinAttack, game.flying, play.destroying(), play.handsBusy()};
    int bits = 0;
    for (std::size_t i = 0; i < std::size(flags); i++) bits |= flags[i] << i;
    Writer w;
    for (const double v : me->pos) w.f64(v);
    for (const double v : me->motion) w.f32(float(v));
    w.f32(me->yRot).f32(me->xRot).u16(bits).u8(p.pose).u8(game.entities.context.keys).u8(play.inventory.selected());
    w.u8(play.usedHand() + 1).varint(play.useRemaining()).varint(play.useDuration()).varint(play.useChargeDuration());
    w.varint(play.attackTicks()).varint(play.swapTicks());
    const Entity* mount = p.driver && me->rides() ? game.entities.find(me->vehicle) : nullptr;  // 내가 모는 것의 자리도 서버가 아니라 내가 정한다
    w.boolean(mount != nullptr);
    if (mount) {
        w.varint(mount->id);
        for (const double v : mount->pos) w.f64(v);
        w.f32(mount->yRot).f32(mount->xRot);
    }
    if (w.data != lastBody) add(State::Own, Own::Body, lastBody = std::move(w.data));
    // 가방은 만지는 즉시 내가 바꾸고, 맞으면 서버가 다시 보내지 않는다. 서버가 바꾼 칸도 함께 적힌다: 가려내는 것보다 틀릴 일이 없다
    const bool all = bag.empty();
    bag.resize(kItems);
    for (int i = 0; i < kItems; i++) {
        const ItemStack& now = play.inventory.item(i);
        if (!all && Inventory::same(bag[std::size_t(i)], now)) continue;
        const std::string text = snbt(Inventory::storedItem(bag[std::size_t(i)] = now));
        add(State::Own, Own::Item, Writer().u8(i).raw(text.data(), text.size()).data);
    }
}

std::shared_ptr<void> Recording::reserve(const fs::path& file) {  // 다른 탭이 먼저 고른 이름이면 없다
    std::wstring name = file.native();
    CharUpperBuffW(name.data(), DWORD(name.size()));
    const auto all = crew();
    const std::lock_guard guard(all->lock);
    if (!all->names.insert(name).second) return nullptr;
    return {all.get(), [all, name](void*) { const std::lock_guard inside(all->lock); all->names.erase(name); }};
}

bool Recording::busy(const fs::path& file) {  // 쓰는 손잡이가 있으면 쓰기를 나누지 않고는 열 수 없다
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    return CloseHandle(h), false;
}

const char* Recording::begin(const std::string& name) {
    const auto refusal = [this] {
        const int s = progress->stage;
        return s == Progress::Armed ? nullptr : s == Progress::Running ? "already recording" : s <= Progress::Saved ? "already recorded" : Progress::kStages[s];
    };
    if (const char* why = refusal()) return why;
    const fs::path file = folder / fs::u8path(name + kEnding);
    auto mine = reserve(file);
    if (!mine) return "name taken";
    auto answer = background([file, folder = folder, room = waiting]() -> const char* {
        std::error_code none;
        if (fs::exists(fs::symlink_status(file, none))) return "name taken";
        const auto left = fs::space(folder, none);
        return !none && left.available < room ? "no space" : nullptr;
    });
    // 애드온이 기다리고 있다. 디스크가 잠들어 답이 늦으면 괜찮은 것으로 본다: 그래도 있는 이름이면 rename 이 덮지 않고 실패한다
    if (answer.wait_for(std::chrono::milliseconds(patience)) == std::future_status::ready) if (const char* why = answer.get()) return why;
    title = name;
    if (int was = Progress::Armed; !progress->stage.compare_exchange_strong(was, Progress::Running)) return refusal();
    asked = file, claim = std::move(mine);
    if (hands) start();
    return live() ? nullptr : Progress::kStages[progress->stage];
}

void Recording::start() {
    const fs::path file = std::exchange(asked, {});
    flush();
    head.startTick = ticks, head.startMs = now(), progress->begun = Clock::now();
    lastBody.clear(), bag.clear(), body(*hands, *self);
    add(State::Own, Own::Start, {}), flush(file, std::move(claim));
}

void Recording::stop() {
    if (!live()) return;
    flush(), end(asked.empty() ? Progress::Saving : Progress::Empty);
    asked.clear(), claim.reset();  // 시작하기 전에 그만두었으면 이름을 놓는다
}

void Recording::add(State state, int id, const Bytes& body) {
    const int ms = now();
    if (state != State::Own && (pending.data.size() >= kChunk || ms - from.ms >= kEvery)) flush();  // 틱과 그 틱의 몸은 갈라놓지 않는다
    if (pending.data.empty()) from.tick = ticks, from.ms = ms;
    pending.u8(int(state)).i32(id).i32(std::int32_t(body.size())).raw(body.data(), body.size());
}

void Recording::flush(const fs::path& name, std::shared_ptr<void> claim) {
    if (!live() || (pending.data.empty() && name.empty())) return;
    head.ticks = ticks, head.ms = now();
    const int length = head.ms - head.startMs;
    Disk::Job job{head.bytes(), std::exchange(pending.data, {}), {0, from.tick, from.ms, head.ticks, head.ms}, length, name, std::move(claim)};
    {
        const std::lock_guard guard(disk->lock);
        if (disk->broken) return;
        if (disk->waiting + job.raw.size() <= waiting) {
            disk->waiting += job.raw.size(), disk->jobs.push_back(std::move(job));
            progress->last = length;
            return disk->wake.notify_one();
        }
    }
    end(Progress::Slow);
}

// ---- 새로 짓기 ----
RecordingWriter::RecordingWriter(const fs::path& folder, const RecordingHead& like) : disk(std::make_shared<Recording::Disk>(progress, fs::absolute(folder))) {
    head.game = like.game, head.protocol = like.protocol, head.server = like.server, head.date = like.date;
    Recording::Disk::launch(disk);
}
RecordingWriter::~RecordingWriter() {
    { const std::lock_guard guard(disk->lock); disk->closing = true; }
    disk->wake.notify_one();
}
bool RecordingWriter::room() const {
    const std::lock_guard guard(disk->lock);
    return disk->broken || disk->waiting < Recording::waiting / 4;
}
void RecordingWriter::add(double seconds, State state, int id, const Bytes& body) {
    if (ms < 0) zero = seconds, ms = 0;
    ms = std::max(ms, int(std::lround(std::clamp((seconds - zero) * 1000, 0., 2e9))));
    if ((state != State::Own && (pending.data.size() >= kChunk || ms - from.ms >= kEvery)) || pending.data.size() >= 32 * kChunk) flush();  // 읽는 쪽은 64 MB 까지만 받는다
    if (pending.data.empty()) from.tick = ticks, from.ms = ms;
    const Bytes* out = &body;
    Bytes tick;
    if (state == State::Tick) id = ++ticks, tick = Writer().i32(ms).u8(!body.empty() && body[0]).data, out = &tick;
    if (state == State::Own && id == Own::Start) begun = true, head.startTick = ticks, head.startMs = ms;
    if (const bool setup = state == State::Configuration; (setup || state == State::Play) && id == (setup ? int(config::RESOURCE_PACK_PUSH) : int(in_::RESOURCE_PACK_PUSH))) try {
        Reader r(body);
        const Uuid pack = r.uuid();
        r.utf();
        const std::string hash = RecordingHead::hash(r.utf(40));
        if (head.packs.size() < kPacks && std::none_of(head.packs.begin(), head.packs.end(), [&](const auto& one) { return one.id == pack && one.hash == hash; })) head.packs.push_back({pack, hash});
    } catch (const ProtocolError&) {}
    if (state == State::Own && id == Own::Pack) try {
        Reader r(body);
        const Uuid pack = r.uuid();
        const std::string hash = RecordingHead::hash(r.utf(40));
        for (auto& one : head.packs) if (one.id == pack && one.hash.empty()) one.hash = hash;
    } catch (const ProtocolError&) {}
    pending.u8(int(state)).i32(id).i32(std::int32_t(out->size())).raw(out->data(), out->size());
}
void RecordingWriter::flush(const fs::path& name, std::shared_ptr<void> claim) {
    if (pending.data.empty() && name.empty()) return;
    head.ticks = ticks, head.ms = std::max(0, ms);
    Recording::Disk::Job job{head.bytes(), std::exchange(pending.data, {}), {0, from.tick, from.ms, head.ticks, head.ms}, head.ms - head.startMs, name, std::move(claim)};
    {
        const std::lock_guard guard(disk->lock);
        if (!disk->broken) disk->waiting += job.raw.size(), disk->jobs.push_back(std::move(job));
    }
    disk->wake.notify_one();
}
void RecordingWriter::finish(const fs::path& file, std::shared_ptr<void> claim) {
    flush(file, std::move(claim)), progress->turn(RecordingProgress::Saving);
    { const std::lock_guard guard(disk->lock); disk->closing = true; }
    disk->wake.notify_one();
}

void Recording::end(Progress::Stage why) {
    progress->turn(why);
    { const std::lock_guard guard(disk->lock); disk->closing = true; }
    disk->wake.notify_one();
}

}  // namespace mc
