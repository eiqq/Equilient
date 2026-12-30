#include "video_player.h"
#include "offscreen_view.h"
#include "../log.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <wrl.h>
#include "../../third_party/webview2/WebView2.h"
#include "../../third_party/webview2/WebView2EnvironmentOptions.h"

#include <atomic>
#include <cstdio>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "gdi32.lib")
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
  player = new YT.Player('p', {width: '100%', height: '100%', videoId: q.get('v'), host: 'https://www.youtube-nocookie.com', playerVars: {autoplay: 1, playsinline: 1, rel: 0, fs: 0, disablekb: 1, start: +q.get('start'), ...(q.get('cc') ? {cc_load_policy: 1, cc_lang_pref: q.get('cc')} : {})},
    events: {onReady: e => { e.target.setVolume(+q.get('volume')); e.target.playVideo(); }, onStateChange: e => say('state ' + e.data), onError: e => say('error ' + e.data)}});
}
chrome.webview.addEventListener('message', e => {
  if (!player || !player.setVolume) return;
  if (e.data == 'show') player.playVideo();
  else if (e.data == 'hide') player.pauseVideo();
  else if (e.data.startsWith('seek ')) player.seekTo(+e.data.slice(5), true);
  else player.setVolume(+e.data), setTimeout(() => say('volume ' + player.getVolume()), 200);
});
setInterval(() => player && player.getCurrentTime && say('time ' + player.getCurrentTime()), 250);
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
    HWND game;
    std::filesystem::path loader, folder;
    std::atomic<State> state{State::Closed};
    std::atomic<int> heard{-1};
    std::atomic<int> error{0};
    std::atomic<bool> prepared{false};
    std::atomic<double> at_{-1};       // 페이지가 알려 준 자리(초)와 그때
    std::atomic<ULONGLONG> heardAt{0};
    std::mutex painting;  // 아래 둘
    Image fresh;
    bool painted = false;
    std::mutex lock;  // 아래 셋
    std::vector<std::function<void()>> jobs;
    std::string clicked;
    bool working = false;

    // ---- 게임 쪽이 마지막으로 시킨 것
    RECT asked{};
    bool wanted = false;
    int loud = -1;

    // ---- 여기부터는 일하는 스레드만 만진다
    HWND window = nullptr;  // 게임 창의 자식. 이 안에 브라우저를 둔다
    HMODULE dll = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    std::wstring address;
    RECT at{};  // 창을 만들기 전에 정해 줄 수도 있고, 다음 영상도 그 자리를 이어 쓴다
    bool shown = false;
    int volume = 0;
    int high = 0;                          // 그림으로 그릴 때의 높이
    std::unique_ptr<OffscreenView> canvas;
    Image spare;
    int turn = 0;  // 닫은 뒤에 늦게 온 답을 버린다
    bool leaving = false;

    void ask(std::function<void()> job) {
        const std::lock_guard<std::mutex> hold(lock);
        jobs.push_back(std::move(job));
        if (!std::exchange(working, true)) std::thread([self = shared_from_this()] { self->work(); }).detach();  // 다 닫을 때까지 스스로 살아 있는다
    }
    void work() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        while (!leaving) {
            std::vector<std::function<void()>> now;
            {
                const std::lock_guard<std::mutex> hold(lock);
                now.swap(jobs);
            }
            for (const auto& job : now) try { job(); } catch (const std::exception&) { fail("player", E_FAIL); }
            MsgWaitForMultipleObjectsEx(0, nullptr, 8, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) TranslateMessage(&m), DispatchMessageW(&m);
            if (canvas && canvas->poll(spare)) {
                const std::lock_guard<std::mutex> hold(painting);
                std::swap(spare, fresh), painted = true;
            }
        }
        close();
        CoUninitialize();
    }

    void open() {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!window) {
            WNDCLASSW c{};
            c.lpfnWndProc = DefWindowProcW, c.lpszClassName = L"EquilientVideo", c.hInstance = GetModuleHandleW(nullptr), c.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            RegisterClassW(&c);
            window = CreateWindowExW(WS_EX_NOACTIVATE, c.lpszClassName, L"", WS_CHILD | WS_CLIPCHILDREN | (shown && !high ? WS_VISIBLE : 0), at.left, at.top, at.right - at.left, at.bottom - at.top, game, nullptr, c.hInstance, nullptr);
            if (!window) return void(fail("window", HRESULT_FROM_WIN32(GetLastError())));
        }
        fs::create_directories(folder / "page", ec);
        if (ec) return void(fail("folder", E_FAIL));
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
            if (FAILED(r)) return self->fail("environment", r);
            if (self->high) {
                ComPtr<ICoreWebView2Environment3> newer;
                if (FAILED(environment->QueryInterface(IID_PPV_ARGS(&newer)))) return self->fail("version", E_NOINTERFACE);
                r = newer->CreateCoreWebView2CompositionController(self->window, Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>([weak, mine](HRESULT made, ICoreWebView2CompositionController* c) -> HRESULT {
                    const auto me = weak.lock();
                    ComPtr<ICoreWebView2Controller> plain;
                    if (c) c->QueryInterface(IID_PPV_ARGS(&plain));
                    if (!me || me->turn != mine) return plain ? plain->Close() : S_OK;
                    if (FAILED(made) || !plain) return me->fail("controller", FAILED(made) ? made : E_NOINTERFACE);
                    try {
                        me->canvas = std::make_unique<OffscreenView>(me->high * 16 / 9, me->high);
                    } catch (const std::exception& e) {
                        plain->Close();
                        return me->fail(e.what(), E_FAIL);
                    }
                    c->put_RootVisualTarget(me->canvas->target());
                    return me->ready(plain.Get());
                }).Get());
                return FAILED(r) ? self->fail("controller", r) : S_OK;
            }
            r = environment->CreateCoreWebView2Controller(self->window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([weak, mine](HRESULT made, ICoreWebView2Controller* c) -> HRESULT {
                const auto me = weak.lock();
                if (!me || me->turn != mine) return c ? c->Close() : S_OK;
                return FAILED(made) ? me->fail("controller", made) : me->ready(c);
            }).Get());
            return FAILED(r) ? self->fail("controller", r) : S_OK;
        });
        const HRESULT r = create ? create(nullptr, folder.c_str(), options.Get(), then.Get()) : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        if (FAILED(r)) fail("WebView2", r);
    }

    HRESULT fail(const char* what, HRESULT r) {
        logWarn("Could not open the video player: %s 0x%08lx", what, static_cast<unsigned long>(r));
        close(), error = -1, state = State::Failed;
        return S_OK;
    }

    HRESULT ready(ICoreWebView2Controller* c) {
        controller = c;
        ComPtr<ICoreWebView2_3> hosts;
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(c->get_CoreWebView2(&view)) || FAILED(view.As(&hosts)) || FAILED(view->get_Settings(&settings))) return fail("settings", E_NOINTERFACE);
        if (ComPtr<ICoreWebView2Controller2> look; SUCCEEDED(controller.As(&look))) look->put_DefaultBackgroundColor({255, 0, 0, 0});  // 페이지가 뜨기 전에 하얗게 번쩍이지 않게
        settings->put_AreDefaultContextMenusEnabled(FALSE), settings->put_AreDevToolsEnabled(FALSE), settings->put_IsStatusBarEnabled(FALSE), settings->put_IsZoomControlEnabled(FALSE);
        hosts->SetVirtualHostNameToFolderMapping(kHost, (folder / "page").c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
        EventRegistrationToken token;
        const auto weak = weak_from_this();
        view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([weak, mine = turn](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* e) -> HRESULT {
            Text message;
            const auto self = weak.lock();
            if (!self || self->turn != mine || FAILED(e->TryGetWebMessageAsString(&message.s))) return S_OK;
            const std::string s = message.get();
            if (s == "state 1") self->state = State::Playing, self->say(self->volume);  // 켜지는 동안 바꾼 음량까지
            else if (s.compare(0, 7, "volume ") == 0) self->heard = std::atoi(s.c_str() + 7);
            else if (s == "state 2") self->state = State::Paused;
            else if (s == "state 0") self->state = State::Ended;
            else if (s.compare(0, 5, "time ") == 0) self->at_ = std::atof(s.c_str() + 5), self->heardAt = GetTickCount64();
            else if (s.compare(0, 6, "error ") == 0) self->error = std::atoi(s.c_str() + 6), self->state = State::Failed;
            return S_OK;
        }).Get(), &token);
        view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([weak](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* e) -> HRESULT {  // 제목이나 로고를 눌렀다
            Text url;
            e->put_Handled(TRUE);
            BOOL initiated = FALSE;
            if (const auto self = weak.lock(); self && SUCCEEDED(e->get_IsUserInitiated(&initiated)) && initiated && SUCCEEDED(e->get_Uri(&url.s))) {
                const std::lock_guard<std::mutex> hold(self->lock);
                self->clicked = url.get();
            }
            return S_OK;
        }).Get(), &token);
        view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([weak](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* e) -> HRESULT {
            Text url;
            const auto self = weak.lock();
            if (!self || FAILED(e->get_Uri(&url.s)) || !url.s || self->address != url.s) e->put_Cancel(TRUE);
            return S_OK;
        }).Get(), &token);
        view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([weak, mine = turn](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
            if (const auto self = weak.lock(); self && self->turn == mine) self->error = -2, self->state = State::Failed;
            return S_OK;
        }).Get(), &token);
        c->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>([weak](ICoreWebView2Controller*, IUnknown*) -> HRESULT {  // 키보드는 게임의 것이다
            if (const auto self = weak.lock()) SetFocus(self->game);
            return S_OK;
        }).Get(), &token);
        fill(), c->put_IsVisible(shown);
        prepared = true;
        if (FAILED(view->Navigate(address.c_str()))) return fail("page", E_FAIL);
        return S_OK;
    }

    void fill() {
        RECT r{};
        GetClientRect(window, &r);
        if (ComPtr<ICoreWebView2Controller3> scale; high && controller && SUCCEEDED(controller.As(&scale))) {  // 모니터의 배율과 상관없이 점 하나가 한 픽셀
            r = {0, 0, high * 16 / 9, high};
            scale->put_BoundsMode(COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS), scale->put_ShouldDetectMonitorScaleChanges(FALSE), scale->put_RasterizationScale(1);
        }
        if (controller) controller->put_Bounds(r);
    }
    void move(RECT r, bool visible) {
        at = r;
        if (window && !high) SetWindowPos(window, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE), fill();
        if (std::exchange(shown, visible) == visible || !window) return;
        if (!high) ShowWindow(window, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (controller) controller->put_IsVisible(visible), view->PostWebMessageAsString(visible ? L"show" : L"hide");
    }
    void say(int percent) { if (view) view->PostWebMessageAsString(std::to_wstring(percent).c_str()); }

    void close() {
        turn++, heard = -1, at_ = -1;
        view.Reset();
        if (window) DestroyWindow(std::exchange(window, nullptr));  // 창부터 치운다. 브라우저가 다 닫히기를 기다리지 않는다
        if (controller) controller->Close();
        controller.Reset(), canvas.reset();
        const std::lock_guard<std::mutex> hold(painting);
        painted = false;
    }
};

VideoPlayer::VideoPlayer(void* window, std::filesystem::path loader, std::filesystem::path folder, int picture) : d(std::make_shared<Impl>()) {
    d->high = picture, d->game = static_cast<HWND>(window), d->loader = std::move(loader), d->folder = std::move(folder);
}
VideoPlayer::~VideoPlayer() {
    d->state = State::Closed;
    if (d->working) d->ask([i = d.get()] { i->leaving = true; });
}

void VideoPlayer::play(const std::string& id, int start, int volume, const std::string& captions) {
    if (id.size() != 11 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != id.npos) {
        stop(), d->state = State::Failed;
        return;
    }
    d->prepared = false, d->error = 0;
    d->state = State::Opening, d->heard = -1, d->loud = volume;
    d->ask([i = d.get(), volume, address = L"https://" + std::wstring(kHost) + L"/player.html?v=" + std::wstring(id.begin(), id.end()) + L"&start=" + std::to_wstring(start) + L"&volume=" + std::to_wstring(volume) + L"&cc=" + std::wstring(captions.begin(), captions.end())] {
        i->close();
        i->volume = volume, i->address = address;
        i->open();
    });
}

void VideoPlayer::place(int x, int y, int w, int h, bool visible) {
    const RECT r{x, y, x + w, y + h};
    if (EqualRect(&r, &d->asked) && visible == d->wanted) return;
    d->asked = r, d->wanted = visible;
    d->ask([i = d.get(), r, visible] { i->move(r, visible); });
}

void VideoPlayer::stop() {
    if (d->state.exchange(State::Closed) != State::Closed) d->ask([i = d.get()] { i->close(); });
}
void VideoPlayer::setVolume(int percent) {
    if (std::exchange(d->loud, percent) != percent) d->ask([i = d.get(), percent] { i->volume = percent, i->say(percent); });
}
int VideoPlayer::heard() const { return d->heard; }
bool VideoPlayer::picture(Image& out) {
    const std::lock_guard<std::mutex> hold(d->painting);
    if (!std::exchange(d->painted, false)) return false;
    return std::swap(out, d->fresh), true;
}
void VideoPlayer::seek(double seconds) {
    d->at_ = seconds, d->heardAt = GetTickCount64();
    d->ask([i = d.get(), seconds] { if (i->view) i->view->PostWebMessageAsString((L"seek " + std::to_wstring(seconds)).c_str()); });
}
double VideoPlayer::time() const {  // 페이지는 1초에 네 번 알려 준다. 그 사이는 흐른 만큼 더한다
    const double at = d->at_;
    return at < 0 || d->state != State::Playing ? at : at + double(std::min<ULONGLONG>(GetTickCount64() - d->heardAt, 500)) / 1000;
}
std::string VideoPlayer::takeLink() {
    const std::lock_guard<std::mutex> hold(d->lock);
    return std::exchange(d->clicked, {});
}
VideoPlayer::State VideoPlayer::state() const { return d->state; }
bool VideoPlayer::ready() const { return d->prepared; }
int VideoPlayer::error() const { return d->error; }

}  // namespace mc
