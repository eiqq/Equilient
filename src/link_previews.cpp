#include "link_previews.h"
#include "app_name.h"
#include "http.h"
#include "json.h"
#include "nbt.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace mc {
namespace {

bool starts(std::string_view s, std::string_view with) { return s.substr(0, with.size()) == with; }
std::string word(std::string_view s) {  // 앞에서부터 번호에 쓰는 글자만
    std::size_t n = 0;
    while (n < s.size() && ((s[n] | 32) >= 'a' && (s[n] | 32) <= 'z' || s[n] >= '0' && s[n] <= '9' || s[n] == '_' || s[n] == '-')) n++;
    return std::string(s.substr(0, n));
}
std::string imgur(std::string_view s) {  // 번호는 다섯이나 일곱 글자다. 하나 더 있으면 크기를 고르는 글자
    std::string id = word(s);
    if (id.size() == 6 || id.size() == 8) id.pop_back();
    return id.size() == 5 || id.size() == 7 ? id : "";
}

std::optional<Image> decode(const Bytes& data, int width, int height) {  // 윈도우의 디코더로 풀고, 크면 이 크기에 들게 줄인다 (stb 는 X 의 점진식 JPEG 를 못 푼다)
    using Microsoft::WRL::ComPtr;
    struct Com {
        HRESULT r = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Com() { if (SUCCEEDED(r)) CoUninitialize(); }
    } com;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICBitmapSource> source;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) || FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data.data()), DWORD(data.size()))) || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 8192 || h > 8192) return {};
    const double k = std::min({1.0, double(width) / w, double(height) / h});
    w = std::max(1u, UINT(w * k)), h = std::max(1u, UINT(h * k));
    Image out;
    out.width = int(w), out.height = int(h), out.rgba.resize(std::size_t(w) * h * 4);
    if (FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(frame.Get(), w, h, WICBitmapInterpolationModeFant)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, scaler.Get(), &source)) || FAILED(source->CopyPixels(nullptr, w * 4, UINT(out.rgba.size()), out.rgba.data()))) return {};
    return out;
}

Bytes grab(const std::string& url) { return httpGet(url, {{"User-Agent", APP_NAME " (+" APP_PAGE ")"}}, 4 << 20); }
std::string text(const Bytes& b) { return {b.begin(), b.end()}; }

std::optional<Image> fetch(const std::string& name) {
    const bool large = name[0] == '+';
    const std::string key = name.substr(large), size = large ? "h.jpg" : "l.jpg";
    const auto slash = key.find('/');
    const std::string site = key.substr(0, slash), id = key.substr(slash + 1), pictures = "https://i.imgur.com/";
    std::string url;
    if (site == "youtube") url = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg";
    else if (site == "imgur") url = pictures + id + size;
    else if (site == "album") {  // 페이지에 처음 나오는 그림
        const std::string page = text(grab("https://imgur.com/" + id));
        const auto at = page.find(pictures);
        const std::string first = at == page.npos ? "" : imgur(std::string_view(page).substr(at + pictures.size()));
        if (first.empty()) return {};
        url = pictures + first + size;
    } else {  // X 의 페이지에는 그림의 주소가 없다. FxTwitter 가 알려 준다
        const Json answer = Json::parse(text(grab("https://api.fxtwitter.com/status/" + id)));
        const Json& tweet = answer.at("tweet");
        if (tweet.boolean("possibly_sensitive", false)) return {};
        const Json* media = tweet.find("media");
        if (!media) return {};
        if (const Json* photos = media->find("photos"); photos && !photos->items().empty()) url = photos->items()[0].string("url", "");
        else if (const Json* videos = media->find("videos"); videos && !videos->items().empty()) url = videos->items()[0].string("thumbnail_url", "");
        if (!starts(url, "https://pbs.twimg.com/")) return {};
        url = url.substr(0, url.find('?')) + (large ? "?name=large" : "?name=small");
    }
    Bytes data;
    if (site == "youtube" && large) try { data = grab("https://i.ytimg.com/vi/" + id + "/maxresdefault.jpg"); } catch (const std::exception&) {}  // 없는 영상도 있다
    if (data.empty()) data = grab(url);
    auto image = decode(data, large ? 1920 : 480, large ? 1080 : 360);
    if (!image) throw std::runtime_error("그림을 풀 수 없음");
    if (site == "youtube" && image->width * 3 == image->height * 4) {  // 4:3 그림의 위아래 검은 띠
        const int band = image->height / 8;
        const auto row = std::ptrdiff_t(image->width) * 4;
        image->rgba.erase(image->rgba.end() - band * row, image->rgba.end());
        image->rgba.erase(image->rgba.begin(), image->rgba.begin() + band * row);
        image->height -= band * 2;
    }
    return image;
}

}  // namespace

LinkPreviews::LinkPreviews() : download(fetch) {}

std::string LinkPreviews::keyOf(std::string_view url) {
    if (const auto at = url.find("http"); at != url.npos) url.remove_prefix(at);
    for (const char* p : {"https://", "http://", "www.", "m.", "music.", "mobile."}) if (starts(url, p)) url.remove_prefix(std::string_view(p).size());
    const auto rest = [&](std::string_view p) { return starts(url, p) ? url.substr(p.size()) : std::string_view(); };
    std::string id;
    for (const char* p : {"youtu.be/", "youtube.com/shorts/", "youtube.com/live/", "youtube.com/embed/"}) if (id.empty()) id = word(rest(p));
    if (starts(url, "youtube.com/watch?"))
        for (const char* p : {"?v=", "&v="}) if (const auto at = url.find(p); at != url.npos) id = word(url.substr(at + 3));
    if (id.size() == 11) return "youtube/" + id;
    if (const auto path = rest("i.imgur.com/"); !path.empty()) return id = imgur(path), id.empty() ? "" : "imgur/" + id;
    if (const auto path = rest("imgur.com/"); !path.empty()) {
        for (const char* p : {"a/", "gallery/"}) if (starts(path, p)) return id = word(path.substr(std::string_view(p).size())), id.empty() ? "" : "album/" + (p + id);
        const auto slash = path.find('/');
        return id = slash == path.npos ? imgur(path) : "", id.empty() ? "" : "imgur/" + id;
    }
    for (const char* p : {"x.com/", "twitter.com/", "fxtwitter.com/", "vxtwitter.com/", "fixupx.com/", "fixvx.com/"})
        if (const auto path = rest(p); !path.empty())
            if (const auto at = path.find("/status/"); at != path.npos) {
                id = word(path.substr(at + 8));
                if (!id.empty() && id.size() <= 20 && id.find_first_not_of("0123456789") == id.npos) return "x/" + id;
            }
    return {};
}

LinkPreviews::Link LinkPreviews::find(const Component& message, const Language& language) {
    std::string plain;
    for (const TextPart& part : flatten(message, language)) {
        if (part.style.clickEvent && part.style.clickEvent->string("action") == "open_url") {
            const std::string url = part.style.clickEvent->string("url");
            if (std::string key = keyOf(url); !key.empty()) return {std::move(key), url};
        }
        for (const char16_t c : part.text) plain += c > 32 && c < 127 ? char(c) : ' ';
    }
    for (std::size_t at = 0; at < plain.size();) {
        const std::size_t end = std::min(plain.find(' ', at), plain.size());
        std::string url = plain.substr(at, end - at);
        at = end + 1;
        if (std::string key = keyOf(url); !key.empty()) {
            const auto http = url.find("http");
            return {std::move(key), http == url.npos ? "https://" + url : url.substr(http)};
        }
    }
    return {};
}

const LinkPreviews::Preview& LinkPreviews::get(const std::string& key) {
    auto it = all.find(key);
    if (it == all.end()) {
        if (key[0] == '+') for (auto e = all.begin(); e != all.end();) e = e->first[0] == '+' && !e->second.image.valid() ? all.erase(e) : std::next(e);  // 큰 것은 하나만 둔다
        bool taken[64] = {};
        if (all.size() >= std::size(taken)) {  // 가장 오래 안 쓴 것을 버린다. 받는 중인 것은 버리면 기다려야 하니 둔다
            auto old = all.end();
            for (auto e = all.begin(); e != all.end(); ++e) if (!e->second.image.valid() && (old == all.end() || e->second.used < old->second.used)) old = e;
            all.erase(old);
        }
        for (const auto& [name, e] : all) taken[e.slot] = true;
        it = all.try_emplace(key).first;
        it->second.slot = int(std::find(std::begin(taken), std::end(taken), false) - taken);
        it->second.preview.texture = "equilient:preview/" + std::to_string(it->second.slot);
        pending = true;
    }
    it->second.used = ++clock;
    return it->second.preview;
}

bool LinkPreviews::poll(const std::function<void(const std::string&, const Image&)>& upload) {
    bool changed = false;
    int running = 0;
    for (auto& [key, e] : all) {
        if (!e.image.valid()) continue;
        if (e.image.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { running++; continue; }
        std::optional<Image> image;
        try {
            image = e.image.get();
        } catch (const std::exception& error) {  // 못 받으면 없는 것으로 둔다
            std::fprintf(stderr, "링크의 그림을 못 받음: %s: %s\n", key.c_str(), error.what());
        }
        e.preview.state = image ? Preview::Ready : Preview::Failed;
        if (image) upload(e.preview.texture, *image), e.preview.width = image->width, e.preview.height = image->height, revision++;
        changed = true;
    }
    pending = running > 0;
    while (running < 4) {  // 한꺼번에 많이 올라와도 넷씩, 가장 새 것부터
        const std::pair<const std::string, Entry>* next = nullptr;
        for (const auto& e : all) if (!e.second.started && (!next || e.second.used > next->second.used)) next = &e;
        if (!next) break;
        Entry& e = all.at(next->first);
        e.started = true, e.image = std::async(std::launch::async, download, next->first), running++, pending = true;
    }
    return changed;
}

void LinkPreviews::clear() {
    for (auto it = all.begin(); it != all.end();) it->second.image.valid() ? ++it : it = all.erase(it);
}

}  // namespace mc
