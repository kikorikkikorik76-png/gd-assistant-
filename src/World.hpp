#pragma once
#include <Geode/Geode.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/utils/cocos.hpp>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

// Всё, что ИИ делает с уровнем: очередь правок, цвета, отмена
class World {
public:
    struct Photo {
        std::vector<std::uint8_t> rgba;
        int w = 0, h = 0;
    };

    void attach(LevelEditorLayer* editor) { m_editor = editor; }
    void beginTurn() { m_history.emplace_back(); }
    // Разбирает одно действие и ставит правки в очередь. Возвращает текст проблемы или ""
    std::string apply(matjson::Value const& action, std::vector<Photo> const& photos);
    // Выполняет до count правок
    void step(int count);
    bool busy() const { return !m_queue.empty(); }
    size_t pending() const { return m_queue.size(); }
    void clearQueue() { m_queue.clear(); }
    bool undo();
    std::string describe(double viewFrom, double viewTo);
    bool knownObject(int id) const;

private:
    struct Op {
        std::string add;                   // строка объекта для создания
        geode::Ref<GameObject> remove;     // и/или объект для удаления
    };
    struct ColorState {
        cocos2d::ccColor3B color;
        bool blending;
        float opacity;
    };
    struct Turn {
        std::vector<geode::Ref<GameObject>> created;
        std::vector<std::string> removed;
        std::map<int, ColorState> colors;
    };

    LevelEditorLayer* m_editor = nullptr;
    std::deque<Op> m_queue;
    std::vector<Turn> m_history;
    std::map<std::uint64_t, int> m_allocated; // цвет+прозрачность -> канал
    std::set<int> m_taken;

    void setColor(int channel, cocos2d::ccColor3B color, bool blending, float opacity);
    int channelFor(std::string const& hex, float opacity = 1.f, bool blending = false);
    std::vector<GameObject*> targets(matjson::Value const& action);
    void refreshColors();
    std::string addImage(matjson::Value const& action, std::vector<Photo> const& photos);
    void addBox(double cx, double cy, double w, double h, double rotation, int channel, matjson::Value const& a, int z);
    void decorate(matjson::Value const& action);
    void addShape(int id, double cx, double cy, double w, double h, double rotation, bool flipX, bool flipY,
                  int channel, matjson::Value const& a, int z);
};
