#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// Заливка многоугольника прямоугольниками и прямоугольными треугольниками
namespace poly {
    struct Point { double x, y; };
    struct Piece {
        bool triangle;
        double x, y, w, h;        // x,y левый нижний угол
        bool flipX, flipY;        // базовый треугольник: прямой угол снизу справа
    };

    inline void slab(std::vector<Piece>& out, double y0, double y1,
                     double l0, double l1, double r0, double r1, int depth) {
        constexpr double E = 0.02;
        double inL = std::max(l0, l1), inR = std::min(r0, r1);
        if (inR < inL - E && depth < 4) {
            double ym = (y0 + y1) / 2, lm = (l0 + l1) / 2, rm = (r0 + r1) / 2;
            slab(out, y0, ym, l0, lm, r0, rm, depth + 1);
            slab(out, ym, y1, lm, l1, rm, r1, depth + 1);
            return;
        }
        if (inR < inL - E) {
            double a = (l0 + l1) / 2, b = (r0 + r1) / 2;
            if (b - a > E) out.push_back({ false, a, y0, b - a, y1 - y0, false, false });
            return;
        }
        if (inR - inL > E) out.push_back({ false, inL, y0, inR - inL, y1 - y0, false, false });
        if (std::abs(l1 - l0) > E)
            out.push_back({ true, std::min(l0, l1), y0, std::abs(l1 - l0), y1 - y0, false, l1 < l0 });
        if (std::abs(r1 - r0) > E)
            out.push_back({ true, std::min(r0, r1), y0, std::abs(r1 - r0), y1 - y0, true, r1 > r0 });
    }

    inline std::vector<Piece> fill(std::vector<Point> const& p) {
        std::vector<Piece> out;
        if (p.size() < 3 || p.size() > 64) return out;
        std::vector<double> ys;
        for (auto const& v : p) ys.push_back(v.y);
        std::sort(ys.begin(), ys.end());
        ys.erase(std::unique(ys.begin(), ys.end(), [](double a, double b) { return b - a < 1e-3; }), ys.end());
        for (size_t s = 0; s + 1 < ys.size(); s++) {
            double y0 = ys[s], y1 = ys[s + 1], mid = (y0 + y1) / 2;
            struct Edge { double mid, x0, x1; };
            std::vector<Edge> edges;
            for (size_t i = 0; i < p.size(); i++) {
                auto a = p[i], b = p[(i + 1) % p.size()];
                if (std::min(a.y, b.y) > mid || std::max(a.y, b.y) <= mid) continue;
                auto at = [&](double y) { return a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y); };
                edges.push_back({ at(mid), at(y0), at(y1) });
            }
            std::sort(edges.begin(), edges.end(), [](Edge const& a, Edge const& b) { return a.mid < b.mid; });
            for (size_t i = 0; i + 1 < edges.size(); i += 2)
                slab(out, y0, y1, edges[i].x0, edges[i].x1, edges[i + 1].x0, edges[i + 1].x1, 0);
        }
        return out;
    }
}
