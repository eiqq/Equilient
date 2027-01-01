#pragma once
// 맥의 빌드에서만 보이는 windows.h. 윈도우용으로 적은 소스가 부르는 작은 함수들을 맥의 것으로 잇는다 (몸통은 src/mac/win.cpp)
//   윈도우판이 먼저다: 여기에 맞추려고 윈도우의 소스를 고치지 않는다. 느려도 되고, 없는 것은 실패했다고 답한다
#include <cstddef>
#include <cstdint>
#include <string>

#ifdef __OBJC__
#include <objc/objc.h>  // 거기의 BOOL 은 bool 이다. 둘이 함께 쓰는 구조체에는 INT 로 적는다
#else
using BOOL = int;
#endif
using BYTE = unsigned char; using WORD = unsigned short; using DWORD = unsigned long; using UINT = unsigned; using LONG = long; using ULONG = unsigned long; using INT = int;
using WCHAR = wchar_t; using LONGLONG = long long; using ULONGLONG = unsigned long long; using DWORD64 = unsigned long long; using SIZE_T = std::size_t; using INT_PTR = std::intptr_t; using UINT_PTR = std::uintptr_t;
using LPARAM = std::intptr_t; using WPARAM = std::uintptr_t; using LRESULT = std::intptr_t; using BOOLEAN = unsigned char; using UINT32 = unsigned; using HRESULT = long; using NTSTATUS = long;
using HANDLE = void*; using HWND = void*; using HMODULE = void*; using HINSTANCE = void*; using LPVOID = void*; using LPCWSTR = const wchar_t*; using LPWSTR = wchar_t*; using PUCHAR = unsigned char*; using PWSTR = wchar_t*;
using FARPROC = void (*)();
using DWORD_PTR = std::uintptr_t; using LONG_PTR = std::intptr_t; using PCWSTR = const wchar_t*; using LPCSTR = const char*; using HRSRC = void*; using LPOLESTR = wchar_t*;
union LARGE_INTEGER { struct { unsigned LowPart; int HighPart; }; LONGLONG QuadPart; };
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
#define TRUE 1
#define FALSE 0
#define CALLBACK
#define WINAPI
#define MAX_PATH 1024
#define SUCCEEDED(hr) ((hr) >= 0)
#define FAILED(hr) ((hr) < 0)
constexpr HRESULT S_OK = 0, S_FALSE = 1, E_FAIL = -2147467259, E_OUTOFMEMORY = -2147024882, E_INVALIDARG = -2147024809, E_ABORT = -2147467260;
inline HRESULT HRESULT_FROM_WIN32(DWORD e) { return e ? HRESULT(-2147024896 + long(e & 0xffff)) : 0; }

struct WinPath {  // 윈도우의 소스는 경로를 wchar_t 로 주고, 맥의 fs::path::c_str() 은 char 다. 둘 다 받는다
    std::string text;
    bool none = false;
    WinPath(const char* s) : text(s ? s : ""), none(!s) {}
    WinPath(const wchar_t* s);
    WinPath(std::nullptr_t) : none(true) {}
    const char* c_str() const { return text.c_str(); }
};

// ---- 오류 ----
DWORD GetLastError();
void SetLastError(DWORD e);
enum : DWORD { ERROR_SUCCESS = 0, ERROR_FILE_NOT_FOUND = 2, ERROR_PATH_NOT_FOUND = 3, ERROR_ACCESS_DENIED = 5, ERROR_NO_MORE_FILES = 18, ERROR_SHARING_VIOLATION = 32, ERROR_HANDLE_DISK_FULL = 39, ERROR_FILE_EXISTS = 80,
               ERROR_DISK_FULL = 112, ERROR_ALREADY_EXISTS = 183, ERROR_NOT_SUPPORTED = 50, ERROR_MORE_DATA = 234, ERROR_INSUFFICIENT_BUFFER = 122 };

// ---- 파일 ----
inline const HANDLE INVALID_HANDLE_VALUE = reinterpret_cast<HANDLE>(std::intptr_t(-1));
enum : DWORD { GENERIC_READ = 0x80000000, GENERIC_WRITE = 0x40000000, DELETE_ACCESS = 0x10000, FILE_READ_ATTRIBUTES = 0x80, FILE_LIST_DIRECTORY = 1,
               FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2, FILE_SHARE_DELETE = 4, CREATE_NEW = 1, CREATE_ALWAYS = 2, OPEN_EXISTING = 3, OPEN_ALWAYS = 4,
               FILE_ATTRIBUTE_READONLY = 1, FILE_ATTRIBUTE_HIDDEN = 2, FILE_ATTRIBUTE_DIRECTORY = 0x10, FILE_ATTRIBUTE_NORMAL = 0x80, FILE_ATTRIBUTE_TEMPORARY = 0x100, FILE_ATTRIBUTE_REPARSE_POINT = 0x400, INVALID_FILE_ATTRIBUTES = 0xffffffff,
               FILE_FLAG_OPEN_REPARSE_POINT = 0x200000, FILE_FLAG_BACKUP_SEMANTICS = 0x2000000, FILE_FLAG_SEQUENTIAL_SCAN = 0x8000000, FILE_BEGIN = 0, FILE_CURRENT = 1, FILE_END = 2, FILE_TYPE_DISK = 1, FILE_TYPE_UNKNOWN = 0,
               MOVEFILE_REPLACE_EXISTING = 1, MOVEFILE_COPY_ALLOWED = 2, MOVEFILE_DELAY_UNTIL_REBOOT = 4, MOVEFILE_WRITE_THROUGH = 8, PAGE_READONLY = 2, FILE_MAP_READ = 4 };
#define DELETE DELETE_ACCESS
struct BY_HANDLE_FILE_INFORMATION { DWORD dwFileAttributes, nFileSizeHigh, nFileSizeLow, nNumberOfLinks; FILETIME ftLastWriteTime; };
struct WIN32_FIND_DATAW { DWORD dwFileAttributes, nFileSizeHigh, nFileSizeLow; FILETIME ftLastWriteTime; wchar_t cFileName[MAX_PATH]; };
struct WIN32_FILE_ATTRIBUTE_DATA { DWORD dwFileAttributes, nFileSizeHigh, nFileSizeLow; FILETIME ftLastWriteTime; };
struct FILE_DISPOSITION_INFO { BOOLEAN DeleteFile; };
struct FILE_RENAME_INFO { BOOLEAN ReplaceIfExists; HANDLE RootDirectory; DWORD FileNameLength; wchar_t FileName[1]; };
enum FILE_INFO_BY_HANDLE_CLASS { FileRenameInfo = 3, FileDispositionInfo = 4 };
enum GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard };
HANDLE CreateFileW(const WinPath& at, DWORD access, DWORD share, void*, DWORD how, DWORD flags, HANDLE);
BOOL CloseHandle(HANDLE h);
BOOL ReadFile(HANDLE h, void* out, DWORD n, DWORD* done, void*);
BOOL WriteFile(HANDLE h, const void* data, DWORD n, DWORD* done, void*);
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER* now, DWORD from);
BOOL SetEndOfFile(HANDLE h);
BOOL FlushFileBuffers(HANDLE h);
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* size);
DWORD GetFileType(HANDLE h);
BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION* out);
BOOL SetFileInformationByHandle(HANDLE h, FILE_INFO_BY_HANDLE_CLASS what, void* data, DWORD size);
DWORD GetFileAttributesW(const WinPath& at);
BOOL GetFileAttributesExW(const WinPath& at, GET_FILEEX_INFO_LEVELS, void* out);
BOOL SetFileAttributesW(const WinPath& at, DWORD);
BOOL DeleteFileW(const WinPath& at);
BOOL MoveFileExW(const WinPath& from, const WinPath& to, DWORD flags);
inline BOOL MoveFileW(const WinPath& from, const WinPath& to) { return MoveFileExW(from, to, 0); }
UINT GetTempFileNameW(const WinPath& folder, const wchar_t* prefix, UINT, wchar_t* out);
HANDLE FindFirstFileW(const WinPath& pattern, WIN32_FIND_DATAW* out);  // "폴더/*" 만
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* out);
BOOL FindClose(HANDLE h);
HANDLE CreateFileMappingW(HANDLE file, void*, DWORD, DWORD, DWORD, const wchar_t*);
void* MapViewOfFile(HANDLE mapping, DWORD, DWORD, DWORD, SIZE_T);
BOOL UnmapViewOfFile(const void* at);

// ---- 프로세스, 스레드, 이름 있는 것 (다른 창과 나누는 것은 임시 폴더의 파일로) ----
enum : DWORD { WAIT_OBJECT_0 = 0, WAIT_ABANDONED = 0x80, WAIT_TIMEOUT = 258, WAIT_FAILED = 0xffffffff, INFINITE = 0xffffffff, SYNCHRONIZE = 0x100000, EVENT_MODIFY_STATE = 2 };
enum { THREAD_PRIORITY_IDLE = -15, THREAD_PRIORITY_LOWEST = -2, THREAD_PRIORITY_BELOW_NORMAL = -1, THREAD_PRIORITY_NORMAL = 0, THREAD_PRIORITY_ABOVE_NORMAL = 1 };
HANDLE CreateMutexW(void*, BOOL own, const wchar_t* name);
HANDLE CreateEventW(void*, BOOL manual, BOOL set, const wchar_t* name);
HANDLE OpenEventW(DWORD, BOOL, const wchar_t* name);
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
BOOL ReleaseMutex(HANDLE h);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
void Sleep(DWORD ms);
DWORD GetCurrentProcessId();
DWORD GetCurrentThreadId();
inline HANDLE GetCurrentThread() { return nullptr; }
inline HANDLE GetCurrentProcess() { return nullptr; }
BOOL SetThreadPriority(HANDLE, int priority);
int GetThreadPriority(HANDLE);
DWORD GetModuleFileNameW(HMODULE, wchar_t* out, DWORD size);  // 이 프로그램의 것만
HMODULE GetModuleHandleW(const wchar_t* name);
HMODULE LoadLibraryW(const WinPath& at);  // X.dll 은 같은 자리의 X.dylib
inline HMODULE LoadLibraryExW(const WinPath& at, void*, DWORD) { return LoadLibraryW(at); }
constexpr DWORD LOAD_LIBRARY_SEARCH_SYSTEM32 = 0x800;
FARPROC GetProcAddress(HMODULE h, const char* name);
BOOL FreeLibrary(HMODULE h);
DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* out, DWORD size);
DWORD GetEnvironmentVariableA(const char* name, char* out, DWORD size);
BOOL SetEnvironmentVariableW(const wchar_t* name, const wchar_t* value);
BOOL SetDllDirectoryW(const WinPath&);

// ---- 글과 시각 ----
enum : UINT { CP_ACP = 0, CP_OEMCP = 1, CP_UTF8 = 65001 };
enum : DWORD { MB_ERR_INVALID_CHARS = 8, WC_ERR_INVALID_CHARS = 0x80 };
int MultiByteToWideChar(UINT page, DWORD flags, const char* in, int n, wchar_t* out, int room);  // wchar_t 는 여기서 글자 하나(UTF-32)다
int WideCharToMultiByte(UINT page, DWORD flags, const wchar_t* in, int n, char* out, int room, const char*, BOOL*);
DWORD CharUpperBuffW(wchar_t* text, DWORD n);
void GetLocalTime(SYSTEMTIME* out);
void GetSystemTimeAsFileTime(FILETIME* out);
BOOL QueryPerformanceCounter(LARGE_INTEGER* out);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* out);
ULONGLONG GetTickCount64();

// ---- 바탕화면 ----
constexpr int SW_SHOWNORMAL = 1, SW_HIDE = 0;
HINSTANCE ShellExecuteW(HWND, const wchar_t* verb, const WinPath& what, const wchar_t*, const wchar_t*, int);  // 폴더, 파일, 주소를 여는 것만
struct MEMORYSTATUSEX { DWORD dwLength, dwMemoryLoad; ULONGLONG ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual; };
BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* out);

// ---- 그 밖의 작은 것 ----
constexpr int CSTR_LESS_THAN = 1, CSTR_EQUAL = 2, CSTR_GREATER_THAN = 3;
int CompareStringOrdinal(const wchar_t* a, int n, const wchar_t* b, int m, BOOL ignoreCase);
DWORD CharLowerBuffW(wchar_t* text, DWORD n);
constexpr const wchar_t* LOCALE_NAME_INVARIANT = L"";
constexpr DWORD LCMAP_LOWERCASE = 0x100, LCMAP_UPPERCASE = 0x200;
int LCMapStringEx(const wchar_t*, DWORD how, const wchar_t* in, int n, wchar_t* out, int room, void*, void*, LPARAM);
BOOL SystemTimeToFileTime(const SYSTEMTIME* in, FILETIME* out);
BOOL CreateDirectoryW(const WinPath& at, void*);
BOOL CreateHardLinkW(const WinPath& to, const WinPath& from, void*);
BOOL CopyFileW(const WinPath& from, const WinPath& to, BOOL keep);
inline void SecureZeroMemory(void* p, std::size_t n) { for (volatile unsigned char* b = static_cast<unsigned char*>(p); n; n--) *b++ = 0; }
void* LocalFree(void* p);
struct SYSTEM_INFO { DWORD dwNumberOfProcessors; };
void GetSystemInfo(SYSTEM_INFO* out);
struct RECT { LONG left, top, right, bottom; };
inline BOOL GetClientRect(HWND, RECT* out) { return *out = {}, TRUE; }  // 창 위에 띄우는 유튜브에만 쓴다. 맥에는 아직 없다
inline BOOL IsIconic(HWND) { return FALSE; }
HWND GetForegroundWindow();
struct SHFILEOPSTRUCTW { HWND hwnd; UINT wFunc; const wchar_t *pFrom, *pTo; UINT fFlags; INT fAnyOperationsAborted; };
enum : UINT { FO_DELETE = 3, FOF_SILENT = 4, FOF_NOCONFIRMATION = 0x10, FOF_ALLOWUNDO = 0x40, FOF_NOERRORUI = 0x400, FOF_WANTNUKEWARNING = 0x4000 };
int SHFileOperationW(SHFILEOPSTRUCTW* job);  // 휴지통으로 보내는 것만
constexpr UINT MB_ICONERROR = 0x10, MB_ICONWARNING = 0x30, MB_YESNO = 4;
int MessageBoxW(HWND, const WinPath& text, const WinPath& title, UINT);
constexpr DWORD STD_INPUT_HANDLE = DWORD(-10), STD_OUTPUT_HANDLE = DWORD(-11), ATTACH_PARENT_PROCESS = DWORD(-1), ASFW_ANY = DWORD(-1);
inline BOOL AllowSetForegroundWindow(DWORD) { return TRUE; }
inline BOOL SetConsoleOutputCP(UINT) { return TRUE; }
inline BOOL EmptyWorkingSet(HANDLE) { return TRUE; }
constexpr int THREAD_PRIORITY_HIGHEST = 2;
constexpr DWORD QS_ALLINPUT = 0x4ff;
inline DWORD MsgWaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD ms, DWORD) { return Sleep(ms < 1 ? ms : 1), WAIT_TIMEOUT; }  // 입력이 오면 깨는 대신 1ms 씩 잔다
inline DWORD MsgWaitForMultipleObjectsEx(DWORD, const HANDLE*, DWORD ms, DWORD, DWORD) { return Sleep(ms < 1 ? ms : 1), WAIT_TIMEOUT; }
constexpr DWORD MWMO_INPUTAVAILABLE = 4;
inline void YieldProcessor() {
#if defined(__aarch64__)
    __asm__ volatile("yield");
#else
    __asm__ volatile("pause");
#endif
}
int IdnToAscii(DWORD, const wchar_t* in, int n, wchar_t* out, int room);  // 이름 한 토막을 xn-- 로
