#include "Popup.hpp"
#include <Geode/modify/EditorUI.hpp>

using namespace geode::prelude;

class $modify(AssistantEditorUI, EditorUI) {
    struct Fields {
        CCMenu* m_menu = nullptr;
    };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;

        auto agent = Agent::create(editor);
        this->addChild(agent, 100);

        // кнопка в стиле GD: зелёный квадрат игры + значок
        auto base = CCScale9Sprite::create("GJ_button_01.png");
        base->setContentSize({ 40, 40 });
        auto icon = CCSprite::create("icon.png"_spr);
        icon->setScale(32.f / std::max(1.f, icon->getContentSize().width));
        icon->setPosition({ 20, 20 });
        base->addChild(icon);

        auto button = CCMenuItemSpriteExtra::create(base, this, menu_selector(AssistantEditorUI::onAssistant));
        button->setID("open"_spr);
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::createWithItem(button);
        menu->setID("menu"_spr);
        menu->setPosition({ 30, win.height - 80 });
        this->addChild(menu, 100);
        m_fields->m_menu = menu;
        return true;
    }

    void showUI(bool show) {
        EditorUI::showUI(show);
        if (m_fields->m_menu) m_fields->m_menu->setVisible(show);
    }

    void onAssistant(CCObject*) {
        if (auto agent = Agent::find(this)) AssistantPopup::create(agent, ai::key().empty())->show();
    }
};
