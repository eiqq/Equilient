#pragma once
// 버전마다 뽑아 둔 것 가운데 지금 빌드하는 버전의 것 (26.4.1 은 26.4 와 같다)
#include "../version.h"
#if MC == 260300
#include "26.3/attribute_ranges.h"
#else
#include "26.4/attribute_ranges.h"
#endif
