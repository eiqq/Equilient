#include "text_objects.h"
#include "transient_blocks.h"
#include "entity_data.h"
#include "entity_render.h"
#include "item_codec.h"

#include <fstream>
#include <sstream>

namespace mc {
namespace {

void checkGlyph(std::istringstream& row) {
    static const Resources resources({Pack::open("dev/ref/vanilla")});
    static FontManager fonts(resources, "dev/natives/freetype.dll");
    static Font font(fonts);
    fonts.sprites = [](const std::string&, const std::string&) { return FontManager::Uv{.0625f, .5f, .3125f, .875f}; };
    int kind, shadow, mode;
    std::string pipeline, sorted, bytes;
    if (!(row >> kind >> shadow >> mode >> pipeline >> sorted >> bytes)) throw std::runtime_error("glyph input");
    auto face = std::make_shared<FontDescription>();
    face->kind = kind ? FontDescription::PlayerSprite : FontDescription::AtlasSprite;
    face->hat = kind == 2;
    Style style;
    style.font = face;
    const auto m = TextMode(mode);
    const auto type = TextObjects::type(m, nullptr);
    if ("pipeline/" + type.pipeline.str() != pipeline || type.sort != (sorted == "true") || type.sampler) throw std::runtime_error("glyph render type");
    const auto text = font.prepare({{style, U"\ufffc"}}, 1.5f, -2.25f, 0x8912cba3, shadow != 0, 0, m);
    Bytes vertices;
    for (const TextQuad& q : text.quads) {
        if (q.page >= 0 || q.source != face) throw std::runtime_error("glyph source");
        q.write(vertices, Mat4().translate(4, -7, 10), 0x900060, m);
    }
    if (vertices.size() != text.quads.size() * 4 * std::size_t(type.vertexSize) || bytes.size() != vertices.size() * 2)
        throw std::runtime_error("glyph vertex count");
    for (std::size_t i = 0; i < vertices.size(); ++i)
        if (vertices[i] != std::stoi(bytes.substr(i * 2, 2), nullptr, 16)) throw std::runtime_error("glyph byte " + std::to_string(i));
}

void checkSpawn(std::istringstream& row, const Registries& reg) {
    std::string data;
    if (!std::getline(row, data, '\t')) throw std::runtime_error("spawn input");
    const Nbt tag = parseSnbt(data);
    const auto& type = entityType(reg.id("minecraft:entity_type", tag.string("id")));
    const EntityView v = spawner::load(tag, reg);
    int id, hurt, death;
    float width, height, yaw, pitch;
    std::string baby, invisible, name;
    if (!(row >> id >> width >> height >> baby >> invisible >> yaw >> pitch >> hurt >> death >> name)) throw std::runtime_error("spawn fields");
    if (v.type != type.name.substr(10) || v.id != id || v.baby != (baby == "true") || v.invisible != (invisible == "true") ||
        v.yaw != yaw || v.pitch != pitch || v.hurtTime != hurt || v.deathTime != death || v.name != (name == "-" ? "" : name))
        throw std::runtime_error("spawn entity " + data);
    if (v.width != width || v.height != height) throw std::runtime_error("spawn size " + javaText(v.width) + "," + javaText(v.height));
    std::size_t equipped = 0;
    for (std::string field; row >> field;) {
        const auto at = field.find('=');
        const std::string key = field.substr(0, at), expected = field.substr(at + 1);
        if (key[0] == '@') {
            ++equipped;
            const auto& slot = v.item(key.substr(1));
            const auto* damage = slot.component("minecraft:damage");
            const auto actual = slot.item + "," + std::to_string(slot.count) + "," + std::to_string(damage ? damage->i32() : 0);
            if (expected != actual) throw std::runtime_error(field + " got " + actual);
            continue;
        }
        const auto& full = type.fields.at(std::size_t(std::stoi(key))).name;
        const auto it = v.data.lookup(full.substr(full.find('.') + 1));
        if (it == v.data.end()) throw std::runtime_error("missing " + full);
        const auto& value = it->second;
        if (expected.find(',') == expected.npos) {
            if (!value.isNumber() || value.number() != std::stod(expected)) throw std::runtime_error(full + " " + field + " got " + snbt(value));
        } else {
            std::istringstream pose(expected);
            if (value.list.size() != 3) throw std::runtime_error("pose size " + full);
            for (const auto& angle : value.list) {
                std::string degrees;
                if (!std::getline(pose, degrees, ',') || angle.number() != std::stof(degrees)) throw std::runtime_error("pose " + full);
            }
        }
    }
    if (equipped != v.equipment.size()) throw std::runtime_error("equipment count");
}

}  // namespace

int verifyDetailObjects(const std::string& path) {
    const Registries reg("data/registries.tsv", nullptr);
    std::ifstream input(path);
    int glyphs = 0, spawners = 0;
    for (std::string line; std::getline(input, line);) {
        try {
            std::istringstream row(line.substr(2));
            if (line[0] == 'G') checkGlyph(row), ++glyphs;
            else if (line[0] == 'S') checkSpawn(row, reg), ++spawners;
            else throw std::runtime_error("unexpected record");
        } catch (const std::exception& e) {
            throw std::runtime_error(path + " line " + std::to_string(glyphs + spawners + 1) + " " + e.what());
        }
    }
    if (glyphs != 18 || spawners != 61) throw std::runtime_error(path + " incomplete");
    return glyphs + spawners;
}

}  // namespace mc
