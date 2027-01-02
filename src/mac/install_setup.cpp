// 맥의 빌드에서 install_setup.cpp 대신 들어간다. 맥에서는 앱을 Applications 로 끌어다 놓는 것이 설치다
#include "../install.h"

namespace mc::install {
bool setup(const std::filesystem::path&, std::optional<bool>&) { return false; }
bool uninstall(const std::filesystem::path&) { return false; }
}  // namespace mc::install
