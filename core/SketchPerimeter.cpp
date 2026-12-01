// SketchPerimeter.cpp : sampling a sketch's figures and joining them into loops.

#include "SketchPerimeter.h"

#include <algorithm>
#include <cmath>

namespace scancore
{
    namespace
    {
        const double kTwoPi = 6.28318530717958647692;

        double Distance(const Point2& a, const Point2& b)
        {
            return std::hypot(a[0] - b[0], a[1] - b[1]);
        }

        // How far p is from the chord a to b.
        double FromChord(const Point2& a, const Point2& b, const Point2& p)
        {
            const double dx = b[0] - a[0], dy = b[1] - a[1];
            const double length = std::hypot(dx, dy);
            if (length < 1e-12)
                return Distance(a, p);
            return std::fabs((p[0] - a[0]) * dy - (p[1] - a[1]) * dx) / length;
        }

        // The largest angle a chord may span on a circle of this radius.
        double StepAngle(double radius, double tolerance)
        {
            if (!(radius > 0.0) || tolerance >= radius)
                return kTwoPi / 4.0;
            return std::max(2.0 * std::acos(1.0 - tolerance / radius), kTwoPi / 4096.0);
        }
    }

    std::vector<Point2> SampleArc(const Point2& centre, const Point2& start, const Point2& end, bool anticlockwise,
                                  double tolerance)
    {
        const double radius = Distance(centre, start);
        const double a0 = std::atan2(start[1] - centre[1], start[0] - centre[0]);
        const double a1 = std::atan2(end[1] - centre[1], end[0] - centre[0]);
        double sweep = 0.0;
        if (Distance(start, end) <= 1e-9 * std::max(1.0, radius))
        {
            sweep = kTwoPi;
        }
        else
        {
            sweep = anticlockwise ? a1 - a0 : a0 - a1;
            while (sweep <= 0.0)
                sweep += kTwoPi;
            while (sweep > kTwoPi)
                sweep -= kTwoPi;
        }
        const int count = std::max(2, static_cast<int>(std::ceil(sweep / StepAngle(radius, tolerance))));
        std::vector<Point2> points;
        points.reserve(count + 1);
        for (int k = 0; k <= count; ++k)
        {
            if (k == count)
            {
                points.push_back(end);
                break;
            }
            const double a = a0 + (anticlockwise ? 1.0 : -1.0) * sweep * k / count;
            points.push_back({ centre[0] + radius * std::cos(a), centre[1] + radius * std::sin(a) });
        }
        return points;
    }

    std::vector<Point2> SampleCircle(const Point2& centre, double radius, double tolerance)
    {
        const Point2 start{ centre[0] + radius, centre[1] };
        return SampleArc(centre, start, start, true, tolerance);
    }

    Point2 BSplineCurvePoint(int order, const std::vector<double>& knots, const std::vector<Point2>& points,
                             const std::vector<double>& weights, double u)
    {
        const int p = order - 1;
        const int n = static_cast<int>(points.size());
        u = std::clamp(u, knots[p], knots[n]);
        int span = p;
        while (span < n - 1 && u >= knots[span + 1])
            ++span;

        // de Boor in homogeneous coordinates.
        const bool rational = !weights.empty();
        std::vector<std::array<double, 3>> d(order);
        for (int j = 0; j <= p; ++j)
        {
            const int i = span - p + j;
            const double w = rational ? weights[i] : 1.0;
            d[j] = { points[i][0] * w, points[i][1] * w, w };
        }
        for (int r = 1; r <= p; ++r)
            for (int j = p; j >= r; --j)
            {
                const int i = span - p + j;
                const double denominator = knots[i + order - r] - knots[i];
                const double alpha = (denominator > 0.0) ? (u - knots[i]) / denominator : 0.0;
                for (int c = 0; c < 3; ++c)
                    d[j][c] = (1.0 - alpha) * d[j - 1][c] + alpha * d[j][c];
            }
        const double w = (d[p][2] != 0.0) ? d[p][2] : 1.0;
        return { d[p][0] / w, d[p][1] / w };
    }

    std::vector<Point2> SampleBSplineCurve(int order, const std::vector<double>& knots,
                                           const std::vector<Point2>& points, const std::vector<double>& weights,
                                           double tolerance)
    {
        const int n = static_cast<int>(points.size());
        if (order < 2 || n < order || knots.size() != points.size() + order ||
            (!weights.empty() && weights.size() != points.size()))
            return {};
        for (size_t k = 1; k < knots.size(); ++k)
            if (!(knots[k] >= knots[k - 1]))
                return {};
        for (double w : weights)
            if (!(w > 0.0))
                return {};
        const int p = order - 1;
        if (!(knots[n] > knots[p]))
            return {};

        auto at = [&](double u) { return BSplineCurvePoint(order, knots, points, weights, u); };
        std::vector<Point2> sampled{ at(knots[p]) };
        // Splits [a, b] until each piece's middle is within tolerance of its chord.
        auto refine = [&](auto& self, double a, double b, const Point2& pa, const Point2& pb, int depth) -> void {
            const double m = 0.5 * (a + b);
            const Point2 pm = at(m);
            if (depth < 16 && FromChord(pa, pb, pm) > tolerance)
            {
                self(self, a, m, pa, pm, depth + 1);
                self(self, m, b, pm, pb, depth + 1);
                return;
            }
            sampled.push_back(pb);
        };
        for (int i = p; i < n; ++i)
        {
            if (!(knots[i + 1] > knots[i]))
                continue;
            // Four pieces a span first, so an S bend whose middle is on the chord isn't missed.
            const int pieces = 4;
            for (int k = 0; k < pieces; ++k)
            {
                const double a = knots[i] + (knots[i + 1] - knots[i]) * k / pieces;
                const double b = knots[i] + (knots[i + 1] - knots[i]) * (k + 1) / pieces;
                refine(refine, a, b, sampled.back(), at(b), 0);
            }
        }
        return sampled;
    }

    SketchLoops ClosedLoops(const std::vector<std::vector<Point2>>& pieces, double gap)
    {
        SketchLoops result;
        std::vector<const std::vector<Point2>*> open;
        for (const auto& piece : pieces)
        {
            if (piece.size() < 2)
                continue;
            if (piece.size() >= 3 && Distance(piece.front(), piece.back()) <= gap)
            {
                std::vector<Point2> loop(piece.begin(), piece.end() - 1);
                result.loops.push_back(std::move(loop));
            }
            else
            {
                open.push_back(&piece);
            }
        }

        std::vector<bool> used(open.size(), false);
        for (size_t first = 0; first < open.size(); ++first)
        {
            if (used[first])
                continue;
            used[first] = true;
            std::vector<size_t> chain{ first };
            std::vector<Point2> path(open[first]->begin(), open[first]->end());
            bool closed = false;
            while (true)
            {
                if (path.size() >= 3 && Distance(path.front(), path.back()) <= gap)
                {
                    closed = true;
                    break;
                }
                // The nearest unused piece end within the gap.
                size_t best = open.size();
                bool reversed = false;
                double nearest = std::nextafter(gap, 1e300);
                for (size_t k = 0; k < open.size(); ++k)
                {
                    if (used[k])
                        continue;
                    const double toStart = Distance(path.back(), open[k]->front());
                    const double toEnd = Distance(path.back(), open[k]->back());
                    if (toStart < nearest)
                    {
                        nearest = toStart;
                        best = k;
                        reversed = false;
                    }
                    if (toEnd < nearest)
                    {
                        nearest = toEnd;
                        best = k;
                        reversed = true;
                    }
                }
                if (best == open.size())
                    break;
                used[best] = true;
                chain.push_back(best);
                if (reversed)
                    path.insert(path.end(), open[best]->rbegin() + 1, open[best]->rend());
                else
                    path.insert(path.end(), open[best]->begin() + 1, open[best]->end());
            }
            if (closed)
            {
                path.pop_back();
                result.loops.push_back(std::move(path));
            }
            else
            {
                result.openPieces += chain.size();
            }
        }
        return result;
    }

    double SignedArea(const std::vector<Point2>& loop)
    {
        double sum = 0.0;
        for (size_t i = 0; i < loop.size(); ++i)
        {
            const Point2& a = loop[i];
            const Point2& b = loop[(i + 1) % loop.size()];
            sum += a[0] * b[1] - b[0] * a[1];
        }
        return 0.5 * sum;
    }

    std::vector<Point2> LargestLoop(const std::vector<std::vector<Point2>>& loops)
    {
        const std::vector<Point2>* best = nullptr;
        double largest = 0.0;
        for (const auto& loop : loops)
        {
            const double area = std::fabs(SignedArea(loop));
            if (loop.size() >= 3 && area > largest)
            {
                largest = area;
                best = &loop;
            }
        }
        if (best == nullptr)
            return {};
        std::vector<Point2> loop = *best;
        if (SignedArea(loop) < 0.0)
            std::reverse(loop.begin(), loop.end());
        return loop;
    }
}
