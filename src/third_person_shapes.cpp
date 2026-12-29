// 블록 상태 번호마다 카메라가 부딪히는 모양. 버전마다 뽑아 둔 것 (26.4.1 은 26.4 와 같다)
#include "version.h"
#if MC >= 260400
#include "gen/26.4/third_person_shapes.h"
#else
#include "gen/26.3/third_person_shapes.h"
#endif
