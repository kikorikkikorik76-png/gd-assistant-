#include "Popup.hpp"
#include <Geode/binding/ButtonSprite.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/utils/general.hpp>

using namespace geode::prelude;

namespace {
    constexpr char const* FONT = "geode.loader/mdFont.fnt";
    constexpr char const* BOLD = "geode.loader/mdFontB.fnt";
    // черновик промта переживает закрытие меню
    std::string draft;

    std::string trim(std::string s) {
        auto from = s.find_first_not_of(" \t\r\n");
        if (from == std::string::npos) return "";
        return s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
    }
}

AssistantPopup* AssistantPopup::create(Agent* agent, bool setup) {
    auto popup = new AssistantPopup();
    if (popup->init(agent, setup)) {
        popup->autorelease();
        return popup;
    }
    delete popup;
    return nullptr;
}

bool AssistantPopup::init(Agent* agent, bool setup) {
    if (!Popup::init(420.f, 280.f)) return false;
    m_agent = agent;
    this->setTitle("GD Assistant");
    if (setup) setupPage();
    else chatPage();
    this->scheduleUpdate();
    return true;
}

CCMenuItemSpriteExtra* AssistantPopup::button(CCMenu* menu, char const* caption, CCPoint pos, int width,
                                              Function<void()> callback, char const* bg) {
    auto sprite = ButtonSprite::create(caption, width, true, BOLD, bg, 28.f, .55f);
    auto item = CCMenuItemExt::createSpriteExtra(sprite, [callback = std::move(callback)](CCMenuItemSpriteExtra*) mutable {
        callback();
    });
    item->setPosition(pos);
    menu->addChild(item);
    return item;
}

CCLabelBMFont* AssistantPopup::label(std::string const& text, CCPoint pos, float scale) {
    auto node = CCLabelBMFont::create(text.c_str(), FONT);
    node->setScale(scale);
    node->limitLabelWidth(390.f, scale, .1f);
    node->setPosition(pos);
    m_page->addChild(node);
    return node;
}

void AssistantPopup::setupPage() {
    if (m_page) m_page->removeFromParent();
    m_key = m_model = m_prompt = nullptr;
    m_log = nullptr;
    m_info = nullptr;
    m_page = CCNode::create();
    m_mainLayer->addChild(m_page);
    auto menu = CCMenu::create();
    menu->setPosition({ 0, 0 });
    m_page->addChild(menu);

    label("Вставь API ключ своей нейросети", { 210, 236 }, .55f);
    label(ai::current().name, { 210, 208 }, .8f);
    // смена провайдера перерисовывает страницу на следующем кадре
    auto change = [this](int by) {
        ai::select(ai::selected() + by);
        queueInMainThread([self = Ref<AssistantPopup>(this)] { self->setupPage(); });
    };
    button(menu, "<", { 110, 208 }, 30, [change] { change(-1); });
    button(menu, ">", { 310, 208 }, 30, [change] { change(1); });

    label("API ключ", { 210, 176 }, .4f);
    m_key = TextInput::create(300.f, "sk-...", FONT);
    m_key->setMaxCharCount(400);
    m_key->setPasswordMode(true);
    m_key->setString(ai::key());
    m_key->setPosition({ 175, 154 });
    m_page->addChild(m_key);
    button(menu, "Вставить", { 368, 154 }, 60, [this] {
        m_key->setString(trim(utils::clipboard::read()));
    });

    label("Модель (можно поменять)", { 210, 122 }, .4f);
    m_model = TextInput::create(300.f, ai::current().model, FONT);
    m_model->setMaxCharCount(120);
    m_model->setString(ai::model());
    m_model->setPosition({ 210, 100 });
    m_page->addChild(m_model);

    if (!ai::current().vision) label("DeepSeek не видит фото, но перенести его в объекты мод всё равно сможет", { 210, 72 }, .4f);

    button(menu, "Сохранить", { 210, 36 }, 100, [this] {
        auto key = trim(m_key->getString());
        if (key.empty()) {
            m_key->setPlaceholder("Сначала вставь ключ!");
            return;
        }
        ai::save(key, trim(m_model->getString()));
        queueInMainThread([self = Ref<AssistantPopup>(this)] { self->chatPage(); });
    });
}

void AssistantPopup::chatPage() {
    if (m_page) m_page->removeFromParent();
    m_key = m_model = nullptr;
    m_page = CCNode::create();
    m_mainLayer->addChild(m_page);
    auto menu = CCMenu::create();
    menu->setPosition({ 0, 0 });
    m_page->addChild(menu);

    m_log = MDTextArea::create(" ", CCSize{ 390.f, 125.f });
    m_log->setPosition({ 210, 180 });
    m_log->setAnchorPoint({ .5f, .5f });
    m_page->addChild(m_log);

    m_info = label(" ", { 210, 108 }, .4f);

    m_prompt = TextInput::create(300.f, "Что построить?", FONT);
    m_prompt->setMaxCharCount(1500);
    m_prompt->setString(draft);
    m_prompt->setCallback([](std::string const& value) { draft = value; });
    m_prompt->setPosition({ 165, 84 });
    m_page->addChild(m_prompt);

    button(menu, "Отправить", { 368, 84 }, 68, [this] {
        auto prompt = trim(m_prompt->getString());
        if (prompt.empty() || m_agent->working()) return;
        m_agent->ask(prompt);
        draft.clear();
        // закрываемся, чтобы было видно стройку
        this->onClose(nullptr);
    });
    button(menu, "Фото +", { 55, 36 }, 62, [this] { m_agent->pickPhoto(); }, "GJ_button_02.png");
    button(menu, "Убрать фото", { 140, 36 }, 72, [this] { m_agent->clearPhotos(); }, "GJ_button_04.png");
    button(menu, "Отменить", { 224, 36 }, 62, [this] { m_agent->undo(); }, "GJ_button_05.png");
    button(menu, "Стоп", { 298, 36 }, 44, [this] { m_agent->stop(); }, "GJ_button_06.png");
    button(menu, "Ключ", { 370, 36 }, 52, [this] {
        queueInMainThread([self = Ref<AssistantPopup>(this)] { self->setupPage(); });
    }, "GJ_button_04.png");

    m_shown = -1;
}

void AssistantPopup::update(float) {
    if (!m_log || !m_info || m_key || m_shown == m_agent->version()) return;
    m_shown = m_agent->version();
    auto log = m_agent->log();
    if (log.empty()) {
        log = "Напиши, что сделать. Например:\n\n"
              "Построй возле выделенных шипов то, что на фото, и убери фон\n\n"
              "Задекорируй весь уровень в неоновом стиле";
    }
    m_log->setString(log.c_str());
    auto info = fmt::format("{} | фото: {} {}", ai::current().name, m_agent->photoCount(), m_agent->status());
    m_info->setString(info.c_str());
}

void AssistantPopup::onClose(CCObject* sender) {
    this->unscheduleUpdate();
    Popup::onClose(sender);
}
