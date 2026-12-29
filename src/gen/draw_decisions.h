#pragma once
// 버전마다 뽑아 둔 것 가운데 지금 빌드하는 버전의 것
#include "../version.h"
#if MC == 260300
#include "26.3/draw_decisions.h"
#elif MC == 260400
#include "26.4/draw_decisions.h"
#else
#include "26.4.1/draw_decisions.h"
#endif
