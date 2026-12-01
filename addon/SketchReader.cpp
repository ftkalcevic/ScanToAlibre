// SketchReader.cpp : reads a part's sketch for 5 Surface's Use sketch perimeter.

#include "stdafx.h"
#include "ScanToAlibre.h"
#include "SketchReader.h"
#include "ScanImport.h"
#include "Log.h"

#include <cmath>
#include <limits>

using scancore::Point2;
using scancore::Point3;

namespace
{
    const double kTwoPi = 6.28318530717958647692;

    Point3 ReadPoint(IADPointPtr p)
    {
        return { p->GetX(), p->GetY(), p->GetZ() };
    }

    // Every number in a SAFEARRAY, whatever its element type (as CAMForAlibre
    // reads Alibre's arrays); the array is destroyed.
    std::vector<double> TakeNumbers(SAFEARRAY* pArray)
    {
        std::vector<double> values;
        if (pArray == nullptr)
            return values;
        VARTYPE vt = VT_EMPTY;
        SafeArrayGetVartype(pArray, &vt);
        const UINT dims = SafeArrayGetDim(pArray);
        size_t total = (dims > 0) ? 1 : 0;
        for (UINT d = 1; d <= dims; ++d)
        {
            LONG low = 0, high = -1;
            SafeArrayGetLBound(pArray, d, &low);
            SafeArrayGetUBound(pArray, d, &high);
            total *= (high >= low) ? static_cast<size_t>(high - low + 1) : 0;
        }
        void* pData = nullptr;
        if (total > 0 && SUCCEEDED(SafeArrayAccessData(pArray, &pData)))
        {
            for (size_t k = 0; k < total; ++k)
            {
                double value = std::numeric_limits<double>::quiet_NaN();
                switch (vt)
                {
                case VT_R8: value = static_cast<const double*>(pData)[k]; break;
                case VT_R4: value = static_cast<const float*>(pData)[k]; break;
                case VT_I4: value = static_cast<const LONG*>(pData)[k]; break;
                case VT_I2: value = static_cast<const SHORT*>(pData)[k]; break;
                case VT_VARIANT:
                {
                    VARIANT converted;
                    VariantInit(&converted);
                    if (SUCCEEDED(VariantChangeType(&converted, &static_cast<const VARIANT*>(pData)[k], 0, VT_R8)))
                        value = converted.dblVal;
                    VariantClear(&converted);
                    break;
                }
                default: break;
                }
                values.push_back(value);
            }
            SafeArrayUnaccessData(pArray);
        }
        SafeArrayDestroy(pArray);
        return values;
    }

    IADSketchPtr FindSketch(IADDesignSessionPtr design, const std::wstring& name)
    {
        IADSketchesPtr sketches = design->GetSketches();
        const long count = (sketches != nullptr) ? sketches->GetCount() : 0;
        for (long i = 0; i < count; ++i)
        {
            IADSketchPtr sketch = sketches->GetItem(_variant_t(i));
            if (sketch != nullptr && name == static_cast<LPCWSTR>(sketch->GetName()))
                return sketch;
        }
        return nullptr;
    }

    struct Counts
    {
        size_t lines = 0, arcs = 0, circles = 0, splines = 0;
        size_t reference = 0, points = 0, other = 0, unread = 0, splinesUnread = 0;
    };

    // A B-spline's points in sketch mm, or empty (logged) if its data doesn't read.
    std::vector<Point2> ReadSpline(IADSketchBsplinePtr spline, double unit, double tolerance, bool logFirst)
    {
        long order = 0, count = 0, knotCount = 0;
        VARIANT_BOOL rational = VARIANT_FALSE, closed = VARIANT_FALSE, periodic = VARIANT_FALSE;
        spline->GetDefinition(&order, &count, &knotCount, &rational, &closed, &periodic);
        SAFEARRAY* pPoints = nullptr;
        SAFEARRAY* pKnots = nullptr;
        SAFEARRAY* pWeights = nullptr;
        spline->GetBsplineData(&pPoints, &pKnots, &pWeights);
        const std::vector<double> values = TakeNumbers(pPoints);
        std::vector<double> knots = TakeNumbers(pKnots);
        const std::vector<double> weightValues = TakeNumbers(pWeights);
        if (logFirst)
            Log(L"[sketch] first spline: order %ld, %ld control points, %ld knots, rational %d, closed %d, periodic "
                L"%d; arrays of %zu, %zu and %zu numbers",
                order, count, knotCount, rational != VARIANT_FALSE ? 1 : 0, closed != VARIANT_FALSE ? 1 : 0,
                periodic != VARIANT_FALSE ? 1 : 0, values.size(), knots.size(), weightValues.size());

        // Control points as (x, y) or (x, y, z), in model units.
        if (count <= 0)
            return {};
        const size_t n = static_cast<size_t>(count);
        size_t stride = 0;
        if (values.size() == 2 * n)
            stride = 2;
        else if (values.size() == 3 * n)
            stride = 3;
        if (stride == 0)
            return {};
        std::vector<Point2> points;
        for (size_t i = 0; i < n; ++i)
            points.push_back({ values[i * stride] * unit, values[i * stride + 1] * unit });
        // Knots without their two end ones are given them back.
        if (knots.size() + 2 == n + static_cast<size_t>(order) && !knots.empty())
        {
            knots.insert(knots.begin(), knots.front());
            knots.push_back(knots.back());
        }
        std::vector<double> weights;
        if (rational != VARIANT_FALSE && weightValues.size() == n)
            weights = weightValues;
        std::vector<Point2> sampled =
            scancore::SampleBSplineCurve(static_cast<int>(order), knots, points, weights, tolerance);

        // Checked against its start and end points.
        if (!sampled.empty())
        {
            IAD2DPointPtr start = spline->GetStartPoint();
            IAD2DPointPtr end = spline->GetEndPoint();
            if (start != nullptr && end != nullptr)
            {
                const Point2 s{ start->GetX() * unit, start->GetY() * unit };
                const Point2 e{ end->GetX() * unit, end->GetY() * unit };
                auto apart = [&](const Point2& a, const Point2& b) {
                    return std::hypot(a[0] - b[0], a[1] - b[1]) > (std::max)(0.01, tolerance);
                };
                const bool forwards = !apart(sampled.front(), s) && !apart(sampled.back(), e);
                const bool backwards = !apart(sampled.front(), e) && !apart(sampled.back(), s);
                if (!forwards && !backwards)
                {
                    Log(L"[sketch] a spline's curve runs from %.3f, %.3f to %.3f, %.3f, but its ends are %.3f, %.3f "
                        L"and %.3f, %.3f; left out",
                        sampled.front()[0], sampled.front()[1], sampled.back()[0], sampled.back()[1], s[0], s[1],
                        e[0], e[1]);
                    return {};
                }
            }
        }
        return sampled;
    }
}

std::vector<std::wstring> ListPartSketches(const std::wstring& sessionId)
{
    std::vector<std::wstring> names;
    try
    {
        IADSessionPtr session = theApp.m_pRoot->GetSessions()->GetItem(_variant_t(sessionId.c_str()));
        IADDesignSessionPtr design = session;
        if (design == nullptr)
            return names;
        IADSketchesPtr sketches = design->GetSketches();
        const long count = (sketches != nullptr) ? sketches->GetCount() : 0;
        for (long i = 0; i < count; ++i)
        {
            IADSketchPtr sketch = sketches->GetItem(_variant_t(i));
            if (sketch != nullptr)
                names.push_back(static_cast<LPCWSTR>(sketch->GetName()));
        }
    }
    catch (const _com_error& error)
    {
        Log(L"[sketch] listing the sketches failed: hr=0x%08X", static_cast<unsigned>(error.Error()));
    }
    return names;
}

bool ReadSketchPerimeter(const std::wstring& sessionId, const std::wstring& name, double tolerance,
                         bool needOutline, scancore::SurfaceFrame& frame, std::vector<Point2>& outline,
                         std::wstring& message)
{
    outline.clear();
    if (name.empty())
    {
        message = L"Choose the sketch from the list.";
        return false;
    }
    const double unit = MillimetresPerModelUnit(sessionId);
    Counts counts;
    std::vector<std::vector<Point2>> pieces;
    try
    {
        IADSessionPtr session = theApp.m_pRoot->GetSessions()->GetItem(_variant_t(sessionId.c_str()));
        IADDesignSessionPtr design = session;
        IADSketchPtr sketch = (design != nullptr) ? FindSketch(design, name) : nullptr;
        if (sketch == nullptr)
        {
            message = L"The sketch " + name + L" isn't in the part any more. Choose another.";
            return false;
        }

        // The sketch's plane, from where its (0, 0), (1, 0) and (0, 1) are.
        IADPointPtr p0, px, py;
        sketch->MapFromSketchToWorld(0.0, 0.0, &p0);
        sketch->MapFromSketchToWorld(1.0, 0.0, &px);
        sketch->MapFromSketchToWorld(0.0, 1.0, &py);
        frame.origin = ReadPoint(p0) * unit;
        frame.u = scancore::Normalised(ReadPoint(px) - ReadPoint(p0));
        frame.v = scancore::Normalised(ReadPoint(py) - ReadPoint(p0));
        frame.n = scancore::Normalised(scancore::Cross(frame.u, frame.v));

        IADSketchFiguresPtr figures = sketch->GetFigures();
        const long count = (figures != nullptr) ? figures->GetCount() : 0;
        for (long f = 0; f < count; ++f)
        {
            try
            {
                IADSketchFigurePtr figure = figures->GetItem(_variant_t(f));
                if (figure == nullptr)
                    continue;
                if (figure->GetIsReference() != VARIANT_FALSE)
                {
                    ++counts.reference;
                    continue;
                }
                if (IADSketchLinePtr line = figure)
                {
                    pieces.push_back({ { line->GetStart()->GetX() * unit, line->GetStart()->GetY() * unit },
                                       { line->GetEnd()->GetX() * unit, line->GetEnd()->GetY() * unit } });
                    ++counts.lines;
                }
                else if (IADSketchCircularArcPtr arc = figure)
                {
                    const Point2 c{ arc->GetCenter()->GetX() * unit, arc->GetCenter()->GetY() * unit };
                    const Point2 s{ arc->GetStart()->GetX() * unit, arc->GetStart()->GetY() * unit };
                    const Point2 e{ arc->GetEnd()->GetX() * unit, arc->GetEnd()->GetY() * unit };
                    // Which way: the anticlockwise sweep from start to end matches
                    // the included angle (radians or degrees), or it's clockwise.
                    double sweep = std::atan2(e[1] - c[1], e[0] - c[0]) - std::atan2(s[1] - c[1], s[0] - c[0]);
                    while (sweep <= 1e-9)
                        sweep += kTwoPi;
                    const double included = std::fabs(arc->GetIncludedAngle());
                    const bool anticlockwise = std::fabs(included - sweep) < 1e-3 ||
                                               std::fabs(included * kTwoPi / 360.0 - sweep) < 1e-3;
                    if (counts.arcs == 0)
                        Log(L"[sketch] first arc: included angle %.6f, anticlockwise sweep %.6f rad, so %s",
                            arc->GetIncludedAngle(), sweep, anticlockwise ? L"anticlockwise" : L"clockwise");
                    pieces.push_back(scancore::SampleArc(c, s, e, anticlockwise, tolerance));
                    ++counts.arcs;
                }
                else if (IADSketchCirclePtr circle = figure)
                {
                    const Point2 c{ circle->GetCenter()->GetX() * unit, circle->GetCenter()->GetY() * unit };
                    pieces.push_back(scancore::SampleCircle(c, circle->GetRadius() * unit, tolerance));
                    ++counts.circles;
                }
                else if (IADSketchBsplinePtr spline = figure)
                {
                    std::vector<Point2> sampled = ReadSpline(spline, unit, tolerance, counts.splines == 0);
                    ++counts.splines;
                    if (sampled.size() >= 2)
                        pieces.push_back(std::move(sampled));
                    else
                        ++counts.splinesUnread;
                }
                else if (IADSketchPointPtr point = figure)
                {
                    ++counts.points;
                }
                else
                {
                    ++counts.other;
                }
            }
            catch (const _com_error&)
            {
                ++counts.unread;        // Alibre's hidden reference figures
            }
        }
    }
    catch (const _com_error& error)
    {
        Log(L"[sketch] reading %s failed: hr=0x%08X", name.c_str(), static_cast<unsigned>(error.Error()));
        message = L"The sketch " + name + L" couldn't be read.";
        return false;
    }

    const scancore::SketchLoops loops = scancore::ClosedLoops(pieces, 0.01);
    outline = scancore::LargestLoop(loops.loops);
    Log(L"[sketch] %s: %zu lines, %zu arcs, %zu circles, %zu splines (%zu unread); left out %zu reference, %zu "
        L"points, %zu others, %zu unreadable; %zu closed loops, %zu pieces not closed; the largest has %zu points; "
        L"plane at %.3f, %.3f, %.3f, normal %.4f, %.4f, %.4f",
        name.c_str(), counts.lines, counts.arcs, counts.circles, counts.splines, counts.splinesUnread,
        counts.reference, counts.points, counts.other, counts.unread, loops.loops.size(), loops.openPieces,
        outline.size(), frame.origin.x, frame.origin.y, frame.origin.z, frame.n.x, frame.n.y, frame.n.z);
    if (!needOutline)
        return true;
    if (outline.size() < 3)
    {
        message = L"The sketch " + name + L" has no closed outline: its ends must meet within 0.01 mm.";
        if (counts.splinesUnread > 0)
            message += L" Some of its splines couldn't be read.";
        return false;
    }
    if (loops.loops.size() > 1)
        message = L"The sketch has " + std::to_wstring(loops.loops.size()) + L" closed loops; the largest is used.";
    return true;
}
