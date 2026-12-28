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
    };
    KeyBinds();
    int size() const { return static_cast<int>(mappings.size()); }
    int find(const std::string& name) const;
    const Mapping& operator[](int i) const { return mappings[i]; }
    void bind(int i, int key);
    void reset();
    std::vector<int> conflicts(int i) const;
    Component display(int i, const Language& language) const;
    void install(Language& language) const;  // 이 객체와 언어가 같은 주소에 남아 있어야 한다
    static int parse(const std::string& name);
    static std::string name(int key);
    void setToggle(int i, bool toggle);
    void set(int key, bool down);
    void click(int key);
    bool consumeClick(int i);
    bool isDown(int i) const { return i >= 0 && i < size() && mappings[i].down; }
    bool shiftDown = false;  // 확장 보기용 실제 Shift. 웅크리기 설정과 무관하다
    void releaseAll();
    void restoreToggleStatesOnScreenClosed();
    void resetToggleKeys();
    void setAll(const bool* keyboard, int count);
private:
    std::vector<Mapping> mappings;
    std::vector<int> byKey;
    void index();
};

}  // namespace mc
