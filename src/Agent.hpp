#pragma once
#include "Providers.hpp"
#include "World.hpp"
#include <Geode/utils/async.hpp>

// Живёт внутри редактора: меню можно закрыть, стройка продолжается
class Agent : public cocos2d::CCNode {
public:
    static Agent* create(LevelEditorLayer* editor);
    static Agent* find(cocos2d::CCNode* editorUI);

    void ask(std::string const& prompt);
    void stop();
    void undo();
    void pickPhoto();
    void clearPhotos();
    void update(float dt) override;

    bool working() const { return m_waiting || m_world.busy(); }
    std::string const& log() const { return m_log; }
    std::string const& status() const { return m_status; }
    size_t photoCount() const { return m_photos.size(); }
    int version() const { return m_version; }

private:
    LevelEditorLayer* m_editor = nullptr;
    World m_world;
    geode::async::TaskHolder<geode::utils::web::WebResponse> m_request;
    std::vector<World::Photo> m_photos;
    std::vector<std::string> m_images;       // те же фото в JPEG base64 для модели
    std::vector<ai::Message> m_messages;
    std::string m_log, m_status;
    cocos2d::CCLabelBMFont* m_label = nullptr;
    bool m_waiting = false;
    bool m_continue = false;
    bool m_retried = false;
    int m_steps = 0;
    int m_version = 0;
    double m_viewFrom = 0, m_viewTo = 0;
    std::string m_problems;
    float m_timer = 0;

    void send();
    void receive(geode::utils::web::WebResponse const& response);
    void note(std::string const& line);
    void setStatus(std::string const& status);
    bool loadPhoto(asp::fs::Path const& path);
    std::string state();
    std::string screenshot();
};
