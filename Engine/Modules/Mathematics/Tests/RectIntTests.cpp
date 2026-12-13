#include "Mathematics/RectInt.h"

#include <gtest/gtest.h>

using GameEngine::Mathematics::RectInt;

TEST(RectIntTests, ContainsTheLeftAndTopEdgesButNotTheRightAndBottomEdges)
{
    const RectInt rect{10, 20, 30, 40};
    EXPECT_EQ(rect.Right(), 40);
    EXPECT_EQ(rect.Bottom(), 60);
    EXPECT_TRUE(rect.Contains(10, 20));
    EXPECT_TRUE(rect.Contains(39, 59));
    EXPECT_FALSE(rect.Contains(40, 30));
    EXPECT_FALSE(rect.Contains(20, 60));
    EXPECT_FALSE(rect.Contains(9, 30));
    EXPECT_FALSE(RectInt{}.Contains(0, 0));
}

TEST(RectIntTests, EqualityComparesEveryField)
{
    EXPECT_EQ((RectInt{1, 2, 3, 4}), (RectInt{1, 2, 3, 4}));
    EXPECT_NE((RectInt{1, 2, 3, 4}), (RectInt{9, 2, 3, 4}));
    EXPECT_NE((RectInt{1, 2, 3, 4}), (RectInt{1, 9, 3, 4}));
    EXPECT_NE((RectInt{1, 2, 3, 4}), (RectInt{1, 2, 9, 4}));
    EXPECT_NE((RectInt{1, 2, 3, 4}), (RectInt{1, 2, 3, 9}));
}

TEST(RectIntTests, IntersectionHoldsTheCellsBothRectsHold)
{
    EXPECT_EQ((RectInt{0, 0, 10, 10}.Intersection(RectInt{5, 2, 10, 4})), (RectInt{5, 2, 5, 4}));
    EXPECT_TRUE((RectInt{0, 0, 10, 10}.Intersection(RectInt{10, 0, 5, 5})).IsEmpty())
        << "rects that share only an edge hold no common cell";
    EXPECT_TRUE((RectInt{0, 0, 10, 10}.Intersection(RectInt{})).IsEmpty());
    EXPECT_FALSE((RectInt{0, 0, 1, 1}).IsEmpty());
}
