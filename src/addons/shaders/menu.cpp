#include "pack.h"
#include <algorithm>

namespace mc::addons::shaders {

std::string Option::display(int i) const { return labels.empty() ? values[i] + unit.get() : labels[i].get(); }
int Menu::profile(const Values& v) const {
    for (int i = 0; i < int(profiles.size()); i++)
        if (std::all_of(options.begin(), options.end(), [&, &want = profiles[i].values](const Option& o) { const auto it = want.find(o.id); return it == want.end() || it->second == o.index(v); })) return i;
    return -1;
}
void Menu::set(Values& v, const Option& o, int i) const { if (i == o.initial) v.erase(o.id); else v[o.id] = i; }  // 처음 값과 다른 것만 적어 둔다
void Menu::use(Values& v, int profile) const {
    for (const Option& o : options) if (const auto it = profiles[profile].values.find(o.id); it != profiles[profile].values.end()) set(v, o, it->second);
}

}  // namespace mc::addons::shaders
