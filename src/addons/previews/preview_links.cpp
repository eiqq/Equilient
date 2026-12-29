#include "link_previews.h"
#include "../../widgets.h"

#include <algorithm>
#include <charconv>

namespace mc {
namespace {
using View = std::string_view;
using Link = LinkPreviews::Link;
bool take(View& s, View p) {
    if (s.substr(0, p.size()) != p) return false;
    s.remove_prefix(p.size());
    return true;
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool word(char c) { return digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
std::string id(View& s, bool dash = false) {
    std::size_t n = 0;
    while (n < s.size() && (word(s[n]) || (dash && s[n] == '-'))) ++n;
    auto part = s.substr(0, n);
    s.remove_prefix(n);
    return n <= 256 ? std::string(part) : "";
}
int startTime(View text) {
    for (std::size_t n = 0; n < text.size(); ++n) if (text[n] == '?' || text[n] == '&') {
        auto rest = text.substr(n + 1);
        if ((!take(rest, "t=") && !take(rest, "start=")) || rest.empty() || !digit(rest.front())) continue;
        int value = 0;
        return std::from_chars(rest.data(), rest.data() + rest.size(), value).ec == std::errc{} ? value : 0;
    }
    return 0;
}
Link match(View text, const PreviewConfig& config) {
    Link album, youtube, twitter;
    for (std::size_t n = 0; n < text.size(); ++n) {
        View s = text.substr(n);
        const auto found = [&](Link link) {
            if (config.displayMode == PreviewConfig::HOVER) {
                auto part = text.substr(n);
                link.token = part.substr(0, part.find_first_of(" \r\n\t<>\"()[]"));
            }
            return link;
        };
        const bool scheme = take(s, "https://") || take(s, "http://");
        if (n && !scheme && (word(text[n - 1]) || View("./@=-").find(text[n - 1]) != View::npos)) continue;
        if (n && scheme && View("/@=").find(text[n - 1]) != View::npos) continue;
        take(s, "www.");
        take(s, "mobile.") || take(s, "music.") || take(s, "m.");
        if (take(s, "i.imgur.com/") || take(s, "imgur.com/")) {
            const bool gallery = take(s, "gallery/");
            if (gallery || take(s, "a/")) {
                const auto slug = id(s, true);
                if (!slug.empty() && album.key.empty()) {
                    const auto url = "https://imgur.com/a/" + slug.substr(slug.rfind('-') + 1);
                    album = found({std::string(gallery ? "album/gallery/" : "album/a/") + slug, url, {}, url, url});
                }
                continue;
            }
            auto hash = id(s);
            if (hash.size() < 5) continue;
            if ((hash.size() == 6 || hash.size() == 8) && View("sbtmlh").find(hash.back()) != View::npos) hash.pop_back();
            auto ext = take(s, ".") ? id(s) : "";
            if (ext.empty()) ext = "jpg";
            const std::string root = "https://i.imgur.com/" + hash, original = root + "." + ext;
            const bool video = ext == "gifv" || ext == "mp4";
            return found({"imgur/" + hash, original, {}, video ? root + ".mp4" : root + "l." + ext, original});
        }
        if (config.youtubePreview && youtube.key.empty()) {
            auto path = s;
            bool video = take(path, "youtu.be/");
            if (take(path, "youtube.com/")) {
                video = take(path, "shorts/") || take(path, "live/") || take(path, "embed/");
                if (take(path, "watch?")) {
                    path = path.substr(0, path.find_first_of(" \t\r\n#\"<>"));
                    while (!path.empty()) {
                        if (take(path, "v=")) { video = true; break; }
                        auto amp = path.find('&');
                        if (amp == path.npos) break;
                        path.remove_prefix(amp + 1);
                    }
                }
            }
            if (video) {
                const auto hash = id(path, true);
                if (hash.size() != 11) continue;
                const std::string root = "https://img.youtube.com/vi/" + hash;
                youtube = found({"youtube/" + hash, "https://www.youtube.com/watch?v=" + hash, {}, root + "/hqdefault.jpg", root + "/maxresdefault.jpg", startTime(text)});
                continue;
            }
        }
        if (config.twitterPreview && twitter.key.empty() && (take(s, "x.com/") || take(s, "twitter.com/") || take(s, "fxtwitter.com/") ||
            take(s, "vxtwitter.com/") || take(s, "fixupx.com/") || take(s, "fixvx.com/"))) {
            auto user = id(s);
            if (user == "i" && take(s, "/web")) user = "i/web";
            if (user.empty() || !take(s, "/status/")) continue;
            auto number = id(s);
            if (number.empty() || number.size() > 20 || !std::all_of(number.begin(), number.end(), digit)) continue;
            const auto url = "https://x.com/" + user + "/status/" + number;
            const auto api = "https://api.fxtwitter.com/" + (user == "i/web" ? "" : user + "/") + "status/" + number;
            twitter = found({"x/" + number, url, {}, api, url});
        }
    }
    return !album.key.empty() ? album : !youtube.key.empty() ? youtube : twitter;
}
}  // namespace

LinkPreviews::Link LinkPreviews::parse(View text, const PreviewConfig& config) {
    if (!config.previewEnabled || config.blocks(text)) return {};
    Link link = match(text, config);
    if (!link.key.empty()) link.text = text;
    return link;
}

LinkPreviews::Link LinkPreviews::find(const Component& message, const Language& language, const PreviewConfig& config) {
    if (!config.previewEnabled) return {};
    auto parts = flatten(message, language);
    std::u16string plain;
    for (const auto& p : parts) plain += p.text;
    const auto text = widgets::utf8(plain);
    if (config.blocks(text)) return {};
    Link link = match(text, config);
    if (link.key.empty()) for (const auto& p : parts) if (p.style.clickEvent) {
        std::string event;
        for (const auto& f : p.style.clickEvent->fields) if (f.second.type == Nbt::String) event += f.second.text + "\n";
        link = match(event, config);
        if (!link.key.empty()) break;
    }
    if (!link.key.empty()) link.text = text;
    return link;
}

bool LinkPreviews::allowed(View url) {
    if (url.size() > 8192 || !take(url, "https://")) return false;
    for (unsigned char c : url) if (c < 33 || c == 127 || c == '\\') return false;
    const auto slash = url.find('/');
    if (slash == url.npos) return false;
    const auto host = url.substr(0, slash);
    for (auto name : {"i.imgur.com", "imgur.com", "img.youtube.com", "i.ytimg.com", "api.fxtwitter.com", "pbs.twimg.com", "video.twimg.com"})
        if (host == name) return true;
    return false;
}
}  // namespace mc
