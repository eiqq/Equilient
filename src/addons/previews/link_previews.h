#pragma once
// 말 속 주소는 열지 않는다. 번호만 꺼내 여기서 주소를 짓고, 응답 속 주소와 리디렉션도 검사한다.
#include "preview_config.h"
#include "../../bytes.h"
#include "../../component.h"
#include "../../image.h"

#include <atomic>
#include <deque>
#include <functional>
#include <future>
#include <map>

namespace mc {

class LinkPreviews {
public:
    struct Link {
        std::string key, url, text, thumbnail, original;
        int start = 0;
        std::string token;
        bool youtube() const { return key.compare(0, 8, "youtube/") == 0; }
    };
    struct History {
        Link link;
        std::string server;
        std::int64_t timestamp;
        bool matches(const std::string& query) const;
    };
    using File = std::shared_ptr<const Bytes>;
    struct Library {
        PreviewConfig config;
        std::deque<History> history;
        std::map<std::string, File> cache;
        std::deque<std::string> order;
        std::size_t bytes = 0;
        unsigned generation = 0;
        void clearCache();
        void keep(const std::string& key, File raw);
        std::vector<History> search(const std::string& query) const;
    };
    static std::shared_ptr<Library> library(const std::filesystem::path& home, const Options& options);
    struct Picture {
        File file;
        std::vector<Image> frames;
        std::vector<int> ends;  // 처음부터 이 프레임이 끝날 때까지 (ms)
        int index(std::int64_t now) const;
        std::size_t bytes() const;
    };
    struct Progress {
        std::atomic<bool> cancelled{false}, gif{false};
    };
    using Network = std::function<Bytes(const std::string&)>;
    using Upload = std::function<void(const std::string&, const Image&)>;
    struct Preview {
        enum State { Loading, Ready, Failed, TimedOut } state = Loading;
        std::string texture;
        int width = 0, height = 0;
        std::int64_t completed = 0;
        bool retry = false;
        std::shared_ptr<Progress> progress;
        std::shared_ptr<const Picture> picture;
        const char* status() const;
        bool failed() const { return state == Failed || state == TimedOut; }
    };
    explicit LinkPreviews(std::shared_ptr<Library> library = std::make_shared<Library>()) : book(std::move(library)) {}
    static Link find(const Component&, const Language&, const PreviewConfig& = {});
    static Link parse(std::string_view text, const PreviewConfig& = {});
    static std::string keyOf(std::string_view url) { return parse(url).key; }
    static bool allowed(std::string_view url);
    static std::shared_ptr<Picture> decode(File file, int size, bool still, const Progress& progress);
    static std::shared_ptr<Picture> fetch(const Link&, bool large, bool still, File cached, Progress&, const Network&);
    const Preview& get(const Link&, std::int64_t now, bool large = false, bool fresh = false);
    const Preview* lookup(const Link& link, bool large = false) const;
    const Preview& visible(const Link&, std::int64_t now, bool large = false, bool poster = false, bool covered = false);  // covered: 다른 화면에 가려졌다. 움직이는 그림을 넘기지 않고, 한 번도 안 올린 그림만 올린다
    bool poll(std::int64_t now);
    bool busy() const { return pending || !jobs.empty(); }
    void clear();
    void reload(Upload send);
    ~LinkPreviews() { clear(); }
    Network network;
    Upload upload;
    std::function<bool(const Image&)> clipboard;
    std::filesystem::path folder;
    std::shared_ptr<Library> book;

private:
    struct Entry {
        Link link;
        Preview preview;
        bool large = false, started = false, still = false;
        int slot = 0, uploaded = -1;
        std::int64_t used = 0, since = 0;
        std::uint64_t rank = 0;
    };
    struct Work {
        std::string key;
        std::shared_ptr<Progress> progress;
        std::future<std::shared_ptr<Picture>> task;
        unsigned generation;
    };
    std::map<std::string, Entry> all;
    std::vector<Work> jobs;
    std::uint64_t serial = 0;
    bool pending = false;
    void discard(Entry&);
};
}  // namespace mc
