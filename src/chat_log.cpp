#include "chat_log.h"
#include "widgets.h"

namespace mc {
namespace {

std::string oneLine(const std::string& s) {
    std::string out;
    for (const char c : s) c == '\n' ? out += "\\n" : c == '\r' ? out += "\\r" : out += c;
    return out;
}

}  // namespace

std::vector<std::string> chatLog(const Component& text, const std::optional<HudInput::Tag>& tag, const Language& language) {
    static constexpr const char* kActions[][3] = {{"open_url", "url", "LINK"}, {"run_command", "command", "COMMAND"}, {"suggest_command", "command", "SUGGESTION"}, {"copy_to_clipboard", "value", "COPY"}};
    const auto parts = flatten(text, language);
    std::string all, action, to, words;
    for (const TextPart& p : parts) all += widgets::utf8(p.text);
    const std::string kind = tag && tag->tooltip ? tag->tooltip->text : std::string();
    std::vector<std::string> out{(!tag ? "" : tag->modified ? "[Modified] " : kind == "chat.tag.not_secure" ? "[Not Secure] " : kind == "chat.tag.error" ? "[Chat Error] " : "[System] ") + ("[CHAT] " + oneLine(all))};
    const auto done = [&] {  // 주소가 글자로 다 보이면 또 적지 않는다
        if (!to.empty() && words.find(to) == words.npos && out.size() <= 32) out.push_back("[CHAT " + action + "] " + oneLine(words) + " -> " + oneLine(to));
        words.clear();
    };
    for (const TextPart& p : parts) {  // 같은 것을 여는 조각이 이어지면 한 줄로
        std::string does, what;
        if (const Nbt* click = p.style.clickEvent.get())
            for (const auto& k : kActions) if (click->string("action") == k[0]) does = k[2], what = click->string(k[1]);
        if (does == "SUGGESTION" && what.compare(0, 6, "/tell ") == 0) what.clear();  // 바닐라가 사람 이름마다 붙이는 것
        if (does != action || what != to) done(), action = does, to = what;
        words += widgets::utf8(p.text);
    }
    return done(), out;
}

}  // namespace mc
