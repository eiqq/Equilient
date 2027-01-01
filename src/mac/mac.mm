// 맥의 빌드에서만: mac.h 의 몸통
#include "mac.h"
#include "../app_name.h"

#import <AppKit/AppKit.h>

#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

extern char** environ;
std::string macNatives();  // win.cpp

namespace fs = std::filesystem;
namespace mc::mac {
fs::path bundle(const fs::path& exe) { return exe.parent_path().parent_path() / "Resources/bundle.zip"; }
fs::path root() {
    @autoreleasepool {
        NSURL* at = [NSFileManager.defaultManager URLForDirectory:NSApplicationSupportDirectory inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
        if (!at) throw std::runtime_error("macOS did not say where the files of a program go");
        const fs::path out = fs::path(at.fileSystemRepresentation) / APP_NAME;
        return fs::create_directories(out), out;
    }
}
fs::path body(const fs::path& exe, const std::string& version) { return exe.parent_path() / (APP_NAME "-" + version); }
unsigned long run(const fs::path& program, const std::wstring& args, bool wait) {  // args: 윈도우처럼 한 줄. 빈칸으로 나누고 " 로 묶는다
    std::vector<std::string> all{program.string()};
    std::wstring one;
    bool quoted = false, any = false;
    for (const wchar_t c : args + L" ") {
        if (c == L'"') { quoted = !quoted, any = true; continue; }
        if (c != L' ' || quoted) { one += c, any = true; continue; }
        if (any) all.push_back(fs::path(one).string());
        one.clear(), any = false;
    }
    std::vector<char*> raw;
    for (std::string& a : all) raw.push_back(a.data());
    raw.push_back(nullptr);
    pid_t pid = 0;
    posix_spawn_file_actions_t out;  // 따로 도는 게임은 제 로그에 적는다. 런처의 로그 파일을 물려주지 않는다
    posix_spawn_file_actions_init(&out);
    if (!wait) for (const int fd : {1, 2}) posix_spawn_file_actions_addopen(&out, fd, "/dev/null", O_WRONLY, 0);
    const int e = posix_spawn(&pid, program.c_str(), &out, nullptr, raw.data(), environ);
    posix_spawn_file_actions_destroy(&out);
    if (e) throw std::runtime_error("Could not start " + program.string() + ": " + std::strerror(e));
    int status = 0;
    if (!wait) return std::thread([pid] { waitpid(pid, nullptr, 0); }).detach(), 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? unsigned(WEXITSTATUS(status)) : 1;
}
std::wstring args(int argc, wchar_t** argv) {
    std::wstring out;
    for (int i = 1; i < argc; i++) out += (i > 1 ? L" \"" : L"\"") + std::wstring(argv[i]) + L"\"";
    return out;
}
PFN_vkVoidFunction (*vulkan())(VkInstance, const char*) {
    void* h = dlopen((macNatives() + "/libMoltenVK.dylib").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) std::fprintf(stderr, "%s\n", dlerror());
    return h ? reinterpret_cast<PFN_vkVoidFunction (*)(VkInstance, const char*)>(dlsym(h, "vkGetInstanceProcAddr")) : nullptr;
}
void hold(const fs::path& file) { if (const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC); fd >= 0) flock(fd, LOCK_SH | LOCK_NB); }
bool idle(const fs::path& file) {
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    const bool free = fd < 0 || !flock(fd, LOCK_EX | LOCK_NB);
    if (fd >= 0) close(fd);
    return free;
}
bool watched() {
    struct stat s{};
    return isatty(STDOUT_FILENO) || (!fstat(STDOUT_FILENO, &s) && (S_ISFIFO(s.st_mode) || S_ISREG(s.st_mode)));
}
void progress(const char* title, const char* text, const std::atomic<std::int64_t>& done, const std::atomic<std::int64_t>& total, const std::atomic<bool>& finished, std::atomic<bool>& stop) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSAlert* box = [NSAlert new];
        box.messageText = [NSString stringWithUTF8String:title], box.informativeText = [NSString stringWithUTF8String:text];
        NSProgressIndicator* bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(0, 0, 260, 20)];
        bar.indeterminate = NO, bar.minValue = 0, bar.maxValue = 1;
        box.accessoryView = bar;
        [box addButtonWithTitle:[NSString stringWithUTF8String:"Cancel"]];
        [box layout];
        [NSApp activateIgnoringOtherApps:YES];
        const NSModalSession session = [NSApp beginModalSessionForWindow:box.window];
        while (!finished) {
            if ([NSApp runModalSession:session] != NSModalResponseContinue) { stop = true; break; }
            bar.doubleValue = total > 0 ? double(done) / double(total) : 0;
            usleep(30000);
        }
        [NSApp endModalSession:session];
        [box.window orderOut:nil];
    }
}
}  // namespace mc::mac
