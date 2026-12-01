// SketchPerimeterTests.cpp : 5 Surface's Use sketch perimeter: sampling a
// sketch's figures and joining them into loops.

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "SketchPerimeter.h"

using namespace scancore;

namespace
{
    const double kPi = 3.14159265358979323846;

    double Distance(const Point2& a, const Point2& b)
    {
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    }

    std::vector<Point2> Reversed(std::vector<Point2> piece)
    {
        std::reverse(piece.begin(), piece.end());
        return piece;
    }
}

TEST_CASE("an arc is sampled within the tolerance, either way round")
{
    const Point2 centre{ 10, -5 };
    const double r = 20.0, tolerance = 0.01;
    const Point2 start{ centre[0] + r, centre[1] };
    const Point2 end{ centre[0], centre[1] + r };
    for (bool anticlockwise : { true, false })
    {
        const std::vector<Point2> points = SampleArc(centre, start, end, anticlockwise, tolerance);
        REQUIRE(points.size() >= 3);
        CHECK(Distance(points.front(), start) < 1e-12);
        CHECK(Distance(points.back(), end) < 1e-12);
        double swept = 0.0;
        for (size_t i = 0; i < points.size(); ++i)
        {
            CHECK(std::fabs(Distance(points[i], centre) - r) < 1e-9);
            if (i == 0)
                continue;
            // The chord's middle is within the tolerance of the circle.
            const Point2 mid{ 0.5 * (points[i - 1][0] + points[i][0]), 0.5 * (points[i - 1][1] + points[i][1]) };
            CHECK(r - Distance(mid, centre) <= tolerance + 1e-12);
            const double a0 = std::atan2(points[i - 1][1] - centre[1], points[i - 1][0] - centre[0]);
            double step = std::atan2(points[i][1] - centre[1], points[i][0] - centre[0]) - a0;
            step = std::remainder(step, 2 * kPi);
            swept += step;
        }
        CHECK(std::fabs(swept - (anticlockwise ? kPi / 2 : -3 * kPi / 2)) < 1e-9);
    }

    const std::vector<Point2> circle = SampleCircle({ 0, 0 }, 5.0, 0.001);
    CHECK(Distance(circle.front(), circle.back()) < 1e-12);
    CHECK(SignedArea(circle) > 0.0);
    CHECK(std::fabs(SignedArea(circle) - kPi * 25.0) < 0.03);      // about 2/3 of the tolerance times the perimeter
}

TEST_CASE("a B-spline curve gives its known points, plain and rational")
{
    // A cubic Bezier: (0,0), (1,2), (3,2), (4,0); at 0.5 it's (2, 1.5).
    const std::vector<double> knots{ 0, 0, 0, 0, 1, 1, 1, 1 };
    const std::vector<Point2> points{ { 0, 0 }, { 1, 2 }, { 3, 2 }, { 4, 0 } };
    const Point2 middle = BSplineCurvePoint(4, knots, points, {}, 0.5);
    CHECK(middle[0] == doctest::Approx(2.0));
    CHECK(middle[1] == doctest::Approx(1.5));
    const std::vector<Point2> sampled = SampleBSplineCurve(4, knots, points, {}, 0.001);
    REQUIRE(sampled.size() > 4);
    CHECK(Distance(sampled.front(), points.front()) < 1e-12);
    CHECK(Distance(sampled.back(), points.back()) < 1e-12);
    // Every sample is on the curve: y = 6 u (1 - u) where x = ... checked against a fine search.
    for (const Point2& p : sampled)
    {
        double nearest = 1e300;
        for (int k = 0; k <= 20000; ++k)
            nearest = std::min(nearest, Distance(p, BSplineCurvePoint(4, knots, points, {}, k / 20000.0)));
        CHECK(nearest < 1e-3);
    }

    // A rational quadratic quarter circle of radius 10: weights 1, root 2 / 2, 1.
    const std::vector<double> qKnots{ 0, 0, 0, 1, 1, 1 };
    const std::vector<Point2> qPoints{ { 10, 0 }, { 10, 10 }, { 0, 10 } };
    const std::vector<double> weights{ 1.0, std::sqrt(0.5), 1.0 };
    const std::vector<Point2> arc = SampleBSplineCurve(3, qKnots, qPoints, weights, 0.001);
    REQUIRE(arc.size() > 4);
    for (const Point2& p : arc)
        CHECK(std::hypot(p[0], p[1]) == doctest::Approx(10.0).epsilon(1e-9));

    // A definition that doesn't fit together.
    CHECK(SampleBSplineCurve(4, { 0, 0, 1, 1 }, points, {}, 0.01).empty());
}

TEST_CASE("shuffled and reversed pieces join into a closed loop, and an open sketch makes none")
{
    // A 40 x 20 rectangle with a round end, its pieces out of order, some turned round.
    const std::vector<Point2> bottom{ { 0, 0 }, { 40, 0 } };
    const std::vector<Point2> end = SampleArc({ 40, 10 }, { 40, 0 }, { 40, 20 }, true, 0.01);
    const std::vector<Point2> top{ { 40, 20 }, { 0, 20 } };
    const std::vector<Point2> left{ { 0, 20 }, { 0, 0.004 } };      // 0.004 short of meeting the bottom
    const SketchLoops joined = ClosedLoops({ top, Reversed(bottom), left, Reversed(end) }, 0.01);
    REQUIRE(joined.loops.size() == 1);
    CHECK(joined.openPieces == 0);
    const std::vector<Point2> loop = LargestLoop(joined.loops);
    CHECK(SignedArea(loop) == doctest::Approx(800.0 + kPi * 100.0 / 2.0).epsilon(1e-3));

    // Without the left side it's open.
    const SketchLoops open = ClosedLoops({ top, bottom, end }, 0.01);
    CHECK(open.loops.empty());
    CHECK(open.openPieces == 3);
    CHECK(LargestLoop(open.loops).empty());
}

TEST_CASE("the largest of several loops is chosen, made anticlockwise")
{
    std::vector<Point2> small{ { 0, 0 }, { 0, 5 }, { 5, 5 }, { 5, 0 }, { 0, 0 } };           // clockwise, closed
    std::vector<Point2> large = SampleCircle({ 50, 50 }, 10.0, 0.01);
    std::reverse(large.begin(), large.end());                                                  // clockwise
    const SketchLoops joined = ClosedLoops({ small, large }, 0.01);
    REQUIRE(joined.loops.size() == 2);
    const std::vector<Point2> loop = LargestLoop(joined.loops);
    CHECK(SignedArea(loop) > 300.0);
    CHECK(std::fabs(Distance(loop[0], { 50, 50 }) - 10.0) < 1e-9);
}
