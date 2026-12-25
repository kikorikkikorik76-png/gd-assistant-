#include "Agent.hpp"
#include "Prompt.hpp"
#include <Geode/binding/EditorUI.hpp>
#include <Geode/utils/base64.hpp>
#include <cocos2d.h>
#include <Geode/utils/file.hpp>
#include <algorithm>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/stb_image.h"
#include "third_party/stb_image_write.h"

using namespace geode::prelude;

constexpr int MAX_STEPS = 8;

namespace {
    std::string toJpeg(std::uint8_t const* rgb, int w, int h) {
        std::vector<std::uint8_t> jpeg;
        stbi_write_jpg_to_func([](void* ctx, void* d, int size) {
            auto out = static_cast<std::vector<std::uint8_t>*>(ctx);
            auto p = static_cast<std::uint8_t*>(d);
            out->insert(out->end(), p, p + size);
        }, &jpeg, w, h, 3, rgb, 85);
        return base64::encode(std::span<std::uint8_t const>(jpeg), base64::Base64Variant::Normal);
    }
}

// Снимок уровня без интерфейса редактора, чтобы модель видела результат
std::string Agent::screenshot() {
    if (!ai::current().vision) return "";
    auto win = CCDirector::get()->getWinSize();
    auto target = CCRenderTexture::create(static_cast<int>(win.width), static_cast<int>(win.height));
    if (!target) return "";
    auto ui = m_editor->m_editorUI;
    bool visible = ui->isVisible();
    ui->setVisible(false);
    target->beginWithClear(0, 0, 0, 1);
    m_editor->visit();
    target->end();
    ui->setVisible(visible);

    auto image = target->newCCImage(true);
    if (!image) return "";
    int w = image->getWidth(), h = image->getHeight();
    auto data = image->getData();
    std::string out;
    if (data && w > 0 && h > 0) {
        int tw = std::min(w, 768), th = std::max(1, h * tw / w);
        std::vector<std::uint8_t> rgb(size_t(tw) * th * 3);
        for (int y = 0; y < th; y++) {
            for (int x = 0; x < tw; x++) {
                auto src = data + (size_t(y * h / th) * w + x * w / tw) * 4;
                std::copy(src, src + 3, rgb.begin() + (size_t(y) * tw + x) * 3);
            }
        }
        out = toJpeg(rgb.data(), tw, th);
    }
    image->release();
    return out;
}

Agent* Agent::create(LevelEditorLayer* editor) {
    auto node = new Agent();
    if (node->init()) {
        node->autorelease();
        node->m_editor = editor;
        node->m_world.attach(editor);
        node->setID("agent"_spr);
        auto win = CCDirector::get()->getWinSize();
        node->m_label = CCLabelBMFont::create("", "geode.loader/mdFontB.fnt");
        node->m_label->setPosition({ win.width / 2, win.height - 48 });
        node->m_label->setScale(.5f);
        node->addChild(node->m_label);
        node->scheduleUpdate();
        return node;
    }
    delete node;
    return nullptr;
}

Agent* Agent::find(CCNode* editorUI) {
    return static_cast<Agent*>(editorUI->getChildByID("agent"_spr));
}

void Agent::note(std::string const& line) {
    m_log += line + "\n\n";
    if (m_log.size() > 6000) {
        auto cut = m_log.find("\n\n", m_log.size() - 5000);
        if (cut != std::string::npos) m_log.erase(0, cut + 2);
    }
    m_version++;
}

void Agent::setStatus(std::string const& status) {
    m_status = status;
    m_label->setString(status.c_str());
    m_version++;
}

std::string Agent::state() {
    return m_world.describe(m_viewFrom, m_viewTo);
}

void Agent::ask(std::string const& prompt) {
    if (working()) return;
    auto win = CCDirector::get()->getWinSize();
    auto layer = m_editor->m_objectLayer;
    auto center = layer->convertToNodeSpace(win / 2);
    double half = win.width / 2 / std::max(layer->getScale(), .05f) / 30.0;
    m_viewFrom = center.x / 30.0 - half - 5;
    m_viewTo = center.x / 30.0 + half + 5;

    // из прошлых запросов оставляем только слова, без старых состояний уровня
    if (m_messages.size() > 8) m_messages.erase(m_messages.begin(), m_messages.end() - 8);
    for (auto& m : m_messages) {
        auto at = m.text.find("\n\n=== УРОВЕНЬ ===");
        if (at != std::string::npos) m.text.erase(at);
        m.images.clear();
    }

    std::string text = "ЗАПРОС: " + prompt;
    if (!m_photos.empty()) {
        text += "\nПрикреплённые фото (номера для действия image):";
        for (size_t i = 0; i < m_photos.size(); i++)
            text += fmt::format(" {}: {}x{};", i, m_photos[i].w, m_photos[i].h);
    }
    text += fmt::format("\nЦентр экрана: x={:.1f} y={:.1f}", center.x / 30.0, (center.y - 90) / 30.0);
    text += "\n\n=== УРОВЕНЬ ===\n" + state();
    auto images = m_images;
    if (auto shot = screenshot(); !shot.empty()) {
        text += "\nПоследняя картинка это снимок экрана редактора сейчас.";
        images.push_back(shot);
    }
    m_messages.push_back({ true, text, images });

    note("Ты: " + prompt);
    m_world.beginTurn();
    m_steps = 0;
    m_retried = false;
    send();
}

void Agent::send() {
    m_waiting = true;
    m_continue = false;
    setStatus("ИИ думает...");
    m_request.spawn(ai::send(SYSTEM_PROMPT, m_messages), [this](web::WebResponse response) {
        this->receive(response);
    });
}

void Agent::receive(web::WebResponse const& response) {
    m_waiting = false;
    auto result = ai::read(response);
    if (!result) {
        note(result.unwrapErr());
        setStatus("Ошибка ИИ, открой меню");
        return;
    }
    auto reply = result.unwrap();
    m_messages.push_back({ false, reply, {} });

    // модель могла обернуть JSON в ``` или добавить слова вокруг
    auto from = reply.find('{');
    auto to = reply.rfind('}');
    std::optional<matjson::Value> json;
    if (from != std::string::npos && to != std::string::npos && to > from) {
        if (auto parsed = matjson::parse(reply.substr(from, to - from + 1))) json = parsed.unwrap();
    }
    if (!json) {
        if (!m_retried) {
            m_retried = true;
            m_messages.push_back({ true, "Ответ не разобрался как JSON (возможно, обрезан). Верни только один корректный JSON, покороче.", {} });
            send();
            return;
        }
        note("ИИ: " + reply.substr(0, 600));
        setStatus("");
        return;
    }

    auto& j = *json;
    if (j.contains("say")) note("ИИ: " + j["say"].asString().unwrapOr(""));
    m_problems.clear();
    if (j.contains("actions") && j["actions"].isArray()) {
        for (auto const& action : j["actions"]) {
            auto problem = m_world.apply(action, m_photos);
            if (!problem.empty()) m_problems += problem + "; ";
        }
    }
    if (!m_problems.empty()) note("Не вышло: " + m_problems);
    if (j.contains("view") && j["view"].isArray() && j["view"].size() == 2) {
        m_viewFrom = j["view"][0].asDouble().unwrapOr(m_viewFrom);
        m_viewTo = j["view"][1].asDouble().unwrapOr(m_viewTo);
    }
    m_continue = j.contains("done") && !j["done"].asBool().unwrapOr(true) && ++m_steps < MAX_STEPS;
    if (!working() && !m_continue) setStatus("Готово");
}

void Agent::update(float dt) {
    // во время плейтеста уровень не трогаем
    if (m_editor->m_playbackMode != PlaybackMode::Not) return;
    m_timer += dt;
    if (m_timer < .03f) return;
    m_timer = 0;

    if (m_world.busy()) {
        m_world.step(static_cast<int>(Mod::get()->getSettingValue<int64_t>("build-speed")));
        if (m_world.busy()) setStatus(fmt::format("Строю... осталось {}", m_world.pending()));
        else if (!m_continue) setStatus("Готово");
        return;
    }
    if (m_continue && !m_waiting) {
        auto text = std::string("Действия выполнены. ");
        if (!m_problems.empty()) text += "Проблемы: " + m_problems;
        text += "Продолжай.\n\n=== УРОВЕНЬ ===\n" + state();
        // старые копии уровня не пересылаем
        for (auto& m : m_messages) {
            auto at = m.text.find("\n\n=== УРОВЕНЬ ===");
            if (at != std::string::npos) m.text.erase(at);
        }
        std::vector<std::string> images;
        if (auto shot = screenshot(); !shot.empty()) {
            // прошлые снимки убираем, оставляя фото игрока
            for (auto& m : m_messages)
                if (m.images.size() > m_images.size()) m.images.resize(m_images.size());
                else if (m.images.size() == 1 && m_images.empty()) m.images.clear();
            images.push_back(shot);
            text += "\nНа картинке снимок результата: сравни с запросом и исправь, что выглядит плохо.";
        }
        m_messages.push_back({ true, text, images });
        send();
    }
}

void Agent::stop() {
    m_request.cancel();
    m_world.clearQueue();
    if (m_waiting && !m_messages.empty() && m_messages.back().fromUser) m_messages.pop_back();
    m_waiting = false;
    m_continue = false;
    note("Остановлено");
    setStatus("");
}

void Agent::undo() {
    if (working()) stop();
    note(m_world.undo() ? "Последний запрос отменён" : "Отменять нечего");
    setStatus("");
}

void Agent::clearPhotos() {
    m_photos.clear();
    m_images.clear();
    m_version++;
}

bool Agent::loadPhoto(asp::fs::Path const& path) {
    auto data = file::readBinary(path);
    if (!data) return false;
    auto bytes = data.unwrap();
    int w = 0, h = 0, n = 0;
    if (!stbi_info_from_memory(bytes.data(), bytes.size(), &w, &h, &n) || w <= 0 || h <= 0 || double(w) * h > 40e6) return false;
    auto pixels = stbi_load_from_memory(bytes.data(), bytes.size(), &w, &h, &n, 4);
    if (!pixels) return false;

    // уменьшаем до 512 по большой стороне
    double k = std::min(1.0, 512.0 / std::max(w, h));
    World::Photo photo;
    photo.w = std::max(1, int(w * k));
    photo.h = std::max(1, int(h * k));
    photo.rgba.resize(size_t(photo.w) * photo.h * 4);
    std::vector<std::uint8_t> rgb(size_t(photo.w) * photo.h * 3);
    for (int y = 0; y < photo.h; y++) {
        for (int x = 0; x < photo.w; x++) {
            auto src = pixels + (size_t(y * h / photo.h) * w + x * w / photo.w) * 4;
            size_t i = size_t(y) * photo.w + x;
            std::copy(src, src + 4, photo.rgba.begin() + i * 4);
            for (int c = 0; c < 3; c++) rgb[i * 3 + c] = (src[c] * src[3] + 255 * (255 - src[3])) / 255;
        }
    }
    stbi_image_free(pixels);

    if (m_photos.size() >= 4) {
        m_photos.erase(m_photos.begin());
        m_images.erase(m_images.begin());
    }
    m_photos.push_back(std::move(photo));
    m_images.push_back(toJpeg(rgb.data(), m_photos.back().w, m_photos.back().h));
    return true;
}

void Agent::pickPhoto() {
    file::FilePickOptions options;
    options.filters.push_back({ "Картинки", { "*.png", "*.jpg", "*.jpeg" } });
    async::spawn(file::pick(file::PickMode::OpenFile, options), [self = Ref<Agent>(this)](file::PickResult result) {
        if (!result) {
            self->note("Не удалось открыть выбор файла: " + result.unwrapErr());
            return;
        }
        auto path = result.unwrap();
        if (!path) return;
        self->note(self->loadPhoto(*path) ? "Фото прикреплено" : "Это фото не читается (нужен PNG или JPG)");
    });
}
