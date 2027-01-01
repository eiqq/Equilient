// 맥의 빌드에서만: shim/windows.h 의 몸통
#include <sys/clonefile.h>
#include <atomic>
#include <windows.h>
#include <psapi.h>
#include <windns.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <resolv.h>
#include <spawn.h>
#include <string>
#include <sys/file.h>
#include <copyfile.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/stdio.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <wctype.h>

extern char** environ;
namespace fs = std::filesystem;

namespace {
thread_local DWORD last = 0;
bool fail(int e = errno) {
    last = e == ENOENT ? ERROR_FILE_NOT_FOUND : e == ENOTDIR ? ERROR_PATH_NOT_FOUND : e == EEXIST || e == ENOTEMPTY ? ERROR_ALREADY_EXISTS : e == ENOSPC || e == EDQUOT ? ERROR_DISK_FULL
         : e == EWOULDBLOCK || e == ETXTBSY || e == EBUSY ? ERROR_SHARING_VIOLATION : ERROR_ACCESS_DENIED;
    return false;
}
struct Object {
    enum Kind { File, Mapping, Find, Mutex, Event } kind;
    int fd = -1;
    std::string at;          // 파일의 자리, 이름 있는 것의 파일
    bool doomed = false;     // 손을 놓으면 지운다
    bool held = false;       // 뮤텍스를 쥐고 있다
    bool manual = false, set = false;
    DIR* dir = nullptr;
    off_t size = 0;
    std::mutex lock;
};
Object* of(HANDLE h) { return static_cast<Object*>(h); }
bool real(HANDLE h) { return h && h != INVALID_HANDLE_VALUE; }
int fdOf(HANDLE h) { return real(h) ? of(h)->fd : -1; }
DWORD kindOf(const struct stat& s) { return S_ISLNK(s.st_mode) ? FILE_ATTRIBUTE_REPARSE_POINT : S_ISDIR(s.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL; }
FILETIME timeOf(const struct stat& s) {
    const ULONGLONG t = (ULONGLONG(s.st_mtimespec.tv_sec) + 11644473600ull) * 10000000ull + ULONGLONG(s.st_mtimespec.tv_nsec) / 100;
    return {DWORD(t & 0xffffffff), DWORD(t >> 32)};
}
template <class T> void fill(T& out, const struct stat& s) {
    out.dwFileAttributes = kindOf(s), out.nFileSizeHigh = DWORD(ULONGLONG(s.st_size) >> 32), out.nFileSizeLow = DWORD(s.st_size & 0xffffffff), out.ftLastWriteTime = timeOf(s);
}
std::string narrow(const wchar_t* s) { return s ? fs::path(std::wstring(s)).string() : std::string(); }
std::string shared(const wchar_t* name) {  // 프로그램끼리 나누는 이름 -> 임시 폴더의 파일. 이름에는 경로가 들기도 한다
    unsigned long long sum = 14695981039346656037ull;
    for (const char c : narrow(name)) sum = (sum ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char text[48];
    std::snprintf(text, sizeof text, "equilient-%016llx.lock", sum);
    return (fs::temp_directory_path() / text).string();
}
}  // namespace

WinPath::WinPath(const wchar_t* s) : text(narrow(s)), none(!s) {}
DWORD GetLastError() { return last; }
void SetLastError(DWORD e) { last = e; }

// ---- 파일 ----
HANDLE CreateFileW(const WinPath& at, DWORD access, DWORD share, void*, DWORD how, DWORD flags, HANDLE) {
    const bool write = access & GENERIC_WRITE, read = access & GENERIC_READ;
    int mode = write ? (read ? O_RDWR : O_WRONLY) : O_RDONLY;
    mode |= how == CREATE_NEW ? O_CREAT | O_EXCL : how == CREATE_ALWAYS ? O_CREAT : how == OPEN_ALWAYS ? O_CREAT : 0;
    if (flags & FILE_FLAG_OPEN_REPARSE_POINT) mode |= O_NOFOLLOW;  // 연결점이면 열지 않는다
    const int fd = open(at.c_str(), mode | O_CLOEXEC, 0644);
    if (fd < 0) return fail(), INVALID_HANDLE_VALUE;
    struct stat s{};
    if (fstat(fd, &s) || (S_ISDIR(s.st_mode) && !(flags & FILE_FLAG_BACKUP_SEMANTICS))) return close(fd), fail(EACCES), INVALID_HANDLE_VALUE;
    // 나누어 쓰기: 쓰는 쪽은 혼자, 쓰기를 나누지 않겠다는 읽는 쪽은 함께 쥔다
    if (S_ISREG(s.st_mode) && !(share & FILE_SHARE_WRITE) && (write || read) && flock(fd, (write ? LOCK_EX : LOCK_SH) | LOCK_NB)) return close(fd), fail(EWOULDBLOCK), INVALID_HANDLE_VALUE;
    if (how == CREATE_ALWAYS) ftruncate(fd, 0);
    auto* o = new Object{Object::File};
    return o->fd = fd, o->at = at.text, last = 0, o;
}
BOOL CloseHandle(HANDLE h) {
    if (!real(h)) return FALSE;
    Object* o = of(h);
    if (struct stat mine{}, now{}; o->doomed && !fstat(o->fd, &mine) && !lstat(o->at.c_str(), &now) && mine.st_ino == now.st_ino && mine.st_dev == now.st_dev)  // 그사이 다른 것이 그 이름을 차지했으면 두고 간다
        unlink(o->at.c_str()) == 0 || rmdir(o->at.c_str());
    if (o->dir) closedir(o->dir);
    if (o->fd >= 0) close(o->fd);
    return delete o, TRUE;
}
BOOL ReadFile(HANDLE h, void* out, DWORD n, DWORD* done, void*) {
    const ssize_t got = read(fdOf(h), out, n);
    *done = got > 0 ? DWORD(got) : 0;
    return got >= 0 || fail();
}
BOOL ReadFileAt(HANDLE h, void* out, DWORD n, DWORD* done, std::int64_t at) {  // 자리를 옮기지 않고
    const ssize_t got = pread(fdOf(h), out, n, at);
    *done = got > 0 ? DWORD(got) : 0;
    return got >= 0 || fail();
}
BOOL WriteFile(HANDLE h, const void* data, DWORD n, DWORD* done, void*) {
    for (*done = 0; *done < n;) {
        const ssize_t put = write(fdOf(h), static_cast<const char*>(data) + *done, n - *done);
        if (put < 0 && errno == EINTR) continue;
        if (put <= 0) return fail(put ? errno : ENOSPC);
        *done += DWORD(put);
    }
    return TRUE;
}
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER* now, DWORD from) {
    const off_t at = lseek(fdOf(h), to.QuadPart, from == FILE_BEGIN ? SEEK_SET : from == FILE_CURRENT ? SEEK_CUR : SEEK_END);
    if (now) now->QuadPart = at;
    return at >= 0 || fail();
}
BOOL SetEndOfFile(HANDLE h) { return ftruncate(fdOf(h), lseek(fdOf(h), 0, SEEK_CUR)) == 0 || fail(); }
BOOL FlushFileBuffers(HANDLE h) { return fsync(fdOf(h)) == 0 || fail(); }
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* size) {
    struct stat s{};
    return fstat(fdOf(h), &s) ? fail() : (size->QuadPart = s.st_size, true);
}
DWORD GetFileType(HANDLE h) {
    struct stat s{};
    return !fstat(fdOf(h), &s) && (S_ISREG(s.st_mode) || S_ISDIR(s.st_mode)) ? FILE_TYPE_DISK : FILE_TYPE_UNKNOWN;
}
BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION* out) {
    struct stat s{};
    return fstat(fdOf(h), &s) ? fail() : (fill(*out, s), out->nNumberOfLinks = S_ISDIR(s.st_mode) ? 1 : s.st_nlink, true);
}
BOOL SetFileInformationByHandle(HANDLE h, FILE_INFO_BY_HANDLE_CLASS what, void* data, DWORD) {
    Object* o = of(h);
    if (what == FileDispositionInfo) {
        const bool doom = static_cast<FILE_DISPOSITION_INFO*>(data)->DeleteFile != 0;
        struct stat s{};
        if (doom && !fstat(o->fd, &s)) {
            std::error_code none;
            if (S_ISDIR(s.st_mode) && !fs::is_empty(o->at, none)) return last = 145, FALSE;            // ERROR_DIR_NOT_EMPTY
            if (S_ISREG(s.st_mode) && flock(o->fd, LOCK_EX | LOCK_NB)) return fail(EWOULDBLOCK);  // 다른 창이 쓰고 있다
        }
        return o->doomed = doom, TRUE;
    }
    auto* info = static_cast<FILE_RENAME_INFO*>(data);
    const std::string to = fs::path(std::wstring(info->FileName, info->FileNameLength / sizeof(wchar_t))).string();
    if (renamex_np(o->at.c_str(), to.c_str(), info->ReplaceIfExists ? 0 : RENAME_EXCL)) return fail();
    return o->at = to, TRUE;
}
DWORD GetFileAttributesW(const WinPath& at) {
    struct stat s{};
    return lstat(at.c_str(), &s) ? (fail(), DWORD(INVALID_FILE_ATTRIBUTES)) : kindOf(s);
}
BOOL GetFileAttributesExW(const WinPath& at, GET_FILEEX_INFO_LEVELS, void* out) {
    struct stat s{};
    return lstat(at.c_str(), &s) ? fail() : (fill(*static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(out), s), true);
}
BOOL SetFileAttributesW(const WinPath&, DWORD) { return TRUE; }
BOOL DeleteFileW(const WinPath& at) {  // 윈도우처럼 누가 쥐고 있는 것은 지우지 않는다: 적는 중인 녹화
    const int fd = open(at.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    const bool busy = fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK, gone = !busy && unlink(at.c_str()) == 0;
    const int why = busy ? EWOULDBLOCK : errno;
    if (fd >= 0) close(fd);
    return gone || fail(why);
}
BOOL MoveFileExW(const WinPath& from, const WinPath& to, DWORD flags) {
    if (to.none) return fail(ENOTSUP);  // 다시 켤 때 지워 달라는 것은 맥에 없다
    return renamex_np(from.c_str(), to.c_str(), flags & MOVEFILE_REPLACE_EXISTING ? 0 : RENAME_EXCL) == 0 || fail();
}
UINT GetTempFileNameW(const WinPath& folder, const wchar_t* prefix, UINT, wchar_t* out) {
    std::string at = (fs::path(folder.text) / (narrow(prefix) + "XXXXXX")).string();
    const int fd = mkstemp(at.data());
    if (fd < 0) return fail(), 0;
    close(fd);
    const std::wstring wide = fs::path(at).wstring();
    if (wide.size() >= MAX_PATH) return unlink(at.c_str()), 0;
    return wcscpy(out, wide.c_str()), 1;
}
HANDLE FindFirstFileW(const WinPath& pattern, WIN32_FIND_DATAW* out) {
    const std::string folder = fs::path(pattern.text).parent_path().string();
    DIR* dir = opendir(folder.c_str());
    if (!dir) return fail(), INVALID_HANDLE_VALUE;
    auto* o = new Object{Object::Find};
    o->dir = dir, o->at = folder;
    if (FindNextFileW(o, out)) return o;
    return FindClose(o), last = ERROR_FILE_NOT_FOUND, INVALID_HANDLE_VALUE;
}
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* out) {
    for (;;) {
        errno = 0;
        const dirent* e = readdir(of(h)->dir);
        if (!e) return errno ? fail() : (last = ERROR_NO_MORE_FILES, false);
        struct stat s{};
        const std::wstring name = fs::path(e->d_name).wstring();
        if (name.size() >= MAX_PATH || lstat((of(h)->at + "/" + e->d_name).c_str(), &s)) continue;
        return fill(*out, s), wcscpy(out->cFileName, name.c_str()), TRUE;
    }
}
BOOL FindClose(HANDLE h) { return CloseHandle(h); }
HANDLE CreateFileMappingW(HANDLE file, void*, DWORD, DWORD, DWORD, const wchar_t*) {
    struct stat s{};
    static std::atomic<unsigned> count{0};  // 연 파일을 다른 프로그램이 줄이면 읽다가 죽는다. 디스크를 더 쓰지 않는 사본(APFS)을 떠서 그것을 읽는다
    const std::string copy = (fs::temp_directory_path() / ("equilient-" + std::to_string(getpid()) + "-" + std::to_string(count++))).string();
    int fd = fclonefileat(fdOf(file), AT_FDCWD, copy.c_str(), 0) ? -1 : open(copy.c_str(), O_RDONLY | O_CLOEXEC);
    unlink(copy.c_str());
    if (fd < 0) fd = dup(fdOf(file));
    if (fd >= 0 && fstat(fd, &s)) close(fd), fd = -1;
    if (fd < 0) return fail(), nullptr;
    auto* o = new Object{Object::Mapping};
    return o->fd = fd, o->size = s.st_size, o;
}
namespace {
std::mutex viewLock;
std::map<const void*, std::size_t>& views() { static auto& all = *new std::map<const void*, std::size_t>; return all; }
}
void* MapViewOfFile(HANDLE mapping, DWORD, DWORD, DWORD, SIZE_T) {
    void* at = mmap(nullptr, std::size_t(of(mapping)->size), PROT_READ, MAP_PRIVATE, of(mapping)->fd, 0);
    if (at == MAP_FAILED) return fail(), nullptr;
    const std::lock_guard guard(viewLock);
    return views()[at] = std::size_t(of(mapping)->size), at;
}
BOOL UnmapViewOfFile(const void* at) {
    const std::lock_guard guard(viewLock);
    const auto it = views().find(at);
    if (it == views().end()) return FALSE;
    return munmap(const_cast<void*>(at), it->second), views().erase(it), TRUE;
}

// ---- 이름 있는 것. 쥐고 있는 동안 그 파일에 flock 을 건다: 프로그램이 죽으면 저절로 풀린다 ----
namespace {
HANDLE named(Object::Kind kind, const wchar_t* name) {
    auto* o = new Object{kind};
    if (!name) return o;
    o->at = shared(name), o->fd = open(o->at.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (o->fd < 0) return fail(), delete o, nullptr;
    return o;
}
struct Gate {  // 이름 있는 것을 만들고 여는 동안 프로그램끼리 한 줄로 선다. 하나가 만들다 만 것을 다른 하나가 보지 않게
    const int fd = open(shared(L"gate").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    Gate() { if (fd >= 0) flock(fd, LOCK_EX); }
    ~Gate() { if (fd >= 0) close(fd); }
};
bool rung(Object& o) {  // 이름 있는 사건이 울렸나: 파일에 한 글자가 있다
    struct stat s{};
    if (fstat(o.fd, &s) || !s.st_size) return false;
    return o.manual || ftruncate(o.fd, 0) == 0;
}
}
HANDLE CreateMutexW(void*, BOOL own, const wchar_t* name) {
    HANDLE h = named(Object::Mutex, name);
    if (h && own) WaitForSingleObject(h, 0);
    return h;
}
HANDLE CreateEventW(void*, BOOL manual, BOOL set, const wchar_t* name) {
    HANDLE h = named(Object::Event, name);
    if (!h) return nullptr;
    Object* o = of(h);
    o->manual = manual, o->set = set;
    if (name) {
        const Gate gate;
        // 만든 쪽이 모두 사라졌는지는 함께 쥔 잠금으로 안다
        last = flock(o->fd, LOCK_EX | LOCK_NB) ? DWORD(ERROR_ALREADY_EXISTS) : (ftruncate(o->fd, 0), DWORD(0));
        flock(o->fd, LOCK_SH | LOCK_NB);
        if (set) SetEvent(h);
    }
    return h;
}
HANDLE OpenEventW(DWORD, BOOL, const wchar_t* name) {
    const Gate gate;
    HANDLE h = named(Object::Event, name);
    if (!h) return nullptr;
    if (!flock(of(h)->fd, LOCK_EX | LOCK_NB)) return CloseHandle(h), last = ERROR_FILE_NOT_FOUND, nullptr;  // 아무도 쥐고 있지 않다
    return h;
}
BOOL SetEvent(HANDLE h) {
    Object* o = of(h);
    if (o->fd >= 0) return pwrite(o->fd, "!", 1, 0) == 1;
    const std::lock_guard guard(o->lock);
    return o->set = true, TRUE;
}
BOOL ResetEvent(HANDLE h) {
    Object* o = of(h);
    if (o->fd >= 0) return ftruncate(o->fd, 0) == 0;
    const std::lock_guard guard(o->lock);
    return o->set = false, TRUE;
}
BOOL ReleaseMutex(HANDLE h) { return real(h) && (of(h)->held = false, of(h)->fd < 0 || flock(of(h)->fd, LOCK_UN) == 0); }
DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    if (!real(h)) return WAIT_FAILED;
    Object* o = of(h);
    const auto ready = [&] {
        if (o->kind == Object::Mutex) return o->held || (o->held = o->fd < 0 || flock(o->fd, LOCK_EX | LOCK_NB) == 0);
        if (o->fd >= 0) return rung(*o);
        const std::lock_guard guard(o->lock);
        return o->set && (o->manual || !(o->set = false));
    };
    for (DWORD past = 0;; past += 5) {
        errno = 0;
        if (ready()) return WAIT_OBJECT_0;
        if (o->kind == Object::Mutex && errno != EWOULDBLOCK && errno != EINTR) return fail(), WAIT_FAILED;  // 기다려도 안 될 것
        if (ms != INFINITE && past >= ms) return WAIT_TIMEOUT;
        Sleep(5);
    }
}
DWORD MsgWaitForMultipleObjects(DWORD n, const HANDLE* all, BOOL, DWORD ms, DWORD) { return n ? WaitForSingleObject(*all, std::min<DWORD>(ms, 100)) : (Sleep(std::min<DWORD>(ms, 100)), WAIT_TIMEOUT); }
void Sleep(DWORD ms) { ms ? (void)usleep(useconds_t(std::min<DWORD>(ms, 1000000) * 1000)) : (void)sched_yield(); }
DWORD GetCurrentProcessId() { return DWORD(getpid()); }
DWORD GetCurrentThreadId() {
    std::uint64_t id = 0;
    return pthread_threadid_np(nullptr, &id), DWORD(id);
}
namespace { thread_local int priority = THREAD_PRIORITY_NORMAL; }
BOOL SetThreadPriority(HANDLE, int to) {
    priority = to;
    return pthread_set_qos_class_self_np(to < THREAD_PRIORITY_LOWEST ? QOS_CLASS_BACKGROUND : to < 0 ? QOS_CLASS_UTILITY : to > 0 ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_DEFAULT, 0) == 0;
}
int GetThreadPriority(HANDLE) { return priority; }
DWORD GetModuleFileNameW(HMODULE h, wchar_t* out, DWORD size) {
    char at[4096];
    std::uint32_t n = sizeof at;
    if (h || _NSGetExecutablePath(at, &n)) return 0;
    std::error_code none;
    const std::wstring wide = fs::weakly_canonical(at, none).wstring();
    if (wide.empty() || wide.size() >= size) return 0;
    return wcscpy(out, wide.c_str()), DWORD(wide.size());
}
HMODULE GetModuleHandleW(const wchar_t*) { return nullptr; }
std::string macNatives() {  // 라이브러리가 있는 폴더: 앱 안의 Frameworks, 앱이 아니면 프로그램 옆의 mac-natives
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const fs::path here = fs::path(self).parent_path(), inside = here.parent_path() / "Frameworks";
    std::error_code none;
    return (fs::is_directory(inside, none) ? inside : here / "mac-natives").string();
}
HMODULE LoadLibraryW(const WinPath& at) {
    fs::path to = at.text;
    if (to.filename() == "icu.dll") to = "/usr/lib/libicucore.A.dylib";  // 아랍어, 히브리어의 차례와 모양 (bidi.cpp)
    else if (to.extension() == ".dll") to = fs::path(macNatives()) / to.filename().replace_extension(".dylib");  // 윈도우의 dev/natives/X.dll
    void* h = dlopen(to.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) std::fprintf(stderr, "%s\n", dlerror()), last = ERROR_FILE_NOT_FOUND;
    return h;
}
FARPROC GetProcAddress(HMODULE h, const char* name) { return reinterpret_cast<FARPROC>(dlsym(h, name)); }
BOOL FreeLibrary(HMODULE h) { return dlclose(h) == 0; }
DWORD GetEnvironmentVariableA(const char* name, char* out, DWORD size) {
    const char* v = getenv(name);
    if (!v) return last = 203, 0;
    const DWORD n = DWORD(std::strlen(v));
    if (!out || n + 1 > size) return n + 1;
    return std::memcpy(out, v, n + 1), n;
}
DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* out, DWORD size) {
    const char* v = getenv(narrow(name).c_str());
    if (!v) return last = 203, 0;
    const std::wstring wide = fs::path(v).wstring();
    if (!out || wide.size() + 1 > size) return DWORD(wide.size() + 1);
    return wcscpy(out, wide.c_str()), DWORD(wide.size());
}
BOOL SetEnvironmentVariableW(const wchar_t* name, const wchar_t* value) { return (value ? setenv(narrow(name).c_str(), narrow(value).c_str(), 1) : unsetenv(narrow(name).c_str())) == 0; }
BOOL SetDllDirectoryW(const WinPath&) { return TRUE; }

// ---- 글과 시각 ----
int MultiByteToWideChar(UINT page, DWORD flags, const char* in, int n, wchar_t* out, int room) {
    const std::size_t size = n < 0 ? std::strlen(in) + 1 : std::size_t(n);
    int made = 0;
    const auto put = [&](char32_t c) { if (out && room) { if (made >= room) return false; out[made] = wchar_t(c); } return made++, true; };
    for (std::size_t i = 0; i < size;) {
        const auto b = static_cast<unsigned char>(in[i]);
        if (page != CP_UTF8) { if (!put(b)) return last = ERROR_INSUFFICIENT_BUFFER, 0; i++; continue; }  // 옛 코드 쪽은 라틴으로 읽는다
        const int more = b < 0x80 ? 0 : b >= 0xc2 && b < 0xe0 ? 1 : b >= 0xe0 && b < 0xf0 ? 2 : b >= 0xf0 && b < 0xf5 ? 3 : -1;
        char32_t c = more < 1 ? b : b & (0x3f >> more);
        bool good = more >= 0 && i + std::size_t(more) < size + (more == 0);
        for (int k = 1; good && k <= more; k++) (static_cast<unsigned char>(in[i + std::size_t(k)]) & 0xc0) == 0x80 ? (void)(c = c << 6 | (static_cast<unsigned char>(in[i + std::size_t(k)]) & 0x3f)) : (void)(good = false);
        good = good && !(more == 2 && (c < 0x800 || (c >= 0xd800 && c < 0xe000))) && !(more == 3 && (c < 0x10000 || c > 0x10ffff));
        if (!good && flags & MB_ERR_INVALID_CHARS) return last = 1113, 0;
        if (!put(good ? c : 0xfffd)) return last = ERROR_INSUFFICIENT_BUFFER, 0;
        i += good ? std::size_t(more) + 1 : 1;
    }
    return made;
}
int WideCharToMultiByte(UINT, DWORD flags, const wchar_t* in, int n, char* out, int room, const char*, BOOL*) {
    const std::size_t size = n < 0 ? wcslen(in) + 1 : std::size_t(n);
    int made = 0;
    for (std::size_t i = 0; i < size; i++) {
        char32_t c = char32_t(in[i]);
        if (c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) { if (flags & WC_ERR_INVALID_CHARS) return last = 1113, 0; c = 0xfffd; }
        char b[4];
        const int k = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (k == 1) b[0] = char(c);
        else { for (int j = k - 1; j > 0; j--) b[j] = char(0x80 | (c & 0x3f)), c >>= 6; b[0] = char((0xf00 >> k) | c); }
        if (out && room) { if (made + k > room) return last = ERROR_INSUFFICIENT_BUFFER, 0; std::memcpy(out + made, b, std::size_t(k)); }
        made += k;
    }
    return made;
}
DWORD CharUpperBuffW(wchar_t* text, DWORD n) {
    for (DWORD i = 0; i < n; i++) text[i] = wchar_t(towupper(wint_t(text[i])));
    return n;
}
void GetLocalTime(SYSTEMTIME* out) {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    std::tm t{};
    localtime_r(&now.tv_sec, &t);
    *out = {WORD(t.tm_year + 1900), WORD(t.tm_mon + 1), WORD(t.tm_wday), WORD(t.tm_mday), WORD(t.tm_hour), WORD(t.tm_min), WORD(t.tm_sec), WORD(now.tv_nsec / 1000000)};
}
void GetSystemTimeAsFileTime(FILETIME* out) {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    const ULONGLONG t = (ULONGLONG(now.tv_sec) + 11644473600ull) * 10000000ull + ULONGLONG(now.tv_nsec) / 100;
    *out = {DWORD(t & 0xffffffff), DWORD(t >> 32)};
}
BOOL QueryPerformanceCounter(LARGE_INTEGER* out) { return out->QuadPart = LONGLONG(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)), TRUE; }
BOOL QueryPerformanceFrequency(LARGE_INTEGER* out) { return out->QuadPart = 1000000000, TRUE; }
ULONGLONG GetTickCount64() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000; }

// ---- 바탕화면 ----
HINSTANCE ShellExecuteW(HWND, const wchar_t*, const WinPath& what, const wchar_t*, const wchar_t*, int) {
    if (what.none || what.text.empty() || what.text[0] == '-') return nullptr;  // open 의 옵션으로 읽히지 않게
    char* args[] = {const_cast<char*>("/usr/bin/open"), const_cast<char*>(what.c_str()), nullptr};
    pid_t pid = 0;
    return reinterpret_cast<HINSTANCE>(std::intptr_t(posix_spawn(&pid, args[0], nullptr, nullptr, args, environ) ? 0 : 42));
}
BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* out) {
    std::uint64_t all = 0;
    std::size_t n = sizeof all;
    sysctlbyname("hw.memsize", &all, &n, nullptr, 0);
    vm_statistics64_data_t v{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&v), &count);
    out->ullTotalPhys = all, out->ullAvailPhys = (ULONGLONG(v.free_count) + v.inactive_count) * vm_page_size;
    out->ullTotalPageFile = all, out->ullAvailPageFile = out->ullAvailPhys, out->ullTotalVirtual = out->ullAvailVirtual = 1ull << 47;
    return out->dwMemoryLoad = all ? DWORD(100 - out->ullAvailPhys * 100 / all) : 0, TRUE;
}
BOOL GetProcessMemoryInfo(HANDLE, PROCESS_MEMORY_COUNTERS* out, DWORD size) {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count)) return FALSE;
    std::memset(static_cast<void*>(out), 0, size);
    out->WorkingSetSize = info.resident_size, out->PeakWorkingSetSize = info.resident_size_peak, out->PagefileUsage = info.phys_footprint;
    if (size >= sizeof(PROCESS_MEMORY_COUNTERS_EX)) static_cast<PROCESS_MEMORY_COUNTERS_EX*>(out)->PrivateUsage = info.phys_footprint;
    return TRUE;
}

// ---- 그 밖의 작은 것 ----
int CompareStringOrdinal(const wchar_t* a, int n, const wchar_t* b, int m, BOOL ignoreCase) {
    for (int i = 0; i < n && i < m; i++) {
        const wint_t x = ignoreCase ? towupper(wint_t(a[i])) : wint_t(a[i]), y = ignoreCase ? towupper(wint_t(b[i])) : wint_t(b[i]);
        if (x != y) return x < y ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
    }
    return n == m ? CSTR_EQUAL : n < m ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
}
DWORD CharLowerBuffW(wchar_t* text, DWORD n) {
    for (DWORD i = 0; i < n; i++) text[i] = wchar_t(towlower(wint_t(text[i])));
    return n;
}
int LCMapStringEx(const wchar_t*, DWORD how, const wchar_t* in, int n, wchar_t* out, int room, void*, void*, LPARAM) {
    const int size = n < 0 ? int(wcslen(in)) + 1 : n;
    if (!out || !room) return size;
    if (size > room) return last = ERROR_INSUFFICIENT_BUFFER, 0;
    for (int i = 0; i < size; i++) out[i] = wchar_t(how & LCMAP_UPPERCASE ? towupper(wint_t(in[i])) : towlower(wint_t(in[i])));
    return size;
}
BOOL SystemTimeToFileTime(const SYSTEMTIME* in, FILETIME* out) {
    std::tm t{};
    t.tm_year = in->wYear - 1900, t.tm_mon = in->wMonth - 1, t.tm_mday = in->wDay, t.tm_hour = in->wHour, t.tm_min = in->wMinute, t.tm_sec = in->wSecond;
    const std::tm asked = t;
    const time_t at = timegm(&t);
    if (t.tm_mday != asked.tm_mday || t.tm_mon != asked.tm_mon || t.tm_hour != asked.tm_hour || t.tm_min != asked.tm_min || t.tm_sec != asked.tm_sec || in->wMilliseconds > 999) return FALSE;  // 없는 날짜
    const ULONGLONG v = ULONGLONG(LONGLONG(at) + 11644473600ll) * 10000000ull + in->wMilliseconds * 10000ull;
    return *out = {DWORD(v & 0xffffffff), DWORD(v >> 32)}, TRUE;
}
BOOL CreateDirectoryW(const WinPath& at, void*) { return mkdir(at.c_str(), 0755) == 0 || fail(); }
BOOL CreateHardLinkW(const WinPath& to, const WinPath& from, void*) { return link(from.c_str(), to.c_str()) == 0 || fail(); }
BOOL CopyFileW(const WinPath& from, const WinPath& to, BOOL keep) { return copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_DATA | (keep ? COPYFILE_EXCL : 0)) == 0 || fail(); }
void* LocalFree(void* p) { return std::free(p), nullptr; }
void GetSystemInfo(SYSTEM_INFO* out) { out->dwNumberOfProcessors = DWORD(sysconf(_SC_NPROCESSORS_ONLN)); }

int DnsQuery_A(const char* name, WORD type, DWORD, void*, PDNS_RECORDA* out, void*) {
    unsigned char answer[4096];
    *out = nullptr;
    struct __res_state state{};
    if (type != DNS_TYPE_SRV || res_ninit(&state)) return 1;
    const int n = res_nquery(&state, name, ns_c_in, ns_t_srv, answer, sizeof answer);
    res_nclose(&state);
    ns_msg message;
    if (n <= 0 || ns_initparse(answer, n, &message)) return 9003;
    PDNS_RECORDA* to = out;
    for (int i = 0; i < ns_msg_count(message, ns_s_an); i++) {
        ns_rr r;
        if (ns_parserr(&message, ns_s_an, i, &r) || ns_rr_type(r) != ns_t_srv || ns_rr_rdlen(r) < 7) continue;
        const unsigned char* d = ns_rr_rdata(r);
        auto* one = new DNS_RECORDA{};
        if (dn_expand(ns_msg_base(message), ns_msg_end(message), d + 6, one->name, sizeof one->name) < 0) { delete one; continue; }
        if (!one->name[0]) std::strcpy(one->name, ".");  // "여기에는 서버가 없다"
        one->wType = DNS_TYPE_SRV, one->Data.SRV = {one->name, WORD(d[0] << 8 | d[1]), WORD(d[2] << 8 | d[3]), WORD(d[4] << 8 | d[5])};
        *to = one, to = &one->pNext;
    }
    return *out ? 0 : 9003;
}
void DnsFree(void* list, DNS_FREE_TYPE) { for (auto* r = static_cast<PDNS_RECORDA>(list); r;) delete std::exchange(r, r->pNext); }

int IdnToAscii(DWORD, const wchar_t* in, int n, wchar_t* out, int room) {  // RFC 3492. 소문자로 바꾼 다음에
    std::u32string text;
    for (int i = 0; i < n; i++) text += char32_t(towlower(wint_t(in[i])));
    std::string made;
    for (const char32_t c : text) if (c < 128) made += char(c);
    const std::size_t plain = made.size();
    std::size_t done = plain;
    if (plain) made += '-';
    char32_t code = 128;
    std::uint64_t delta = 0, bias = 72;
    const auto digit = [](std::uint64_t d) { return char(d < 26 ? 'a' + d : '0' + d - 26); };
    while (done < text.size()) {
        char32_t next = 0x110000;
        for (const char32_t c : text) if (c >= code && c < next) next = c;
        delta += std::uint64_t(next - code) * (done + 1), code = next;
        for (const char32_t c : text) {
            if (c < code) delta++;
            if (c != code) continue;
            std::uint64_t q = delta;
            for (std::uint64_t k = 36;; k += 36) {
                const std::uint64_t t = k <= bias ? 1 : k >= bias + 26 ? 26 : k - bias;
                if (q < t) break;
                made += digit(t + (q - t) % (36 - t)), q = (q - t) / (36 - t);
            }
            made += digit(q);
            std::uint64_t d = done == plain ? delta / 700 : delta / 2, k = 0;
            for (d += d / (done + 1); d > 455; k += 36) d /= 35;
            bias = k + 36 * d / (d + 38), delta = 0, done++;
        }
        delta++, code++;
    }
    made = "xn--" + made;
    if (int(made.size()) > room) return last = ERROR_INSUFFICIENT_BUFFER, 0;
    for (std::size_t i = 0; i < made.size(); i++) out[i] = wchar_t(made[i]);
    return int(made.size());
}
