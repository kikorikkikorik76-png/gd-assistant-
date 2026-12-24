#include "Providers.hpp"
#include <algorithm>

using namespace geode::prelude;

namespace ai {
    std::vector<Provider> const& providers() {
        static std::vector<Provider> const list = {
            { "openai", "OpenAI", "https://api.openai.com/v1/chat/completions", "gpt-5.4-mini", true },
            { "gemini", "Gemini", "https://generativelanguage.googleapis.com/v1beta/models/", "gemini-flash-latest", true },
            { "deepseek", "DeepSeek", "https://api.deepseek.com/chat/completions", "deepseek-flash", false },
            { "claude", "Claude", "https://api.anthropic.com/v1/messages", "claude-sonnet-5-6", true },
            { "openrouter", "OpenRouter", "https://openrouter.ai/api/v1/chat/completions", "openrouter/auto", true },
        };
        return list;
    }

    int selected() {
        int i = static_cast<int>(Mod::get()->getSavedValue<int64_t>("provider", 0));
        return std::clamp(i, 0, static_cast<int>(providers().size()) - 1);
    }
    Provider const& current() { return providers()[selected()]; }
    void select(int index) {
        int n = static_cast<int>(providers().size());
        Mod::get()->setSavedValue<int64_t>("provider", (index % n + n) % n);
    }
    std::string key() {
        return Mod::get()->getSavedValue<std::string>(std::string("key-") + current().id, "");
    }
    std::string model() {
        auto m = Mod::get()->getSavedValue<std::string>(std::string("model-") + current().id, "");
        return m.empty() ? current().model : m;
    }
    void save(std::string const& key, std::string const& model) {
        Mod::get()->setSavedValue<std::string>(std::string("key-") + current().id, key);
        Mod::get()->setSavedValue<std::string>(std::string("model-") + current().id, model);
    }

    namespace {
        matjson::Value object(std::initializer_list<std::pair<std::string, matjson::Value>> pairs) {
            auto v = matjson::Value::object();
            for (auto const& [k, value] : pairs) v.set(k, value);
            return v;
        }
    }

    web::WebFuture send(std::string const& system, std::vector<Message> const& messages) {
        auto const& p = current();
        std::string id = p.id;
        std::string url = p.url;
        auto body = matjson::Value::object();
        web::WebRequest req;
        req.timeout(asp::Duration::fromSecs(300));

        auto list = matjson::Value::array();
        if (id == "gemini") {
            for (auto const& m : messages) {
                auto parts = matjson::Value::array();
                parts.push(object({ { "text", m.text } }));
                for (auto const& img : m.images)
                    parts.push(object({ { "inline_data", object({ { "mime_type", "image/jpeg" }, { "data", img } }) } }));
                list.push(object({ { "role", m.fromUser ? "user" : "model" }, { "parts", parts } }));
            }
            auto sys = matjson::Value::array();
            sys.push(object({ { "text", system } }));
            body.set("systemInstruction", object({ { "parts", sys } }));
            body.set("contents", list);
            body.set("generationConfig", object({ { "responseMimeType", "application/json" } }));
            url += model() + ":generateContent";
            req.header("x-goog-api-key", key());
        }
        else {
            bool claude = id == "claude";
            if (!claude) list.push(object({ { "role", "system" }, { "content", system } }));
            for (auto const& m : messages) {
                matjson::Value content = m.text;
                if (!m.images.empty() && p.vision) {
                    content = matjson::Value::array();
                    content.push(object({ { "type", "text" }, { "text", m.text } }));
                    for (auto const& img : m.images) {
                        if (claude) content.push(object({ { "type", "image" }, { "source", object({
                            { "type", "base64" }, { "media_type", "image/jpeg" }, { "data", img } }) } }));
                        else content.push(object({ { "type", "image_url" }, { "image_url", object({
                            { "url", "data:image/jpeg;base64," + img } }) } }));
                    }
                }
                list.push(object({ { "role", m.fromUser ? "user" : "assistant" }, { "content", content } }));
            }
            body.set("model", model());
            body.set("messages", list);
            if (claude) {
                body.set("system", system);
                body.set("max_tokens", 16000);
                req.header("x-api-key", key());
                req.header("anthropic-version", "2023-06-01");
            }
            else {
                req.header("Authorization", "Bearer " + key());
                if (id != "openrouter") body.set("response_format", object({ { "type", "json_object" } }));
            }
        }
        req.header("Content-Type", "application/json");
        req.bodyJSON(body);
        return req.post(url);
    }

    Result<std::string> read(web::WebResponse const& res) {
        auto parsed = res.json();
        if (!res.ok()) {
            std::string why;
            if (parsed) {
                auto json = parsed.unwrap();
                if (json.contains("error") && json["error"].contains("message"))
                    why = json["error"]["message"].asString().unwrapOr("");
            }
            if (why.empty()) why = std::string(res.errorMessage());
            if (why.size() > 300) why.resize(300);
            return Err(fmt::format("Ошибка {}: {}", res.code(), why));
        }
        if (!parsed) return Err("Сервер вернул не JSON");
        auto json = parsed.unwrap();
        std::string id = current().id;
        std::string text;
        if (id == "gemini") {
            if (json.contains("candidates") && json["candidates"].isArray() && json["candidates"].size() > 0) {
                auto candidate = json["candidates"][0];
                if (candidate.contains("content") && candidate["content"].contains("parts"))
                    for (auto const& part : candidate["content"]["parts"])
                        if (part.contains("text")) text += part["text"].asString().unwrapOr("");
            }
        }
        else if (id == "claude") {
            if (json.contains("content"))
                for (auto const& part : json["content"])
                    if (part.contains("text")) text += part["text"].asString().unwrapOr("");
        }
        else if (json.contains("choices") && json["choices"].isArray() && json["choices"].size() > 0) {
            auto choice = json["choices"][0];
            if (choice.contains("message") && choice["message"].contains("content"))
                text = choice["message"]["content"].asString().unwrapOr("");
        }
        if (text.empty()) return Err("Модель вернула пустой ответ");
        return Ok(text);
    }
}
