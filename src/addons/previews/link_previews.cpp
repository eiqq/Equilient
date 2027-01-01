#include "link_previews.h"
#include "../../connection.h"
#include "../../app_name.h"
#include "../../http.h"

#include <algorithm>
#include <chrono>
#include <cwctype>

namespace mc {
namespace {
using File = LinkPreviews::File;
using Picture = LinkPreviews::Picture;
using View = std::string_view;
constexpr std::size_t kLimit = 16u << 20, kCache = 64u << 20, kDecoded = 192u << 20;
constexpr int kSlots = 32;
std::atomic<int> workers{0};
std::string nameOf(const LinkPreviews::Link& link, bool large) { return large ? "+" + link.original : link.thumbnail; }

std::u16string lower(const std::string& text) {
    auto s = utf16(text);
    for (auto& ch : s) ch = char16_t(std::towlower(ch));
    return s;
}
std::string meta(View page, View name) {
    const auto at = page.find(name);
    if (at == page.npos) return {};
    auto tag = page.substr(at);
    tag = tag.substr(0, tag.find('>'));
    const auto start = tag.find("content=\"");
    if (start == tag.npos) return {};
    tag.remove_prefix(start + 9);
    return std::string(tag.substr(0, tag.find('"')));
}
std::string firstImage(View page) {
    const View prefix = "https://i.imgur.com/";
    View first;
    while (!page.empty()) {
        const auto at = page.find(prefix);
        if (at == page.npos) break;
        page.remove_prefix(at);
        auto rest = page.substr(prefix.size());
        const auto n = rest.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
        if (n != rest.npos && n >= 5 && n <= 256) for (View ext : {".gif", ".jpg", ".png", ".webp", ".mp4"}) {
            if (rest.substr(n, ext.size()) != ext) continue;
            auto url = page.substr(0, prefix.size() + n + ext.size());
            if (ext == ".gif") return std::string(url);
            if (first.empty()) first = url;
        }
        page = rest;
    }
    return std::string(first);
}
}  // namespace

std::shared_ptr<LinkPreviews::Library> LinkPreviews::library(const std::filesystem::path& home, const Options& options) {
    static std::map<std::filesystem::path, std::shared_ptr<Library>> libraries;
    auto& book = libraries[home.lexically_normal()];
    if (!book) book = std::make_shared<Library>(), book->config.load(home, options);
    return book;
}
bool LinkPreviews::History::matches(const std::string& query) const {
    if (query.empty()) return true;
    const auto needle = lower(query);
    for (auto field : {&link.text, &server, &link.original}) if (lower(*field).find(needle) != std::u16string::npos) return true;
    return false;
}
std::vector<LinkPreviews::History> LinkPreviews::Library::search(const std::string& query) const {
    std::vector<History> rows;
    for (auto i = history.rbegin(); i != history.rend(); ++i) if (i->matches(query)) rows.push_back(*i);
    return rows;
}
void LinkPreviews::Library::clearCache() { order.clear(), cache.clear(), bytes = 0, generation++; }
void LinkPreviews::Library::keep(const std::string& key, File raw) {
    if (!raw || cache.count(key) || raw->size() > kLimit) return;
    while (!order.empty() && (bytes + raw->size() > kCache || order.size() >= 256)) {
        bytes -= cache.at(order.front())->size(), cache.erase(order.front()), order.pop_front();
    }
    order.push_back(key), bytes += raw->size(), cache.emplace(key, std::move(raw));
}
int Picture::index(std::int64_t now) const {
    if (ends.size() < 2 || ends.back() <= 0) return 0;
    return int(std::upper_bound(ends.begin(), ends.end(), int(now % ends.back())) - ends.begin());
}
std::size_t Picture::bytes() const {
    return (file ? file->size() : 0) + (frames.empty() ? 0 : frames.front().rgba.size() * frames.size());
}
const char* LinkPreviews::Preview::status() const {
    if (state == TimedOut) return "status.load_timeout";
    if (state == Failed) return "status.load_failed";
    if (retry) return "status.retrying";
    if (progress && progress->gif) return "status.loading_gif";
    return "status.loading";
}

std::shared_ptr<Picture> LinkPreviews::fetch(const Link& link, bool large, bool still, File cached, Progress& progress, const Network& network) {
    const auto get = [&](const std::string& url, std::size_t limit = kLimit) -> File {
        if (progress.cancelled || !allowed(url)) return {};
        try {
            auto file = network ? network(url) : httpGet(url, {{"User-Agent", APP_NAME " (+" APP_PAGE ")"}}, limit,
                [&](std::int64_t, std::int64_t total) { if (progress.cancelled || total > std::int64_t(limit)) throw std::runtime_error("받기 중단"); }, allowed);
            if (!file.empty() && file.size() <= limit && !progress.cancelled) return std::make_shared<Bytes>(std::move(file));
        } catch (const std::exception&) {}
        return {};
    };
    const auto read = [&](File file) -> std::shared_ptr<Picture> {
        if (!file || file->size() < 8 || file->size() > kLimit || progress.cancelled) return {};
        progress.gif = !still && (!std::memcmp(file->data(), "GIF", 3) || !std::memcmp(file->data() + 4, "ftyp", 4));
        return decode(std::move(file), large ? 1920 : 960, still, progress);
    };
    if (cached) return read(std::move(cached));
    if (link.youtube()) {
        if (auto p = read(get(large ? link.original : link.thumbnail))) return p;
        const auto root = "https://i.ytimg.com/vi/" + link.key.substr(8) + "/";
        if (large) if (auto p = read(get(root + "maxresdefault.jpg"))) return p;
        return read(get(root + "hqdefault.jpg"));
    }
    if (link.key.compare(0, 6, "album/") == 0) {
        auto file = get(link.thumbnail, 4u << 20);
        if (!file) return {};
        View page(reinterpret_cast<const char*>(file->data()), file->size());
        auto video = meta(page, "og:video"), image = meta(page, "og:image");
        if (!video.empty()) if (auto p = read(get(video))) return p;
        if (!image.empty()) if (auto p = read(get(image.substr(0, image.find('?'))))) return p;
        return read(get(firstImage(page)));
    }
    if (link.key.compare(0, 2, "x/") == 0) {
        auto file = get(link.thumbnail, 1u << 20);
        if (!file) return {};
        auto json = Json::parse(View(reinterpret_cast<const char*>(file->data()), file->size()));
        const auto& tweet = json.at("tweet");
        if (tweet.boolean("possibly_sensitive", false)) return {};
        const auto& media = tweet.at("media");
        const auto first = [&](const char* key) -> const Json* {
            const auto* items = media.find(key);
            return items && items->is(Json::Type::Array) && !items->items().empty() ? &items->items().front() : nullptr;
        };
        if (auto photo = first("photos")) if (auto p = read(get(photo->string("url", "")))) return p;
        if (auto video = first("videos")) {
            if (video->string("type", "") == "gif") {
                progress.gif = !still;
                if (auto p = read(get(video->string("url", "")))) return p;
            }
            if (auto p = read(get(video->string("thumbnail_url", "")))) return p;
        }
        if (auto mosaic = media.find("mosaic")) if (auto formats = mosaic->find("formats"))
            for (auto name : {"jpeg", "webp"}) if (auto p = read(get(formats->string(name, "")))) return p;
        if (auto ext = media.find("external")) return read(get(ext->string("thumbnail_url", "")));
        return {};
    }
    auto url = large ? link.original : link.thumbnail;
    if (url.size() > 5 && url.substr(url.size() - 5) == ".gifv") url.replace(url.size() - 5, 5, ".mp4");
    if (url.size() > 4 && (url.substr(url.size() - 4) == ".gif" || url.substr(url.size() - 4) == ".mp4")) progress.gif = !still;
    if (auto p = read(get(url))) return p;
    if (url != link.original && link.original.find(".gifv") == std::string::npos) return read(get(link.original));
    return {};
}

void LinkPreviews::discard(Entry& e) {
    if (e.preview.progress) e.preview.progress->cancelled = true;
    e.preview.picture.reset();
}
const LinkPreviews::Preview* LinkPreviews::lookup(const Link& link, bool large) const {
    auto it = all.find(nameOf(link, large));
    return it == all.end() ? nullptr : &it->second.preview;
}
const LinkPreviews::Preview& LinkPreviews::get(const Link& link, std::int64_t now, bool large, bool fresh) {
    const auto key = nameOf(link, large);
    auto it = all.find(key);
    const auto& config = book->config;
    if (it != all.end() && (it->second.still != config.gifAsStatic ||
        (fresh && it->second.preview.state != Preview::Loading && (it->second.preview.failed() || !config.cacheEnabled ||
            !book->cache.count(key) || !it->second.preview.picture->file)))) {
        discard(it->second), all.erase(it), it = all.end();
    }
    if (it == all.end()) {
        if (large) for (auto i = all.begin(); i != all.end();) {
            if (i->second.large) discard(i->second), i = all.erase(i);
            else ++i;
        }
        if (all.size() >= kSlots) {
            auto old = std::min_element(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.second.rank < b.second.rank; });
            discard(old->second), all.erase(old);
        }
        bool used[kSlots]{};
        for (auto& item : all) used[item.second.slot] = true;
        it = all.try_emplace(key).first;
        Entry& e = it->second;
        e.slot = int(std::find(std::begin(used), std::end(used), false) - used);
        e.preview.texture = "equilient:preview/" + std::to_string(e.slot);
        e.link = link, e.large = large, e.still = config.gifAsStatic, e.since = now;
        pending = true;
    }
    it->second.used = now, it->second.rank = ++serial;
    return it->second.preview;
}
const LinkPreviews::Preview& LinkPreviews::visible(const Link& link, std::int64_t now, bool large, bool poster, bool covered) {
    const Preview& p = get(link, now, large);
    if (p.picture && upload) {
        auto& e = all.at(nameOf(link, large));
        const int index = poster ? 0 : p.picture->index(now);
        if (index != e.uploaded && (!covered || e.uploaded < 0)) upload(p.texture, p.picture->frames[index]), e.uploaded = index;
    }
    return p;
}
void LinkPreviews::reload(Upload send) {
    upload = std::move(send);
    for (auto& pair : all) pair.second.uploaded = -1;
}
void LinkPreviews::clear() {
    for (auto& pair : all) discard(pair.second);
    all.clear(), jobs.clear(), pending = false;
}

bool LinkPreviews::poll(std::int64_t now) {
    bool changed = false;
    const auto& config = book->config;
    for (auto& item : all) {
        auto& e = item.second;
        auto& p = e.preview;
        if (p.state != Preview::Loading || now - e.since < config.loadTimeoutSeconds * 1000LL) continue;
        if (p.progress) p.progress->cancelled = true;
        changed = true;
        if (!p.retry && config.timeoutBehavior == PreviewConfig::RETRY_ONCE)
            p.retry = true, e.started = false, e.since = now;
        else p.state = Preview::TimedOut, p.completed = now;
    }
    for (auto job = jobs.begin(); job != jobs.end();) {
        if (job->task.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++job; continue; }
        auto it = all.find(job->key);
        if (!job->progress->cancelled && it != all.end() && it->second.preview.progress == job->progress) {
            Preview& p = it->second.preview;
            try { p.picture = job->task.get(); } catch (const std::exception&) {}
            p.completed = now, p.state = p.picture ? Preview::Ready : Preview::Failed;
            if (p.picture) {
                p.width = p.picture->frames.front().width, p.height = p.picture->frames.front().height;
                if (config.cacheEnabled && job->generation == book->generation) book->keep(job->key, p.picture->file);
            }
            changed = true;
        }
        job = jobs.erase(job);
    }
    std::size_t total = 0;
    for (auto i = all.begin(); i != all.end();) {
        auto& e = i->second;
        if (now - e.used > 30000 && e.preview.state != Preview::Loading) {
            discard(e), i = all.erase(i);
        } else {
            if (e.preview.picture) total += e.preview.picture->bytes();
            ++i;
        }
    }
    while (total > kDecoded) {
        auto old = all.end();
        for (auto i = all.begin(); i != all.end(); ++i) {
            const auto& e = i->second;
            if (!e.large && e.preview.picture && e.preview.picture->file && (old == all.end() || e.rank < old->second.rank)) old = i;
        }
        if (old == all.end()) break;
        auto& e = old->second;
        auto& pic = e.preview.picture;
        total -= pic->bytes();
        if (now - e.used > 1000) discard(e), all.erase(old);
        else {
            // 보이는 것까지 버리면 프레임마다 다시 받게 된다.
            auto first = std::make_shared<Picture>();
            first->frames.push_back(pic->frames.front());
            pic = std::move(first), e.uploaded = -1, total += pic->bytes();
        }
    }
    pending = false;
    for (;;) {
        auto next = all.end();
        for (auto i = all.begin(); i != all.end(); ++i)
            if (!i->second.started && i->second.preview.state == Preview::Loading && (next == all.end() || i->second.rank > next->second.rank)) next = i;
        if (next == all.end()) break;
        if (jobs.size() >= 4 || workers >= 4) { pending = true; break; }
        Entry& e = next->second;
        auto progress = e.preview.progress = std::make_shared<Progress>();
        auto cached = book->cache.find(next->first);
        if (cached == book->cache.end() && e.large && !e.link.youtube() && (e.link.key.compare(0, 6, "imgur/") || e.link.thumbnail.find(".mp4") != std::string::npos))
            cached = book->cache.find(e.link.thumbnail);
        File raw = config.cacheEnabled && cached != book->cache.end() ? cached->second : nullptr;
        e.started = true;
        ++workers;
        try {
            auto work = background([link = e.link, large = e.large, still = e.still, raw, progress, net = network] {
                struct Done { ~Done() { --workers; } } done;
                return fetch(link, large, still, raw, *progress, net);
            });
            jobs.push_back({next->first, progress, std::move(work), book->generation});
        } catch (const std::system_error&) {
            --workers, e.preview.state = Preview::Failed, e.preview.completed = now, changed = true;
        }
    }
    return changed;
}
}  // namespace mc
