// 검사: 카메라와 자세 행렬이 바닐라(JOML)와 비트까지 같은가.   사용: verify_matrices build/matrices.bin
#include "../bytes.h"
#include "../matrix.h"

#include <cstdio>
#include <fstream>
#include <iterator>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace mc;

int main(int argc, char** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    std::ifstream in(argc > 1 ? argv[1] : "build/matrices.bin", std::ios::binary);
    const Bytes all{std::istreambuf_iterator<char>(in), {}};
    Reader r(all);
    const char* names[] = {"회전", "보기", "투영", "평행 투영", "사이 회전", "벡터 돌리기", "자세 스택"};
    int bad[7] = {}, n = r.i32();
    if (n < 1000) throw std::runtime_error("정답지가 비었음");
    for (int i = 0; i < n; i++) {
        float v[11];
        for (float& f : v) f = r.f32();
        const auto [yaw, pitch, fov, w, h, far_, x, y, z, s, t] = v;
        auto same = [&](int what, const float* got, int count) {
            bool ok = true;
            for (int k = 0; k < count; k++) {
                const float want = r.f32();
                ok = ok && (want == got[k] || std::memcmp(&want, &got[k], 4) == 0);  // -0 과 0 은 같다고 본다
            }
            if (!ok && bad[what]++ < 2) std::printf("다름: %s, %d번째 (yaw %g pitch %g)\n", names[what], i, double(yaw), double(pitch));
        };
        const Quat q = Quat::yxz(kPi - yaw * kDegToRad, -pitch * kDegToRad, 0), b = Quat::yxz(x, y, z), mixed = q.slerp(b, t);
        same(0, &q.x, 4);
        same(1, Mat4::rotation(q.conjugate()).m, 16);
        same(2, Mat4::perspective(fov, w / h, 0.05f, far_).m, 16);
        same(3, Mat4::ortho(w, h, 1000, 11000, true).m, 16);
        same(4, &mixed.x, 4);
        same(5, q.rotate({x, y, z}).data(), 3);
        Mat4 p;
        p.translate(x, y, z).rotate(q).mul(Mat4().translate(z, x, y).rotate(b).scale(s, s * 2, s / 3).rotate(q)).rotateY(kPi).scale(-0.025f, -0.025f, -0.025f).translate(s, -y, 0);
        same(6, p.m, 16);
    }
    if (r.remaining()) throw std::runtime_error("정답지에 남은 것이 있음");  // 형식이 어긋났다
    int total = 0;
    for (int i = 0; i < 7; i++) std::printf("%s %d/%d\n", names[i], n - bad[i], n), total += bad[i];
    std::printf("%s\n", total ? "실패" : "통과");
    return total ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
