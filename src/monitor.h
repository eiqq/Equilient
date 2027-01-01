#pragma once
// 이 PC 에 꽂힌 모니터 하나 (Window::monitors, 애드온의 window.monitors)
#include <string>

namespace mc {

struct Monitor {
    std::string id, name;  // id: 기억해 둘 이름. 이름이 같은 모니터가 여럿이면 뒤의 것에 번호가 붙는다
    int width = 0, height = 0;
    float rate = 0;        // 초당 새로 그리는 횟수
    bool current = false;  // 지금 창이 있는 곳
    int x = 0, y = 0;      // 모니터를 모두 이은 자리에서 왼쪽 위
};

}  // namespace mc
