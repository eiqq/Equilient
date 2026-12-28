#include "video_player.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <wrl.h>
#include "../third_party/webview2/WebView2.h"
#include "../third_party/webview2/WebView2EnvironmentOptions.h"

#include <cstdio>
#include <fstream>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")

namespace mc {
namespace {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

// 유튜브는 임베드하는 쪽이 누구인지(Referer) 알려 주기를 바란다. 그래서 문자열이 아니라 우리 주소의 페이지로 연다
constexpr wchar_t kHost[] = L"equilient.player";
constexpr char kPage[] = R"page(<!doctype html><meta charset="utf-8"><meta name="referrer" content="strict-origin-when-cross-origin">
<style>html,body,#p{margin:0;width:100%;height:100%;background:#000;overflow:hidden}</style><div id="p"></div>
<script>
const q = new URLSearchParams(location.search), say = s => chrome.webview.postMessage(s);
let player;
function onYouTubeIframeAPIReady() {
  player = new YT.Player('p', {width: '100%', height: '100%', videoId: q.get('v'), host: 'https://www.youtube-nocookie.com', playerVars: {autoplay: 1, playsinline: 1, rel: 0, start: +q.get('start')},
    events: {onReady: e => { e.target.setVolume(+q.get('volume')); e.target.playVideo(); }, onStateChange: e => say('state ' + e.data), onError: e => say('error ' + e.data)}});
}
chrome.webview.addEventListener('message', e => {
  if (!player || !player.setVolume) return;
  if (e.data == 'show') player.playVideo();
  else if (e.data == 'hide') player.pauseVideo();
  else player.setVolume(+e.data), setTimeout(() => say('volume ' + player.getVolume()), 200);
});
</script><script src="https://www.youtube.com/iframe_api" onerror="say('error load')"></script>
)page";

std::string utf8(const wchar_t* s) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(std::max(1, n)) - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}
struct Text {  // WebView2 가 준 글. CoTaskMemFree 로 돌려준다
    wchar_t* s = nullptr;
    ~Text() { CoTaskMemFree(s); }
    std::string get() const { return s ? utf8(s) : ""; }
};

}  // namespace

struct VideoPlayer::Impl : std::enable_shared_from_this<VideoPlayer::Impl> {
    HWND window;
    std::filesystem::path loader, folder;
    HMODULE dll = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    std::function<void(const std::string&)>* link = nullptr;
    std::wstring address;
    RECT at{};
    bool shown = false;
    State state = State::Closed;
    int volume = 0, heard = -1;
    int turn = 0;  // 닫은 뒤에 늦게 온 답을 버린다

    void open() {
        namespace fs = std::filesystem;
        std::error_code error;
        fs::create_directories(folder / "page", error);
        std::ofstream(folder / "page/player.html", std::ios::binary) << kPage;
        if (!dll) dll = LoadLibraryW(fs::absolute(loader).c_str());
        using Create = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
        const auto create = dll ? reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(dll, "CreateCoreWebView2EnvironmentWithOptions"))) : nullptr;
        const auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        options->put_AdditionalBrowserArguments(L"--autoplay-policy=no-user-gesture-required");  // 게임에서 이미 눌렀다. 페이지는 그것을 모른다
        options->put_TargetCompatibleBrowserVersion(L"100.0.0.0");
        const auto then = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([weak = weak_from_this(), mine = turn](HRESULT r, ICoreWebView2Environment* environment) -> HRESULT {
            const auto self = weak.lock();
            if (!self || self->turn != mine) return S_OK;
            if (FAILED(r)) return self->fail("환경", r);
            r = environment->CreateCoreWebView2Controller(self->window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([weak, mine](HRESULT made, ICoreWebView2Controller* c) -> HRESULT {
                const auto me = weak.lock();
                if (!me || me->turn != mine) return c ? c->Close() : S_OK;
                return FAILED(made) ? me->fail("화면", made) : me->ready(c);
            }).Get());
            return FAILED(r) ? self->fail("화면", r) : S_OK;
        });
        const HRESULT r = create ? create(nullptr, folder.c_str(), options.Get(), then.Get()) : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        if (FAILED(r)) fail("WebView2", r);
    }

    HRESULT fail(const char* what, HRESULT r) {
        std::fprintf(stderr, "영상을 띄우지 못함: %s 0x%08lx\n", what, static_cast<unsigned long>(r));
        close(), state = State::Failed;
        return S_OK;
    }

    HRESULT ready(ICoreWebView2Controller* c) {
        controller = c;
        ComPtr<ICoreWebView2_3> hosts;
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(c->get_CoreWebView2(&view)) || FAILED(view.As(&hosts)) || FAILED(view->get_Settings(&settings))) return fail("설정", E_NOINTERFACE);
        settings->put_AreDefaultContextMenusEnabled(FALSE), settings->put_AreDevToolsEnabled(FALSE), settings->put_IsStatusBarEnabled(FALSE), settings->put_IsZoomControlEnabled(FALSE);
        hosts->SetVirtualHostNameToFolderMapping(kHost, (folder / "page").c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
        EventRegistrationToken token;
        const auto weak = weak_from_this();
        view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([weak](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* e) -> HRESULT {
            Text message;
            const auto self = weak.lock();
            if (!self || FAILED(e->TryGetWebMessageAsString(&message.s))) return S_OK;
            const std::string s = message.get();
            if (s == "state 1") self->state = State::Playing, self->say(self->volume);  // 켜지는 동안 바꾼 음량까지
            else if (s.compare(0, 7, "volume ") == 0) self->heard = std::atoi(s.c_str() + 7);
            else if (s == "state 0") self->state = State::Ended;
            else if (s.compare(0, 6, "error ") == 0) std::fprintf(stderr, "영상을 띄우지 못함: %s\n", s.c_str()), self->state = State::Failed;
            return S_OK;
        }).Get(), &token);
        view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([weak](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* e) -> HRESULT {  // 제목이나 로고를 눌렀다
            Text url;
            e->put_Handled(TRUE);
            if (const auto self = weak.lock(); self && self->link && *self->link && SUCCEEDED(e->get_Uri(&url.s))) (*self->link)(url.get());
            return S_OK;
        }).Get(), &token);
        view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([weak](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
            if (const auto self = weak.lock()) self->state = State::Failed;
            return S_OK;
        }).Get(), &token);
        c->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>([weak](ICoreWebView2Controller*, IUnknown*) -> HRESULT {  // 키보드는 게임의 것이다
            if (const auto self = weak.lock()) SetFocus(self->window);
            return S_OK;
        }).Get(), &token);
        c->put_Bounds(at), c->put_IsVisible(shown);
        view->Navigate(address.c_str());
        return S_OK;
    }

    void say(int percent) { if (view) view->PostWebMessageAsString(std::to_wstring(percent).c_str()); }

    void close() {
        turn++, heard = -1;
        view.Reset();
        if (controller) controller->Close();
        controller.Reset();
        state = State::Closed;
    }
};

VideoPlayer::VideoPlayer(void* window, std::filesystem::path loader, std::filesystem::path folder) : d(std::make_shared<Impl>()) {
    d->window = static_cast<HWND>(window), d->loader = std::move(loader), d->folder = std::move(folder), d->link = &link;
}
VideoPlayer::~VideoPlayer() { d->close(), d->link = nullptr; }

void VideoPlayer::play(const std::string& id, int start, int volume) {
    d->close();
    d->state = State::Opening, d->volume = volume;
    d->address = L"https://" + std::wstring(kHost) + L"/player.html?v=" + std::wstring(id.begin(), id.end()) + L"&start=" + std::to_wstring(start) + L"&volume=" + std::to_wstring(volume);
    d->open();
}

void VideoPlayer::place(int x, int y, int w, int h, bool visible) {
    const RECT r{x, y, x + w, y + h};
    if (d->controller && !EqualRect(&r, &d->at)) d->controller->put_Bounds(r);
    if (d->controller && visible != d->shown) d->controller->put_IsVisible(visible), d->view->PostWebMessageAsString(visible ? L"show" : L"hide");
    d->at = r, d->shown = visible;
}

void VideoPlayer::setVolume(int percent) { if (std::exchange(d->volume, percent) != percent) d->say(percent); }
int VideoPlayer::heard() const { return d->heard; }
void VideoPlayer::stop() { if (d->state != State::Closed) d->close(); }
VideoPlayer::State VideoPlayer::state() const { return d->state; }

}  // namespace mc
