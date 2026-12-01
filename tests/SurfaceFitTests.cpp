// SurfaceFitTests.cpp : 5 Surface: selecting areas and fitting height-field surfaces.

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numeric>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "Iges.h"
#include "Orient.h"
#include "SurfaceFit.h"

using namespace scancore;

namespace
{
    // A grid of (nx + 1) x (ny + 1) points over x0..x1, y0..y1 with z = height(x, y),
    // two triangles a square, facing +Z.
    Mesh HeightMesh(double x0, double x1, double y0, double y1, int nx, int ny,
                    const std::function<double(double, double)>& height)
    {
        Mesh mesh;
        for (int j = 0; j <= ny; ++j)
            for (int i = 0; i <= nx; ++i)
            {
                const double x = x0 + (x1 - x0) * i / nx, y = y0 + (y1 - y0) * j / ny;
                mesh.vertices.push_back({ x, y, height(x, y) });
            }
        auto at = [&](int i, int j) { return i + j * (nx + 1); };
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i)
            {
                mesh.triangles.push_back({ at(i, j), at(i + 1, j), at(i + 1, j + 1) });
                mesh.triangles.push_back({ at(i, j), at(i + 1, j + 1), at(i, j + 1) });
            }
        return mesh;
    }

    std::vector<int> All(const Mesh& mesh)
    {
        std::vector<int> all(mesh.triangles.size());
        std::iota(all.begin(), all.end(), 0);
        return all;
    }

    // A repeatable number from -1 to 1.
    double Noise(unsigned& state)
    {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) / static_cast<double>(1u << 24) * 2.0 - 1.0;
    }

    std::vector<std::string> Lines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::istringstream stream(text);
        std::string line;
        while (std::getline(stream, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(line);
        }
        return lines;
    }
}

TEST_CASE("a smooth height field is fitted back closely")
{
    auto height = [](double x, double y) { return 5.0 * std::sin(x / 30.0) * std::cos(y / 25.0); };
    const Mesh mesh = HeightMesh(0, 100, 0, 80, 100, 80, height);
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Rectangle;
    options.tolerance = 0.002;
    options.smoothing = 0.0;
    const SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    REQUIRE(result.ok);
    std::string message;
    CHECK(ValidateSurface(result.surface, message));
    CHECK(result.within99 <= 0.002);
    CHECK(result.largest < 0.01);
    CHECK(result.outline.empty());

    // The surface is in place: its height at a few points matches.
    for (double x : { 20.0, 50.0, 85.0 })
        for (double y : { 10.0, 40.0, 70.0 })
        {
            const Point3 d = Point3{ x, y, 0 } - result.frame.origin;
            CHECK(SurfaceHeightAt(result, Dot(d, result.frame.u), Dot(d, result.frame.v)) + result.frame.origin.z ==
                  doctest::Approx(height(x, y)).epsilon(0.002));
        }
}

TEST_CASE("noise on a height field shows in the RMS, and smoothing stops it being followed")
{
    unsigned state = 12345;
    Mesh mesh = HeightMesh(0, 60, 0, 60, 120, 120, [](double x, double y) { return 0.002 * (x * x - y * y); });
    for (Point3& p : mesh.vertices)
        p.z += 0.02 * std::sqrt(3.0) * Noise(state);    // uniform, standard deviation 0.02
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Rectangle;
    options.tolerance = 0.05;
    const SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    REQUIRE(result.ok);
    CHECK(result.rms > 0.015);
    CHECK(result.rms < 0.03);
    CHECK(result.within99 <= 0.05);
    CHECK(result.surface.countU < 20);
}

TEST_CASE("a half dome with YZ symmetry fits a symmetric whole dome")
{
    const Mesh mesh = HeightMesh(0, 30, -30, 30, 30, 60, [](double x, double y) { return 20.0 - (x * x + y * y) / 60.0; });
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.symmetryYZ = true;
    options.perimeter = SurfacePerimeter::Rectangle;
    const SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    REQUIRE(result.ok);
    CHECK(result.s0 == doctest::Approx(-result.s1));
    CHECK(std::fabs(result.frame.u.x) == doctest::Approx(1.0));
    for (double s : { 3.0, 11.0, 25.0 })
        for (double t : { -20.0, 0.0, 17.0 })
            CHECK(std::fabs(SurfaceHeightAt(result, s, t) - SurfaceHeightAt(result, -s, t)) < 1e-9);
    // Its middle is the dome's top.
    const Point3 d = Point3{ 0, 0, 0 } - result.frame.origin;
    CHECK(SurfaceHeightAt(result, Dot(d, result.frame.u), Dot(d, result.frame.v)) + result.frame.origin.z ==
          doctest::Approx(20.0).epsilon(0.01));
}

TEST_CASE("a symmetry plane can't also be the base plane, nor can there be three")
{
    const Mesh mesh = HeightMesh(0, 10, 0, 10, 4, 4, [](double, double) { return 0.0; });
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.symmetryXY = true;
    SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    CHECK_FALSE(result.ok);
    CHECK_FALSE(result.message.empty());

    options.base = SurfaceBase::Auto;
    options.symmetryYZ = options.symmetryZX = true;
    result = FitScanSurface(mesh, All(mesh), options);
    CHECK_FALSE(result.ok);
}

TEST_CASE("Auto with two symmetry planes uses their common direction as the normal")
{
    const Mesh mesh = HeightMesh(-20, 20, -20, 20, 20, 20, [](double x, double y) { return 10.0 - 0.01 * (x * x + y * y); });
    SurfaceFitOptions options;
    options.base = SurfaceBase::Auto;
    options.symmetryYZ = options.symmetryZX = true;
    options.perimeter = SurfacePerimeter::Rectangle;
    const SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    REQUIRE(result.ok);
    CHECK(result.frame.n.z == doctest::Approx(1.0));
    CHECK(SurfaceHeightAt(result, 7, 4) == doctest::Approx(SurfaceHeightAt(result, -7, -4)).epsilon(1e-9));
}

TEST_CASE("a selection folding over the base plane is refused")
{
    // A tube round Z: its sides face sideways.
    Mesh mesh;
    const int n = 24;
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < n; ++i)
        {
            const double a = 2.0 * 3.14159265358979 * i / n;
            mesh.vertices.push_back({ 10 * std::cos(a), 10 * std::sin(a), 10.0 * k });
        }
    for (int i = 0; i < n; ++i)
    {
        const int a = i, b = (i + 1) % n;
        mesh.triangles.push_back({ a, b, b + n });
        mesh.triangles.push_back({ a, b + n, a + n });
    }
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    const SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    CHECK_FALSE(result.ok);
    CHECK(result.message.find("85 degrees") != std::string::npos);
}

TEST_CASE("a disc's outline is a near circle and the trimmed surface is written")
{
    const Mesh grid = HeightMesh(-25, 25, -25, 25, 100, 100, [](double x, double y) { return 0.01 * x * y; });
    std::vector<int> disc;
    for (size_t t = 0; t < grid.triangles.size(); ++t)
    {
        const auto& tri = grid.triangles[t];
        const Point3 middle = (grid.vertices[tri[0]] + grid.vertices[tri[1]] + grid.vertices[tri[2]]) / 3.0;
        if (middle.x * middle.x + middle.y * middle.y < 20.0 * 20.0)
            disc.push_back(static_cast<int>(t));
    }
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Selection;
    const SurfaceFitResult result = FitScanSurface(grid, disc, options);
    REQUIRE(result.ok);
    REQUIRE(result.outline.size() >= 12);
    REQUIRE(result.outline.size() == result.outlineUV.size());
    double area = 0.0;
    for (size_t i = 0; i < result.outline.size(); ++i)
    {
        const Point3& p = result.outline[i];
        CHECK(std::sqrt(p.x * p.x + p.y * p.y) == doctest::Approx(20.0).epsilon(0.03));
        // On the surface, which is within about the tolerance of the scan at its rim.
        CHECK(std::fabs(p.z - 0.01 * p.x * p.y) < 2.0 * options.tolerance);
        const auto& a = result.outlineUV[i];
        const auto& b = result.outlineUV[(i + 1) % result.outlineUV.size()];
        area += a[0] * b[1] - b[0] * a[1];
    }
    CHECK(area > 0.0);      // anticlockwise

    IgesHeader header;
    const std::vector<std::string> lines =
        Lines(WriteIgesTrimmedSurface(result.surface, result.outlineUV, result.outline, header));
    std::vector<std::string> types;
    int parameterLines = 0;
    for (const std::string& line : lines)
    {
        REQUIRE(line.size() == 80);
        if (line[72] == 'D')
            types.push_back(line.substr(0, 8));
        if (line[72] == 'P')
            ++parameterLines;
    }
    REQUIRE(types.size() == 10);
    CHECK(types[0] == "     128");
    CHECK(types[2] == "     126");
    CHECK(types[4] == "     126");
    CHECK(types[6] == "     142");
    CHECK(types[8] == "     144");
    const std::string& terminate = lines.back();
    CHECK(terminate[72] == 'T');
    CHECK(std::stoi(terminate.substr(17, 7)) == 10);
    CHECK(std::stoi(terminate.substr(25, 7)) == parameterLines);
}

TEST_CASE("the offset makes every perimeter bigger, and Box covers the scan's box")
{
    const Mesh grid = HeightMesh(-25, 25, -25, 25, 100, 100, [](double x, double y) { return 0.002 * (x * x + y * y); });
    std::vector<int> disc;
    for (size_t t = 0; t < grid.triangles.size(); ++t)
    {
        const auto& tri = grid.triangles[t];
        const Point3 middle = (grid.vertices[tri[0]] + grid.vertices[tri[1]] + grid.vertices[tri[2]]) / 3.0;
        if (middle.x * middle.x + middle.y * middle.y < 15.0 * 15.0)
            disc.push_back(static_cast<int>(t));
    }
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;

    // Rectangle: the disc's square, 2% more, then the offset.
    options.perimeter = SurfacePerimeter::Rectangle;
    const SurfaceFitResult plain = FitScanSurface(grid, disc, options);
    options.offset = 4.0;
    const SurfaceFitResult offset = FitScanSurface(grid, disc, options);
    REQUIRE(plain.ok);
    REQUIRE(offset.ok);
    CHECK(offset.s1 - offset.s0 == doctest::Approx(plain.s1 - plain.s0 + 8.0));
    CHECK(offset.t1 - offset.t0 == doctest::Approx(plain.t1 - plain.t0 + 8.0));

    // Selection: the circle of radius 15 grows to about 19.
    options.perimeter = SurfacePerimeter::Selection;
    const SurfaceFitResult grown = FitScanSurface(grid, disc, options);
    REQUIRE(grown.ok);
    REQUIRE(grown.outline.size() >= 12);
    for (const Point3& p : grown.outline)
        CHECK(std::sqrt(p.x * p.x + p.y * p.y) == doctest::Approx(19.0).epsilon(0.04));

    // Box: the rectangle round a box from -40 to 30 in X and -10 to 50 in Y, and the offset.
    options.perimeter = SurfacePerimeter::Box;
    options.offset = 1.0;
    for (int i = 0; i < 8; ++i)
        options.boxCorners.push_back({ (i & 1) ? 30.0 : -40.0, (i & 2) ? 50.0 : -10.0, (i & 4) ? 5.0 : -5.0 });
    const SurfaceFitResult box = FitScanSurface(grid, disc, options);
    REQUIRE(box.ok);
    CHECK(box.outline.empty());
    CHECK(box.s0 + box.frame.origin.x < -41.0);
    CHECK(box.s1 + box.frame.origin.x > 31.0);
    CHECK(box.t0 + box.frame.origin.y < -11.0);
    CHECK(box.t1 + box.frame.origin.y > 51.0);
    CHECK(box.s1 + box.frame.origin.x < 34.0);

    options.boxCorners.clear();
    CHECK_FALSE(FitScanSurface(grid, disc, options).ok);
}

TEST_CASE("Projection trims to the whole scan's outline, though only the selection is fitted")
{
    // A 50 x 50 square of scan, with a disc in its middle selected.
    const Mesh grid = HeightMesh(-25, 25, -25, 25, 100, 100, [](double x, double y) { return 0.002 * (x * x + y * y); });
    std::vector<int> disc;
    for (size_t t = 0; t < grid.triangles.size(); ++t)
    {
        const auto& tri = grid.triangles[t];
        const Point3 middle = (grid.vertices[tri[0]] + grid.vertices[tri[1]] + grid.vertices[tri[2]]) / 3.0;
        if (middle.x * middle.x + middle.y * middle.y < 10.0 * 10.0)
            disc.push_back(static_cast<int>(t));
    }
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Projection;
    options.offset = 2.0;
    const SurfaceFitResult result = FitScanSurface(grid, disc, options);
    REQUIRE(result.ok);
    REQUIRE(result.outline.size() >= 4);

    // The outline is the scan's square grown by 2 (rounded corners), not the disc.
    double area = 0.0, farthest = 0.0;
    for (size_t i = 0; i < result.outline.size(); ++i)
    {
        const Point3& a = result.outline[i];
        const Point3& b = result.outline[(i + 1) % result.outline.size()];
        area += a.x * b.y - b.x * a.y;
        farthest = std::max({ farthest, std::fabs(a.x), std::fabs(a.y) });
    }
    area *= 0.5;
    const double expected = 54.0 * 54.0 - (4.0 - 3.14159265) * 2.0 * 2.0;
    CHECK(area == doctest::Approx(expected).epsilon(0.03));
    CHECK(farthest == doctest::Approx(27.0).epsilon(0.02));
    CHECK(result.s1 - result.s0 > 54.0);
    // The fit's numbers are the selection's alone.
    CHECK(result.samples < 2000);
}

TEST_CASE("a sketch's outline trims the surface, on the sketch's own plane")
{
    // A shallow bowl, with a disc of radius 10 in its middle selected.
    const Mesh grid = HeightMesh(-25, 25, -25, 25, 100, 100, [](double x, double y) { return 0.002 * (x * x + y * y); });
    std::vector<int> disc;
    for (size_t t = 0; t < grid.triangles.size(); ++t)
    {
        const auto& tri = grid.triangles[t];
        const Point3 middle = (grid.vertices[tri[0]] + grid.vertices[tri[1]] + grid.vertices[tri[2]]) / 3.0;
        if (middle.x * middle.x + middle.y * middle.y < 10.0 * 10.0)
            disc.push_back(static_cast<int>(t));
    }

    // A sketch on a plane 10 below, tilted 20 degrees about X, its origin off
    // to one side: a 36 x 30 rectangle, clockwise, reaching past the selection.
    const double angle = 20.0 * 3.14159265358979 / 180.0;
    SurfaceFitOptions options;
    options.base = SurfaceBase::Sketch;     // the sketch's own plane (Perimeter)
    options.offset = 5.0;                   // ignored too
    options.perimeter = SurfacePerimeter::Sketch;
    SurfaceFrame& k = options.sketchFrame;
    k.origin = { 3, -2, -10 };
    k.u = { 1, 0, 0 };
    k.v = { 0, std::cos(angle), std::sin(angle) };
    k.n = Cross(k.u, k.v);
    options.sketchOutline = { { -21, -17 }, { -21, 13 }, { 15, 13 }, { 15, -17 } };

    const SurfaceFitResult result = FitScanSurface(grid, disc, options);
    REQUIRE(result.ok);
    CHECK(std::fabs(std::fabs(Dot(result.frame.n, k.n)) - 1.0) < 1e-9);
    REQUIRE(result.outline.size() == 4);

    // Each outline point is a sketch corner moved along the sketch's normal.
    for (const auto& c : options.sketchOutline)
    {
        const Point3 corner = k.origin + k.u * c[0] + k.v * c[1];
        double nearest = 1e300;
        for (const Point3& p : result.outline)
        {
            const Point3 d = p - corner;
            nearest = std::min(nearest, Length(d - k.n * Dot(d, k.n)));
        }
        CHECK(nearest < 1e-6);
    }
    // The outline runs anticlockwise about the frame's normal.
    double area = 0.0;
    for (size_t i = 0; i < result.outlineUV.size(); ++i)
    {
        const auto& a = result.outlineUV[i];
        const auto& b = result.outlineUV[(i + 1) % result.outlineUV.size()];
        area += a[0] * b[1] - b[0] * a[1];
    }
    CHECK(area > 0.0);
    // No offset: the domain is the sketch's (with 2%), past the selection's.
    CHECK(result.s1 - result.s0 == doctest::Approx(36.0 * 1.04).epsilon(0.01));
    // The surface near the bowl at the selection's middle.
    CHECK(std::fabs(Dot(Evaluate(result.surface, 0.5, 0.5) - result.frame.origin, result.frame.n)) < 50.0);

    // YZ symmetry is square to this sketch; tilted about Y instead, it isn't.
    options.symmetryYZ = true;
    CHECK(FitScanSurface(grid, disc, options).ok);
    k.u = { std::cos(angle), 0, -std::sin(angle) };
    k.v = { 0, 1, 0 };
    k.n = Cross(k.u, k.v);
    const SurfaceFitResult refused = FitScanSurface(grid, disc, options);
    CHECK_FALSE(refused.ok);
    CHECK(refused.message.find("square to the sketch") != std::string::npos);

    // No outline.
    options.symmetryYZ = false;
    options.sketchOutline.clear();
    CHECK_FALSE(FitScanSurface(grid, disc, options).ok);
}

TEST_CASE("a sketch's outline is projected along another base plane's normal, and its plane serves any perimeter")
{
    const Mesh grid = HeightMesh(-25, 25, -25, 25, 100, 100, [](double x, double y) { return 0.002 * (x * x + y * y); });
    std::vector<int> disc;
    for (size_t t = 0; t < grid.triangles.size(); ++t)
    {
        const auto& tri = grid.triangles[t];
        const Point3 middle = (grid.vertices[tri[0]] + grid.vertices[tri[1]] + grid.vertices[tri[2]]) / 3.0;
        if (middle.x * middle.x + middle.y * middle.y < 10.0 * 10.0)
            disc.push_back(static_cast<int>(t));
    }
    const double angle = 20.0 * 3.14159265358979 / 180.0;
    SurfaceFitOptions options;
    SurfaceFrame& k = options.sketchFrame;
    k.origin = { 3, -2, -10 };
    k.u = { 1, 0, 0 };
    k.v = { 0, std::cos(angle), std::sin(angle) };
    k.n = Cross(k.u, k.v);
    options.sketchOutline = { { -21, -17 }, { -21, 13 }, { 15, 13 }, { 15, -17 } };

    // Use sketch on XY: the trim is the sketch seen from above.
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Sketch;
    const SurfaceFitResult above = FitScanSurface(grid, disc, options);
    REQUIRE(above.ok);
    CHECK(std::fabs(above.frame.n.z - 1.0) < 1e-12);
    REQUIRE(above.outline.size() == 4);
    for (const auto& c : options.sketchOutline)
    {
        const Point3 corner = k.origin + k.u * c[0] + k.v * c[1];
        double nearest = 1e300;
        for (const Point3& p : above.outline)
            nearest = std::min(nearest, std::hypot(p.x - corner.x, p.y - corner.y));
        CHECK(nearest < 1e-6);
    }

    // The sketch's plane as the base for the Box perimeter: no outline needed, the offset applies.
    options.base = SurfaceBase::Sketch;
    options.perimeter = SurfacePerimeter::Box;
    options.sketchOutline.clear();
    for (int i = 0; i < 8; ++i)
        options.boxCorners.push_back({ (i & 1) ? 20.0 : -20.0, (i & 2) ? 20.0 : -20.0, (i & 4) ? 5.0 : -5.0 });
    const SurfaceFitResult box = FitScanSurface(grid, disc, options);
    options.offset = 3.0;
    const SurfaceFitResult grown = FitScanSurface(grid, disc, options);
    REQUIRE(box.ok);
    REQUIRE(grown.ok);
    CHECK(std::fabs(Dot(box.frame.n, k.n) - 1.0) < 1e-9);
    CHECK(box.outline.empty());
    CHECK(grown.s1 - grown.s0 == doctest::Approx(box.s1 - box.s0 + 6.0));

    // A sketch standing upright is edge-on to XY.
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Sketch;
    options.sketchOutline = { { -10, -10 }, { 10, -10 }, { 10, 10 }, { -10, 10 } };
    k.v = { 0, 0, 1 };
    k.n = Cross(k.u, k.v);
    const SurfaceFitResult edgeOn = FitScanSurface(grid, disc, options);
    CHECK_FALSE(edgeOn.ok);
    CHECK(edgeOn.message.find("edge-on") != std::string::npos);

    // The Perimeter base with no sketch.
    options.base = SurfaceBase::Sketch;
    options.perimeter = SurfacePerimeter::Selection;
    options.sketchFrame = SurfaceFrame();
    CHECK_FALSE(FitScanSurface(grid, disc, options).ok);
}

namespace
{
    // Two bumps either side of x = 0, the right one a little higher.
    Mesh TwoBumps()
    {
        return HeightMesh(-60, 60, 0, 40, 120, 40, [](double x, double y) {
            const double top = (x > 0.0) ? 5.2 : 5.0;
            const double r2 = (std::fabs(x) - 30.0) * (std::fabs(x) - 30.0) + (y - 20.0) * (y - 20.0);
            return top * std::exp(-r2 / 150.0);
        });
    }

    // The triangles whose middles have |x| over 10, or x over 10 only.
    std::vector<int> Sides(const Mesh& mesh, bool both)
    {
        std::vector<int> chosen;
        for (size_t t = 0; t < mesh.triangles.size(); ++t)
        {
            const auto& tri = mesh.triangles[t];
            const double x = (mesh.vertices[tri[0]].x + mesh.vertices[tri[1]].x + mesh.vertices[tri[2]].x) / 3.0;
            if (x > 10.0 || (both && x < -10.0))
                chosen.push_back(static_cast<int>(t));
        }
        return chosen;
    }

    double LoopArea(const std::vector<std::array<double, 2>>& loop)
    {
        double sum = 0.0;
        for (size_t i = 0; i < loop.size(); ++i)
        {
            const auto& a = loop[i];
            const auto& b = loop[(i + 1) % loop.size()];
            sum += a[0] * b[1] - b[0] * a[1];
        }
        return 0.5 * sum;
    }

    // The mirror surface is the surface reflected, u reversed, and so is its trim.
    void CheckMirrorImage(const SurfaceFitResult& r, const Point3& point, const Point3& normal)
    {
        const Point3 n = Normalised(normal);
        for (double u : { 0.0, 0.2, 0.5, 0.9 })
            for (double v : { 0.1, 0.5, 1.0 })
            {
                const Point3 a = ReflectPoint(Evaluate(r.surface, u, v), point, n);
                const Point3 b = Evaluate(r.mirrorSurface, 1.0 - u, v);
                CHECK(Length(a - b) < 1e-9);
            }
        REQUIRE(r.mirrorOutline.size() == r.outline.size());
        if (r.outline.empty())
            return;
        CHECK(LoopArea(r.mirrorOutlineUV) > 0.0);
        const size_t count = r.outline.size();
        for (size_t i = 0; i < count; ++i)
            CHECK(Length(ReflectPoint(r.outline[i], point, n) - r.mirrorOutline[count - 1 - i]) < 1e-9);
    }
}

TEST_CASE("a mirrored pair is fitted to both sides, and the second surface is the first's mirror image")
{
    const Mesh mesh = TwoBumps();
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Selection;
    options.mirrorPair = true;
    options.mirrorPoint = { 0, 0, 0 };
    options.mirrorNormal = { 2, 0, 0 };
    const SurfaceFitResult r = FitScanSurface(mesh, Sides(mesh, true), options);
    REQUIRE(r.ok);
    CHECK(r.mirrored);
    CHECK(r.nearSamples > 100);
    CHECK(r.farSamples > 100);
    // Halfway between the two bumps' tops, on the right side.
    const Point3 d = Point3{ 30, 20, 0 } - r.frame.origin;
    const double top = SurfaceHeightAt(r, Dot(d, r.frame.u), Dot(d, r.frame.v)) + r.frame.origin.z;
    CHECK(top == doctest::Approx(5.1).epsilon(0.01));
    CHECK(r.nearRms == doctest::Approx(0.1).epsilon(0.25));
    CHECK(r.farRms == doctest::Approx(0.1).epsilon(0.25));
    // The surface is all on one side, its mirror on the other.
    for (const Point3& p : r.surface.points)
        CHECK(p.x > 0.0);
    for (const Point3& p : r.mirrorSurface.points)
        CHECK(p.x < 0.0);
    std::string message;
    CHECK(ValidateSurface(r.mirrorSurface, message));
    CheckMirrorImage(r, options.mirrorPoint, options.mirrorNormal);
}

TEST_CASE("a mirrored pair from one side only, and across a tilted plane")
{
    const Mesh mesh = TwoBumps();
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Rectangle;
    options.mirrorPair = true;
    options.mirrorPoint = { 0, 0, 0 };
    options.mirrorNormal = { -1, 0, 0 };
    SurfaceFitResult r = FitScanSurface(mesh, Sides(mesh, false), options);
    REQUIRE(r.ok);
    CHECK(r.farSamples == 0);
    CHECK(r.outline.empty());
    CheckMirrorImage(r, options.mirrorPoint, options.mirrorNormal);

    options.base = SurfaceBase::Auto;
    options.perimeter = SurfacePerimeter::Selection;
    options.mirrorPoint = { 0, 0, 1 };
    options.mirrorNormal = { 1, 0.1, 0.2 };
    r = FitScanSurface(mesh, Sides(mesh, true), options);
    REQUIRE(r.ok);
    CheckMirrorImage(r, options.mirrorPoint, options.mirrorNormal);
}

TEST_CASE("a mirrored pair refuses a parallel symmetry plane, and folds the box and the projection")
{
    const Mesh mesh = TwoBumps();
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.mirrorPair = true;
    options.mirrorPoint = { 0, 0, 0 };
    options.mirrorNormal = { 1, 0, 0 };
    options.symmetryYZ = true;
    options.perimeter = SurfacePerimeter::Rectangle;
    SurfaceFitResult r = FitScanSurface(mesh, Sides(mesh, true), options);
    CHECK_FALSE(r.ok);
    CHECK(r.message.find("parallel") != std::string::npos);

    options.symmetryYZ = false;
    options.mirrorNormal = {};
    r = FitScanSurface(mesh, Sides(mesh, true), options);
    CHECK_FALSE(r.ok);
    CHECK(r.message == "Pick the mirror plane.");

    // Box: the near half of the box, reaching the plane.
    options.mirrorNormal = { 1, 0, 0 };
    options.perimeter = SurfacePerimeter::Box;
    options.boxCorners = { { -60, 0, 0 }, { 60, 0, 0 }, { -60, 40, 0 }, { 60, 40, 0 },
                           { -60, 0, 6 }, { 60, 0, 6 }, { -60, 40, 6 }, { 60, 40, 6 } };
    r = FitScanSurface(mesh, Sides(mesh, true), options);
    REQUIRE(r.ok);
    const double x0 = r.frame.origin.x + r.s0 * r.frame.u.x, x1 = r.frame.origin.x + r.s1 * r.frame.u.x;
    CHECK(std::min(x0, x1) == doctest::Approx(0.0).epsilon(0.05).scale(60.0));
    CHECK(std::min(x0, x1) < 0.0);
    CHECK(std::max(x0, x1) > 60.0);
    CHECK(std::max(x0, x1) < 63.0);

    // Projection: the whole scan folded, so its outline is on the near side.
    options.perimeter = SurfacePerimeter::Projection;
    r = FitScanSurface(mesh, Sides(mesh, true), options);
    REQUIRE(r.ok);
    REQUIRE(r.outline.size() >= 3);
    for (const Point3& p : r.outline)
        CHECK(p.x > -2.0);
    CheckMirrorImage(r, options.mirrorPoint, options.mirrorNormal);
}

TEST_CASE("Smooth Area stops at a box's edge, and Brush takes a disc")
{
    // A box with each face split into a 4 x 4 grid of squares.
    Mesh box;
    auto face = [&](Point3 origin, Point3 a, Point3 b) {
        const int base = static_cast<int>(box.vertices.size());
        for (int j = 0; j <= 4; ++j)
            for (int i = 0; i <= 4; ++i)
                box.vertices.push_back(origin + a * (i / 4.0) + b * (j / 4.0));
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i)
            {
                const int p = base + i + j * 5;
                box.triangles.push_back({ p, p + 1, p + 6 });
                box.triangles.push_back({ p, p + 6, p + 5 });
            }
    };
    face({ 0, 0, 10 }, { 10, 0, 0 }, { 0, 10, 0 });       // top
    face({ 0, 0, 0 }, { 0, 10, 0 }, { 10, 0, 0 });        // bottom
    face({ 0, 0, 0 }, { 10, 0, 0 }, { 0, 0, 10 });        // front
    face({ 0, 10, 0 }, { 0, 0, 10 }, { 10, 0, 0 });       // back
    face({ 0, 0, 0 }, { 0, 0, 10 }, { 0, 10, 0 });        // left
    face({ 10, 0, 0 }, { 0, 10, 0 }, { 0, 0, 10 });       // right
    // Join the corners that are the same point.
    Mesh joined;
    std::map<std::tuple<long, long, long>, int> seen;
    std::vector<int> remap;
    for (const Point3& p : box.vertices)
    {
        const auto key = std::make_tuple(std::lround(p.x * 100), std::lround(p.y * 100), std::lround(p.z * 100));
        auto it = seen.find(key);
        if (it == seen.end())
        {
            it = seen.insert({ key, static_cast<int>(joined.vertices.size()) }).first;
            joined.vertices.push_back(p);
        }
        remap.push_back(it->second);
    }
    for (const auto& tri : box.triangles)
        joined.triangles.push_back({ remap[tri[0]], remap[tri[1]], remap[tri[2]] });

    const auto neighbours = TriangleNeighbours(joined);
    const std::vector<int> top = GrowSmoothArea(joined, neighbours, 0, 15.0);
    CHECK(top.size() == 32);
    const std::vector<int> all = GrowSmoothArea(joined, neighbours, 0, 95.0);
    CHECK(all.size() == joined.triangles.size());

    // Brush on a flat grid: everything near the centre, nothing far from it.
    const Mesh flat = HeightMesh(-10, 10, -10, 10, 40, 40, [](double, double) { return 0.0; });
    const auto flatNeighbours = TriangleNeighbours(flat);
    int seed = -1;
    for (size_t t = 0; t < flat.triangles.size() && seed < 0; ++t)
        for (int k = 0; k < 3; ++k)
            if (Length(flat.vertices[flat.triangles[t][k]]) < 1e-9)
                seed = static_cast<int>(t);
    REQUIRE(seed >= 0);
    const std::vector<int> brushed = BrushArea(flat, flatNeighbours, seed, { 0, 0, 0 }, 4.0);
    size_t expected = 0;
    for (size_t t = 0; t < flat.triangles.size(); ++t)
    {
        const auto& tri = flat.triangles[t];
        const Point3 middle = (flat.vertices[tri[0]] + flat.vertices[tri[1]] + flat.vertices[tri[2]]) / 3.0;
        const bool selected = std::binary_search(brushed.begin(), brushed.end(), static_cast<int>(t));
        if (Length(middle) < 3.5)
        {
            CHECK(selected);
            ++expected;
        }
        if (Length(middle) > 4.6)
            CHECK_FALSE(selected);
    }
    CHECK(brushed.size() >= expected);
}

TEST_CASE("surface fit timing" * doctest::skip())
{
    const Mesh mesh = HeightMesh(0, 150, 0, 120, 300, 240, [](double x, double y) {
        return 4.0 * std::sin(x / 7.0) * std::cos(y / 9.0) + 0.001 * x * y;
    });
    SurfaceFitOptions options;
    options.base = SurfaceBase::XY;
    options.perimeter = SurfacePerimeter::Selection;
    options.tolerance = 0.0001;     // so it goes to the most control points
    const auto start = std::chrono::steady_clock::now();
    const SurfaceFitResult result = FitScanSurface(mesh, All(mesh), options);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    REQUIRE(result.ok);
    std::printf("surface fit: %zu samples, %d x %d control points, largest %.4f, 99%% %.4f, RMS %.4f mm, %.2f s\n",
                result.samples, result.surface.countU, result.surface.countV, result.largest, result.within99,
                result.rms, seconds);
}
