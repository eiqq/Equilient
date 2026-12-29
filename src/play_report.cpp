#include "play.h"
#include "http.h"

#include <ctime>
#include <fstream>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

namespace mc {

void Play::packetError(const std::exception& e) {
    ending = Ending{Component::translatable("disconnect.lost"), Component::translatable("disconnect.packetError"), false, {}};
    report(e);
}

void Play::report(const std::exception& e) {
    if (!dialogs->bugReport.empty() && validHttpUrl(dialogs->bugReport)) ending->bugReport = dialogs->bugReport;
    const auto folder = view.shell.home / "debug";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) return;
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    char name[64]{};
    if (localtime_s(&local, &now) || !std::strftime(name, sizeof name, "disconnect-%Y-%m-%d_%H.%M.%S-client.txt", &local)) return;
    const auto path = folder / name;
    std::ofstream out(path, std::ios::binary);
    // 패킷 본문과 계정 정보는 보고서에 넣지 않는다.
    out << "---- Minecraft Network Protocol Error Report ----\n\nPacket handling error\n" << e.what()
        << "\n\nProtocol: " << (session->state == State::Play ? "play" : "configuration") << '\n';
    if (session->handling >= 0) out << "Packet: " << Session::packetName(session->state, session->handling) << " (" << session->handling << ")\n";
    if (!ending->bugReport.empty()) out << "Server bug reporting link: " << ending->bugReport << '\n';
    if (!session->reportDetails.empty()) {
        out << "\n-- Server details --\n";
        for (const auto& [key, value] : session->reportDetails) out << key << ": " << value << '\n';
    }
    out.close();
    if (out) ending->report = path;
}

std::unique_ptr<Screen> Play::Ending::screen(ScreenHost& host, std::function<void()> back, addons::Reconnect retry) const {
    std::function<void()> open;
    if (!report.empty()) open = [folder = report.parent_path()] {
        ShellExecuteW(nullptr, L"open", std::filesystem::absolute(folder).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    return menus::disconnected(host, title, reason, std::move(back), bugReport, std::move(open), Component::translatable("gui.toMenu"), std::move(retry));
}

}  // namespace mc
