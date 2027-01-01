// 맥의 빌드에서만: 게임의 파일이 하나도 없어도 되는 것까지만 켜 본다. 라이브러리, 창, 그래픽 장치, 셰이더 번역, 화면에 내보내기 (GitHub 의 맥에서 돌린다)
#include "../../accounts.h"
#include "../../crypto.h"
#include "../../gpu.h"
#include "../../http.h"
#include "../../view_window.h"
#include "../../window.h"

#include <cstdio>
#include <filesystem>
#include <windows.h>

using namespace mc;
namespace {
Bytes unhexed(const std::string& s) {
    Bytes out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) out.push_back(std::uint8_t(std::stoi(s.substr(i, 2), nullptr, 16)));
    return out;
}
int wrong = 0;
void check(bool ok, const char* what) { std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what), std::fflush(stdout), wrong += !ok; }
void secrets() {
    Bytes text = unhexed("6bc1bee22e409f96e93d7e117393172aae2d");  // NIST SP 800-38A F.3.7
    StreamCipher in(unhexed("2b7e151628aed2a6abf7158809cf4f3c"), unhexed("000102030405060708090a0b0c0d0e0f"), true), out(unhexed("2b7e151628aed2a6abf7158809cf4f3c"), unhexed("000102030405060708090a0b0c0d0e0f"), false);
    in.apply(text.data(), 5), in.apply(text.data() + 5, text.size() - 5);
    check(text == unhexed("3b79424c9c0dd436bace9e0ed4586a4f32b9"), "the cipher of a connection, in two parts");
    out.apply(text.data(), 7), out.apply(text.data() + 7, text.size() - 7);
    check(text == unhexed("6bc1bee22e409f96e93d7e117393172aae2d"), "and back");
    check(loginDigest("Notch", {}, {}) == "4ed1f46bbe04bc756bcb17c0c7ce3e4632f06a48" && loginDigest("jeb_", {}, {}) == "-7c9d5b0044c130109a5d7b5fb5c317c02b4e28c1", "the login digest");
    const Bytes key = unhexed("30819f300d06092a864886f70d010101050003818d0030818902818100d8bc1aaca7242f6f4c28dde29b8581962bdec19df5c5d5dcbe3e33c8bc05b1627fbd721a2ce01b4da94307e4382ffb8c341cfd4b56d833b7c7d876cf96122bc8380d9beaf7555baacdb899ba009fb530e1cfb79c9bda6aca1c3ea855d36aad354adcadaa487ccacbc030835ced6ab27e02af6e48dc05f729019cd9c795af90e90203010001"), word{'p', 'r', 'o', 'b', 'e'};  // 이 시험에만 쓰고 버린 열쇠
    check(rsaEncrypt(key, Bytes(16, 7)).size() == 128, "RSA for the secret of a connection");
    Bytes signature = unhexed("8ae181eadff44d186d850efe9de88f086da115acc18f2d3d8def9fce73ea58164c35d1dc88aaf37e79963fc2f31f0db8e412c5a74df5d9de1e7de58952cb115775d9818524b7703ee67951fbd78e7b3f78a3df45fa85d4bf1a5d5271cd37f1d48181511d835dcf851a37b3690a02d621196004989afa8a9b35645290907ac963");
    const bool good = rsaVerify(key, word, signature);
    signature[9] ^= 1;
    check(good && !rsaVerify(key, word, signature), "RSA signatures");
    const Bytes lock(32, 9), nonce(12, 3);
    Bytes closed = seal(lock, nonce, word);
    const auto open = unseal(lock, nonce, closed);
    closed[0] ^= 1;
    check(open && *open == word && !unseal(lock, nonce, closed), "AES-GCM");
    const auto file = std::filesystem::temp_directory_path() / "probe-accounts.json";
    std::filesystem::remove(file);
    login::Player made;
    made.name = "Probe", made.id[0] = 1, made.token = "not-a-token", made.refresh = "not-a-refresh", made.expires = 4102444800;
    Accounts(file).remember(made);
    Accounts again(file);
    check(again.list.size() == 1 && again.list[0].refresh == made.refresh, "an account, locked with the keychain and read again");
    std::filesystem::remove(file);
}
void web() {
    const auto reply = httpAsk("GET", "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json", {});
    check(reply.status == 200 && reply.body.size() > 100000 && reply.body.find("\"26.3\"") != std::string::npos, "a web request");
}
}  // namespace
int wmain(int, wchar_t**) try {
    secrets();
    try { web(); } catch (const std::exception& e) { check(false, e.what()); }
    for (const wchar_t* name : {L"dev/natives/freetype.dll", L"dev/natives/OpenAL.dll", L"dev/natives/shaderc.dll"}) std::printf("%ls %s\n", name, LoadLibraryW(name) ? "ok" : "MISSING");
    Window window(std::filesystem::absolute("dev/natives"), "Probe", 640, 360);
    window.show();
    std::printf("window ok, %d x %d, scale %.1f\n", window.size().first, window.size().second, window.displayScale()), std::fflush(stdout);
    const ShaderCompiler compiler("dev/natives/shaderc.dll");
    gpu::Device device(false, Window::vulkanExtensions(), false);
    const auto gpu = device.info();
    std::printf("device ok: %s, %s, %s\n", gpu.name.c_str(), gpu.vendor.c_str(), gpu.driver.c_str()), std::fflush(stdout);
    gpu::Swapchain screen(device, window.createSurface(device.instance()));
    const auto color = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 320, 180, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    auto other = std::make_unique<ViewWindow>(device, "Probe to look at", std::pair(660, 60), 320, 180, false);  // 둘째 창 (session:detach)
    const auto green = device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, 320, 180, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    int both = 0;
    for (int i = 0; i < 600; i++) {
        if (i == 540) other->poke("close");
        if (other && other->closed) other.reset(), check(both > 30, "the second window is shown, then closes alone");
        if (const auto at = other ? other->size() : std::pair(0, 0); at.first > 0 && i % 2) device.clear(*green, .2f, 1, .4f, 1), other->present(*green), both++;
        window.poll();
        device.clear(*color, .2f, .6f, 1, 1);
        const auto [w, h] = window.size();
        screen.present(*color, w, h, true);
    }
    device.clear(*color, .2f, .6f, 1, 1);
    const auto seen = device.read(*color);
    const bool right = seen.size() == 320 * 180 * 4 && seen[0] == 51 && seen[1] == 153 && seen[2] == 255;
    std::printf("second window: %d frames\n", both), check(!other, "nothing of it is left");
    std::printf("600 frames shown (%s), pixel %d %d %d: %s\n", screen.mode(), seen[0], seen[1], seen[2], right ? "PASS" : "FAIL");
    return right && !wrong ? 0 : 1;
} catch (const std::exception& e) {
    return std::printf("FAIL: %s\n", e.what()), 1;
}
