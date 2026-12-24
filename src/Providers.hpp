#pragma once
#include <Geode/Geode.hpp>
#include <Geode/utils/web.hpp>
#include <string>
#include <vector>

namespace ai {
    struct Provider {
        char const* id;
        char const* name;
        char const* url;
        char const* model;
        bool vision;
    };
    struct Message {
        bool fromUser;
        std::string text;
        std::vector<std::string> images; // base64 JPEG
    };

    std::vector<Provider> const& providers();
    Provider const& current();
    void select(int index);
    int selected();
    std::string key();
    std::string model();
    void save(std::string const& key, std::string const& model);

    geode::utils::web::WebFuture send(std::string const& system, std::vector<Message> const& messages);
    // Текст ответа модели или описание ошибки
    geode::Result<std::string> read(geode::utils::web::WebResponse const& response);
}
