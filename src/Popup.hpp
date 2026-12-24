#pragma once
#include "Agent.hpp"
#include <Geode/ui/MDTextArea.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>

class AssistantPopup : public geode::Popup {
public:
    static AssistantPopup* create(Agent* agent, bool setup);

protected:
    bool init(Agent* agent, bool setup);
    void update(float dt) override;
    void onClose(cocos2d::CCObject* sender) override;

private:
    geode::Ref<Agent> m_agent;
    cocos2d::CCNode* m_page = nullptr;
    geode::TextInput* m_key = nullptr;
    geode::TextInput* m_model = nullptr;
    geode::TextInput* m_prompt = nullptr;
    geode::MDTextArea* m_log = nullptr;
    cocos2d::CCLabelBMFont* m_info = nullptr;
    int m_shown = -1;

    void setupPage();
    void chatPage();
    CCMenuItemSpriteExtra* button(cocos2d::CCMenu* menu, char const* caption, cocos2d::CCPoint pos, int width,
                                  geode::Function<void()> callback, char const* bg = "GJ_button_01.png");
    cocos2d::CCLabelBMFont* label(std::string const& text, cocos2d::CCPoint pos, float scale);
};
