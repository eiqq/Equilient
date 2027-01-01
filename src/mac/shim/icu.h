#pragma once
// 맥의 빌드에서만: 맥에 든 ICU (libicucore) 에서 쓰는 것. 헤더는 맥에 들어 있지 않아 여기에 적는다
#include <cstdint>
extern "C" {
using UChar = char16_t;
using UBool = signed char;
using UDate = double;
using UDateFormat = void;
enum UErrorCode : int { U_ZERO_ERROR = 0 };
enum UDateFormatStyle : int { UDAT_PATTERN = -2 };
std::int32_t ucal_getCanonicalTimeZoneID(const UChar* id, std::int32_t n, UChar* out, std::int32_t room, UBool* system, UErrorCode* status);
UDate ucal_getNow();
UDateFormat* udat_open(UDateFormatStyle time, UDateFormatStyle date, const char* locale, const UChar* zone, std::int32_t zoneLength, const UChar* pattern, std::int32_t patternLength, UErrorCode* status);
void udat_close(UDateFormat* f);
std::int32_t udat_format(const UDateFormat* f, UDate at, UChar* out, std::int32_t room, void* position, UErrorCode* status);
char* u_strToUTF8(char* out, std::int32_t room, std::int32_t* used, const UChar* in, std::int32_t n, UErrorCode* status);
}
inline bool U_FAILURE(UErrorCode e) { return e > 0; }
