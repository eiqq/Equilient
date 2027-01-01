#pragma once
// 맥의 빌드에서만: http.cpp 가 쓰는 WinHTTP 를 맥에 든 libcurl 로 (몸통은 src/mac/winhttp.cpp). 주소를 읽는 규칙과 옮겨 가기는 http.cpp 의 것 그대로다
#include <windows.h>
using HINTERNET = void*;
using INTERNET_PORT = unsigned short;
struct OVERLAPPED { DWORD Offset, OffsetHigh; };
enum : DWORD { WINHTTP_ACCESS_TYPE_NO_PROXY = 1, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY = 4, WINHTTP_FLAG_SECURE = 1, WINHTTP_FLAG_ESCAPE_DISABLE = 2, WINHTTP_FLAG_ESCAPE_DISABLE_QUERY = 4,
               WINHTTP_OPTION_IPV6_FAST_FALLBACK = 140, WINHTTP_OPTION_DISABLE_FEATURE = 63, WINHTTP_OPTION_AUTOLOGON_POLICY = 77, WINHTTP_DISABLE_COOKIES = 1, WINHTTP_DISABLE_REDIRECTS = 2, WINHTTP_DISABLE_AUTHENTICATION = 4,
               WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH = 2, WINHTTP_ADDREQ_FLAG_ADD = 0x20000000, WINHTTP_QUERY_CONTENT_TYPE = 1, WINHTTP_QUERY_CONTENT_LENGTH = 5, WINHTTP_QUERY_STATUS_CODE = 19, WINHTTP_QUERY_TRANSFER_ENCODING = 21, WINHTTP_QUERY_RAW_HEADERS_CRLF = 22,
               WINHTTP_QUERY_LOCATION = 33, WINHTTP_QUERY_FLAG_NUMBER = 0x20000000, WINHTTP_QUERY_FLAG_NUMBER64 = 0x08000000, ERROR_WINHTTP_HEADER_NOT_FOUND = 12150 };
constexpr INTERNET_PORT INTERNET_DEFAULT_HTTPS_PORT = 443;
#define WINHTTP_HEADER_NAME_BY_INDEX nullptr
#define WINHTTP_NO_OUTPUT_BUFFER nullptr
#define WINHTTP_NO_HEADER_INDEX nullptr
HINTERNET WinHttpOpen(const wchar_t* agent, DWORD access, const wchar_t*, const wchar_t*, DWORD);
HINTERNET WinHttpConnect(HINTERNET session, const wchar_t* host, INTERNET_PORT port, DWORD);
HINTERNET WinHttpOpenRequest(HINTERNET connection, const wchar_t* method, const wchar_t* path, const wchar_t*, const wchar_t*, const wchar_t**, DWORD flags);
BOOL WinHttpCloseHandle(HINTERNET h);
BOOL WinHttpSetTimeouts(HINTERNET h, int resolve, int connect, int send, int receive);
BOOL WinHttpSetOption(HINTERNET h, DWORD what, void*, DWORD);
BOOL WinHttpAddRequestHeaders(HINTERNET h, const wchar_t* line, DWORD, DWORD);
BOOL WinHttpSendRequest(HINTERNET h, const wchar_t*, DWORD, void* body, DWORD n, DWORD total, DWORD_PTR);
BOOL WinHttpWriteData(HINTERNET h, const void* data, DWORD n, DWORD* done);
BOOL WinHttpReceiveResponse(HINTERNET h, void*);
BOOL WinHttpQueryHeaders(HINTERNET h, DWORD what, const wchar_t*, void* out, DWORD* bytes, DWORD* index);
BOOL WinHttpQueryDataAvailable(HINTERNET h, DWORD* ready);  // 올 때까지 기다린다. 0 이면 끝났다
BOOL WinHttpReadData(HINTERNET h, void* out, DWORD n, DWORD* done);
BOOL ReadFile(HANDLE h, void* out, DWORD n, DWORD* done, OVERLAPPED* at);  // at 의 자리에서
