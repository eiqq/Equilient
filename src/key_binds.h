#pragma once
#include <string>
#include <vector>

namespace mc {
struct Language;
struct Component;

// SDL 스캔 코드는 양수, 마우스는 단추 번호의 음수, 미지정은 0.
class KeyBinds {
public:
    struct Mapping {
        std::string name, category;
        int categoryOrder = 0, order = 0, key = 0, defaultKey = 0;
        int clicks = 0;
        bool down = false, toggle = false, canToggle = false, restore = false, released = false;
        bool kept = false;  // 화면이 뜰 때 누르고 있었고 아직 떼지 않았다
        bool typed = false; // 화면에서 누른 키가 화면이 닫힌 뒤에도 눌려 있다. 바닐라처럼 눌린 상태(down)이지만 누른 사건은 없다
        bool held = false;  // 손이 아닌 것(애드온)이 누르고 있다. 손으로 누른 것(down)과 따로라서 서로 지우지 않는다
    };
    KeyBinds();
    bool asleep = false;  // Window::asleep 과 함께 켜고 끈다
    int size() const { return static_cast<int>(mappings.size()); }
    int find(const std::string& name) const;
    const Mapping& operator[](int i) const { return mappings[i]; }
    unsigned revision = 0;
    void bind(int i, int key);
    void reset();
    std::vector<int> conflicts(int i) const;
    Component display(int i, const Language& language) const;
    void install(Language& language) const;  // 이 객체와 언어가 같은 주소에 남아 있어야 한다
    static int parse(const std::string& name);
    static std::string name(int key);
    void setToggle(int i, bool toggle);
    bool filtering() const { return !blocked.empty(); }
    bool intercept(int key, bool down, bool repeat, bool playing);
    void set(int key, bool down);
    void click(int key);
    bool consumeClick(int i);
    bool isDown(int i) const { return !asleep && i >= 0 && i < size() && (mappings[i].down || mappings[i].held); }
    bool isPressed(int i) const { return isDown(i) && (mappings[i].held || !mappings[i].typed); }  // 애드온의 키가 보는 것: 화면에서 치던 글자는 뺀다
    void inScreen(int key, bool heard = false) { for (auto& m : mappings) if (m.key == key) m.kept = heard; }  // 화면이 뜬 동안 새로 누르거나 뗐다. heard: 상자처럼 애드온도 그 누름을 들었다
    void hold(int i, bool on) { if (!asleep && i >= 0 && i < size()) mappings[i].held = on; }  // 이 동작을 누르고 있게 한다. 화면이 뜨면(releaseAll) 풀린다
    bool tap(int i, const void* source, bool once);  // 다음 입력 때까지. 단축 칸처럼 틱에 한 번만 읽는 것은 겹쳐 쌓지 않는다
    void cancel(const void* source);
    bool shiftDown = false;  // 확장 보기용 실제 Shift. 웅크리기 설정과 무관하다
    void releaseAll();
    void releaseHeld();  // 창을 떠날 때: 손을 뗀 것만큼만. 토글로 켜 둔 달리기와 웅크리기는 그대로다 (바닐라도 SDL 이 키를 뗐다고 알리는 것뿐이다)
    void restoreToggleStatesOnScreenClosed();
    void resetToggleKeys();
    void setAll(const bool* keyboard, int count);
private:
    std::vector<Mapping> mappings;
    std::vector<int> byKey, blocked;
    std::vector<std::pair<int, const void*>> taps;
    void index();
};

}  // namespace mc
