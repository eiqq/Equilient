#pragma once
// 오른쪽부터 쓰는 글(아랍어, 히브리어): 글자를 이어 쓰고 보이는 차례로 놓는다 (FormattedBidiReorder). 윈도우에 든 ICU(icu.dll, 윈도우 10 1903 부터)가 한다
#include "component.h"

namespace mc {

bool turnsText(std::u16string_view text);  // 순서가 달라질 수 있는 글자가 있다. 거의 모든 글은 여기서 거짓이고, 그러면 bidi 를 부르지 않는다
std::optional<StyledText> bidi(const std::vector<TextPart>& parts, bool rightToLeft);  // rightToLeft: 고른 언어가 오른쪽부터다. ICU 가 없으면 비었다

}  // namespace mc
