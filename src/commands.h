#pragma once
#include "component.h"

#if MC >= 260400
#include <regex>
#endif
#include <set>

namespace mc {
class Game;
class Registries;
struct ScreenHost;

// 연결마다 하나. 입력 문자열은 UTF-8, 범위와 커서는 Java와 같은 UTF-16 단위.
class Commands {
public:
    struct Suggestion {
        std::string text;
        std::optional<Component> tooltip;
    };
    struct Result {
        int start = 0, end = 0, usageStart = 0, parsed = 0;
        bool command = false, message = false, pending = false;
        std::vector<Suggestion> suggestions;
        std::vector<Component> usage;
    } result;
    struct Check { bool valid, restricted, message; }; // restricted는 권한이 있어야만 실행 가능

    bool handle(int packet, Reader r, const Game& game);
    void readTree(Reader r, const Registries& reg);  // 26.4 부터는 설정 단계에서도 온다 (ClientCommonPacketListenerImpl.handleCommands)
    void readTags(Reader r);  // configuration의 update_tags도 받는다.
    void update(ScreenHost&, const std::string& text, int cursor = -1, bool commandsOnly = false, bool request = true);
    StyledText format(std::string_view text, int offset) const;
    Check check(const Game&, std::string_view command) const;  // '/' 제외
    bool needsSigning(const Game&, std::string_view command) const;
    bool containsMessage(const Game&, std::string_view command) const;
    std::vector<std::pair<std::string, std::string>> signedArguments(const Game&, std::string_view command) const;  // 서명할 인자의 이름과 적은 글자 그대로 (SignableCommand)
    std::size_t size() const { return nodes.size(); }
    unsigned revision = 0;
    bool permissions = true;  // 접속 후에는 자기 ENTITY_EVENT가 선택자 권한을 갱신한다.
    // 그릴 때의 조준 결과가 있으면 지정한다. 비어 있으면 입력할 때 다시 조준한다.
    std::optional<std::array<int, 3>> blockHit;
    std::optional<std::array<double, 3>> hitLocation;
    std::string selectedEntity;
    std::vector<std::string> sounds, postEffects;
private:
    struct Node {
        int first = 0, count = 0, redirect = -1, flags = 0, options = 0;
        std::string name, parser, registry, provider;
        double low = 0, high = 0;
        std::int64_t minValue = 0, maxValue = 0;
#if MC >= 260400
        std::vector<std::string> literals;               // SuggestLiteralString
        std::shared_ptr<const std::wregex> pattern;      // PatternStringArgument
        std::optional<Component> patternError;
#endif
        int kind() const { return flags & 3; }
    };
    struct Match { int node, start, end; };
    struct Parse {
        int parsed = 0;
        bool message = false, executable = false;
        std::vector<Match> path;
        std::vector<Component> errors;
    };
    struct Engine;
    std::vector<Node> nodes;
    std::vector<int> children;
    int root = -1, pendingId = -1, cursorPos = 0;
    std::set<std::string> custom, dimensions;
    const Resources *soundPack = nullptr, *effectPack = nullptr;
    std::unordered_map<std::string, std::vector<std::string>> tags;
    std::u16string input;
    Parse parsed;
    std::string completed;
    int completedAt = -1;
    unsigned completionRevision = 0;
    std::vector<std::string> answers;
    void finish();
};
}  // namespace mc
