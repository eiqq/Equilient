#pragma once
// 접속마다 Chat 하나. 시각은 UTC 밀리초, 화면의 지연만 단조 시계와 HUD 틱으로 센다.
#include "hud.h"

namespace mc::signing {

using Signature = std::array<std::uint8_t, 256>;

struct ProfilePublicKey {
    std::int64_t expiresAt = 0;
    Bytes key, signature;
};
struct KeyHandle;
class PublicKey {
    std::shared_ptr<KeyHandle> handle;
public:
    explicit PublicKey(const Bytes& der);
    bool verify(const Bytes& payload, const Signature&) const;
    bool verifyProfile(const Uuid&, const ProfilePublicKey&) const;
};

class ProfileKeyPair {
    std::shared_ptr<KeyHandle> handle;
public:
    ProfilePublicKey publicKey;
    std::int64_t refreshedAfter = 0;
    static ProfileKeyPair parse(std::string_view json);
    static std::optional<ProfileKeyPair> load(const std::filesystem::path& root, const Uuid&);
    void save(const std::filesystem::path& root, const Uuid&) const;
    Signature sign(const Bytes&) const;
    bool expired(std::int64_t now) const { return publicKey.expiresAt < now; }
    bool dueRefresh(std::int64_t now) const { return refreshedAfter < now; }
};

// 계정마다 하나. 작업 스레드에서 순서대로 부른다. 폴더를 비우면 메모리에만 둔다.
class ProfileKeys {
    Uuid id;
    std::filesystem::path directory;
    std::optional<ProfileKeyPair> cached;
    std::int64_t next = 0;
public:
    explicit ProfileKeys(Uuid profile, std::filesystem::path root = {}) : id(profile), directory(std::move(root)) {}
    bool shouldRefresh(std::int64_t now) const;
    std::optional<ProfileKeyPair> prepare(std::int64_t now, const std::function<std::string()>& fetch);
};

struct Stamp {
    std::int64_t timestamp, salt;
    static Stamp fresh();
};

struct Argument {
    std::string_view name, value;  // 파싱된 인자 이름과 원문 범위. 선택자도 그대로 서명한다.
};

enum class Trust { Secure, Modified, NotSecure, System, Invalid };
struct Message {
    Component text;
    std::optional<HudInput::Tag> tag;
    Trust trust = Trust::System;
    std::optional<Signature> signature, named;  // named: 확인하지 못했어도 서버가 지우라고 할 때 찾는 이름 (Chat::partial 일 때만)
    std::uint64_t id = 0;
    int tick = 0;
    bool replace = false, overlay = false;  // replace면 같은 id의 줄을 원래 시각에 교체
    bool player = false;  // 위장 채팅도 플레이어 메시지 표시 설정을 따른다
    struct Author { Component name; Uuid uuid; };
    std::shared_ptr<Author> author;
};

struct Time {
    std::int64_t utc, millis;
    int tick;
};

class Chat {
public:
    explicit Chat(const Registries&, const std::vector<Bytes>& certificateKeys = {});
    ~Chat();
    std::function<void(int, const Writer&)> send;
    std::function<void(Message&&)> display;
    std::function<bool(const Uuid&)> blocked;
    bool onlyShowSecureChat = false, hideMatchedNames = true;
    bool receivePlayers = true, receiveSystem = true;
    std::int64_t delayMs = 0;
    bool partial = false;  // 앞의 채팅이 빠진 기록이다 (다시 보기). 몇 번째부터든 받고, 가리키는 서명이 없는 말은 확인하지 못한 것으로 보인다

    void reset(bool onlineMode, bool enforcesSecureChat);
    bool online() const;
    bool enforced() const;
    bool setKeyPair(const Uuid& profile, const ProfileKeyPair&, std::optional<Uuid> session = {});
    Bytes nextPayload(std::string_view content, Stamp) const;
    void sendChat(std::string_view content, Stamp stamp = Stamp::fresh());
    void sendCommand(std::string_view command, const std::vector<Argument>& arguments, Stamp stamp = Stamp::fresh());

    // 참이면 HudFeed와 ChatSession에서 같은 채팅을 두 번 처리하지 않는다.
    bool receive(int packet, Reader, const Language&, Time);
    void tick(Time);
    std::size_t queued() const;
    void acceptNext(Time);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc::signing
