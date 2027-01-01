#pragma once
// 맥의 빌드에서만 모든 파일의 맨 앞에 들어간다: MSVC 에만 있는 이름들
#ifdef __cplusplus
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <ctime>
#include <filesystem>
#include <string>
#include <strings.h>
#include <system_error>
#include <algorithm>
#include <dispatch/dispatch.h>
#include <execution>
#include <iterator>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>
#include <xlocale.h>
#define __declspec(x)
#define __stdcall
#define __cdecl
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _fileno fileno
inline int _dup2(int from, int to) { return dup2(from, to) < 0 ? -1 : 0; }  // 윈도우의 것은 되면 0 이다
#define swprintf_s(to, ...) swprintf((to), sizeof(to) / sizeof *(to), __VA_ARGS__)
#define sscanf_s sscanf
#define _mkgmtime timegm
#define _locale_t locale_t
#define _towlower_l towlower_l
#define _towupper_l towupper_l
#define _create_locale(kind, name) newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr)
template <std::size_t N> int wcscpy_s(wchar_t (&to)[N], const wchar_t* from) { return wcslcpy(to, from, N) < N ? 0 : ERANGE; }
template <std::size_t N> int wcscpy_s(wchar_t (&to)[N], const char* from) { return wcslcpy(to, std::filesystem::path(from).wstring().c_str(), N) < N ? 0 : ERANGE; }
inline int fopen_s(std::FILE** out, const char* at, const char* how) { return (*out = std::fopen(at, how)) ? 0 : errno; }
template <std::size_t N> int getenv_s(std::size_t* n, char (&out)[N], const char* name) {
    const char* v = std::getenv(name);
    *n = v ? std::char_traits<char>::length(v) + 1 : 0;
    if (out[0] = 0; *n > N) return ERANGE;
    for (std::size_t i = 0; i < *n; i++) out[i] = v[i];
    return 0;
}
inline int localtime_s(std::tm* out, const std::time_t* t) { return localtime_r(t, out) ? 0 : EINVAL; }
inline int gmtime_s(std::tm* out, const std::time_t* t) { return gmtime_r(t, out) ? 0 : EINVAL; }
inline std::wstring macWide(const char* s) { return std::filesystem::path(s).wstring(); }
inline int _wcsicmp(const wchar_t* a, const wchar_t* b) { return wcscasecmp(a, b); }
inline int _wcsicmp(const char* a, const wchar_t* b) { return wcscasecmp(macWide(a).c_str(), b); }
inline int _wcsicmp(const char* a, const char* b) { return wcscasecmp(macWide(a).c_str(), macWide(b).c_str()); }
namespace std {  // 여러 스레드로 나누는 셈. 맥의 표준 라이브러리에는 아직 없어 맥의 것(GCD)으로 한다
namespace execution { struct MacPar {}; inline constexpr MacPar par{}; }
template <class It, class F> void for_each(const execution::MacPar&, It a, It b, F f) {
    struct Work { It at; F& f; } work{a, f};
    dispatch_apply_f(size_t(b - a), DISPATCH_APPLY_AUTO, &work, [](void* p, size_t i) { auto& w = *static_cast<Work*>(p); w.f(w.at[ptrdiff_t(i)]); });
}
template <class It, class Out, class F> Out transform(const execution::MacPar&, It a, It b, Out out, F f) {
    struct Work { It at; Out to; F& f; } work{a, out, f};
    dispatch_apply_f(size_t(b - a), DISPATCH_APPLY_AUTO, &work, [](void* p, size_t i) { auto& w = *static_cast<Work*>(p); w.to[ptrdiff_t(i)] = w.f(w.at[ptrdiff_t(i)]); });
    return out + (b - a);
}
}
namespace std {  // libc++ 에는 소수를 읽는 from_chars 가 없다. strtod 는 나라마다 소수점이 달라 늘 "C" 로 읽는다
template <class T, enable_if_t<is_floating_point_v<T>, int> = 0> from_chars_result from_chars(const char* a, const char* b, T& out) {
    const char* p = a;
    if (p == b || *p == '+' || *p == ' ' || (*p >= '\t' && *p <= '\r')) return {a, errc::invalid_argument};
    const string text(a, size_t(b - a));
    char* end = nullptr;
    static const locale_t plain = newlocale(LC_ALL_MASK, "C", nullptr);
    if (const size_t digits = text.find_first_not_of('-'); digits != string::npos && text.size() > digits + 1 && text[digits] == '0' && (text[digits + 1] | 32) == 'x') return out = 0, from_chars_result{a + digits + 1, errc()};  // 0x 는 읽지 않는다
    errno = 0;
    const T v = is_same_v<T, float> ? T(strtof_l(text.c_str(), &end, plain)) : T(strtod_l(text.c_str(), &end, plain));
    if (end == text.c_str()) return {a, errc::invalid_argument};
    if (errno == ERANGE) return {a + (end - text.c_str()), errc::result_out_of_range};
    return out = v, from_chars_result{a + (end - text.c_str()), errc()};
}
}
#endif
