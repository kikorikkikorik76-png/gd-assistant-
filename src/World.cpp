#include "World.hpp"
#include "Pixel.hpp"
#include "Poly.hpp"
#include <Geode/binding/ColorAction.hpp>
#include <Geode/binding/EditorUI.hpp>
#include <Geode/binding/GJEffectManager.hpp>
#include <Geode/binding/GJSpriteColor.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

namespace {
    constexpr double CELL = 30.0;
    constexpr size_t MAX_QUEUE = 20000;
    using Keys = std::map<int, std::string>;

    double number(matjson::Value const& v, char const* k, double fallback) {
        if (!v.contains(k)) return fallback;
        double d = v[k].asDouble().unwrapOr(fallback);
        return std::isfinite(d) ? std::clamp(d, -100000.0, 100000.0) : fallback;
    }
    int whole(matjson::Value const& v, char const* k, int fallback) {
        return static_cast<int>(std::lround(number(v, k, fallback)));
    }
    bool flag(matjson::Value const& v, char const* k, bool fallback = false) {
        if (!v.contains(k)) return fallback;
        return v[k].asBool().unwrapOr(fallback);
    }
    std::string text(matjson::Value const& v, char const* k, std::string fallback = "") {
        if (!v.contains(k)) return fallback;
        return v[k].asString().unwrapOr(fallback);
    }

    std::string fmtNum(double d) {
        auto s = fmt::format("{:.3f}", d);
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
        return s;
    }

    Keys parse(std::string const& str) {
        Keys out;
        size_t at = 0;
        auto next = [&]() {
            auto end = str.find_first_of(",;", at);
            if (end == std::string::npos) end = str.size();
            auto part = str.substr(at, end - at);
            at = end + 1;
            return part;
        };
        while (at < str.size()) {
            auto key = utils::numFromString<int>(next());
            auto value = next();
            if (key) out[key.unwrap()] = value;
        }
        return out;
    }
    std::string join(Keys const& keys) {
        std::string out;
        // ключ 1 (ID объекта) всегда первый
        for (auto const& [k, v] : keys) {
            if (!out.empty()) out += ',';
            out += fmt::format("{},{}", k, v);
        }
        return out + ";";
    }

    bool parseHex(std::string hex, ccColor3B& out) {
        if (!hex.empty() && hex[0] == '#') hex.erase(0, 1);
        if (hex.size() != 6 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
        unsigned v = std::stoul(hex, nullptr, 16);
        out = ccc3((v >> 16) & 255, (v >> 8) & 255, v & 255);
        return true;
    }

    std::string groupList(matjson::Value const& v) {
        std::string out;
        int count = 0;
        if (v.isArray()) {
            for (auto const& g : v) {
                int id = static_cast<int>(g.asDouble().unwrapOr(0));
                if (id < 1 || id > 9999 || ++count > 10) continue;
                if (!out.empty()) out += '.';
                out += std::to_string(id);
            }
        }
        return out;
    }

    // Общие свойства объекта из описания ИИ
    void style(Keys& k, matjson::Value const& a) {
        if (a.contains("z")) k[25] = std::to_string(whole(a, "z", 0));
        if (a.contains("layer")) k[24] = std::to_string(whole(a, "layer", 0));
        if (a.contains("editor_layer")) k[20] = std::to_string(whole(a, "editor_layer", 0));
        if (a.contains("groups")) {
            auto g = groupList(a["groups"]);
            if (g.empty()) k.erase(57);
            else k[57] = g;
        }
        if (a.contains("channel")) k[21] = std::to_string(std::clamp(whole(a, "channel", 1), 1, 1101));
        if (a.contains("detail_channel")) k[22] = std::to_string(std::clamp(whole(a, "detail_channel", 1), 1, 1101));
    }

    bool isDecoType(GameObject* o) {
        return o->m_objectType == GameObjectType::Decoration;
    }

    int pixelObject() {
        return static_cast<int>(Mod::get()->getSettingValue<int64_t>("pixel-object"));
    }
    double pixelSize() {
        auto obj = GameObject::createWithKey(pixelObject());
        double size = obj ? obj->getContentSize().width : 0.0;
        return size > 1.0 ? size : CELL;
    }
}

void World::setColor(int channel, ccColor3B color, bool blending, float opacity) {
    auto manager = m_editor->m_levelSettings->m_effectManager;
    auto action = manager->getColorAction(channel);
    if (!action) return;
    if (!m_history.empty() && !m_history.back().colors.count(channel)) {
        m_history.back().colors[channel] = { action->m_fromColor, action->m_blending, action->m_fromOpacity };
    }
    action->m_colorID = channel;
    action->m_color = color;
    action->m_fromColor = color;
    action->m_toColor = color;
    action->m_blending = blending;
    action->m_fromOpacity = opacity;
    action->m_toOpacity = opacity;
    action->m_currentOpacity = opacity;
    action->m_copyID = 0;
}

int World::channelFor(std::string const& hex, float opacity, bool blending) {
    ccColor3B color;
    if (!parseHex(hex, color)) return 0;
    std::uint64_t rgb = (color.r << 16) | (color.g << 8) | color.b;
    rgb |= std::uint64_t(std::lround(opacity * 100)) << 24;
    rgb |= std::uint64_t(blending) << 32;
    auto manager = m_editor->m_levelSettings->m_effectManager;
    if (auto found = m_allocated.find(rgb); found != m_allocated.end()) {
        auto action = manager->getColorAction(found->second);
        if (action && action->m_fromColor == color && action->m_blending == blending) return found->second;
    }
    std::set<int> used = m_taken;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        if (obj->m_baseColor) used.insert(obj->m_baseColor->m_colorID);
        if (obj->m_detailColor) used.insert(obj->m_detailColor->m_colorID);
    }
    for (int id = 1; id < 1000; id++) {
        if (used.count(id)) continue;
        auto action = manager->getColorAction(id);
        // не трогаем каналы, которые автор уже покрасил
        if (action && action->m_fromColor != ccc3(255, 255, 255)) continue;
        m_taken.insert(id);
        m_allocated[rgb] = id;
        setColor(id, color, blending, opacity);
        return id;
    }
    return 0;
}

void World::refreshColors() {
    m_editor->updateLevelColors();
    m_editor->updateObjectColors(m_editor->m_objects);
    m_editor->updateBlendValues();
}

std::vector<GameObject*> World::targets(matjson::Value const& a) {
    std::set<int> ids;
    if (a.contains("ids") && a["ids"].isArray())
        for (auto const& v : a["ids"]) ids.insert(static_cast<int>(v.asDouble().unwrapOr(-1)));
    bool selected = flag(a, "selected");
    bool all = flag(a, "all");
    bool rect = a.contains("x1") || a.contains("x2");
    int objectID = whole(a, "object_id", 0);
    if (ids.empty() && !selected && !all && !rect && !objectID) return {};

    std::set<GameObject*> picked;
    if (selected)
        for (auto obj : CCArrayExt<GameObject*>(m_editor->m_editorUI->getSelectedObjects())) picked.insert(obj);

    double x1 = number(a, "x1", -100000), x2 = number(a, "x2", 100000);
    double y1 = number(a, "y1", -100000), y2 = number(a, "y2", 100000);
    bool decoOnly = flag(a, "deco_only");
    std::vector<GameObject*> out;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        if (!ids.empty()) {
            if (!ids.count(obj->m_uniqueID)) continue;
        }
        else if (selected) {
            if (!picked.count(obj)) continue;
        }
        if (rect) {
            double x = obj->getPositionX() / CELL;
            double y = (obj->getPositionY() - 90) / CELL;
            if (x < std::min(x1, x2) || x > std::max(x1, x2) || y < std::min(y1, y2) || y > std::max(y1, y2)) continue;
        }
        if (objectID && obj->m_objectID != objectID) continue;
        if (decoOnly && !isDecoType(obj)) continue;
        out.push_back(obj);
    }
    return out;
}

// Растянутый объект-фигура. cx, cy, w, h в блоках
void World::addShape(int id, double cx, double cy, double w, double h, double rotation, bool flipX, bool flipY,
                     int channel, matjson::Value const& a, int z) {
    if (m_queue.size() >= MAX_QUEUE || w <= 0 || h <= 0) return;
    auto probe = GameObject::createWithKey(id);
    if (!probe) return;
    auto size = probe->getContentSize();
    if (size.width < 1 || size.height < 1) size = CCSize(30.f, 30.f);
    Keys k;
    k[1] = std::to_string(id);
    k[2] = fmtNum(cx * CELL);
    k[3] = fmtNum(cy * CELL);
    if (flipX) k[4] = "1";
    if (flipY) k[5] = "1";
    if (rotation != 0) k[6] = fmtNum(rotation);
    k[128] = fmtNum(w * CELL / size.width);
    k[129] = fmtNum(h * CELL / size.height);
    k[24] = "-1";
    k[25] = std::to_string(z);
    if (!flag(a, "solid")) k[121] = "1";
    style(k, a);
    if (channel) k[21] = std::to_string(channel);
    m_queue.push_back({ join(k), nullptr });
}

void World::addBox(double cx, double cy, double w, double h, double rotation, int channel, matjson::Value const& a, int z) {
    addShape(pixelObject(), cx, cy, w, h, rotation, false, false, channel, a, z);
}

bool World::knownObject(int id) const {
    // проверенные объекты; триггеры и текст сюда не входят
    static std::set<int> const safe = {
        1, 2, 3, 4, 6, 7, 8, 39, 103, 1705, 1706, 1707, 36, 141, 84, 1022, 1333, 1330, 35, 140, 67, 1332,
        10, 11, 12, 13, 45, 46, 47, 99, 101, 111, 200, 201, 202, 203, 286, 287, 660, 745, 1331, 1334, 1933,
        207, 211, 236, 259, 266, 467, 503, 693, 694, 917, 1011, 1013, 1753, 1764, 3621,
    };
    if (safe.count(id)) return true;
    // остальное разрешаем, только если автор уже использует это в уровне
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects))
        if (obj->m_objectID == id && obj->m_objectType != GameObjectType::Modifier) return true;
    return false;
}

std::string World::addImage(matjson::Value const& a, std::vector<Photo> const& photos) {
    int index = whole(a, "photo", 0);
    if (index < 0 || index >= static_cast<int>(photos.size())) return "нет фото с таким номером";
    auto const& photo = photos[index];
    pixel::Options options;
    options.width = whole(a, "detail", 48);
    options.colors = whole(a, "colors", 12);
    options.removeBackground = flag(a, "remove_bg");
    options.maxObjects = std::clamp(whole(a, "max_objects", 1200), 20, 5000);
    auto result = pixel::convert(photo.rgba.data(), photo.w, photo.h, options);
    if (result.rects.empty()) return "картинка получилась пустой";

    std::vector<int> channels;
    for (auto const& c : result.palette) channels.push_back(channelFor(fmt::format("{:02x}{:02x}{:02x}", c.r, c.g, c.b)));

    double width = std::clamp(number(a, "width", 8), 0.5, 500.0);
    double cell = width / result.width;
    double left = number(a, "x", 0);
    double top = number(a, "y", 0) + result.height * cell; // x,y = левый нижний угол
    int z = whole(a, "z", 0);
    auto props = a;
    int order = 0;
    std::vector<int> layerOf(result.palette.size(), -1);
    for (auto const& r : result.rects) {
        if (layerOf[r.color] < 0) layerOf[r.color] = order++;
        Keys extra;
        // чуть шире клетки, чтобы не было щелей
        addBox(left + (r.x + r.w / 2.0) * cell, top - (r.y + r.h / 2.0) * cell,
               r.w * cell + 0.01, r.h * cell + 0.01, 0, channels[r.color], props, z + layerOf[r.color]);
    }
    return "";
}

// Декор всего участка: обводка открытых краёв длинными полосами, заливка, фоновые колонны
void World::decorate(matjson::Value const& a) {
    double from = number(a, "x1", -100000), to = number(a, "x2", 100000);
    std::set<std::pair<int, int>> blocks;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        if (obj->m_objectType != GameObjectType::Solid) continue;
        double x = obj->getPositionX() / CELL, y = (obj->getPositionY() - 90) / CELL;
        if (x < from || x > to) continue;
        auto box = obj->getObjectRect();
        int w = std::clamp(static_cast<int>(std::lround(box.size.width / CELL)), 1, 40);
        int h = std::clamp(static_cast<int>(std::lround(box.size.height / CELL)), 0, 40);
        if (h == 0) continue;
        for (int i = 0; i < w; i++)
            for (int j = 0; j < h; j++)
                blocks.insert({ static_cast<int>(std::floor(x - w / 2.0 + 0.5)) + i, static_cast<int>(std::floor(y - h / 2.0 + 0.5)) + j });
    }
    if (blocks.empty()) return;

    auto color = [&](char const* k) { return a.contains(k) ? channelFor(text(a, k)) : 0; };
    int edge = color("edge"), fill = color("fill"), pillar = color("background");
    double t = std::clamp(number(a, "edge_width", 0.1), 0.03, 0.5);
    auto has = [&](int x, int y) { return blocks.count({ x, y }) > 0; };
    matjson::Value props = matjson::Value::object();

    int minX = 1000000, maxX = -1000000, minY = 1000000, maxY = -1000000;
    for (auto [x, y] : blocks) {
        minX = std::min(minX, x); maxX = std::max(maxX, x);
        minY = std::min(minY, y); maxY = std::max(maxY, y);
    }

    // горизонтальные полосы (верх и низ)
    if (edge) for (int side : { 1, -1 }) {
        std::set<std::pair<int, int>> open; // {y, x}
        for (auto [x, y] : blocks) if (!has(x, y + side)) open.insert({ y, x });
        for (auto it = open.begin(); it != open.end();) {
            auto [y, x] = *it;
            int len = 1;
            for (++it; it != open.end() && it->first == y && it->second == x + len; ++it) len++;
            addBox(x + len / 2.0, y + 0.5 + side * (0.5 - t / 2), len, t, 0, edge, props, 5);
        }
    }
    // вертикальные полосы (лево и право)
    if (edge) for (int side : { 1, -1 }) {
        std::set<std::pair<int, int>> open; // {x, y}
        for (auto [x, y] : blocks) if (!has(x + side, y)) open.insert({ x, y });
        for (auto it = open.begin(); it != open.end();) {
            auto [x, y] = *it;
            int len = 1;
            for (++it; it != open.end() && it->first == x && it->second == y + len; ++it) len++;
            addBox(x + 0.5 + side * (0.5 - t / 2), y + len / 2.0, t, len, 0, edge, props, 5);
        }
    }
    // заливка прямоугольниками
    if (fill) {
        auto left = blocks;
        std::vector<std::pair<int, int>> order(blocks.begin(), blocks.end());
        for (auto [x, y] : order) {
            if (!left.count({ x, y })) continue;
            int h = 1;
            while (left.count({ x, y + h })) h++;
            int w = 1;
            for (;; w++) {
                bool full = true;
                for (int j = 0; j < h && full; j++) full = left.count({ x + w, y + j }) > 0;
                if (!full) break;
            }
            for (int i = 0; i < w; i++) for (int j = 0; j < h; j++) left.erase({ x + i, y + j });
            addBox(x + w / 2.0, y + h / 2.0, w, h, 0, fill, props, 3);
        }
    }
    if (pillar) {
        int every = std::clamp(whole(a, "pillar_every", 8), 3, 100);
        int top = std::max(maxY + 4, 10);
        for (int x = minX, i = 0; x <= maxX; x += every, i++) {
            double h = 3 + (i * 7 % 11) * (top - 3) / 11.0;
            double w = 1.0 + (i % 3) * 0.6;
            addBox(x, h / 2, w, h, 0, pillar, props, -20);
            addBox(x, h + 0.15, w + 0.5, 0.3, 0, pillar, props, -19);
        }
    }
}

std::string World::apply(matjson::Value const& a, std::vector<Photo> const& photos) {
    auto type = text(a, "type");
    if (m_history.empty()) beginTurn();
    if (m_queue.size() >= MAX_QUEUE) return "слишком много объектов за раз";

    if (type == "add") {
        if (!a.contains("objects") || !a["objects"].isArray()) return "add без objects";
        std::string skipped;
        for (auto const& o : a["objects"]) {
            int id = whole(o, "id", 0);
            if (!knownObject(id)) { skipped += std::to_string(id) + " "; continue; }
            int count = std::clamp(whole(o, "count", 1), 1, 500);
            int channel = o.contains("color") ? channelFor(text(o, "color")) : 0;
            for (int i = 0; i < count && m_queue.size() < MAX_QUEUE; i++) {
                Keys k;
                k[1] = std::to_string(id);
                k[2] = fmtNum((number(o, "x", 0) + i * number(o, "dx", 1)) * CELL);
                k[3] = fmtNum((number(o, "y", 0) + i * number(o, "dy", 0)) * CELL);
                if (o.contains("rot")) k[6] = fmtNum(number(o, "rot", 0));
                if (o.contains("scale")) k[32] = fmtNum(std::clamp(number(o, "scale", 1), 0.05, 50.0));
                if (flag(o, "flip_x")) k[4] = "1";
                if (flag(o, "flip_y")) k[5] = "1";
                if (flag(o, "no_touch")) k[121] = "1";
                style(k, o);
                if (channel) k[21] = std::to_string(channel);
                m_queue.push_back({ join(k), nullptr });
            }
        }
        if (!skipped.empty()) return "эти id не разрешены (триггеры, текст или неизвестные): " + skipped;
    }
    else if (type == "shapes") {
        if (!a.contains("items") || !a["items"].isArray()) return "shapes без items";
        for (auto const& o : a["items"]) {
            auto kind = text(o, "kind", "rect");
            int id = kind == "triangle" ? 693 : kind == "circle" ? 3621 : kind == "ring" ? 236
                : kind == "gradient" ? 1011 : kind == "glow" ? 1013 : pixelObject();
            double x = number(o, "x", 0), y = number(o, "y", 0), w = number(o, "w", 1), h = number(o, "h", 1);
            int channel = channelFor(text(o, "color", "#ffffff"),
                static_cast<float>(std::clamp(number(o, "opacity", 1), 0.0, 1.0)), flag(o, "blending"));
            addShape(id, x + w / 2, y + h / 2, w, h, number(o, "rot", 0), flag(o, "flip_x"), flag(o, "flip_y"),
                     channel, o, whole(o, "z", 0));
        }
    }
    else if (type == "poly") {
        if (!a.contains("items") || !a["items"].isArray()) return "poly без items";
        for (auto const& o : a["items"]) {
            if (!o.contains("points") || !o["points"].isArray()) continue;
            std::vector<poly::Point> points;
            for (auto const& p : o["points"])
                if (p.isArray() && p.size() == 2)
                    points.push_back({ std::clamp(p[0].asDouble().unwrapOr(0), -100000.0, 100000.0),
                                       std::clamp(p[1].asDouble().unwrapOr(0), -1000.0, 3000.0) });
            int channel = channelFor(text(o, "color", "#ffffff"),
                static_cast<float>(std::clamp(number(o, "opacity", 1), 0.0, 1.0)), flag(o, "blending"));
            for (auto const& q : poly::fill(points)) {
                addShape(q.triangle ? 693 : pixelObject(), q.x + q.w / 2, q.y + q.h / 2, q.w + 0.01, q.h + 0.01, 0,
                         q.flipX, q.flipY, channel, o, whole(o, "z", 0));
            }
        }
    }
    else if (type == "copy") {
        auto list = targets(a);
        if (list.empty()) return "copy: объекты не найдены";
        int count = std::clamp(whole(a, "count", 1), 1, 100);
        double dx = number(a, "dx", 0), dy = number(a, "dy", 0);
        bool mirror = flag(a, "mirror_x");
        double left = 1e9, right = -1e9;
        for (auto obj : list) {
            left = std::min<double>(left, obj->getPositionX());
            right = std::max<double>(right, obj->getPositionX());
        }
        for (int i = 1; i <= count; i++) {
            for (auto obj : list) {
                if (m_queue.size() >= MAX_QUEUE) break;
                auto k = parse(obj->getSaveString(m_editor));
                auto at = [&](int key) {
                    auto it = k.find(key);
                    return it == k.end() ? 0.0 : utils::numFromString<double>(it->second).unwrapOr(0.0);
                };
                double x = at(2);
                if (mirror && i % 2 == 1) {
                    x = left + right - x;
                    if (at(4) != 0) k.erase(4); else k[4] = "1";
                    if (k.count(6)) k[6] = fmtNum(-at(6));
                }
                k[2] = fmtNum(x + i * dx * CELL);
                k[3] = fmtNum(at(3) + i * dy * CELL);
                m_queue.push_back({ join(k), nullptr });
            }
        }
    }
    else if (type == "boxes") {
        if (!a.contains("items") || !a["items"].isArray()) return "boxes без items";
        for (auto const& o : a["items"]) {
            double x = number(o, "x", 0), y = number(o, "y", 0), w = number(o, "w", 1), h = number(o, "h", 1);
            addBox(x + w / 2, y + h / 2, w, h, number(o, "rot", 0), channelFor(text(o, "color", "#ffffff")), o, whole(o, "z", 0));
        }
    }
    else if (type == "lines") {
        if (!a.contains("items") || !a["items"].isArray()) return "lines без items";
        for (auto const& o : a["items"]) {
            double x1 = number(o, "x1", 0), y1 = number(o, "y1", 0), x2 = number(o, "x2", 0), y2 = number(o, "y2", 0);
            double length = std::hypot(x2 - x1, y2 - y1);
            double angle = -std::atan2(y2 - y1, x2 - x1) * 180.0 / 3.14159265358979;
            addBox((x1 + x2) / 2, (y1 + y2) / 2, length, number(o, "width", 0.15), angle,
                   channelFor(text(o, "color", "#ffffff")), o, whole(o, "z", 0));
        }
    }
    else if (type == "image") return addImage(a, photos);
    else if (type == "decorate") decorate(a);
    else if (type == "remove") {
        auto list = targets(a);
        if (list.empty()) return "remove: объекты не найдены";
        for (auto obj : list) m_queue.push_back({ "", obj });
    }
    else if (type == "edit") {
        auto list = targets(a);
        if (list.empty()) return "edit: объекты не найдены";
        if (!a.contains("set")) return "edit без set";
        auto set = a["set"];
        int channel = set.contains("color") ? channelFor(text(set, "color")) : 0;
        for (auto obj : list) {
            auto k = parse(obj->getSaveString(m_editor));
            auto at = [&](int key, double fallback) {
                auto it = k.find(key);
                if (it == k.end()) return fallback;
                return utils::numFromString<double>(it->second).unwrapOr(fallback);
            };
            if (set.contains("dx")) k[2] = fmtNum(at(2, 0) + number(set, "dx", 0) * CELL);
            if (set.contains("dy")) k[3] = fmtNum(at(3, 0) + number(set, "dy", 0) * CELL);
            if (set.contains("rot")) k[6] = fmtNum(number(set, "rot", 0));
            if (set.contains("scale")) {
                k.erase(128); k.erase(129);
                k[32] = fmtNum(std::clamp(number(set, "scale", 1), 0.05, 50.0));
            }
            if (set.contains("object_id")) k[1] = std::to_string(std::clamp(whole(set, "object_id", 1), 1, 5000));
            if (set.contains("add_groups")) {
                auto more = groupList(set["add_groups"]);
                if (!more.empty()) k[57] = k.count(57) ? k[57] + "." + more : more;
            }
            style(k, set);
            if (channel) k[21] = std::to_string(channel);
            m_queue.push_back({ join(k), obj });
        }
    }
    else if (type == "color") {
        ccColor3B color;
        if (!parseHex(text(a, "color"), color)) return "color: неверный цвет";
        int channel = std::clamp(whole(a, "channel", 1), 1, 1101);
        m_taken.insert(channel);
        setColor(channel, color, flag(a, "blending"), static_cast<float>(std::clamp(number(a, "opacity", 1), 0.0, 1.0)));
        refreshColors();
    }
    else if (type == "trigger") {
        static std::map<std::string, int> const ids = {
            { "color", 899 }, { "move", 901 }, { "alpha", 1007 }, { "pulse", 1006 }, { "spawn", 1268 },
            { "toggle", 1049 }, { "rotate", 1346 }, { "follow", 1347 }, { "shake", 1520 }, { "stop", 1616 },
        };
        auto found = ids.find(text(a, "kind"));
        if (found == ids.end()) return "неизвестный триггер";
        Keys k;
        k[1] = std::to_string(found->second);
        k[2] = fmtNum(number(a, "x", 0) * CELL);
        k[3] = fmtNum(number(a, "y", 10) * CELL);
        k[36] = "1";
        auto num = [&](char const* name, int key, double mul = 1.0) {
            if (a.contains(name)) k[key] = fmtNum(number(a, name, 0) * mul);
        };
        auto boolean = [&](char const* name, int key) { if (flag(a, name)) k[key] = "1"; };
        num("duration", 10);
        num("target", 51);
        num("easing", 30);
        boolean("touch", 11);
        boolean("spawned", 62);
        boolean("multi", 87);
        ccColor3B color;
        bool colored = parseHex(text(a, "color"), color);
        if (found->second == 899) {
            k[23] = std::to_string(std::clamp(whole(a, "channel", 1), 1, 1101));
            boolean("blending", 17);
            num("opacity", 35);
            if (colored) { k[7] = std::to_string(color.r); k[8] = std::to_string(color.g); k[9] = std::to_string(color.b); }
        }
        if (found->second == 1006) {
            if (colored) { k[7] = std::to_string(color.r); k[8] = std::to_string(color.g); k[9] = std::to_string(color.b); }
            num("fade_in", 45); num("hold", 46); num("fade_out", 47);
            boolean("target_group", 52);
        }
        num("move_x", 28, CELL);
        num("move_y", 29, CELL);
        if (found->second == 1007) num("opacity", 35);
        if (found->second == 1268) num("delay", 63);
        if (found->second == 1049) boolean("activate", 56);
        num("degrees", 68);
        num("center", 71);
        num("strength", 75);
        num("interval", 84);
        if (a.contains("groups")) { auto g = groupList(a["groups"]); if (!g.empty()) k[57] = g; }
        m_queue.push_back({ join(k), nullptr });
    }
    else return "неизвестное действие: " + type;
    return "";
}

void World::step(int count) {
    if (m_queue.empty()) return;
    if (m_history.empty()) beginTurn();
    auto& turn = m_history.back();
    m_editor->m_editorUI->deselectAll();
    for (int i = 0; i < count && !m_queue.empty(); i++) {
        auto op = std::move(m_queue.front());
        m_queue.pop_front();
        if (op.remove) {
            // объект мог уже удалить сам игрок
            if (!m_editor->m_objects->containsObject(op.remove)) continue;
            // созданное в этом же запросе при отмене не возвращаем
            auto own = std::find_if(turn.created.begin(), turn.created.end(),
                [&](auto const& ref) { return ref.data() == op.remove.data(); });
            if (own != turn.created.end()) turn.created.erase(own);
            else turn.removed.push_back(op.remove->getSaveString(m_editor) + ";");
            m_editor->removeObject(op.remove, true);
        }
        if (!op.add.empty()) {
            auto made = m_editor->createObjectsFromString(op.add, true, true);
            if (made) for (auto obj : CCArrayExt<GameObject*>(made)) turn.created.push_back(obj);
        }
    }
    if (m_queue.empty()) refreshColors();
}

bool World::undo() {
    if (m_history.empty()) return false;
    m_queue.clear();
    auto turn = std::move(m_history.back());
    m_history.pop_back();
    m_editor->m_editorUI->deselectAll();
    for (auto const& obj : turn.created) {
        if (m_editor->m_objects->containsObject(obj)) m_editor->removeObject(obj, true);
    }
    for (auto const& str : turn.removed) {
        m_editor->createObjectsFromString(str, true, true);
    }
    for (auto const& [channel, state] : turn.colors) {
        setColor(channel, state.color, state.blending, state.opacity);
    }
    refreshColors();
    return true;
}

std::string World::describe(double viewFrom, double viewTo) {
    std::set<GameObject*> picked;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_editorUI->getSelectedObjects())) picked.insert(obj);

    std::map<int, int> types;
    std::set<int> groups, channels;
    double maxX = 0;
    std::string selected, view;
    int listed = 0, total = 0;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        total++;
        types[obj->m_objectID]++;
        double x = obj->getPositionX() / CELL, y = (obj->getPositionY() - 90) / CELL;
        maxX = std::max(maxX, x);
        if (obj->m_baseColor) channels.insert(obj->m_baseColor->m_colorID);
        if (obj->m_groups)
            for (int i = 0; i < obj->m_groupCount; i++) groups.insert((*obj->m_groups)[i]);
        bool isPicked = picked.count(obj) > 0;
        bool inView = x >= viewFrom && x <= viewTo;
        if (!isPicked && (!inView || listed >= 700)) continue;
        char const* kind = obj->m_objectType == GameObjectType::Solid ? "s"
            : obj->m_objectType == GameObjectType::Hazard ? "h"
            : isDecoType(obj) ? "d" : "o";
        auto line = fmt::format("{} {} {} {} {}", obj->m_uniqueID, obj->m_objectID, fmtNum(x), fmtNum(y), kind);
        auto keys = parse(obj->getSaveString(m_editor));
        static std::pair<int, char const*> const extra[] = {
            { 6, "rot" }, { 4, "fx" }, { 5, "fy" }, { 32, "scale" }, { 128, "sx" }, { 129, "sy" },
            { 21, "ch" }, { 25, "z" }, { 57, "g" },
        };
        for (auto [key, name] : extra)
            if (auto it = keys.find(key); it != keys.end()) line += fmt::format(" {}={}", name, it->second);
        line += '\n';
        if (isPicked) { if (selected.size() < 6000) selected += line; }
        else { view += line; listed++; }
    }

    std::string out = fmt::format("Объектов в уровне: {}. Последний x: {}\n", total, fmtNum(maxX));
    out += "Типы (id:количество): ";
    for (auto [id, n] : types) out += fmt::format("{}:{} ", id, n);
    out += "\nЗанятые группы: ";
    for (int g : groups) out += fmt::format("{} ", g);
    out += "\nЗанятые цветовые каналы: ";
    for (int c : channels) out += fmt::format("{} ", c);
    out += "\nЦвета: ";
    auto manager = m_editor->m_levelSettings->m_effectManager;
    channels.insert({ 1000, 1001 });
    for (int c : channels)
        if (auto action = manager->getColorAction(c))
            out += fmt::format("{}=#{:02x}{:02x}{:02x} ", c, action->m_fromColor.r, action->m_fromColor.g, action->m_fromColor.b);

    // схема участка, чтобы модель видела форму постройки
    std::map<std::pair<int, int>, char> cells;
    int low = 1000000, high = -1000000, start = 1000000, end = -1000000;
    for (auto obj : CCArrayExt<GameObject*>(m_editor->m_objects)) {
        bool solid = obj->m_objectType == GameObjectType::Solid, hazard = obj->m_objectType == GameObjectType::Hazard;
        if (!solid && !hazard) continue;
        int x = static_cast<int>(std::floor(obj->getPositionX() / CELL));
        int y = static_cast<int>(std::floor((obj->getPositionY() - 90) / CELL));
        if (x < viewFrom || x > viewTo || x > viewFrom + 90 || y < 0 || y > 40) continue;
        cells[{ x, y }] = picked.count(obj) ? (solid ? 'S' : 'H') : (solid ? '#' : '^');
        start = std::min(start, x); end = std::max(end, x);
        low = std::min(low, y); high = std::max(high, y);
    }
    if (!cells.empty()) {
        out += fmt::format("\nСхема (# блок, ^ опасность, S/H выделенные), столбцы x={}..{}:\n", start, end);
        for (int y = high; y >= low; y--) {
            out += fmt::format("y={:<3}", y);
            for (int x = start; x <= end; x++) {
                auto it = cells.find({ x, y });
                out += it == cells.end() ? '.' : it->second;
            }
            out += '\n';
        }
    }
    out += "\nФормат объектов: uid id x y вид(s=блок h=опасность d=декор o=прочее) свойства\n";
    out += "ВЫДЕЛЕНО игроком:\n" + (selected.empty() ? "ничего\n" : selected);
    out += fmt::format("Видимый участок x={}..{}:\n", fmtNum(viewFrom), fmtNum(viewTo)) + view;
    if (listed >= 700) out += "(список обрезан, запроси участок поуже через view)\n";
    return out;
}
