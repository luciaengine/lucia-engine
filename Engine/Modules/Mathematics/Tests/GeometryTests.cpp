#include "Mathematics/Geometry.h"

#include <gtest/gtest.h>

#include <cmath>
#include <optional>
#include <vector>

using GameEngine::Mathematics::AABB;
using GameEngine::Mathematics::IntersectRaySphere;
using GameEngine::Mathematics::PointInPolygon;
using GameEngine::Mathematics::Ray3D;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector4;

namespace
{
Ray3D RayAlongZ(float originZ)
{
    Ray3D ray;
    ray.origin = Vector3(0.0f, 0.0f, originZ);
    ray.direction = Vector3(0.0f, 0.0f, 1.0f);
    return ray;
}
} // namespace

TEST(GeometryTests, AabbCornerIndexBitsSelectTheMaxOnEachAxis)
{
    const AABB box{Vector3(-1.0f, -2.0f, -3.0f), Vector3(4.0f, 5.0f, 6.0f)};
    const auto corners = box.Corners();
    for (int i = 0; i < 8; ++i)
    {
        EXPECT_EQ(corners[i].x, (i & 1) ? 4.0f : -1.0f) << "corner " << i;
        EXPECT_EQ(corners[i].y, (i & 2) ? 5.0f : -2.0f) << "corner " << i;
        EXPECT_EQ(corners[i].z, (i & 4) ? 6.0f : -3.0f) << "corner " << i;
    }
}

TEST(GeometryTests, RaySphereHitsTheNearSurfaceFromOutside)
{
    float t = -1.0f;
    ASSERT_TRUE(IntersectRaySphere(RayAlongZ(-10.0f), Vector3(0.0f, 0.0f, 0.0f), 2.0f, t));
    EXPECT_FLOAT_EQ(t, 8.0f);
}

TEST(GeometryTests, RaySphereHitsTheFarSurfaceFromInside)
{
    float t = -1.0f;
    ASSERT_TRUE(IntersectRaySphere(RayAlongZ(0.0f), Vector3(0.0f, 0.0f, 0.0f), 2.0f, t));
    EXPECT_FLOAT_EQ(t, 2.0f);
}

TEST(GeometryTests, RaySphereMissesASphereBesideOrBehindTheRay)
{
    float t = -1.0f;
    EXPECT_FALSE(IntersectRaySphere(RayAlongZ(-10.0f), Vector3(3.0f, 0.0f, 0.0f), 2.0f, t));
    EXPECT_FALSE(IntersectRaySphere(RayAlongZ(10.0f), Vector3(0.0f, 0.0f, 0.0f), 2.0f, t));
    EXPECT_FLOAT_EQ(t, -1.0f);
}

TEST(GeometryTests, PointInPolygonFollowsTheEvenOddRuleOnAConcaveOutline)
{
    // An L: the square [0,2]x[0,2] with its top-right quarter cut away.
    const std::vector<Vector2> outline = {
        {0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 2.0f}, {0.0f, 2.0f}};
    EXPECT_TRUE(PointInPolygon(Vector2(0.5f, 0.5f), outline));
    EXPECT_TRUE(PointInPolygon(Vector2(1.5f, 0.5f), outline));
    EXPECT_TRUE(PointInPolygon(Vector2(0.5f, 1.5f), outline));
    EXPECT_FALSE(PointInPolygon(Vector2(1.5f, 1.5f), outline));
    EXPECT_FALSE(PointInPolygon(Vector2(3.0f, 0.5f), outline));
    // Left of the outline: the ray to +x crosses two edges.
    EXPECT_FALSE(PointInPolygon(Vector2(-1.0f, 0.5f), outline));
}

TEST(GeometryTests, PointInPolygonBoundaryIsHalfOpenUnderEitherWinding)
{
    // The square [0,2]x[0,2]: the left and bottom edges are inside, the right and top edges
    // outside, so two polygons sharing an edge never both claim a point on it.
    const std::vector<Vector2> counterClockwise = {{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}};
    const std::vector<Vector2> clockwise = {{0.0f, 0.0f}, {0.0f, 2.0f}, {2.0f, 2.0f}, {2.0f, 0.0f}};
    for (const std::vector<Vector2>* square : {&counterClockwise, &clockwise})
    {
        EXPECT_TRUE(PointInPolygon(Vector2(1.0f, 1.0f), *square));
        EXPECT_TRUE(PointInPolygon(Vector2(0.0f, 1.0f), *square));
        EXPECT_TRUE(PointInPolygon(Vector2(1.0f, 0.0f), *square));
        EXPECT_FALSE(PointInPolygon(Vector2(2.0f, 1.0f), *square));
        EXPECT_FALSE(PointInPolygon(Vector2(1.0f, 2.0f), *square));
        EXPECT_TRUE(PointInPolygon(Vector2(0.0f, 0.0f), *square));
        EXPECT_FALSE(PointInPolygon(Vector2(2.0f, 0.0f), *square));
        EXPECT_FALSE(PointInPolygon(Vector2(2.0f, 2.0f), *square));
        EXPECT_FALSE(PointInPolygon(Vector2(0.0f, 2.0f), *square));
    }

    // Inside the bounding box of a triangle but past its hypotenuse.
    const std::vector<Vector2> triangle = {{0.0f, 0.0f}, {4.0f, 0.0f}, {0.0f, 4.0f}};
    EXPECT_FALSE(PointInPolygon(Vector2(3.0f, 3.0f), triangle));
    EXPECT_FALSE(PointInPolygon(Vector2(2.0f, 2.0f), triangle));
}

TEST(GeometryTests, PointInPolygonDegenerateOutlinesContainNothing)
{
    EXPECT_FALSE(PointInPolygon(Vector2(0.0f, 0.0f), std::vector<Vector2>{}));
    EXPECT_FALSE(PointInPolygon(Vector2(0.0f, 0.0f), std::vector<Vector2>{{0.0f, 0.0f}}));
    EXPECT_FALSE(PointInPolygon(Vector2(1.0f, 1.0f), std::vector<Vector2>{{0.0f, 0.0f}, {2.0f, 2.0f}}));
    const std::vector<Vector2> collinear = {{0.0f, 0.0f}, {1.0f, 1.0f}, {2.0f, 2.0f}};
    EXPECT_FALSE(PointInPolygon(Vector2(1.0f, 1.0f), collinear));
    EXPECT_FALSE(PointInPolygon(Vector2(0.5f, 0.6f), collinear));
    const std::vector<Vector2> collapsed = {{1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 1.0f}};
    EXPECT_FALSE(PointInPolygon(Vector2(1.0f, 1.0f), collapsed));
}

TEST(GeometryTests, AabbIntersectionIsTheOverlapAndEmptyWhenDisjoint)
{
    const AABB a{{0.0f, 0.0f, 0.0f}, {4.0f, 2.0f, 2.0f}};
    const AABB b{{1.0f, -1.0f, 1.0f}, {6.0f, 1.0f, 3.0f}};
    const AABB overlap = AABB::Intersection(a, b);
    EXPECT_FALSE(overlap.IsEmpty());
    EXPECT_FLOAT_EQ(overlap.min.x, 1.0f);
    EXPECT_FLOAT_EQ(overlap.min.y, 0.0f);
    EXPECT_FLOAT_EQ(overlap.min.z, 1.0f);
    EXPECT_FLOAT_EQ(overlap.max.x, 4.0f);
    EXPECT_FLOAT_EQ(overlap.max.y, 1.0f);
    EXPECT_FLOAT_EQ(overlap.max.z, 2.0f);

    // Apart on one axis only is still apart, and the result is Empty() itself,
    // which adds nothing when expanded into: an inverted finite box would pull
    // the box it is expanded into toward it.
    const AABB beside{{0.0f, 0.0f, 2.5f}, {4.0f, 2.0f, 3.0f}};
    EXPECT_TRUE(AABB::Intersection(a, beside).IsEmpty());
    AABB grown = b;
    grown.Expand(AABB::Intersection(a, beside));
    EXPECT_FLOAT_EQ(grown.min.x, b.min.x);
    EXPECT_FLOAT_EQ(grown.min.y, b.min.y);
    EXPECT_FLOAT_EQ(grown.min.z, b.min.z);
    EXPECT_FLOAT_EQ(grown.max.x, b.max.x);
    EXPECT_FLOAT_EQ(grown.max.y, b.max.y);
    EXPECT_FLOAT_EQ(grown.max.z, b.max.z);
    EXPECT_TRUE(AABB::Intersection(a, AABB::Empty()).IsEmpty());
    // Touching faces share a plane of points.
    const AABB touching{{4.0f, 0.0f, 0.0f}, {5.0f, 2.0f, 2.0f}};
    EXPECT_FALSE(AABB::Intersection(a, touching).IsEmpty());
}

TEST(GeometryTests, AabbInflateMovesEveryFaceOutAndKeepsAnEmptyBoxEmpty)
{
    AABB box{{0.0f, 0.0f, 0.0f}, {1.0f, 2.0f, 3.0f}};
    box.Inflate(Vector3(0.5f, 1.0f, 0.25f));
    EXPECT_FLOAT_EQ(box.min.x, -0.5f);
    EXPECT_FLOAT_EQ(box.min.y, -1.0f);
    EXPECT_FLOAT_EQ(box.min.z, -0.25f);
    EXPECT_FLOAT_EQ(box.max.x, 1.5f);
    EXPECT_FLOAT_EQ(box.max.y, 3.0f);
    EXPECT_FLOAT_EQ(box.max.z, 3.25f);

    AABB empty = AABB::Empty();
    empty.Inflate(Vector3(10.0f, 10.0f, 10.0f));
    EXPECT_TRUE(empty.IsEmpty());
}

TEST(GeometryTests, PolygonAreaIsSignedByWindingAndHalfTheDoubledSum)
{
    const std::vector<Vector2> counterClockwise = {{0.0f, 0.0f}, {4.0f, 0.0f}, {4.0f, 3.0f}, {0.0f, 3.0f}};
    const std::vector<Vector2> clockwise(counterClockwise.rbegin(), counterClockwise.rend());
    EXPECT_FLOAT_EQ(GameEngine::Mathematics::PolygonDoubledSignedArea(counterClockwise), 24.0f);
    EXPECT_FLOAT_EQ(GameEngine::Mathematics::PolygonDoubledSignedArea(clockwise), -24.0f);
}

// A 2 m square 30 km from the origin: absolute shoelace products there are 9e8 m², whose float
// rounding swamps the 4 m² the square holds.
TEST(GeometryTests, PolygonAreaFarFromTheOriginKeepsItsPrecision)
{
    const std::vector<Vector2> square = {{30000.0f, 30000.0f}, {30002.0f, 30000.0f}, {30002.0f, 30002.0f},
                                         {30000.0f, 30002.0f}};
    EXPECT_NEAR(GameEngine::Mathematics::PolygonDoubledSignedArea(square), 8.0f, 0.08f);
}

TEST(GeometryTests, SegmentsIntersectWhenTheyCrossOrTouchAndNotWhenApart)
{
    using GameEngine::Mathematics::SegmentsIntersect;
    EXPECT_TRUE(SegmentsIntersect({0.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}, {2.0f, 0.0f}));
    EXPECT_TRUE(SegmentsIntersect({0.0f, 0.0f}, {2.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 3.0f})); // a T
    EXPECT_TRUE(SegmentsIntersect({0.0f, 0.0f}, {2.0f, 0.0f}, {1.0f, 0.0f}, {3.0f, 0.0f})); // collinear overlap
    EXPECT_FALSE(SegmentsIntersect({0.0f, 0.0f}, {2.0f, 0.0f}, {3.0f, 0.0f}, {4.0f, 0.0f}));
    EXPECT_FALSE(SegmentsIntersect({0.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 1.0f}, {1.0f, 2.0f}));
}

TEST(GeometryTests, SegmentIntersectionFractionsLocatesTheCrossingOnBothSegments)
{
    using GameEngine::Mathematics::SegmentIntersectionFractions;
    const std::optional<Vector2> cross = SegmentIntersectionFractions({0.0f, 0.0f}, {4.0f, 0.0f}, {1.0f, -1.0f}, {1.0f, 3.0f});
    ASSERT_TRUE(cross.has_value());
    EXPECT_FLOAT_EQ(cross->x, 0.25f);
    EXPECT_FLOAT_EQ(cross->y, 0.25f);
    const std::optional<Vector2> atEnd = SegmentIntersectionFractions({0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, -1.0f}, {2.0f, 1.0f});
    ASSERT_TRUE(atEnd.has_value());
    EXPECT_FLOAT_EQ(atEnd->x, 1.0f);
    EXPECT_FALSE(SegmentIntersectionFractions({0.0f, 0.0f}, {2.0f, 0.0f}, {1.0f, 0.0f}, {3.0f, 0.0f}).has_value()); // collinear
    EXPECT_FALSE(SegmentIntersectionFractions({0.0f, 0.0f}, {2.0f, 0.0f}, {3.0f, -1.0f}, {3.0f, 1.0f}).has_value()); // apart
}

TEST(GeometryTests, GroundDistanceIgnoresHeight)
{
    using GameEngine::Mathematics::GroundDistance;
    using GameEngine::Mathematics::GroundPoint;
    EXPECT_EQ(GroundPoint(Vector3(1.0f, 7.0f, -2.0f)), Vector2(1.0f, -2.0f));
    EXPECT_FLOAT_EQ(GroundDistance(Vector3(0.0f, 0.0f, 0.0f), Vector3(3.0f, 100.0f, 4.0f)), 5.0f);
}

// Two exact positions 300 km out keep their ground distance: on X their ends round to the 32-bit grid
// in opposite directions there. Two 32-bit values give the bits of the Vector3 form.
TEST(GeometryTests, GroundDistanceOfWorldPositionsSubtractsInDouble)
{
    using GameEngine::Mathematics::GroundDistance;
    using GameEngine::Mathematics::WorldPosition;
    const WorldPosition far{300000.012, 2.0, 299999.987};
    EXPECT_FLOAT_EQ(GroundDistance(far, WorldPosition{far.X + 3.02, 100.0, far.Z + 4.0}),
                    static_cast<float>(std::hypot(3.02, 4.0)));
    const Vector3 a(1000.3f, 0.7f, -2000.9f);
    const Vector3 b(-15.1f, 3.0f, 812.6f);
    EXPECT_EQ(GroundDistance(WorldPosition::FromVector3(a), WorldPosition::FromVector3(b)), GroundDistance(a, b));
}

TEST(GeometryTests, ConvexHullKeepsTheCornersCounterClockwiseAndDropsInnerAndCollinearPoints)
{
    const std::vector<Vector2> points = {{1.0f, 1.0f}, {0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f},
                                         {0.0f, 2.0f}, {1.0f, 0.0f}, {2.0f, 2.0f}};
    const std::vector<Vector2> hull = GameEngine::Mathematics::ConvexHull(points);
    ASSERT_EQ(hull.size(), 4u);
    const Vector2 expected[] = {{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}};
    for (size_t i = 0; i < 4; ++i)
    {
        EXPECT_EQ(hull[i].x, expected[i].x) << i;
        EXPECT_EQ(hull[i].y, expected[i].y) << i;
    }
    EXPECT_GT(GameEngine::Mathematics::PolygonDoubledSignedArea(hull), 0.0f);
}

TEST(GeometryTests, ClosestPointOnTriangleResolvesFaceEdgeAndCornerRegions)
{
    using GameEngine::Mathematics::ClosestPointOnTriangle;
    const Vector3 a(0.0f, 0.0f, 0.0f);
    const Vector3 b(2.0f, 0.0f, 0.0f);
    const Vector3 c(0.0f, 0.0f, 2.0f);
    const auto expectNear = [](const Vector3& got, const Vector3& want) {
        EXPECT_NEAR(got.x, want.x, 1e-6f);
        EXPECT_NEAR(got.y, want.y, 1e-6f);
        EXPECT_NEAR(got.z, want.z, 1e-6f);
    };
    expectNear(ClosestPointOnTriangle(Vector3(0.5f, 3.0f, 0.5f), a, b, c), Vector3(0.5f, 0.0f, 0.5f));
    expectNear(ClosestPointOnTriangle(Vector3(1.0f, 1.0f, -4.0f), a, b, c), Vector3(1.0f, 0.0f, 0.0f));
    expectNear(ClosestPointOnTriangle(Vector3(2.0f, 0.0f, 2.0f), a, b, c), Vector3(1.0f, 0.0f, 1.0f));
    expectNear(ClosestPointOnTriangle(Vector3(-1.0f, -1.0f, -1.0f), a, b, c), a);
    expectNear(ClosestPointOnTriangle(Vector3(5.0f, 0.0f, -1.0f), a, b, c), b);
    expectNear(ClosestPointOnTriangle(Vector3(-1.0f, 0.0f, 5.0f), a, b, c), c);
}

TEST(GeometryTests, ClosestPointOnCollinearTriangleLiesOnItsSpan)
{
    using GameEngine::Mathematics::ClosestPointOnTriangle;
    const Vector3 a(0.0f, 0.0f, 0.0f);
    const Vector3 b(1.0f, 0.0f, 0.0f);
    const Vector3 c(3.0f, 0.0f, 0.0f);
    const Vector3 nearest = ClosestPointOnTriangle(Vector3(2.0f, 1.0f, 0.0f), a, b, c);
    EXPECT_NEAR(nearest.x, 2.0f, 1e-6f);
    EXPECT_NEAR(nearest.y, 0.0f, 1e-6f);
    EXPECT_NEAR(nearest.z, 0.0f, 1e-6f);
}

TEST(GeometryTests, ClosestPointOnTriangleWithCoincidentCornersLiesOnItsEdge)
{
    using GameEngine::Mathematics::ClosestPointOnTriangle;
    const Vector3 a(0.0f, 0.0f, 0.0f);
    const Vector3 c(2.0f, 0.0f, 0.0f);
    const Vector3 nearest = ClosestPointOnTriangle(Vector3(1.0f, 1.0f, 0.0f), a, a, c);
    EXPECT_NEAR(nearest.x, 1.0f, 1e-6f);
    EXPECT_NEAR(nearest.y, 0.0f, 1e-6f);
    EXPECT_NEAR(nearest.z, 0.0f, 1e-6f);
}

TEST(GeometryTests, ClosestPointOnSegmentClampsToTheEnds)
{
    using GameEngine::Mathematics::ClosestPointOnSegment;
    const Vector3 a(0.0f, 0.0f, 0.0f);
    const Vector3 b(0.0f, 4.0f, 0.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector3(1.0f, 2.0f, 0.0f), a, b).y, 2.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector3(1.0f, -3.0f, 0.0f), a, b).y, 0.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector3(1.0f, 9.0f, 0.0f), a, b).y, 4.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector3(1.0f, 9.0f, 0.0f), a, a).y, 0.0f);
}

TEST(GeometryTests, ClosestPointOnSegmentOnThePlaneClampsToTheEnds)
{
    using GameEngine::Mathematics::ClosestPointOnSegment;
    using GameEngine::Mathematics::Vector2;
    const Vector2 a(0.0f, 0.0f);
    const Vector2 b(4.0f, 0.0f);
    const Vector2 middle = ClosestPointOnSegment(Vector2(2.0f, 3.0f), a, b);
    EXPECT_FLOAT_EQ(middle.x, 2.0f);
    EXPECT_FLOAT_EQ(middle.y, 0.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector2(-3.0f, 1.0f), a, b).x, 0.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector2(9.0f, -1.0f), a, b).x, 4.0f);
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector2(9.0f, 1.0f), a, a).x, 0.0f);
}

TEST(GeometryTests, DistanceToSegmentOnThePlaneIsToTheNearestPointOfTheSegment)
{
    using GameEngine::Mathematics::DistanceToSegment;
    using GameEngine::Mathematics::Vector2;
    const Vector2 a(0.0f, 0.0f);
    const Vector2 b(4.0f, 0.0f);
    EXPECT_FLOAT_EQ(DistanceToSegment(Vector2(2.0f, 3.0f), a, b), 3.0f);
    EXPECT_FLOAT_EQ(DistanceToSegment(Vector2(7.0f, 4.0f), a, b), 5.0f) << "past the end, to the end";
}

TEST(GeometryTests, LerpBlendsTheEndpointsAndDoesNotClamp)
{
    using GameEngine::Mathematics::Lerp;
    const Vector3 a(1.0f, -2.0f, 3.0f);
    const Vector3 b(5.0f, 2.0f, -1.0f);
    EXPECT_FLOAT_EQ(Lerp(a, b, 0.0f).x, 1.0f);
    EXPECT_FLOAT_EQ(Lerp(a, b, 1.0f).z, -1.0f);
    const Vector3 middle = Lerp(a, b, 0.5f);
    EXPECT_FLOAT_EQ(middle.x, 3.0f);
    EXPECT_FLOAT_EQ(middle.y, 0.0f);
    EXPECT_FLOAT_EQ(middle.z, 1.0f);
    EXPECT_FLOAT_EQ(Lerp(a, b, 1.5f).y, 4.0f);
    EXPECT_FLOAT_EQ(Lerp(a, b, -0.5f).z, 5.0f);
}

TEST(GeometryTests, LerpOnThePlaneBlendsTheEndpointsAndDoesNotClamp)
{
    using GameEngine::Mathematics::Lerp;
    const Vector2 a(1.0f, -2.0f);
    const Vector2 b(5.0f, 2.0f);
    EXPECT_EQ(Lerp(a, b, 0.0f), a);
    EXPECT_EQ(Lerp(a, b, 1.0f), b);
    EXPECT_EQ(Lerp(a, b, 0.5f), Vector2(3.0f, 0.0f));
    EXPECT_EQ(Lerp(a, b, 1.5f), Vector2(7.0f, 4.0f));
    EXPECT_EQ(Lerp(a, b, -0.5f), Vector2(-1.0f, -4.0f));
}

TEST(GeometryTests, LerpOfFourComponentsBlendsEveryComponentAndDoesNotClamp)
{
    using GameEngine::Mathematics::Lerp;
    const Vector4 a(1.0f, -2.0f, 3.0f, 0.0f);
    const Vector4 b(5.0f, 2.0f, -1.0f, 1.0f);
    const Vector4 middle = Lerp(a, b, 0.5f);
    EXPECT_FLOAT_EQ(middle.x, 3.0f);
    EXPECT_FLOAT_EQ(middle.y, 0.0f);
    EXPECT_FLOAT_EQ(middle.z, 1.0f);
    EXPECT_FLOAT_EQ(middle.w, 0.5f);
    EXPECT_FLOAT_EQ(Lerp(a, b, 0.0f).w, 0.0f);
    EXPECT_FLOAT_EQ(Lerp(a, b, 1.0f).x, 5.0f);
    EXPECT_FLOAT_EQ(Lerp(a, b, 1.5f).w, 1.5f);
}

TEST(GeometryTests, ClosestSegmentParameterProjectsOntoTheSegmentAndClampsToItsEnds)
{
    using GameEngine::Mathematics::ClosestSegmentParameter;
    EXPECT_FLOAT_EQ(ClosestSegmentParameter({0.0f, 0.0f}, {4.0f, 0.0f}, {1.0f, 3.0f}), 0.25f);
    EXPECT_FLOAT_EQ(ClosestSegmentParameter({0.0f, 0.0f}, {4.0f, 0.0f}, {-2.0f, 1.0f}), 0.0f);
    EXPECT_FLOAT_EQ(ClosestSegmentParameter({0.0f, 0.0f}, {4.0f, 0.0f}, {9.0f, -1.0f}), 1.0f);
    EXPECT_FLOAT_EQ(ClosestSegmentParameter({1.0f, 1.0f}, {1.0f, 1.0f}, {5.0f, 5.0f}), 0.0f);
}

TEST(GeometryTests, LargeTriangleContainsItsInteriorInEitherWinding)
{
    std::array<Vector2, 3> triangle{{{0, 0}, {1e30f, 1e30f}, {0, 1e30f}}};
    for (int winding = 0; winding < 2; ++winding)
    {
        EXPECT_TRUE(PointInPolygon({2.5e29f, 5e29f}, triangle));
        EXPECT_FALSE(PointInPolygon({7.5e29f, 5e29f}, triangle));
        std::swap(triangle[0], triangle[2]);
    }
}

TEST(GeometryTests, ThinTriangleKeepsItsSignedArea)
{
    const std::array<Vector2, 3> triangle{{{0, 0}, {8192, 8191}, {8193, 8192}}};
    EXPECT_EQ(GameEngine::Mathematics::PolygonDoubledSignedArea(triangle), 1.0f);
}

TEST(GeometryTests, ConvexHullKeepsANoncollinearCorner)
{
    const std::array<Vector2, 3> triangle{{{0, 0}, {8192, 8191}, {8193, 8192}}};
    EXPECT_EQ(GameEngine::Mathematics::ConvexHull(triangle).size(), 3u);
}

TEST(GeometryTests, NearbySegmentsOnTheSameSideDoNotTouch)
{
    EXPECT_FALSE(GameEngine::Mathematics::SegmentsIntersect({0, 0}, {8193, 8192}, {8192, 8191}, {8192, 8190}));
}

TEST(GeometryTests, CrossingLargeSegmentsReturnFiniteFractions)
{
    const auto hit = GameEngine::Mathematics::SegmentIntersectionFractions({0, 0}, {1e30f, 1e30f},
                                                                            {0, 1e30f}, {1e30f, 0});
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit->x, 0.5f);
    EXPECT_EQ(hit->y, 0.5f);
}

TEST(GeometryTests, ProjectionWorksOnVeryShortAndVeryLongPlanarSegments)
{
    for (const float length : {1e-30f, 1e30f})
    {
        const Vector2 sample{length * 0.5f, 1.0f};
        EXPECT_EQ(GameEngine::Mathematics::ClosestSegmentParameter({}, {length, 0}, sample), 0.5f);
        EXPECT_EQ(GameEngine::Mathematics::ClosestPointOnSegment(sample, {}, {length, 0}).x, sample.x);
    }
}

TEST(GeometryTests, DistanceToSegmentKeepsRepresentableLargeDistances)
{
    EXPECT_EQ(GameEngine::Mathematics::DistanceToSegment({0.5f, 1e30f}, {0, 0}, {1, 0}), 1e30f);
}

TEST(GeometryTests, SegmentBoundsKeepTouchingAndDegenerateCases)
{
    using GameEngine::Mathematics::SegmentsIntersect;
    EXPECT_TRUE(SegmentsIntersect({0, 0}, {2, 0}, {2, 0}, {3, 0}));
    EXPECT_TRUE(SegmentsIntersect({0, 0}, {2, 0}, {1, 0}, {3, 0}));
    EXPECT_TRUE(SegmentsIntersect({1, 1}, {1, 1}, {0, 0}, {2, 2}));
    EXPECT_FALSE(SegmentsIntersect({0, 1}, {0, 1}, {0, 0}, {2, 2}));
    EXPECT_FALSE(SegmentsIntersect({0, 0}, {0, 0}, {1, 1}, {1, 1}));
}

TEST(GeometryTests, PartialInversionContributesNoPointsToUnion)
{
    const AABB inverted{{-100, 1, -100}, {100, -1, 100}};
    const AABB unit{{0, 0, 0}, {1, 1, 1}};
    auto merged = unit;
    merged.Expand(inverted);
    EXPECT_EQ(merged, unit);
    merged = inverted;
    merged.Expand(unit);
    EXPECT_EQ(merged, unit);
    merged = inverted;
    merged.Expand(Vector3{2, 2, 2});
    const AABB point{{2, 2, 2}, {2, 2, 2}};
    EXPECT_EQ(merged, point);
}

TEST(GeometryTests, FullWidthLineHasZeroSurfaceArea)
{
    constexpr float kMax = std::numeric_limits<float>::max();
    const AABB line{{-kMax, 0, 0}, {kMax, 0, 0}};
    EXPECT_EQ(line.SurfaceArea(), 0.0f);
}

TEST(GeometryTests, ExtremeCornersProduceFiniteCenterAndHalfExtents)
{
    constexpr float kMax = std::numeric_limits<float>::max();
    const auto box = GameEngine::Mathematics::BoundingBox::FromMinMax({kMax, -kMax, 0}, {kMax, kMax, 0});
    EXPECT_EQ(box.center.x, kMax);
    EXPECT_EQ(box.halfExtents.y, kMax);
}

TEST(GeometryTests, RadiusHandlesLargeAndSmallRepresentableLengths)
{
    GameEngine::Mathematics::BoundingBox box;
    for (float extent : {1e30f, 1e-30f})
    {
        box.halfExtents = {extent, 0, 0};
        EXPECT_EQ(box.Radius(), extent);
    }
}

TEST(GeometryTests, RayMissesAnInvertedSlab)
{
    const AABB inverted{{-1, -1, 2}, {1, 1, 1}};
    float entry = -1;
    float exit = -1;
    EXPECT_FALSE(IntersectRayAABB(RayAlongZ(0), inverted, entry, exit));
    EXPECT_EQ(entry, -1);
    EXPECT_EQ(exit, -1);
}

TEST(GeometryTests, ShallowRayCrossesADistantSlab)
{
    const AABB box{{1, -1, 0}, {2, 1, 3e9f}};
    auto ray = RayAlongZ(0);
    ray.direction.x = 1e-9f;
    float entry = -1;
    float exit = -1;
    ASSERT_TRUE(IntersectRayAABB(ray, box, entry, exit));
    EXPECT_FLOAT_EQ(entry, 1e9f);
    EXPECT_FLOAT_EQ(exit, 2e9f);
}

TEST(GeometryTests, DistantSphereDoesNotGrowToCoverAnOffsetRay)
{
    float distance = 0;
    EXPECT_FALSE(IntersectRaySphere(RayAlongZ(-100000), {2, 0, 0}, 1, distance));
}

TEST(GeometryTests, VectorInterpolationKeepsFiniteMidpoints)
{
    constexpr float kMax = std::numeric_limits<float>::max();
    EXPECT_EQ(Lerp(Vector2{-kMax, 0}, Vector2{kMax, 0}, 0.5f).x, 0);
    EXPECT_EQ(Lerp(Vector3{-kMax, 0, 0}, Vector3{kMax, 0, 0}, 0.5f).x, 0);
    EXPECT_EQ(Lerp(Vector4{-kMax, 0, 0, 0}, Vector4{kMax, 0, 0, 0}, 0.5f).x, 0);
}

TEST(GeometryTests, ShortSpatialSegmentKeepsItsInteriorProjection)
{
    EXPECT_FLOAT_EQ(ClosestPointOnSegment(Vector3{1e-25f, 1, 0}, {}, {2e-25f, 0, 0}).x, 1e-25f);
}

TEST(GeometryTests, PlanarSegmentReturnsItsAuthoredEndWhenClamped)
{
    EXPECT_EQ(ClosestPointOnSegment(Vector2{0, 0}, {1e9f, 0}, {1, 0}).x, 1);
}

TEST(GeometryTests, GroundDistanceKeepsRepresentableLargeAndSmallDistances)
{
    EXPECT_FLOAT_EQ(GroundDistance(Vector3{}, {1e20f, 8, 0}), 1e20f);
    EXPECT_FLOAT_EQ(GroundDistance(Vector3{}, {1e-25f, 8, 0}), 1e-25f);
}

TEST(GeometryTests, ScalingThePlaneEquationPreservesRayHits)
{
    using namespace GameEngine::Mathematics;
    float distance = 0;
    Vector3 point;
    ASSERT_TRUE(IntersectRayPlane(RayAlongZ(-2), Plane{{0, 0, 1e-8f}, 0}, distance, point));
    EXPECT_EQ(distance, 2);
    ASSERT_TRUE(IntersectRayPlane(RayAlongZ(-2), {}, {0, 0, 1e-8f}, distance, point));
    EXPECT_EQ(distance, 2);
}
