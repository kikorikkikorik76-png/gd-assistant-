#include "Pixel.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <numeric>

namespace pixel {
namespace {
    struct Px { int r, g, b; bool on; };

    int dist(Px const& a, Px const& b) {
        return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
    }

    std::vector<Px> shrink(std::uint8_t const* src, int w, int h, int tw, int th) {
        std::vector<Px> out(static_cast<size_t>(tw) * th);
        for (int y = 0; y < th; y++) {
            for (int x = 0; x < tw; x++) {
                int x0 = x * w / tw, x1 = std::max(x0 + 1, (x + 1) * w / tw);
                int y0 = y * h / th, y1 = std::max(y0 + 1, (y + 1) * h / th);
                long long r = 0, g = 0, b = 0, a = 0, n = 0;
                for (int sy = y0; sy < y1; sy++) {
                    for (int sx = x0; sx < x1; sx++) {
                        auto p = src + (static_cast<size_t>(sy) * w + sx) * 4;
                        r += p[0] * p[3]; g += p[1] * p[3]; b += p[2] * p[3]; a += p[3]; n++;
                    }
                }
                auto& o = out[static_cast<size_t>(y) * tw + x];
                o.on = a / n >= 96;
                if (a > 0) o = { int(r / a), int(g / a), int(b / a), o.on };
            }
        }
        return out;
    }

    // Фон: заливка от краёв по цвету, близкому к цвету углов
    void cutBackground(std::vector<Px>& img, int w, int h) {
        std::vector<char> seen(img.size(), 0);
        std::deque<std::pair<int, Px>> queue;
        auto push = [&](int i, Px const& ref) {
            if (seen[i] || !img[i].on || dist(img[i], ref) > 70) return;
            seen[i] = 1;
            queue.push_back({ i, ref });
        };
        for (int corner : { 0, w - 1, (h - 1) * w, h * w - 1 }) {
            Px ref = img[corner];
            for (int x = 0; x < w; x++) { push(x, ref); push((h - 1) * w + x, ref); }
            for (int y = 0; y < h; y++) { push(y * w, ref); push(y * w + w - 1, ref); }
        }
        while (!queue.empty()) {
            auto [i, ref] = queue.front();
            queue.pop_front();
            int x = i % w, y = i / w;
            if (x > 0) push(i - 1, ref);
            if (x < w - 1) push(i + 1, ref);
            if (y > 0) push(i - w, ref);
            if (y < h - 1) push(i + w, ref);
        }
        for (size_t i = 0; i < img.size(); i++) if (seen[i]) img[i].on = false;
    }

    // k-means с детерминированной инициализацией
    std::vector<int> quantize(std::vector<Px> const& img, int k, std::vector<Px>& centers) {
        std::vector<int> label(img.size(), -1);
        auto first = std::find_if(img.begin(), img.end(), [](Px const& p) { return p.on; });
        if (first == img.end()) return label;
        centers = { *first };
        while (static_cast<int>(centers.size()) < k) {
            int best = 0; Px far = *first;
            for (auto const& p : img) {
                if (!p.on) continue;
                int near = 1000;
                for (auto const& c : centers) near = std::min(near, dist(p, c));
                if (near > best) { best = near; far = p; }
            }
            if (best < 24) break;
            centers.push_back(far);
        }
        for (int round = 0; round < 10; round++) {
            std::vector<long long> sum(centers.size() * 4, 0);
            for (size_t i = 0; i < img.size(); i++) {
                if (!img[i].on) continue;
                int best = 0;
                for (size_t c = 1; c < centers.size(); c++)
                    if (dist(img[i], centers[c]) < dist(img[i], centers[best])) best = static_cast<int>(c);
                label[i] = best;
                sum[best * 4] += img[i].r; sum[best * 4 + 1] += img[i].g;
                sum[best * 4 + 2] += img[i].b; sum[best * 4 + 3]++;
            }
            for (size_t c = 0; c < centers.size(); c++) {
                auto n = sum[c * 4 + 3];
                if (n) centers[c] = { int(sum[c * 4] / n), int(sum[c * 4 + 1] / n), int(sum[c * 4 + 2] / n), true };
            }
        }
        return label;
    }

    // Жадные прямоугольники со слоями: нижний слой может заходить под верхние
    std::vector<Rect> cover(std::vector<int> const& label, int w, int h, int colors) {
        std::vector<long long> area(colors, 0);
        for (int l : label) if (l >= 0) area[l]++;
        std::vector<int> order(colors);
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return area[a] > area[b]; });
        std::vector<int> rank(colors);
        for (int i = 0; i < colors; i++) rank[order[i]] = i;

        std::vector<Rect> rects;
        std::vector<char> done(label.size(), 0);
        for (int layer = 0; layer < colors; layer++) {
            int color = order[layer];
            auto allowed = [&](int x, int y) {
                int l = label[static_cast<size_t>(y) * w + x];
                return l >= 0 && rank[l] >= layer;
            };
            auto needed = [&](int x, int y) {
                size_t i = static_cast<size_t>(y) * w + x;
                return label[i] == color && !done[i];
            };
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    if (!needed(x, y)) continue;
                    // пробуем начать с ширины и с высоты, берём лучший вариант
                    Rect best{ x, y, 1, 1, color };
                    int bestScore = 0;
                    auto consider = [&](int rw, int rh) {
                        int score = 0;
                        for (int j = y; j < y + rh; j++)
                            for (int i = x; i < x + rw; i++) score += needed(i, j);
                        if (score > bestScore) { bestScore = score; best = { x, y, rw, rh, color }; }
                    };
                    int limit = w - x;
                    for (int rh = 1; y + rh <= h; rh++) {
                        int run = 0;
                        while (run < limit && allowed(x + run, y + rh - 1)) run++;
                        limit = run;
                        if (!limit) break;
                        consider(limit, rh);
                    }
                    for (int j = best.y; j < best.y + best.h; j++)
                        for (int i = best.x; i < best.x + best.w; i++)
                            if (needed(i, j)) done[static_cast<size_t>(j) * w + i] = 1;
                    rects.push_back(best);
                }
            }
        }
        return rects;
    }
}

Result convert(std::uint8_t const* rgba, int w, int h, Options o) {
    Result out;
    if (!rgba || w <= 0 || h <= 0) return out;
    int width = std::clamp(o.width, 4, 160);
    int colors = std::clamp(o.colors, 1, 32);
    for (;;) {
        int height = std::clamp(static_cast<int>(std::lround(double(width) * h / w)), 1, 200);
        auto img = shrink(rgba, w, h, width, height);
        if (o.removeBackground) cutBackground(img, width, height);
        std::vector<Px> centers;
        auto label = quantize(img, colors, centers);
        out = {};
        out.width = width;
        out.height = height;
        for (auto const& c : centers) out.palette.push_back({ std::uint8_t(c.r), std::uint8_t(c.g), std::uint8_t(c.b) });
        out.rects = cover(label, width, height, static_cast<int>(centers.size()));
        // не влезли в лимит объектов: уменьшаем детализацию
        if (static_cast<int>(out.rects.size()) <= std::max(o.maxObjects, 20) || width <= 8) break;
        width = width * 4 / 5;
    }
    return out;
}
}
