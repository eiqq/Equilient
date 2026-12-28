#pragma once
// 마이크로소프트 계정으로 로그인: 브라우저 -> Xbox Live -> XSTS -> 마인크래프트 (공식 런처가 하던 일, https://minecraft.wiki/w/Microsoft_authentication)
// 비밀번호는 마이크로소프트의 페이지만 받는다. 토큰은 어디에도 찍지 않고 예외에도 담지 않는다
#include "http.h"

#include <atomic>
#include <memory>
#include <optional>

namespace mc::login {

enum class Why { Network, Service, Cancelled, Expired, NoXbox, Country, Adult, Child, Banned, NotApproved, NotOwned, NoName };
struct Error : std::runtime_error {
    explicit Error(Why reason) : std::runtime_error("로그인 실패"), why(reason) {}
    Why why;
};

struct Request { std::string method, url, type, bearer, body; };
using Transport = std::function<HttpReply(const Request&)>;  // 서버에 닿지 못하면 예외
HttpReply send(const Request& r);

struct Player {
    std::string name;
    Uuid id{};
    std::string token, refresh;    // 서버에 들어갈 때 쓰는 것(하루), 그것을 다시 받을 때 쓰는 것
    std::int64_t expires = 0;      // token 이 끝나는 때 (1970 부터의 초)
    bool fresh() const;            // 한 시간 넘게 남았다
};

// 브라우저가 돌아오는 곳: 이 PC 안에서만 들리는 빈 포트. http://localhost 로 등록한 앱은 포트가 무엇이든 된다
class Loopback {
public:
    Loopback();
    ~Loopback();
    Loopback(const Loopback&) = delete;
    std::string address() const { return "http://localhost:" + std::to_string(port); }
    std::string code(const std::string& state, const std::atomic<bool>& stop) const;  // 같은 state 를 들고 온 것만 받는다. 거절했거나 멈추면 Cancelled

private:
    std::uintptr_t four, six;
    int port = 0;
};

std::string challenge(const std::string& verifier);  // PKCE S256
std::string page(const std::string& client, const std::string& redirect, const std::string& state, const std::string& verifier);  // 로그인 페이지의 주소
Player withCode(const Transport& send, const std::string& client, const std::string& redirect, const std::string& code, const std::string& verifier);
Player renew(const Transport& send, const std::string& client, const std::string& refresh);
Player owner(const Transport& send, const std::string& token);  // 마인크래프트 토큰의 주인. 게임을 산 계정이 아니면 예외

// 로그인 한 번. 뒤에서 돈다
class SignIn {
public:
    SignIn(const std::string& client, const std::function<void(const std::string& url)>& browse, Transport send = login::send);  // 새로: 브라우저를 연다
    SignIn(const std::string& client, const std::string& refresh, Transport send = login::send);                                // 저장해 둔 것으로
    ~SignIn() { state->stop = true; }
    SignIn(const SignIn&) = delete;
    bool browsing() const { return state->step == 0; }                 // 사람이 브라우저에서 고르기를 기다린다
    bool done() const { return state->step == 2; }
    const std::optional<Player>& player() const { return state->player; }  // done 다음에. 비었으면 why
    Why why() const { return state->why; }

private:
    struct State {
        std::atomic<int> step{1};
        std::atomic<bool> stop{false};
        std::optional<Player> player;
        Why why = Why::Service;
    };
    std::shared_ptr<State> state = std::make_shared<State>();  // 게임이 먼저 닫혀도 남은 통신이 이것을 쥔다
    void run(std::function<Player()> work);
};

}  // namespace mc::login
