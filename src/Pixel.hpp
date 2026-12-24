#pragma once
#include <cstdint>
#include <vector>

// Фото -> малое число прямоугольников. Без зависимостей от игры.
namespace pixel {
    struct Color { std::uint8_t r, g, b; };
    struct Rect { int x, y, w, h, color; };  // y вниз, в клетках картинки
    struct Result {
        int width = 0, height = 0;
        std::vector<Color> palette;
        std::vector<Rect> rects;             // порядок = порядок слоёв снизу вверх
    };
    struct Options {
        int width = 48;          // клеток по горизонтали
        int colors = 12;
        bool removeBackground = false;
        int maxObjects = 1500;
    };
    Result convert(std::uint8_t const* rgba, int w, int h, Options options);
}
