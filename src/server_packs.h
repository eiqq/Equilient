#pragma once
#include "http.h"
#include "pack.h"
#include "session.h"

namespace mc {

// 내려받기와 화면에 적용하기는 서로 다른 단계다. 한 묶음에서 하나라도 실패하면 새 팩을 모두 버린다.
class ServerPacks {
public:
    using List = std::vector<std::shared_ptr<Pack>>;
    using Reply = std::function<void(const Uuid&, Session::PackReply)>;
    using Fetch = std::function<std::shared_ptr<Pack>(const Session::PackPush&, const HttpProgress&)>;
    static Fetch downloader(const Account&, const std::filesystem::path& home);
    static void vacuum(const std::filesystem::path& downloads, std::size_t most = 20);  // 받아 둔 팩을 이만큼만 남긴다. 게임을 켤 때 부른다

    ServerPacks(Reply send, Fetch fetch) : send(std::move(send)), fetch(std::move(fetch)) {}
    ~ServerPacks();
    void push(Session::PackPush p);
    void pop(const std::optional<Uuid>& id);
    void poll();
    bool changed() const { return ready; }
    void apply(const std::function<void(const List&)>& load);
    List list() const;

    std::function<void(int, int, std::int64_t, std::int64_t)> progress;
    std::function<void(int, int)> finished;

private:
    struct Entry;
    using Entries = std::vector<std::shared_ptr<Entry>>;
    Reply send;
    Fetch fetch;
    Entries wanted, active, batch;
    std::future<void> downloading;
    bool dirty = false, ready = false;
};

}  // namespace mc
