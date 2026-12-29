// 만든 파일: MCV=26.4 dev/tools/oracle.sh Maps build/maps --generate   손으로 고치지 않는다.
#include <array>

namespace mc::camera_data {
int shape(int state) {
    static const auto kinds = [] {
        std::array<unsigned char, 37840> a{};
        for (int i = 661; i < 662; ++i) a[i] = 1;
        for (int i = 2030; i < 2034; ++i) a[i] = 32;
        for (int i = 2034; i < 2038; ++i) a[i] = 48;
        for (int i = 2038; i < 2042; ++i) a[i] = 64;
        for (int i = 2042; i < 2046; ++i) a[i] = 80;
        for (int i = 2046; i < 2050; ++i) a[i] = 32;
        for (int i = 2050; i < 2054; ++i) a[i] = 48;
        for (int i = 2054; i < 2058; ++i) a[i] = 64;
        for (int i = 2058; i < 2062; ++i) a[i] = 80;
        for (int i = 2062; i < 2066; ++i) a[i] = 32;
        for (int i = 2066; i < 2070; ++i) a[i] = 48;
        for (int i = 2070; i < 2074; ++i) a[i] = 64;
        for (int i = 2074; i < 2078; ++i) a[i] = 80;
        for (int i = 2078; i < 2082; ++i) a[i] = 32;
        for (int i = 2082; i < 2086; ++i) a[i] = 48;
        for (int i = 2086; i < 2090; ++i) a[i] = 64;
        for (int i = 2090; i < 2094; ++i) a[i] = 80;
        for (int i = 2094; i < 2098; ++i) a[i] = 32;
        for (int i = 2098; i < 2102; ++i) a[i] = 48;
        for (int i = 2102; i < 2106; ++i) a[i] = 64;
        for (int i = 2106; i < 2110; ++i) a[i] = 80;
        for (int i = 2110; i < 2114; ++i) a[i] = 32;
        for (int i = 2114; i < 2118; ++i) a[i] = 48;
        for (int i = 2118; i < 2122; ++i) a[i] = 64;
        for (int i = 2122; i < 2126; ++i) a[i] = 80;
        for (int i = 2126; i < 2130; ++i) a[i] = 32;
        for (int i = 2130; i < 2134; ++i) a[i] = 48;
        for (int i = 2134; i < 2138; ++i) a[i] = 64;
        for (int i = 2138; i < 2142; ++i) a[i] = 80;
        for (int i = 2142; i < 2146; ++i) a[i] = 32;
        for (int i = 2146; i < 2150; ++i) a[i] = 48;
        for (int i = 2150; i < 2154; ++i) a[i] = 64;
        for (int i = 2154; i < 2158; ++i) a[i] = 80;
        for (int i = 2158; i < 2162; ++i) a[i] = 32;
        for (int i = 2162; i < 2166; ++i) a[i] = 48;
        for (int i = 2166; i < 2170; ++i) a[i] = 64;
        for (int i = 2170; i < 2174; ++i) a[i] = 80;
        for (int i = 2174; i < 2178; ++i) a[i] = 32;
        for (int i = 2178; i < 2182; ++i) a[i] = 48;
        for (int i = 2182; i < 2186; ++i) a[i] = 64;
        for (int i = 2186; i < 2190; ++i) a[i] = 80;
        for (int i = 2190; i < 2194; ++i) a[i] = 32;
        for (int i = 2194; i < 2198; ++i) a[i] = 48;
        for (int i = 2198; i < 2202; ++i) a[i] = 64;
        for (int i = 2202; i < 2206; ++i) a[i] = 80;
        for (int i = 2206; i < 2210; ++i) a[i] = 32;
        for (int i = 2210; i < 2214; ++i) a[i] = 48;
        for (int i = 2214; i < 2218; ++i) a[i] = 64;
        for (int i = 2218; i < 2222; ++i) a[i] = 80;
        for (int i = 2222; i < 2226; ++i) a[i] = 32;
        for (int i = 2226; i < 2230; ++i) a[i] = 48;
        for (int i = 2230; i < 2234; ++i) a[i] = 64;
        for (int i = 2234; i < 2238; ++i) a[i] = 80;
        for (int i = 2238; i < 2242; ++i) a[i] = 32;
        for (int i = 2242; i < 2246; ++i) a[i] = 48;
        for (int i = 2246; i < 2250; ++i) a[i] = 64;
        for (int i = 2250; i < 2254; ++i) a[i] = 80;
        for (int i = 2254; i < 2258; ++i) a[i] = 32;
        for (int i = 2258; i < 2262; ++i) a[i] = 48;
        for (int i = 2262; i < 2266; ++i) a[i] = 64;
        for (int i = 2266; i < 2270; ++i) a[i] = 80;
        for (int i = 2270; i < 2274; ++i) a[i] = 32;
        for (int i = 2274; i < 2278; ++i) a[i] = 48;
        for (int i = 2278; i < 2282; ++i) a[i] = 64;
        for (int i = 2282; i < 2286; ++i) a[i] = 80;
        for (int i = 2286; i < 2290; ++i) a[i] = 32;
        for (int i = 2290; i < 2294; ++i) a[i] = 48;
        for (int i = 2294; i < 2298; ++i) a[i] = 64;
        for (int i = 2298; i < 2302; ++i) a[i] = 80;
        for (int i = 8589; i < 8596; ++i) a[i] = 3;
        for (int i = 8596; i < 8597; ++i) a[i] = 2;
        for (int i = 9048; i < 9080; ++i) a[i] = 3;
        for (int i = 9081; i < 9082; ++i) a[i] = 2;
        for (int i = 9181; i < 9197; ++i) a[i] = 1;
        for (int i = 10105; i < 10393; ++i) a[i] = 1;
        for (int i = 10447; i < 10479; ++i) a[i] = 1;
        for (int i = 11482; i < 11514; ++i) a[i] = 3;
        for (int i = 13640; i < 14152; ++i) a[i] = 1;
        for (int i = 16476; i < 16796; ++i) a[i] = 3;
        for (int i = 24892; i < 24894; ++i) a[i] = 4;
        for (int i = 24894; i < 24908; ++i) a[i] = 5;
        for (int i = 24908; i < 24924; ++i) a[i] = 4;
        for (int i = 25236; i < 25300; ++i) a[i] = 3;
        for (int i = 32594; i < 32595; ++i) a[i] = 1;
        for (int i = 34954; i < 34970; ++i) a[i] = 1;
        for (int i = 35889; i < 35890; ++i) a[i] = 2;
        return a;
    }();
    return kinds[state];
}

float distance(int type) {
    switch (type) {
        case 44: return 16.0f;
        case 59: return 8.0f;
        case 60: return 8.0f;
        case 61: return 16.0f;
        default: return 4.0f;
    }
}
}  // namespace mc::camera_data
