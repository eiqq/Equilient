// 로그인과 계정 저장 검사. 마이크로소프트 대신 흉내 낸 답을 준다. 브라우저 대신 이 프로그램이 localhost 로 돌아온다
#include "../accounts.h"
#include "../encode.h"
#include "../wardrobe.h"
#include "../json.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

using namespace mc;
using namespace mc::login;

static int bad = 0, all = 0;
static void check(bool ok, const char* what) {
    all++;
    if (!ok) bad++, std::cout << "FAIL " << what << '\n';
}

struct Fake {  // 정해 둔 답을 주고 온 것을 적는다
    std::mutex lock;
    std::vector<Request> asked;
    int xsts = 200, minecraft = 200, profile = 200, token = 200, license = 200;
    std::string xerr = "0", items = R"([{"name":"product_minecraft"},{"name":"game_minecraft"}])", error = "invalid_grant", name = "Tester", id = "0123456789abcdef0123456789abcdef";
    bool unreachable = false;
    HttpReply operator()(const Request& r) {
        std::lock_guard guard(lock);
        asked.push_back(r);
        if (unreachable) throw std::runtime_error("secret-in-exception");
        const auto to = [&](const char* s) { return r.url.compare(0, std::string(s).size(), s) == 0; };
        if (to("https://login.microsoftonline.com/consumers/oauth2/v2.0/token")) return token == 200 ? HttpReply{200, R"({"token_type":"Bearer","expires_in":3600,"access_token":"MSA\/1","refresh_token":"R2"})"} : HttpReply{token, R"({"error":")" + error + "\"}"};
        if (to("https://user.auth.xboxlive.com/user/authenticate")) return {200, R"({"Token":"XBL","DisplayClaims":{"xui":[{"uhs":"77"}]}})"};
        if (to("https://xsts.auth.xboxlive.com/xsts/authorize")) return xsts == 200 ? HttpReply{200, R"({"Token":"XSTS","DisplayClaims":{"xui":[{"uhs":"77"}]}})"} : HttpReply{xsts, R"({"Identity":"0","XErr":)" + xerr + "}"};
        if (to("https://api.minecraftservices.com/authentication/login_with_xbox")) return {minecraft, R"({"username":"x","access_token":"MC","token_type":"Bearer","expires_in":86400})"};
        if (to("https://api.minecraftservices.com/entitlements/license?requestId=")) return {license, R"({"items":)" + items + "}"};
        if (to("https://api.minecraftservices.com/minecraft/profile")) return {profile, R"({"id":")" + id + R"(","name":")" + name + R"("})"};
        return {404, {}};
    }
};

template <class F> static std::optional<Why> fails(F&& f) {
    try { f(); } catch (const Error& e) { check(std::string(e.what()).find("secret") == std::string::npos, "예외에 비밀이 담김"); return e.why; }
    return {};
}

static std::string query(const std::string& url, const std::string& key) {  // 이 검사에 나오는 값에는 % 가 필요한 글자가 redirect_uri 에만 있다
    const std::size_t at = url.find(key + "=");
    return at == url.npos ? "" : url.substr(at + key.size() + 1, url.find('&', at) - at - key.size() - 1);
}

int main(int argc, char** argv) {
    if (argc > 1) {  // 시험용 계정 목록을 적어 준다. 토큰은 가짜다. 둘째 인자: 몇 초 뒤에 끝나는 토큰인가
        Accounts a(argv[1]);
        for (const char* name : {"Steve", "Alex", "Builder_Three"}) {
            Player p;
            p.name = name, p.id.fill(std::uint8_t(name[0])), p.token = "fake", p.refresh = "fake", p.expires = std::int64_t(std::time(nullptr)) + (argc > 2 ? std::atoi(argv[2]) : 86400);
            a.remember(p);
        }
        return a.choose(0), 0;
    }
    check(challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") == "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM", "PKCE (RFC 7636 부록 B)");
    const std::string url = page("app-1", "http://localhost:5", "s t", "v");
    check(url.find("redirect_uri=http%3A%2F%2Flocalhost%3A5&") != url.npos && url.find("scope=XboxLive.signin%20offline_access&") != url.npos && url.find("state=s%20t&") != url.npos, "로그인 주소");

    {  // 다 되는 길
        Fake f;
        const Player p = withCode(std::ref(f), "app-1", "http://localhost:5", "M.C5 !*", "ver");
        check(p.name == "Tester" && p.token == "MC" && p.refresh == "R2" && p.id[0] == 0x01 && p.id[15] == 0xef && p.fresh(), "이름과 토큰");
        check(f.asked.size() == 6, "여섯 번 묻는다");
        check(f.asked[0].body == "client_id=app-1&grant_type=authorization_code&code=M.C5%20%21%2A&redirect_uri=http%3A%2F%2Flocalhost%3A5&code_verifier=ver&scope=XboxLive.signin%20offline_access" && f.asked[0].type == "application/x-www-form-urlencoded", "토큰 요청");
        check(Json::parse(f.asked[1].body).at("Properties").at("RpsTicket").string() == "d=MSA/1" && Json::parse(f.asked[1].body).at("RelyingParty").string() == "http://auth.xboxlive.com", "Xbox 요청");
        const Json x = Json::parse(f.asked[2].body);
        check(x.at("Properties").at("UserTokens").items()[0].string() == "XBL" && x.at("Properties").at("SandboxId").string() == "RETAIL" && x.at("RelyingParty").string() == "rp://api.minecraftservices.com/", "XSTS 요청");
        check(Json::parse(f.asked[3].body).at("identityToken").string() == "XBL3.0 x=77;XSTS", "마인크래프트 요청");
        check(f.asked[4].bearer == "MC" && f.asked[5].bearer == "MC" && f.asked[4].method == "GET", "이름 요청");
        for (const Request& r : f.asked) check(r.url.find("MSA") == r.url.npos && r.url.find("MC") == r.url.npos && r.url.find("R2") == r.url.npos, "주소에 토큰이 없다");
        const Player again = renew(std::ref(f), "app-1", "R1");
        check(again.refresh == "R2" && f.asked[6].body.find("grant_type=refresh_token&refresh_token=R1&") != std::string::npos, "갱신");
    }
    const auto with = [](auto change) { Fake f; change(f); return fails([&] { renew(std::ref(f), "a", "r"); }); };
    check(with([](Fake& f) { f.unreachable = true; }) == Why::Network, "인터넷 없음");
    check(with([](Fake& f) { f.token = 400; }) == Why::Expired, "끝난 토큰");
    check(with([](Fake& f) { f.token = 400, f.error = "invalid_client"; }) == Why::Service, "틀린 앱");
    check(with([](Fake& f) { f.token = 500; }) == Why::Service, "서버 고장");
    check(with([](Fake& f) { f.xsts = 401, f.xerr = "2148916233"; }) == Why::NoXbox, "Xbox 없음");
    check(with([](Fake& f) { f.xsts = 401, f.xerr = "2148916238"; }) == Why::Child, "미성년");
    check(with([](Fake& f) { f.xsts = 401, f.xerr = "2148916236"; }) == Why::Adult, "성인 인증");
    check(with([](Fake& f) { f.minecraft = 403; }) == Why::NotApproved, "승인 전");
    check(with([](Fake& f) { f.items = "[]"; }) == Why::NotOwned, "사지 않음");
    check(with([](Fake& f) { f.profile = 404; }) == Why::NoName, "이름 없음");
    check(with([](Fake& f) { f.id = "zz"; }) == Why::Service, "이상한 답");

    {  // 공식 런처가 넘겨준 토큰: 이름은 모장이 말한 것을 쓰고, 산 것이 아니면 받지 않는다
        Fake f;
        const Player p = owner(std::ref(f), "LT");
        check(p.name == "Tester" && p.token == "LT" && p.refresh.empty() && f.asked.size() == 2 && f.asked[0].bearer == "LT" && f.asked[1].bearer == "LT" && f.asked[0].url.find("LT") == std::string::npos, "넘겨받은 토큰");
        const auto refuses = [](auto change) { Fake g; change(g); return fails([&] { owner(std::ref(g), "LT"); }); };
        check(refuses([](Fake& g) { g.license = 401; }) == Why::Expired, "가짜 토큰");
        check(refuses([](Fake& g) { g.items = "[]"; }) == Why::NotOwned, "넘겨받은 토큰: 사지 않음");
        check(refuses([](Fake& g) { g.profile = 404; }) == Why::NoName, "넘겨받은 토큰: 이름 없음");
        check(refuses([](Fake& g) { g.unreachable = true; }) == Why::Network, "넘겨받은 토큰: 인터넷 없음");
    }

    {  // 브라우저 흉내: 미리 여는 연결, 남의 state, 진짜 답
        const auto f = std::make_shared<Fake>();
        std::string opened;
        SignIn in("app-1", [&](const std::string& u) { opened = u; }, [f](const Request& r) { return (*f)(r); });
        check(in.browsing() && !in.done(), "기다림");
        const std::string back = "http://localhost:" + [&] { const std::string r = query(opened, "redirect_uri"); return r.substr(r.rfind("%3A") + 3); }();
        check(httpAsk("GET", back + "/?code=evil&state=other", {}).status == 404 && in.browsing(), "남의 답은 버린다");
        check(httpAsk("GET", back + "/favicon.ico", {}).status == 404 && in.browsing(), "다른 요청");
        const HttpReply page = httpAsk("GET", back + "/?code=M.C1%21x&state=" + query(opened, "state"), {});
        check(page.status == 200 && page.body.find("Signed in") != page.body.npos && page.body.find("M.C1") == page.body.npos, "끝났다는 페이지");
        for (int i = 0; i < 200 && !in.done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(in.done() && in.player() && in.player()->name == "Tester", "브라우저 로그인");
        check(f->asked[0].body.find("&code=M.C1%21x&") != std::string::npos && challenge(query(f->asked[0].body, "code_verifier")) == query(opened, "code_challenge"), "PKCE 가 이어진다");
    }
    {  // 거절
        std::string opened;
        SignIn in("app-1", [&](const std::string& u) { opened = u; }, Fake().operator()(Request{}).status ? Transport([](const Request&) { return HttpReply{500, {}}; }) : Transport());
        const std::string r = query(opened, "redirect_uri");
        httpAsk("GET", "http://localhost:" + r.substr(r.rfind("%3A") + 3) + "/?error=access_denied&state=" + query(opened, "state"), {});
        for (int i = 0; i < 200 && !in.done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(in.done() && !in.player() && in.why() == Why::Cancelled, "거절");
    }
    {  // 스킨과 망토
        using namespace wardrobe;
        struct Mojang {
            std::vector<Request> asked;
            std::string skin = "http://textures.minecraft.net/texture/aa", cape = "";
            bool slim = false, silent = false, unreachable = false;
            int status = 200, capeStatus = 200;
            std::string now() const {
                return R"({"id":"0","name":"T","skins":[{"id":"1","state":"INACTIVE","url":"http://textures.minecraft.net/texture/old","variant":"SLIM"})" + (skin.empty() ? std::string() : R"(,{"id":"2","state":"ACTIVE","url":")" + skin + R"(","variant":")" + (slim ? "SLIM" : "CLASSIC") + "\"}") +
                       R"(],"capes":[{"id":"11-aa","state":")" + (cape == "11-aa" ? "ACTIVE" : "INACTIVE") + R"(","url":"http://textures.minecraft.net/texture/c1","alias":"Migrator"},{"id":"22-bb","state":")" + (cape == "22-bb" ? "ACTIVE" : "INACTIVE") + R"(","url":"http://textures.minecraft.net/texture/c2","alias":"Vanilla"}]})";
            }
            HttpReply operator()(const Request& r) {
                asked.push_back(r);
                if (unreachable) throw std::runtime_error("secret-in-exception");
                const bool cloak = r.url.find("/capes/") != r.url.npos;
                if (const int s = cloak ? capeStatus : status; s != 200) return {s, "secret body"};
                if (r.method == "POST") skin = "http://textures.minecraft.net/texture/new", slim = r.body.find("\r\nslim\r\n") != r.body.npos;
                if (r.method == "DELETE") (cloak ? cape : skin).clear();
                if (r.method == "PUT") cape = Json::parse(r.body).at("capeId").string();
                return {200, silent && r.method != "GET" ? "" : now()};
            }
        } m;
        const std::filesystem::path folder = "build/login/skins";
        std::filesystem::remove_all(folder);
        int fetched = 0;
        const auto paint = [](std::uint8_t red, int height = 64) {  // 한 가지 색의 스킨
            Image i{64, height, std::vector<std::uint8_t>(std::size_t(64 * height * 4), 255)};
            for (std::size_t k = 0; k < i.rgba.size(); k += 4) i.rgba[k] = red;
            return i;
        };
        const auto pngOf = [](const Image& i) {
            const std::filesystem::path at = "build/login/one.png";
            std::filesystem::create_directories(at.parent_path()), i.save(at);
            std::ifstream in(at, std::ios::binary);
            return Bytes(std::istreambuf_iterator<char>(in), {});
        };
        const Bytes worn = pngOf(paint(10)), png = pngOf(paint(20));
        const auto holds = [](const std::string& body, const Bytes& b) { return body.find(std::string(b.begin(), b.end())) != body.npos; };
        const Fetch get = [&](const std::string& url) { return fetched++, check(url.find("//textures.minecraft.net/") != url.npos, "입던 것을 받는다"), worn; };
        const auto saved = [&] { int n = 0; std::error_code none; for (const auto& e : std::filesystem::directory_iterator(folder, none)) n += e.path().extension() == ".png"; return n; };
        Look now = look(std::ref(m), "TOK");
        check(now.skin == m.skin && !now.slim && now.capes.size() == 2 && now.capes[1].name == "Vanilla" && !now.capes[1].on, "지금 모습");
        check(m.asked[0].method == "GET" && m.asked[0].url == "https://api.minecraftservices.com/minecraft/profile" && m.asked[0].bearer == "TOK", "묻는 모양");
        m.asked.clear();
        Change c;
        c.png = png, c.slim = true, c.cape = "22-bb";
        Outcome o = apply(std::ref(m), get, "TOK", c, folder, "T/e");
        check(o.trouble.empty() && o.look.slim && o.look.skin == m.skin && o.look.capes[1].on && saved() == 1, "스킨과 망토를 함께");
        const Request& up = m.asked[1];
        check(up.method == "POST" && up.url == "https://api.minecraftservices.com/minecraft/profile/skins" && up.type.find("multipart/form-data; boundary=") == 0, "올리는 주소");
        const std::string edge = "--" + up.type.substr(up.type.find('=') + 1);
        check(up.body == edge + "\r\nContent-Disposition: form-data; name=\"variant\"\r\n\r\nslim\r\n" + edge + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"skin.png\"\r\nContent-Type: image/png\r\n\r\n" + std::string(png.begin(), png.end()) + "\r\n" + edge + "--\r\n", "올리는 몸");
        check(m.asked[2].method == "PUT" && m.asked[2].url == "https://api.minecraftservices.com/minecraft/profile/capes/active" && m.asked[2].type == "application/json" && m.asked.size() == 3, "망토를 단다. 답에 모습이 있으면 다시 묻지 않는다");
        for (const Request& r : m.asked) check(r.url.find("TOK") == r.url.npos && r.body.find("TOK") == r.body.npos, "토큰은 머리글에만");
        check(m.asked[0].method == "GET", "바꾸기 바로 앞에 지금 것을 다시 묻는다");
        c = {}, c.slim = false, c.seen = "elsewhere", m.asked.clear(), fetched = 0;
        {
            bool stopped = false;
            try { apply(std::ref(m), get, "TOK", c, folder, "T/e"); } catch (const Trouble&) { stopped = m.asked.size() == 1; }
            check(stopped, "그사이 다른 곳에서 갈아입었으면 그것의 팔을 바꾸지 않는다"), m.asked.clear();
        }
        c.seen = m.skin;
        o = apply(std::ref(m), get, "TOK", c, folder, "T/e");
        check(!o.look.slim && fetched == 1 && m.asked.size() == 2 && holds(m.asked[1].body, worn) && saved() == 1, "팔만 바꾸면 입던 것을 다시 올린다");
        c = {}, c.bare = true, c.cape = "", m.silent = true, m.asked.clear();
        o = apply(std::ref(m), get, "TOK", c, folder, "T/e");
        check(o.look.skin.empty() && !o.look.capes[1].on && m.asked.size() == 5 && m.asked[1].method == "DELETE" && m.asked[1].url == "https://api.minecraftservices.com/minecraft/profile/skins/active" && m.asked[2].method == "GET" && m.asked[3].url == "https://api.minecraftservices.com/minecraft/profile/capes/active", "기본 스킨과 망토 벗기. 답이 비었으면 다시 묻는다");
        m = {}, now = look(std::ref(m), "TOK"), c = {}, c.png = png, c.slim = false, c.cape = "11-aa", m.capeStatus = 500;
        o = apply(std::ref(m), get, "TOK", c, folder, "T/e");
        {  // 기본 스킨은 보관하지 않는다
            Mojang fresh_;
            const int before = saved();
            Change next;
            next.png = pngOf(paint(77));
            const Fetch steve = [&](const std::string&) { return pngOf(paint(66)); };
            apply(std::ref(fresh_), steve, "TOK", next, folder, "T", {{"steve", false, {}, paint(66)}});
            check(saved() == before, "입던 것이 기본 스킨이면 보관함에 넣지 않는다");
            apply(std::ref(fresh_), steve, "TOK", next, folder, "T");
            check(saved() == before + 1, "아니면 넣는다");
        }
        check(!o.trouble.empty() && o.look.skin == m.skin && o.look.skin != now.skin, "스킨만 되고 망토는 안 된 때");
        const auto says = [&](auto change, const Change& what) {
            Mojang bad_;
            change(bad_);
            try { apply(std::ref(bad_), get, "TOK", what, folder, "T"); } catch (const Trouble& e) { return check(std::string(e.what()).find("secret") == std::string::npos, "까닭에 비밀이 담기지 않는다"), std::string(e.what()); }
            return std::string();
        };
        check(says([](Mojang& x) { x.status = 401; }, c).find("sign in") != std::string::npos && says([](Mojang& x) { x.status = 429; }, c).find("too often") != std::string::npos && says([](Mojang& x) { x.status = 400; }, c).find("400") != std::string::npos && says([](Mojang& x) { x.unreachable = true; }, c).find("reach") != std::string::npos, "안 된 까닭");
        Mojang safe_;
        bool spared = false;
        try { apply(std::ref(safe_), [](const std::string&) -> Bytes { throw std::runtime_error("x"); }, "TOK", c, folder, "T"); } catch (const Trouble&) { spared = safe_.asked.size() == 1; }
        check(spared, "입던 것을 저장하지 못하면 바꾸지 않는다");
        Image thin_{64, 64, std::vector<std::uint8_t>(64 * 64 * 4, 255)};
        check(!thin(thin_), "보통 팔");
        for (int y = 20; y < 32; y++) for (int x = 54; x < 56; x++) thin_.rgba[std::size_t(y * 64 + x) * 4 + 3] = 0;
        check(thin(thin_), "얇은 팔");
        {  // 보관함
            std::filesystem::remove_all(folder);
            check(kept(folder).empty(), "없는 폴더");
            check(keep(pngOf(paint(9)), false, folder / "names", "Con").filename() == "_Con.png" && kept(folder / "names").size() == 1, "윈도우가 쓰지 못하는 이름");
            const auto shelf = kept(folder / "names");
            check(keep(pngOf(paint(9)), false, folder / "names", "again", false, &shelf).filename() == "_Con.png", "읽어 둔 보관함에서 찾는다");
            const auto a = keep(pngOf(paint(1)), false, folder, "a/b:c");
            check(a.filename() == "a_b_c.png" && keep(pngOf(paint(1)), true, folder, "other") == a && kept(folder).size() == 1, "같은 그림은 한 번만");
            check(keep(pngOf(paint(1)), true, folder, "other", true).filename() == "a_b_c-slim.png" && keep(pngOf(paint(1)), false, folder, "other", true) == a, "입던 팔이 틀림없으면 있던 것에도 적는다");
            const auto b = keep(pngOf(paint(2)), true, folder, "a/b:c"), c_ = keep(pngOf(thin_), true, folder, "thin"), d = keep(pngOf(paint(3, 32)), false, folder, "");
            check(b.filename() == "a_b_c-slim.png" && c_.filename() == "thin.png" && d.filename() == "skin.png", "그림으로 알 수 없는 팔만 이름에 적는다");
            using std::filesystem::last_write_time;
            const auto now_ = last_write_time(a);
            last_write_time(b, now_ + std::chrono::seconds(9)), last_write_time(c_, now_ - std::chrono::seconds(9)), last_write_time(d, now_ - std::chrono::seconds(99));
            paint(4).save(folder / "ok.png"), last_write_time(folder / "ok.png", now_ + std::chrono::seconds(99));
            std::ofstream(folder / "junk.png") << "x", std::ofstream(folder / "note.txt") << "x", Image{128, 128, std::vector<std::uint8_t>(128 * 128 * 4, 255)}.save(folder / "big.png");
            auto all_ = kept(folder);
            check(all_.size() == 5 && all_[0].name == "ok" && all_[1].name == "a_b_c" && all_[1].slim && !all_[2].slim && all_[3].slim && all_[4].image.height == 32, "새것부터. 스킨이 아닌 것은 뺀다");
            check(arms(all_[1], false).filename() == "a_b_c (2).png" && arms(all_[3], false).filename() == "thin-wide.png" && arms(all_[2], false) == a, "다르게 입은 팔을 적는다");
            Image clear = paint(5), other = clear;
            clear.rgba[3] = other.rgba[3] = 0, clear.rgba[0] = 1, other.rgba[0] = 99;
            check(same(clear, other) && !same(paint(5), clear) && !same(paint(5), paint(6)), "비치는 곳의 색은 보지 않는다");
            std::filesystem::remove_all(folder);
        }
        std::filesystem::create_directories(folder), thin_.save(folder / "a.png"), Image{64, 32, std::vector<std::uint8_t>(64 * 32 * 4, 255)}.save(folder / "b.png"), Image{128, 128, std::vector<std::uint8_t>(128 * 128 * 4, 255)}.save(folder / "c.png");
        const auto file = [&](const char* name) { std::ifstream in(folder / name, std::ios::binary); return Bytes(std::istreambuf_iterator<char>(in), {}); };
        const auto refuses = [](const Bytes& b) { try { read(b); } catch (const Trouble&) { return true; } return false; };
        Bytes vast = file("a.png");
        vast[18] = 0x59, vast[22] = 0x59;  // 머리에 적힌 크기만 22848x22848
        check(refuses(vast), "풀면 몇 GB 가 되는 그림은 풀지 않는다");
        check(thin(read(file("a.png"))) && read(file("b.png")).height == 32 && !thin(read(file("b.png"))) && refuses(file("c.png")) && refuses({'x'}) && refuses({}), "스킨으로 쓸 수 있는 그림");
        const auto back = unbase64(textures("http://a/b", true, "http://a/c"));
        check(back && Json::parse({reinterpret_cast<const char*>(back->data()), back->size()}).at("textures").at("SKIN").at("metadata").at("model").string() == "slim", "textures 속성");
        for (const char* other : {"https://example.com/a", "http://textures.minecraft.net.example.com/a", "file:///c:/a"}) { bool no = false; try { fetch(other); } catch (const std::exception&) { no = true; } check(no, "다른 곳에서는 받지 않는다"); }
        std::filesystem::remove_all(folder);
    }
    {  // 저장
        const std::filesystem::path file = "build/login/accounts.json";
        std::filesystem::create_directories(file.parent_path()), std::filesystem::remove(file);
        const auto player = [](const char* name, std::uint8_t n) { Player p; p.name = name, p.id.fill(n), p.token = "TOKEN-" + std::string(name), p.refresh = "REFRESH-" + std::string(name), p.expires = std::int64_t(std::time(nullptr)) + 86400; return p; };
        Accounts a(file);
        check(a.list.empty() && !a.active(), "빈 목록");
        a.remember(player("One", 1)), a.remember(player("Two", 2)), a.remember(player("Three", 3));
        a.choose(1);
        Accounts b(file);
        check(b.list.size() == 3 && b.active() && b.active()->name == "Two" && b.active()->token == "TOKEN-Two" && b.active()->refresh == "REFRESH-Two" && b.active()->fresh(), "다시 읽기");
        std::ifstream in(file, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        check(text.find("TOKEN") == text.npos && text.find("REFRESH") == text.npos, "토큰은 잠겨 있다");
        in.close();
        Player renamed = player("Second", 2);
        b.remember(renamed);
        check(b.list.size() == 3 && b.list[1].name == "Second", "같은 계정은 갈아 끼운다");
        b.remove(1);
        check(b.list.size() == 2 && b.active() && b.active()->name == "Three", "쓰던 것을 지우면 다음 것");
        Accounts other(file);  // 인스턴스를 두 창에서 켜 두었을 때
        other.remember(player("Four", 4)), b.choose(0);
        check(b.list.size() == 3 && b.active()->name == "One" && Accounts(file).list.size() == 3, "다른 창에서 넣은 계정이 남는다");
        other.remove(2), b.remember(player("One", 1));
        check(b.list.size() == 2 && Accounts(file).list.size() == 2 && Accounts(file).active()->name == "One", "다른 창에서 뺀 계정이 되살아나지 않는다");
        Accounts game(file, player("One", 1).id);  // 그 계정으로 켜 둔 게임
        b.remove(0), game.remember(player("One", 1));
        const Accounts left(file);
        check(game.active() && game.active()->name == "One" && left.list.size() == 1 && left.list[0].name != "One", "런처에서 지운 계정을 게임이 되살리지 않는다");
        std::string broken = text;
        for (std::size_t at = 0; (at = broken.find("\"secret\": \"", at)) != broken.npos; at += 60) broken.replace(at + 45, 8, "AAAAAAAA");  // 잠근 열쇠의 번호
        std::ofstream(file, std::ios::binary) << broken;
        Accounts c(file);
        check(c.list.size() == 3 && c.active() && c.active()->name == "Two" && c.active()->refresh.empty() && !c.active()->fresh(), "다른 PC 에서 베껴 온 것");
        std::ofstream(file, std::ios::binary) << "{ 망가짐";
        check(Accounts(file).list.empty(), "망가진 파일");
        std::filesystem::remove(file);
    }
    std::cout << "login " << all - bad << "/" << all << '\n';
    return bad != 0;
}
