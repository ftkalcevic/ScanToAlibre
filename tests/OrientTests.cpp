// OrientTests.cpp : transforms, the fitted box, flat areas and 3-2-1 alignment.

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <tuple>

#include "Orient.h"

using namespace scancore;

namespace
{
    const double kPi = 3.14159265358979323846;

    // A closed box from -half to +half along each axis, each face split n by n.
    Mesh BoxMesh(double hx, double hy, double hz, int n)
    {
        Mesh mesh;
        std::map<std::tuple<int, int, int>, int> index;
        auto vertex = [&](int x, int y, int z) {
            const auto key = std::make_tuple(x, y, z);
            const auto found = index.find(key);
            if (found != index.end())
                return found->second;
            const int i = static_cast<int>(mesh.vertices.size());
            mesh.vertices.push_back({ hx * (2.0 * x / n - 1.0), hy * (2.0 * y / n - 1.0), hz * (2.0 * z / n - 1.0) });
            index[key] = i;
            return i;
        };
        struct Face { int o[3]; int u[3]; int v[3]; };
        const Face faces[6] = {
            { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 } }, { { 0, 0, n }, { 1, 0, 0 }, { 0, 1, 0 } },
            { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { { 0, n, 0 }, { 0, 0, 1 }, { 1, 0, 0 } },
            { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } }, { { n, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } },
        };
        for (const Face& f : faces)
            for (int a = 0; a < n; ++a)
                for (int b = 0; b < n; ++b)
                {
                    auto corner = [&](int da, int db) {
                        return vertex(f.o[0] + (a + da) * f.u[0] + (b + db) * f.v[0],
                                      f.o[1] + (a + da) * f.u[1] + (b + db) * f.v[1],
                                      f.o[2] + (a + da) * f.u[2] + (b + db) * f.v[2]);
                    };
                    const int p00 = corner(0, 0), p10 = corner(1, 0), p11 = corner(1, 1), p01 = corner(0, 1);
                    mesh.triangles.push_back({ p00, p10, p11 });
                    mesh.triangles.push_back({ p00, p11, p01 });
                }
        return mesh;
    }

    // A turn and move that leaves nothing lined up.
    Transform Skew()
    {
        return Transform::Rotation({ 1, 0, 0 }, 0.4, {})
            .Then(Transform::Rotation({ 0, 1, 0 }, -0.7, {}))
            .Then(Transform::Rotation({ 0, 0, 1 }, 1.1, {}))
            .Then(Transform::Translation({ 17.0, -42.0, 230.0 }));
    }

    bool Parallel(const Point3& a, const Point3& b)
    {
        return std::fabs(std::fabs(Dot(Normalised(a), Normalised(b))) - 1.0) < 1e-9;
    }

    Feature Plane(const Point3& point, const Point3& normal)
    {
        Feature f;
        f.kind = Feature::Kind::Plane;
        f.point = point;
        f.direction = normal;
        return f;
    }

    const Feature& Named(const std::vector<Feature>& features, const std::string& name)
    {
        for (const Feature& f : features)
            if (f.name == name)
                return f;
        FAIL("no feature " << name);
        return features.front();
    }
}

TEST_CASE("transforms turn, move and scale points, and compose in order")
{
    const Transform turn = Transform::Rotation({ 0, 0, 1 }, kPi / 2.0, { 1, 0, 0 });
    const Point3 p = turn.Apply({ 2, 0, 0 });
    CHECK(p.x == doctest::Approx(1.0));
    CHECK(p.y == doctest::Approx(1.0));

    const Transform both = Transform::Translation({ 5, 0, 0 }).Then(Transform::Scaling(2.0, {}));
    const Point3 q = both.Apply({ 1, 1, 1 });
    CHECK(q.x == doctest::Approx(12.0));
    CHECK(q.y == doctest::Approx(2.0));

    const Transform half = Transform::RotationBetween({ 1, 0, 0 }, { -1, 0, 0 }, {});
    const Point3 r = half.Apply({ 3, 0, 0 });
    CHECK(r.x == doctest::Approx(-3.0));
    const Transform tilt = Transform::RotationBetween({ 0, 0, 1 }, Normalised({ 1, 1, 1 }), {});
    const Point3 d = tilt.ApplyDirection({ 0, 0, 1 });
    CHECK(d.x == doctest::Approx(1.0 / std::sqrt(3.0)));
}

TEST_CASE("the symmetric eigen solver finds a known basis")
{
    // diag(1, 4, 9) turned by Skew's rotation.
    const Transform r = Skew();
    double m[3][3] = {};
    const double values[3] = { 1, 4, 9 };
    for (int k = 0; k < 3; ++k)
    {
        Point3 e{ k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0, k == 2 ? 1.0 : 0.0 };
        const Point3 v = r.ApplyDirection(e);
        const double pv[3] = { v.x, v.y, v.z };
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                m[i][j] += values[k] * pv[i] * pv[j];
    }
    double found[3];
    Point3 vectors[3];
    SymmetricEigen(m, found, vectors);
    CHECK(found[0] == doctest::Approx(1.0));
    CHECK(found[1] == doctest::Approx(4.0));
    CHECK(found[2] == doctest::Approx(9.0));
    CHECK(Parallel(vectors[2], r.ApplyDirection({ 0, 0, 1 })));
}

TEST_CASE("the fitted box follows a turned box's own axes and size")
{
    Mesh mesh = BoxMesh(40.0, 20.0, 10.0, 8);
    const Transform skew = Skew();
    TransformMesh(mesh, skew);
    const OrientedBox box = FitOrientedBox(mesh);
    CHECK(box.halfSize[0] == doctest::Approx(40.0));
    CHECK(box.halfSize[1] == doctest::Approx(20.0));
    CHECK(box.halfSize[2] == doctest::Approx(10.0));
    CHECK(Parallel(box.axes[0], skew.ApplyDirection({ 1, 0, 0 })));
    CHECK(Parallel(box.axes[1], skew.ApplyDirection({ 0, 1, 0 })));
    CHECK(Parallel(box.axes[2], skew.ApplyDirection({ 0, 0, 1 })));
    const Point3 centre = skew.Apply({});
    CHECK(Length(box.centre - centre) < 1e-9);
    CHECK(Dot(Cross(box.axes[0], box.axes[1]), box.axes[2]) == doctest::Approx(1.0));

    const std::vector<Feature> features = BoxFeatures(box);
    CHECK(features.size() == 7);
    CHECK(Named(features, "Box plane C").kind == Feature::Kind::Plane);
    CHECK(Named(features, "Box centre").kind == Feature::Kind::Point);
}

TEST_CASE("growing from a click picks one face of a box, and the fitted plane is that face")
{
    Mesh mesh = BoxMesh(40.0, 20.0, 10.0, 8);
    const auto neighbours = TriangleNeighbours(mesh);
    for (const auto& n : neighbours)
        for (int k : n)
            REQUIRE(k >= 0);

    // A triangle on the top face (z = +10).
    int seed = -1;
    for (size_t t = 0; t < mesh.triangles.size() && seed < 0; ++t)
    {
        const auto& tri = mesh.triangles[t];
        if (mesh.vertices[tri[0]].z == 10.0 && mesh.vertices[tri[1]].z == 10.0 && mesh.vertices[tri[2]].z == 10.0)
            seed = static_cast<int>(t);
    }
    REQUIRE(seed >= 0);
    const std::vector<int> area = GrowFlatArea(mesh, neighbours, seed, 10.0, 0.5);
    CHECK(area.size() == 8 * 8 * 2);

    Feature plane;
    double rms = 1.0;
    REQUIRE(FitPlane(mesh, area, plane, &rms));
    CHECK(plane.direction.z == doctest::Approx(1.0));
    CHECK(plane.point.z == doctest::Approx(10.0));
    CHECK(rms < 1e-9);
    CHECK(plane.halfWidth > 40.0);
}

TEST_CASE("3-2-1 alignment squares a turned, moved box onto the origin")
{
    Mesh mesh = BoxMesh(40.0, 20.0, 10.0, 6);
    TransformMesh(mesh, Skew());
    OrientedBox box = FitOrientedBox(mesh);

    const Feature xy = Plane({}, { 0, 0, 1 });
    const Feature yz = Plane({}, { 1, 0, 0 });
    const Feature zx = Plane({}, { 0, 1, 0 });
    AlignState state;
    std::string message;

    // Step 1: the box's thin direction's centre plane onto XY.
    Transform move;
    REQUIRE(AlignStep(Named(BoxFeatures(box), "Box plane C"), xy, false, AxisToPlane::Square, state, move, message));
    TransformMesh(mesh, move);
    box.ApplyTransform(move);
    CHECK(state.step == 1);

    // Step 2: the long direction's centre plane onto YZ, turning only about Z.
    REQUIRE(AlignStep(Named(BoxFeatures(box), "Box plane A"), yz, false, AxisToPlane::Square, state, move, message));
    TransformMesh(mesh, move);
    box.ApplyTransform(move);
    CHECK(state.step == 2);

    // Step 3: the middle direction's centre plane onto ZX, sliding only.
    REQUIRE(AlignStep(Named(BoxFeatures(box), "Box plane B"), zx, false, AxisToPlane::Square, state, move, message));
    TransformMesh(mesh, move);
    box.ApplyTransform(move);
    CHECK(state.step == 3);

    const Box3 bounds = Bounds(mesh);
    CHECK(bounds.low.x == doctest::Approx(-40.0));
    CHECK(bounds.high.x == doctest::Approx(40.0));
    CHECK(bounds.low.y == doctest::Approx(-20.0));
    CHECK(bounds.high.y == doctest::Approx(20.0));
    CHECK(bounds.low.z == doctest::Approx(-10.0));
    CHECK(bounds.high.z == doctest::Approx(10.0));

    // A fourth step is refused.
    CHECK_FALSE(AlignStep(Named(BoxFeatures(box), "Box plane B"), zx, false, AxisToPlane::Square, state, move, message));
}

TEST_CASE("alignment refuses a mismatch and a second plane parallel to the first")
{
    Mesh mesh = BoxMesh(40.0, 20.0, 10.0, 2);
    const OrientedBox box = FitOrientedBox(mesh);
    AlignState state;
    std::string message;
    Transform move;

    Feature axis;
    axis.kind = Feature::Kind::Axis;
    axis.direction = { 0, 0, 1 };
    CHECK_FALSE(AlignStep(Named(BoxFeatures(box), "Box plane C"), axis, false, AxisToPlane::Square, state, move, message));
    CHECK(state.step == 0);

    REQUIRE(AlignStep(Named(BoxFeatures(box), "Box plane C"), Plane({}, { 0, 0, 1 }), false, AxisToPlane::Square, state, move, message));
    CHECK_FALSE(AlignStep(Named(BoxFeatures(box), "Box plane C"), Plane({}, { 0, 0, 1 }), false, AxisToPlane::Square, state, move,
                          message));
    CHECK(state.step == 1);
}

TEST_CASE("flipping turns the scan over instead of the short way")
{
    Mesh mesh = BoxMesh(40.0, 20.0, 10.0, 2);
    const OrientedBox box = FitOrientedBox(mesh);
    AlignState state;
    std::string message;
    Transform move;
    // Box plane C's normal is +Z or -Z; onto XY flipped, it must end the other way.
    const Feature c = Named(BoxFeatures(box), "Box plane C");
    REQUIRE(AlignStep(c, Plane({}, { 0, 0, 1 }), true, AxisToPlane::Square, state, move, message));
    const Point3 after = move.ApplyDirection(c.direction);
    CHECK(Dot(after, c.direction) == doctest::Approx(-1.0));
}

TEST_CASE("the fitted box sits on a lopsided part's faces, where the principal directions would tilt")
{
    // A 80 x 40 x 20 block with a 10 mm cube stuck on one corner of its top.
    Mesh mesh = BoxMesh(40.0, 20.0, 10.0, 4);
    Mesh lump = BoxMesh(5.0, 5.0, 5.0, 2);
    TransformMesh(lump, Transform::Translation({ 35.0, 15.0, 15.0 }));
    const int offset = static_cast<int>(mesh.vertices.size());
    mesh.vertices.insert(mesh.vertices.end(), lump.vertices.begin(), lump.vertices.end());
    for (auto tri : lump.triangles)
        mesh.triangles.push_back({ tri[0] + offset, tri[1] + offset, tri[2] + offset });

    for (const Transform& placed : { Transform(), Skew() })
    {
        Mesh moved = mesh;
        TransformMesh(moved, placed);
        const OrientedBox box = FitOrientedBox(moved);
        CHECK(Parallel(box.axes[0], placed.ApplyDirection({ 1, 0, 0 })));
        CHECK(Parallel(box.axes[1], placed.ApplyDirection({ 0, 1, 0 })));
        CHECK(Parallel(box.axes[2], placed.ApplyDirection({ 0, 0, 1 })));
        CHECK(box.halfSize[0] == doctest::Approx(40.0));
        CHECK(box.halfSize[1] == doctest::Approx(20.0));
        CHECK(box.halfSize[2] == doctest::Approx(15.0));
        CHECK(Length(box.centre - placed.Apply({ 0.0, 0.0, 5.0 })) < 1e-9);
    }
}

// Skipped unless asked for: set SCANTOALIBRE_STL to a scan and run
//   ScanCoreTests.exe -tc="fitted box of a real scan*" --no-skip
TEST_CASE("fitted box of a real scan" * doctest::skip())
{
    char* value = nullptr;
    size_t length = 0;
    REQUIRE(_dupenv_s(&value, &length, "SCANTOALIBRE_STL") == 0);
    REQUIRE(value != nullptr);
    const std::string path(value);
    free(value);
    Mesh mesh;
    std::string message;
    REQUIRE(ReadStl(path, mesh, message));
    const auto t0 = std::chrono::steady_clock::now();
    const OrientedBox box = FitOrientedBox(mesh);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    MESSAGE("box " << 2 * box.halfSize[0] << " x " << 2 * box.halfSize[1] << " x " << 2 * box.halfSize[2]
                   << " in " << ms << " ms; axes (" << box.axes[0].x << ", " << box.axes[0].y << ", " << box.axes[0].z
                   << "), (" << box.axes[1].x << ", " << box.axes[1].y << ", " << box.axes[1].z << "), ("
                   << box.axes[2].x << ", " << box.axes[2].y << ", " << box.axes[2].z << ")");
}

TEST_CASE("the scan's frame features follow every move of the scan")
{
    const double eps = 1e-9;
    Mesh mesh = BoxMesh(30, 20, 10, 2);
    for (Point3& p : mesh.vertices)
        p = p + Point3{ 100, 0, 0 };            // the scan's box well away from its own origin

    // Moves as Orient makes them, each applied to the mesh and to the frame.
    const Transform moves[3] = { Transform::Rotation({ 0, 0, 1 }, kPi / 2, { 0, 0, 0 }),
                                 Transform::Translation({ 5, -7, 11 }),
                                 Transform::Rotation({ 1, 0, 0 }, kPi / 2, { 5, 5, 5 }) };
    Transform frame;
    for (const Transform& move : moves)
    {
        TransformMesh(mesh, move);
        frame = frame.Then(move);
    }
    const OrientedBox box = FitOrientedBox(mesh);
    const std::vector<Feature> features = FrameFeatures(frame, box);
    REQUIRE(features.size() == kFrameFeatureCount);

    // The file's origin and axes, moved the same way.
    Point3 origin = { 0, 0, 0 }, x = { 1, 0, 0 }, y = { 0, 1, 0 }, z = { 0, 0, 1 };
    for (const Transform& move : moves)
    {
        origin = move.Apply(origin);
        x = move.ApplyDirection(x);
        y = move.ApplyDirection(y);
        z = move.ApplyDirection(z);
    }
    CHECK(features[0].name == "Scan XY plane");
    CHECK(features[1].name == "Scan YZ plane");
    CHECK(features[2].name == "Scan ZX plane");
    CHECK(features[6].name == "Scan origin");
    CHECK(features[6].kind == Feature::Kind::Point);
    CHECK(Length(features[6].point - origin) < eps);

    const Point3 normals[3] = { z, x, y };
    for (int k = 0; k < 3; ++k)
    {
        const Feature& plane = features[k];
        CHECK(plane.kind == Feature::Kind::Plane);
        CHECK(Length(plane.direction - normals[k]) < eps);
        CHECK(std::fabs(Dot(plane.point - origin, plane.direction)) < eps);      // on the plane through the origin
        // Drawn by the scan: its point is the box's centre moved onto the plane.
        const Point3 off = box.centre - plane.point;
        CHECK(Length(off - plane.direction * Dot(off, plane.direction)) < eps);
    }
    const Point3 axes[3] = { x, y, z };
    for (int k = 0; k < 3; ++k)
    {
        const Feature& axis = features[3 + k];
        CHECK(axis.kind == Feature::Kind::Axis);
        CHECK(Length(axis.direction - axes[k]) < eps);
        const Point3 off = axis.point - origin;
        CHECK(Length(off - axis.direction * Dot(off, axis.direction)) < eps);    // on the axis through the origin
        CHECK(std::fabs(Dot(box.centre - axis.point, axis.direction)) < eps);   // level with the box's centre
    }

    // Scaling keeps the directions unit length.
    const Transform scaled = frame.Then(Transform::Scaling(25.4, { 0, 0, 0 }));
    for (const Feature& f : FrameFeatures(scaled, box))
        if (f.kind != Feature::Kind::Point)
            CHECK(std::fabs(Length(f.direction) - 1.0) < eps);
}
