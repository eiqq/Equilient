#include "script.h"
#include "../../menu_screens.h"

#include <atomic>
#include <list>
#include <thread>

namespace mc::addons::lua {

WebReply (*webTransport)(const WebRequest&) = httpWeb;

namespace {
constexpr std::size_t kUpload = 1u << 20, kDownload = 4u << 20, kFile = 64u << 20;
struct Result {
    WebReply reply;
    std::shared_ptr<PictureData> picture;
    const char* error = nullptr;
    std::atomic<bool> done{false};
};
struct Pending {
    WebRequest request;
    int fn, hops = 0;
    std::shared_ptr<Result> result;
};
std::string consent(const Running& r, const std::string& host) {
    return "webAllowed." + std::string(r.package.addon.id) + "." + host;
}
bool header(WebRequest& request, std::string key, std::string value, std::size_t& total) {
    if (key.empty() || key.size() > 128 || (total += key.size() + value.size() + 4) > 16384) return false;
    for (char& c : key) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789!#$%&'*+-.^_|`~") != key.npos) return false;
    static const std::set<std::string> fixed{"host", "cookie", "user-agent", "content-length", "connection", "transfer-encoding", "proxy-authorization", "proxy-connection"};
    if (fixed.count(key)) return false;
    for (unsigned char c : value) if (c < 32 || c > 126) return false;
    for (const auto& h : request.headers) if (h.first == key) return false;
    request.headers.emplace_back(std::move(key), std::move(value));
    return true;
}
int encodeBody(lua_State* l) {
    json(l, 1, *static_cast<std::string*>(lua_touserdata(l, 2)));
    return 0;
}
const char* options(lua_State* l, WebRequest& request) {
    std::size_t total = 0;
    if (option(l, 2, "headers")) {
        if (!lua_istable(l, -1)) return "invalid headers";
        for (lua_pushnil(l); lua_next(l, -2); lua_pop(l, 1)) {
            if (lua_type(l, -2) != LUA_TSTRING || lua_type(l, -1) != LUA_TSTRING ||
                lua_rawlen(l, -2) > 128 || lua_rawlen(l, -1) > 16384 ||
                !header(request, str(l, -2), str(l, -1), total)) return "invalid or reserved header";
        }
        lua_pop(l, 1);
    }
    if (!request.post) return nullptr;
    std::string type;
    if (option(l, 2, "method")) {
        static constexpr std::string_view kinds[] = {"POST", "PUT", "PATCH", "DELETE"};
        if (lua_type(l, -1) != LUA_TSTRING || std::find(std::begin(kinds), std::end(kinds), lua_tostring(l, -1)) == std::end(kinds)) return "invalid method";
        if (str(l, -1) != "POST") request.method = str(l, -1);
        lua_pop(l, 1);
    }
    if (option(l, 2, "file")) {  // 디스크의 파일에서 한 토막을 그대로. 메모리에 올리지 않는다
        if (option(l, 2, "json") || option(l, 2, "body")) return "choose json, body or file";
        if (!lua_istable(l, -1)) return "invalid file";
        const int at = lua_gettop(l);
        const auto number = [&](const char* key, std::uint64_t& out) {
            if (!option(l, at, key)) return true;
            int fine = 0;
            const auto n = lua_tointegerx(l, -1, &fine);
            lua_pop(l, 1);
            return fine && n >= 0 && (out = std::uint64_t(n), true);
        };
        std::uint64_t from = 0, size = ~0ull;
        if (!number("from", from) || !number("size", size) || !option(l, at, "path") || lua_type(l, -1) != LUA_TSTRING) return "invalid file";
        request.file.path = str(l, -1, 1024);
        lua_pushcfunction(l, sendFile), lua_insert(l, -2), lua_pushlightuserdata(l, &request.file);
        if (lua_pcall(l, 2, 0, 0) != LUA_OK || !request.file.handle) return "file not available";
        if (from > request.file.size || (size != ~0ull && size > request.file.size - from)) return "file is shorter";
        request.file.from = from, request.file.size = size;  // 적지 않았으면 보낼 때의 끝까지 (start)
        if (size != ~0ull && size > kFile) return "file part too large";
        request.file.handle.reset();  // 허락을 기다리는 동안 잡고 있지 않는다. 보낼 때 다시 연다 (start)
        if (option(l, 2, "type")) {
            if (lua_type(l, -1) != LUA_TSTRING || lua_rawlen(l, -1) > 256) return "invalid content type";
            type = str(l, -1);
        }
        return !type.empty() && !header(request, "content-type", type, total) ? "invalid content type" : nullptr;
    }
    if (request.method == "DELETE" && !option(l, 2, "json") && !option(l, 2, "body")) return nullptr;
    lua_settop(l, 3);
    if (option(l, 2, "json")) {
        if (option(l, 2, "body") || option(l, 2, "type")) return "choose json or body";
        // JSON 자체의 크기나 깊이 한도에 걸려도 답을 기다리는 함수에 알린다.
        lua_pushcfunction(l, safe<encodeBody>);
        lua_insert(l, -2);
        lua_pushlightuserdata(l, &request.body);
        if (lua_pcall(l, 2, 0, 0) != LUA_OK) return "invalid or oversized JSON";
        type = "application/json";
    } else {
        if (!option(l, 2, "body") || lua_type(l, -1) != LUA_TSTRING) return "expected json or body";
        if (lua_rawlen(l, -1) > kUpload) return "body too large";
        request.body = str(l, -1, kUpload);
        if (option(l, 2, "type")) {
            if (lua_type(l, -1) != LUA_TSTRING || lua_rawlen(l, -1) > 256) return "invalid content type";
            type = str(l, -1);
        }
    }
    if (request.body.size() > kUpload) return "body too large";
    if (!type.empty() && !header(request, "content-type", type, total)) return "invalid content type";
    return nullptr;
}
}  // namespace

struct Web {
    std::list<Pending> pending;
    std::deque<std::pair<int, const char*>> errors;
};

namespace {
template<bool post> int send(lua_State* l) {
    const int fn = lua_gettop(l);
    if ((fn != 3 && (post || fn != 2)) || lua_type(l, 1) != LUA_TSTRING || (fn == 3 && !lua_istable(l, 2)) || !lua_isfunction(l, fn))
        return luaL_error(l, post ? "web.post expects url, options, fn" : "web.get expects url, [options,] fn");
    auto& s = script(l);
    if (!s.web) s.web = std::make_shared<Web>();
    WebRequest request;
    request.post = post;
    if (lua_rawlen(l, 1) <= 8192) request.url = str(l, 1);
    const auto host = webHost(request.url);
    const char* error = nullptr;
    if (host.empty()) error = "invalid HTTPS address";
    else if (!s.owner.package.web.count(host)) error = "host not listed";
    else if (s.web->pending.size() >= 4) error = "too many requests";
    else if (fn == 3) error = options(l, request);
    lua_settop(l, fn);
    const int ref = luaL_ref(l, LUA_REGISTRYINDEX);
    if (error) s.web->errors.emplace_back(ref, error);
    else s.web->pending.push_back({std::move(request), ref});
    return 0;
}

void question(const std::shared_ptr<Web>& web, Running& r, ScreenHost& ui, const std::string& host) {
    if (ui.now()) return;
    const std::string name = r.package.addon.name.now();
    const auto text = name + " (" + r.package.addon.id + ")" + phrase(" wants to connect to ", " 애드온이 다음 주소에 연결하려고 합니다.\n") + host +
        phrase("\nIt can send chat, logs, screenshots, other files of this instance and server addresses.", "\n채팅, 로그, 스크린샷, 이 인스턴스의 다른 파일, 서버 주소를 보낼 수 있습니다.");
    Controls::Action internal;
    ui.open(menus::confirm(ui, Component::literal(phrase("Allow web access?", "웹 연결을 허용할까요?")), Component::literal(text),
        [weak = std::weak_ptr<Web>(web), &r, host, &ui](bool yes) {
            if (!weak.lock()) {
            } else if (!yes) r.noWeb.insert(host);  // video 처럼 게임을 끌 때까지만 기억한다
            else {
                ui.options.set(consent(r, host), "true");
                if (ui.saveControls) ui.saveControls();
            }
            if (ui.open) ui.open(nullptr);
        }, Component::literal(phrase("Allow", "허용")), Component::literal(phrase("Do not allow", "허용 안 함"))));
}

using Allowed = std::function<bool(std::string_view)>;
const char* start(Script& s, Pending& p, const Allowed& allow) {
    Running& r = s.owner;
    if (!allow(p.request.url)) return "host not allowed";
    if (auto& file = p.request.file; !file.path.empty() && !file.handle) {
        WebFile now;
        s.call([&](lua_State* l) { lua_pushcfunction(l, sendFile), lua_pushlstring(l, file.path.data(), file.path.size()), lua_pushlightuserdata(l, &now), lua_pcall(l, 2, 0, 0); });
        if (!now.handle) return "file not available";
        if (now.size < file.from || (file.size != ~0ull && file.size > now.size - file.from)) return "file is shorter";
        if (file.size == ~0ull) file.size = now.size - file.from;  // 허락을 기다리는 동안 길어졌을 수 있다
        if (file.size > kFile) return "file part too large";
        file.handle = std::move(now.handle);
    }
    const auto now = Clock::now();
    if (p.hops && now >= p.request.until) return "timeout";
    while (!r.requests.empty() && now - r.requests.front() >= std::chrono::minutes(1)) r.requests.pop_front();
    if (r.requests.size() >= 60) return "rate limit";
    auto& workers = r.workers;
    workers.erase(std::remove_if(workers.begin(), workers.end(), [](const auto& job) { return job.expired(); }), workers.end());
    if (workers.size() >= 4) return "too many requests";
    if (!p.hops) p.request.until = now + std::chrono::seconds(p.request.file.handle ? 600 : 15);
    r.requests.push_back(now);
    p.result = std::make_shared<Result>();
    workers.emplace_back(p.result);
    try {
        // 작업 쪽에는 Lua 상태나 화면을 가리키는 것이 없다. 늦게 끝나면 결과만 사라진다.
        std::thread([transport = webTransport, request = p.request, out = p.result]() mutable {
            try {
                out->reply = transport(request);
                if (out->reply.body.size() > kDownload) out->error = "reply too large";
                else if (!out->reply.status) out->error = "request failed";
                else if (out->reply.location.empty()) out->picture = decodeReceived(out->reply.body);
            } catch (const std::exception&) { out->error = "request failed"; }
            if (Clock::now() >= request.until) out->error = "timeout";
            request.file = {};  // 답을 알리기 전에 놓아준다
            out->done = true;
        }).detach();
    } catch (const std::exception&) { return "could not start request"; }
    p.request.file.handle.reset();  // 보내는 쪽만 쥔다. 옮겨 가라고 하면 다시 연다
    return nullptr;
}

bool redirect(Pending& p, const WebReply& reply) {
    const int status = reply.status;
    if (reply.location.empty() || (status != 301 && status != 302 && status != 303 && status != 307 && status != 308)) return false;
    const auto next = webRedirect(p.request.url, reply.location);
    const bool changed = webHost(next) != webHost(p.request.url);
    // 다른 호스트에 첫 호스트의 인증 헤더나 본문을 넘기지 않는다.
    if (changed) p.request.headers.clear();
    if (status == 303 || ((status == 301 || status == 302) && p.request.method.empty())) {  // PUT 같은 것은 그대로 옮겨 보낸다. 브라우저처럼 POST 만 GET 이 된다
        p.request.post = false;
        p.request.body.clear(), p.request.method.clear(), p.request.file = {};
        auto& h = p.request.headers;
        h.erase(std::remove_if(h.begin(), h.end(), [](const auto& e) { return e.first == "content-type"; }), h.end());
    }
    p.request.url = changed && p.request.post ? "" : next;
    ++p.hops;
    return true;
}

void deliver(Script& s, int fn, const char* error, const std::shared_ptr<Result>& result) {
    if (!error) s.received = result->picture;
    s.call([&](lua_State* l) {
        lua_rawgeti(l, LUA_REGISTRYINDEX, fn);
        s.forget(fn);
        if (error) {
            lua_pushnil(l), lua_pushstring(l, error), lua_call(l, 2, 0);
            return;
        }
        auto& reply = result->reply;
        lua_createtable(l, 0, 4);
        lua_createtable(l, 0, int(reply.headers.size()));
        for (const auto& [name, value] : reply.headers) {  // 같은 이름이 여럿이면 쉼표로 잇는다
            lua_pushlstring(l, name.data(), name.size()), lua_pushvalue(l, -1), lua_rawget(l, -3);
            const std::string all = lua_type(l, -1) == LUA_TSTRING ? lua_tostring(l, -1) + (", " + value) : value;
            lua_pop(l, 1), lua_pushlstring(l, all.data(), all.size()), lua_rawset(l, -3);
        }
        lua_setfield(l, -2, "headers");
        lua_pushinteger(l, reply.status), lua_setfield(l, -2, "status");
        lua_pushlstring(l, reply.body.data(), reply.body.size()), lua_setfield(l, -2, "body");
        lua_pushlstring(l, reply.type.data(), reply.type.size()), lua_setfield(l, -2, "type");
        lua_call(l, 1, 0);
    }, Script::left(Script::now()));
    s.received.reset();
}
}  // namespace

void pollWeb(Script& s, ScreenHost& ui) {
    const auto web = s.web;
    if (web->pending.empty() && web->errors.empty()) return;
    auto& r = s.owner;
    const Allowed allow = [&](std::string_view url) {
        const auto host = webHost(url);
        return r.package.web.count(host) && ui.options.get(consent(r, host)) == "true";
    };
    auto& pending = web->pending;
    std::size_t n = pending.size();
    for (auto it = pending.begin(); n && s.web && !s.off; --n) {
        auto& p = *it;
        const char* error = nullptr;
        if (p.result) {
            if (!p.result->done) {
                if (Clock::now() < p.request.until) { ++it; continue; }
                error = "timeout";
            } else if (!(error = p.result->error) && redirect(p, p.result->reply)) {
                p.result.reset();
                if (p.hops > 10 || !allow(p.request.url)) error = "redirect not allowed";
            }
        }
        if (!p.result && !error) {
            const auto host = webHost(p.request.url);
            if (!allow(p.request.url) && !r.noWeb.count(host) && ui.open && ui.now) {
                question(web, r, ui, host);
                ++it;
                continue;
            }
            error = start(s, p, allow);
            if (!error) { ++it; continue; }
        }
        const int fn = p.fn;
        auto result = std::move(p.result);
        it = pending.erase(it);
        deliver(s, fn, error, result);
    }
    for (std::size_t left = std::min<std::size_t>(web->errors.size(), 4); left && s.web && !s.off; --left) {
        const auto [fn, error] = web->errors.front();
        web->errors.pop_front();
        deliver(s, fn, error, {});
    }
}

void openWeb(lua_State* l) {
    library(l, "web", {{"get", safe<send<false>>}, {"post", safe<send<true>>}});
}
}  // namespace mc::addons::lua
