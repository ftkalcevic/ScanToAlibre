// SketchPerimeter.h : 5 Surface's Use sketch perimeter: a sketch's figures, in
// the sketch's own (s, t) millimetres, sampled into polylines and joined end to
// end into closed loops. The largest loop trims the fitted surface.

#pragma once

#include <array>
#include <vector>

namespace scancore
{
    using Point2 = std::array<double, 2>;

    // Points from start to end (both included) round centre, anticlockwise or
    // clockwise, no further than tolerance (mm) from the true arc between them.
    // A start and end at the same place make a whole circle.
    std::vector<Point2> SampleArc(const Point2& centre, const Point2& start, const Point2& end, bool anticlockwise,
                                  double tolerance);

    // A whole circle from (centre + radius, 0) round anticlockwise, ending
    // where it started.
    std::vector<Point2> SampleCircle(const Point2& centre, double radius, double tolerance);

    // A B-spline curve's points from its first parameter to its last, within
    // tolerance of the curve. order is the degree plus one; knots has
    // points.size() + order values; weights is empty, or one per point
    // (rational). Empty if the definition doesn't fit together.
    std::vector<Point2> SampleBSplineCurve(int order, const std::vector<double>& knots,
                                           const std::vector<Point2>& points, const std::vector<double>& weights,
                                           double tolerance);

    // A point on that curve at parameter u (clamped to the knots' range).
    Point2 BSplineCurvePoint(int order, const std::vector<double>& knots, const std::vector<Point2>& points,
                             const std::vector<double>& weights, double u);

    struct SketchLoops
    {
        std::vector<std::vector<Point2>> loops;     // closed, not repeating the first point
        size_t openPieces = 0;                      // pieces that didn't join into a loop
    };

    // Joins polylines end to end where their ends are within gap (mm), turning
    // them round as needed, into closed loops.
    SketchLoops ClosedLoops(const std::vector<std::vector<Point2>>& pieces, double gap);

    // Positive when the loop runs anticlockwise.
    double SignedArea(const std::vector<Point2>& loop);

    // The loop enclosing the most area, made anticlockwise; empty if there's none.
    std::vector<Point2> LargestLoop(const std::vector<std::vector<Point2>>& loops);
}
