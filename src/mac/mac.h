#pragma once
// 맥의 빌드에서만: 베낀 소스의 바꾼 자리(dev/tools/mac_build.py 의 PATCH)가 부르는 것
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vulkan/vulkan_core.h>

namespace mc::mac {
std::filesystem::path bundle(const std::filesystem::path& exe);  // 앱 꾸러미의 Contents/Resources/bundle.zip. 윈도우에서는 exe 뒤에 붙어 있다
std::filesystem::path root();                                    // ~/Library/Application Support/<이름>. 윈도우에서는 exe 가 있는 폴더
std::filesystem::path body(const std::filesystem::path& exe, const std::string& version);  // 그 버전의 본체. 앱 안에 나란히 있다
unsigned long run(const std::filesystem::path& program, const std::wstring& args, bool wait);
std::wstring args(int argc, wchar_t** argv);                     // 받은 것을 그대로 넘겨줄 글로
PFN_vkVoidFunction (*vulkan())(VkInstance, const char*);           // 앱 안의 MoltenVK 에서. 없으면 빈 것
void hold(const std::filesystem::path& file);                    // 끌 때까지 쓰는 중이라고 표시한다
bool idle(const std::filesystem::path& file);                    // 쓰는 중이라고 표시한 프로그램이 없다
bool watched();                                                  // 터미널이나 파일로 적고 있나
void progress(const char* title, const char* text, const std::atomic<std::int64_t>& done, const std::atomic<std::int64_t>& total, const std::atomic<bool>& finished, std::atomic<bool>& stop);  // 게임 파일을 받는 동안의 창
}  // namespace mc::mac
