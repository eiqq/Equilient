// 맥의 빌드에서만: 윈도우의 wmain 을 부르는 main. wmain 이 있는 프로그램에만 들어간다
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv);
std::string macNatives();  // win.cpp
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    setlocale(LC_CTYPE, "UTF-8");  // 영어가 아닌 글자의 크고 작은 꼴 (towupper)
    setenv("SDL_VULKAN_LIBRARY", (macNatives() + "/libMoltenVK.dylib").c_str(), 1);  // SDL 도 같은 것을 쓰게
    std::vector<std::wstring> wide;
    for (int i = 0; i < argc; i++) if (std::strncmp(argv[i], "-psn_", 5) != 0) wide.push_back(fs::path(argv[i]).wstring());  // 옛 Finder 가 붙이던 것
    std::vector<wchar_t*> raw;
    for (std::wstring& w : wide) raw.push_back(w.data());
    raw.push_back(nullptr);
    return wmain(int(wide.size()), raw.data());
}
