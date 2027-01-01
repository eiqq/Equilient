// Lua 5.4 를 C++ 로, 한 덩어리로 빌드한다 (Lua 에 딸린 onelua.c 처럼). C++ 로 빌드해야 Lua 의 오류가 예외가 되어, 오류가 지나가는 길에 있는 우리 물체가 치워진다
// 파일, 운영 체제, 디버그, 모듈 읽기(liolib, loslib, ldblib, loadlib, linit)는 third_party/lua 에 없고 여기에도 넣지 않는다. 애드온이 파일과 프로세스에 닿을 길이 처음부터 없다
#ifdef _MSC_VER
#pragma warning(push, 0)
#pragma warning(disable : 4702 4310 4324 4334 4127 4244 4267 4701 4703 4996)
#endif

#include "../../../third_party/lua/lprefix.h"

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LUA_CORE
#define LUA_LIB
#define ltable_c
#define lvm_c
#include "../../../third_party/lua/luaconf.h"

// 속의 이름은 이 파일 밖으로 내보내지 않는다
#undef LUAI_FUNC
#undef LUAI_DDEC
#undef LUAI_DDEF
#define LUAI_FUNC static
#define LUAI_DDEC(def)
#define LUAI_DDEF static

#include "../../../third_party/lua/lzio.c"
#include "../../../third_party/lua/lctype.c"
#include "../../../third_party/lua/lopcodes.c"
#include "../../../third_party/lua/lmem.c"
#include "../../../third_party/lua/lundump.c"
#include "../../../third_party/lua/ldump.c"
#include "../../../third_party/lua/lstate.c"
#include "../../../third_party/lua/lgc.c"
#include "../../../third_party/lua/llex.c"
#include "../../../third_party/lua/lcode.c"
// 큰 코드를 읽는 일(load)도 Lua 의 명령을 거치지 않는다. 문장과 식마다 (enterlevel) 시간을 묻는다
static int eqLate(size_t work = 0);
#define luaE_incCstack(L) ((eqLate() ? luaG_runerror(L, "took too long") : (void)0), luaE_incCstack(L))
#include "../../../third_party/lua/lparser.c"
#undef luaE_incCstack
#include "../../../third_party/lua/ldebug.c"
#include "../../../third_party/lua/lfunc.c"
#include "../../../third_party/lua/lobject.c"
#include "../../../third_party/lua/ltm.c"
#include "../../../third_party/lua/lstring.c"
#include "../../../third_party/lua/ltable.c"
#include "../../../third_party/lua/ldo.c"
#include "../../../third_party/lua/lvm.c"
// __gc 는 훅이 꺼진 채로 돌아 (lgc.c GCTM) 시간 한도가 닿지 않는다. 끝낼 때 부를 것으로 표시하지 않으니 한 번도 돌지 않는다
#define luaC_checkfinalizer(L, o, mt) ((void)0)
#include "../../../third_party/lua/lapi.c"

// 표나 함수를 글로 바꿀 때 메모리의 주소가 나오지 않게 (tostring, print, string.format 의 %p). 애드온에는 어떤 주소도 주지 않는다
static const void* eqNoPointer(lua_State*, int) { return nullptr; }
#define lua_topointer eqNoPointer

#include "../../../third_party/lua/lauxlib.c"

// 명령 수를 세는 훅은 C 안에서 도는 일을 보지 못한다. 길어질 수 있는 곳마다 시간 확인을 얹는다. 늦었으면 Lua 의 오류로 끝나고,
// 지금 도는 스레드는 다음 명령에서 멈추게 된다 (Script::overdue). 그래서 pcall 로 삼키며 다시 불러도 이어 가지 못한다
namespace mc::addons::lua {
bool late(bool look);      // script.cpp: 지금 도는 부름이 시간을 다 썼다. look 이 거짓이면 시계는 보지 않고 이미 아는 것만
void enter(lua_State* l);  // 이제 이 스레드(코루틴)가 돈다
// 훅 안에서 오류를 내기 전에 부른다. Lua 는 훅을 부르는 동안 그 스레드의 훅을 꺼 두고, 오류로 나가면 다시 켜지 않는다.
// 그대로 두면 xpcall 의 오류 처리 함수와 죽은 코루틴의 __close 가 한도 없이 돈다
void hooked(lua_State* l) { l->allowhook = 1; }
}
static int eqLate(size_t work) {  // work: 이번 걸음이 다룰 바이트. 크면 바로 시계를 보고, 아니면 1024 걸음마다
    static thread_local unsigned steps = 0;
    return mc::addons::lua::late(work >= 0x10000 || (++steps & 0x3ff) == 0);
}
static const char* eqText(lua_State* L, int arg, size_t* size) {  // 큰 글을 다루는 함수는 들어갈 때 시간을 본다
    size_t n = 0;
    const char* s = luaL_checklstring(L, arg, &n);
    if (eqLate(n)) luaL_error(L, "took too long");
    if (size) *size = n;
    return s;
}
static const char* eqToText(lua_State* L, int index, size_t* size) {
    size_t n = 0;
    const char* s = lua_tolstring(L, index, &n);
    if (s && n >= 0x10000 && eqLate(n)) luaL_error(L, "took too long");
    if (size) *size = n;
    return s;
}
static int eqGeti(lua_State* L, int index, lua_Integer n) {  // table.move, insert, remove, concat, sort, unpack 의 걸음
    if (eqLate()) luaL_error(L, "took too long");
    return lua_geti(L, index, n);
}
// 코루틴은 명령 수를 따로 센다. 넘어갈 때마다 시간을 보지 않으면, 저마다 1000 명령을 넘지 않는 코루틴을 끝없이 만들어 한도를 벗어난다
static int eqResume(lua_State* co, lua_State* from, int n, int* results) {
    mc::addons::lua::enter(co);
    const int status = lua_resume(co, from, n, results);
    return mc::addons::lua::enter(from), status;
}
static int eqCloseThread(lua_State* co, lua_State* from) {  // 닫을 때 __close 가 그 코루틴에서 돈다
    mc::addons::lua::enter(co);
    const int status = lua_closethread(co, from);
    return mc::addons::lua::enter(from), status;
}

#define lua_tolstring eqToText
#include "../../../third_party/lua/lbaselib.c"
#undef lua_tolstring
#define lua_resume eqResume
#define lua_closethread eqCloseThread
#include "../../../third_party/lua/lcorolib.c"
#undef lua_resume
#undef lua_closethread
#include "../../../third_party/lua/lmathlib.c"
#define lua_geti eqGeti
#include "../../../third_party/lua/ltablib.c"
#undef lua_geti
#define luaL_checklstring eqText
#include "../../../third_party/lua/lutf8lib.c"

// 패턴 찾기(string.find, match, gmatch, gsub)는 C 안에서만 돌고, 고약한 패턴은 끝나지 않는다.
// 그 안에서 걸음마다 지나는 검사(l_unlikely)에 시간 확인을 얹는다. 시간이 다 되면 그 검사가 참이 되어 Lua 의 오류로 끝난다 (lstrlib.c 에서 이 검사는 모두 오류로 가는 길이다)
#undef l_unlikely
#define l_unlikely(x) (luai_unlikely(x) || eqLate())
// 패턴이 아닌 글 찾기(lmemfind)는 자리마다 memchr 와 memcmp 를 한다. 긴 글 둘이면 제곱으로 걸린다. 늦었으면 "없다"로 끝낸다
#define memcmp(a, b, n) (eqLate(n) ? 1 : memcmp(a, b, n))
#define memchr(s, c, n) (mc::addons::lua::late(false) ? nullptr : memchr(s, c, n))
#include "../../../third_party/lua/lstrlib.c"

#ifdef _MSC_VER
#pragma warning(pop)
#endif
