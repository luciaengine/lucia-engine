#include <gtest/gtest.h>

#include <limits>

#include "Mathematics/BezierCurve.h"
#include "Mathematics/Easing.h"
#include "Mathematics/Interpolation.h"

using namespace GameEngine::Math;

// ---------------------------------------------------------------------------
// Lerp
// ---------------------------------------------------------------------------

TEST(MathInterpolation, LerpAtZero)
{
    EXPECT_FLOAT_EQ(Lerp(0.0f, 10.0f, 0.0f), 0.0f);
}

TEST(MathInterpolation, LerpAtOne)
{
    EXPECT_FLOAT_EQ(Lerp(0.0f, 10.0f, 1.0f), 10.0f);
}

TEST(MathInterpolation, LerpAtHalf)
{
    EXPECT_FLOAT_EQ(Lerp(0.0f, 10.0f, 0.5f), 5.0f);
}

TEST(MathInterpolation, LerpNegativeValues)
{
    EXPECT_FLOAT_EQ(Lerp(-10.0f, 10.0f, 0.5f), 0.0f);
    EXPECT_FLOAT_EQ(Lerp(-20.0f, -10.0f, 0.5f), -15.0f);
}

// ---------------------------------------------------------------------------
// Clamp01
// ---------------------------------------------------------------------------

TEST(MathInterpolation, Clamp01BelowZero)
{
    EXPECT_FLOAT_EQ(Clamp01(-0.5f), 0.0f);
}

TEST(MathInterpolation, Clamp01AboveOne)
{
    EXPECT_FLOAT_EQ(Clamp01(1.5f), 1.0f);
}

TEST(MathInterpolation, Clamp01InRange)
{
    EXPECT_FLOAT_EQ(Clamp01(0.5f), 0.5f);
}

// ---------------------------------------------------------------------------
// SmoothStep
// ---------------------------------------------------------------------------

TEST(MathInterpolation, SmoothStepAtEdges)
{
    EXPECT_FLOAT_EQ(SmoothStep(0.0f, 1.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(SmoothStep(0.0f, 1.0f, 1.0f), 1.0f);
}

TEST(MathInterpolation, SmoothStepAtHalf)
{
    EXPECT_FLOAT_EQ(SmoothStep(0.0f, 1.0f, 0.5f), 0.5f);
}

// ---------------------------------------------------------------------------
// SmootherStep, Fract, Wrap
// ---------------------------------------------------------------------------

TEST(MathInterpolation, SmootherStepMeetsTheEdgesFlatterThanSmoothStep)
{
    EXPECT_FLOAT_EQ(SmootherStep(0.0f, 1.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(SmootherStep(0.0f, 1.0f, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(SmootherStep(2.0f, 4.0f, 3.0f), 0.5f);
    EXPECT_FLOAT_EQ(SmootherStep(0.0f, 1.0f, 0.1f), 0.00856f);
    EXPECT_LT(SmootherStep(0.0f, 1.0f, 0.1f), SmoothStep(0.0f, 1.0f, 0.1f));
}

TEST(MathInterpolation, FractWrapsNegativeInputsUpward)
{
    EXPECT_FLOAT_EQ(Fract(1.25f), 0.25f);
    EXPECT_FLOAT_EQ(Fract(-0.25f), 0.75f);
}

// The double form keeps the fraction of a large value, which fp32 holds only to about 3e-5 at 390.
TEST(MathInterpolation, FractOfADoubleKeepsItsFractionPastTheFloatPrecision)
{
    EXPECT_NEAR(Fract(300032.0 * 0.0013), 0.0416, 1e-9);
    EXPECT_DOUBLE_EQ(Fract(-0.25), 0.75);
}

TEST(MathInterpolation, WrapFoldsIntoThePeriodAndPassesANonPositivePeriod)
{
    EXPECT_FLOAT_EQ(Wrap(7.0f, 3.0f), 1.0f);
    EXPECT_FLOAT_EQ(Wrap(-1.0f, 3.0f), 2.0f);
    EXPECT_FLOAT_EQ(Wrap(5.0f, 0.0f), 5.0f);
}

// The double form keeps a remainder that a float loses: 300,032.015625 m has no float, and fmod does not round.
TEST(MathInterpolation, WrapOfADoubleKeepsTheExactRemainderFarOut)
{
    EXPECT_EQ(Wrap(300032.0, 0.234375), 0.125);
    EXPECT_EQ(Wrap(-300032.0, 0.234375), 0.109375);
    EXPECT_EQ(Wrap(300032.015625, 0.25), 0.015625);
    EXPECT_EQ(Wrap(-300032.015625, 0.25), 0.234375);
    EXPECT_EQ(Wrap(5.0, 0.0), 5.0);
}

TEST(MathInterpolation, TheDoubleFormsKeepNegativeRemaindersBelowTheEndpoint)
{
    EXPECT_EQ(Fract(-0x1p-60), std::nextafter(1.0, 0.0));
    EXPECT_EQ(Wrap(-0x1p-60, 0.25), std::nextafter(0.25, 0.0));
}

TEST(MathInterpolation, FractionJustBelowZeroStaysInTheLastUnitIntervalCell)
{
    const float fraction = Fract(-0x1p-30f);
    EXPECT_EQ(fraction, std::nextafter(1.0f, 0.0f));
    EXPECT_EQ(static_cast<int>(fraction * 8.0f), 7);
    EXPECT_EQ(Fract(-1.0f), 0.0f);
}

TEST(MathInterpolation, WrapKeepsNegativeRemaindersBelowThePeriod)
{
    for (float period : {0.25f, 1.0f, 10.0f, 256.0f})
    {
        const float wrapped = Wrap(-0x1p-30f, period);
        EXPECT_EQ(wrapped, std::nextafter(period, 0.0f)) << period;
        EXPECT_EQ(Wrap(wrapped, period), wrapped) << period;
        EXPECT_EQ(Wrap(-period, period), 0.0f) << period;
    }
}

// ---------------------------------------------------------------------------
// LerpColorARGB
// ---------------------------------------------------------------------------

TEST(MathInterpolation, LerpColorBlackToWhiteAtHalf)
{
    uint32_t result = LerpColorARGB(0xFF000000u, 0xFFFFFFFFu, 0.5f);
    EXPECT_EQ(result, 0xFF808080u);
}

TEST(MathInterpolation, LerpColorSameColorReturnsIdentity)
{
    uint32_t color = 0xAABBCCDDu;
    EXPECT_EQ(LerpColorARGB(color, color, 0.0f), color);
    EXPECT_EQ(LerpColorARGB(color, color, 0.5f), color);
    EXPECT_EQ(LerpColorARGB(color, color, 1.0f), color);
}

TEST(MathInterpolation, LerpColorAlphaChannel)
{
    uint32_t result = LerpColorARGB(0x00FF0000u, 0xFFFF0000u, 0.5f);
    uint32_t alpha = (result >> 24) & 0xFFu;
    EXPECT_NEAR(static_cast<float>(alpha), 128.0f, 1.0f);
    uint32_t red = (result >> 16) & 0xFFu;
    EXPECT_EQ(red, 0xFFu);
}

// GitHub #766. css-color-4 13.3 interpolates colours in PREMULTIPLIED alpha.
// The `transparent` keyword is rgba(0, 0, 0, 0), so interpolating toward it
// without premultiplying drags every channel toward zero and the colour goes
// dark on its way out. Chrome resolves red -> transparent at 50% to
// rgba(255, 0, 0, 0.5); un-premultiplied arithmetic gives rgba(128, 0, 0, 0.5).
TEST(MathInterpolation, LerpColorToTransparentKeepsChannelsAtChromesValue)
{
    const uint32_t result = LerpColorARGB(0xFFFF0000u, 0x00000000u, 0.5f);
    EXPECT_EQ(result, 0x80FF0000u);
}

// The channels holding is the whole property, not an artefact of t = 0.5: a
// premultiplied fade keeps the visible colour constant and moves only alpha.
TEST(MathInterpolation, LerpColorToTransparentHoldsHueAcrossTheFade)
{
    for (float t : {0.25f, 0.5f, 0.75f})
    {
        const uint32_t result = LerpColorARGB(0xFF3366CCu, 0x00000000u, t);
        EXPECT_EQ((result >> 16) & 0xFFu, 0x33u) << "t=" << t;
        EXPECT_EQ((result >> 8) & 0xFFu, 0x66u) << "t=" << t;
        EXPECT_EQ(result & 0xFFu, 0xCCu) << "t=" << t;
    }
}

// Both endpoints fully transparent: premultiplied space has no colour left to
// un-premultiply, and dividing by the zero result alpha must not escape.
TEST(MathInterpolation, LerpColorBetweenTransparentEndpointsStaysTransparent)
{
    EXPECT_EQ(LerpColorARGB(0x00FF0000u, 0x0000FF00u, 0.5f), 0x00000000u);
}

// The tests above all fade toward a transparent BLACK, so on their own they are
// also satisfied by a rule that merely leaves channels alone while alpha moves.
// Fading to a transparent BLUE separates the two: a zero-alpha endpoint
// contributes no colour at all, so the result stays pure red rather than
// picking up the blue. Chrome 150 resolves
//   rgba(255,0,0,1) -> rgba(0,0,255,0) at 50%  =>  rgba(255, 0, 0, 0.5)
// where un-premultiplied arithmetic gives rgba(128, 0, 128, 0.5).
TEST(MathInterpolation, LerpColorToATransparentNonBlackTakesNoColourFromIt)
{
    const uint32_t result = LerpColorARGB(0xFFFF0000u, 0x000000FFu, 0.5f);
    EXPECT_EQ(result, 0x80FF0000u);
}

// The general case: both alphas non-zero and unequal, so the un-premultiply
// divisor is neither 1 nor the endpoint alpha and every channel moves. Chrome
// 150 resolves
//   rgba(255,0,0,1) -> rgba(0,0,255,0.2) at 50%  =>  rgba(213, 0, 43, 0.6)
// where un-premultiplied arithmetic gives rgba(128, 0, 128, 0.6).
TEST(MathInterpolation, LerpColorBetweenPartialAlphasMatchesChrome)
{
    // 0.2 alpha is 51/255; Chrome's reported 0.6 result alpha is 153/255.
    const uint32_t result = LerpColorARGB(0xFFFF0000u, 0x330000FFu, 0.5f);
    EXPECT_EQ((result >> 24) & 0xFFu, 153u);
    EXPECT_EQ((result >> 16) & 0xFFu, 213u);
    EXPECT_EQ((result >> 8) & 0xFFu, 0u);
    EXPECT_EQ(result & 0xFFu, 43u);
}

// ---------------------------------------------------------------------------
// EvalEasing
// ---------------------------------------------------------------------------

TEST(MathInterpolation, EvalEasingLinear)
{
    EXPECT_FLOAT_EQ(EvalEasing(EasingFunction::Linear, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(EvalEasing(EasingFunction::Linear, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(EvalEasing(EasingFunction::Linear, 0.5f), 0.5f);
}

TEST(MathInterpolation, EvalEasingBoundaryConditions)
{
    const EasingFunction functions[] = {
        EasingFunction::Ease,
        EasingFunction::EaseIn,
        EasingFunction::EaseOut,
        EasingFunction::EaseInOut};

    for (auto fn : functions)
    {
        EXPECT_NEAR(EvalEasing(fn, 0.0f), 0.0f, 1e-5f);
        EXPECT_NEAR(EvalEasing(fn, 1.0f), 1.0f, 1e-5f);
    }
}

TEST(MathInterpolation, EvalEasingMonotonicity)
{
    const EasingFunction functions[] = {
        EasingFunction::Linear,
        EasingFunction::Ease,
        EasingFunction::EaseIn,
        EasingFunction::EaseOut,
        EasingFunction::EaseInOut};

    constexpr int kSamples = 50;
    for (auto fn : functions)
    {
        float prev = EvalEasing(fn, 0.0f);
        for (int i = 1; i <= kSamples; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(kSamples);
            float curr = EvalEasing(fn, t);
            EXPECT_GE(curr, prev - 1e-5f)
                << "Monotonicity violated at t=" << t
                << " for easing " << static_cast<int>(fn);
            prev = curr;
        }
    }
}

// ---------------------------------------------------------------------------
// CubicBezierEval
// ---------------------------------------------------------------------------

TEST(MathInterpolation, CubicBezierLinearIdentity)
{
    constexpr int kSamples = 20;
    for (int i = 0; i <= kSamples; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(kSamples);
        float y = CubicBezierEval(0.0f, 0.0f, 1.0f, 1.0f, t);
        EXPECT_NEAR(y, t, 0.02f) << "Linear bezier diverges at t=" << t;
    }
}

TEST(MathInterpolation, CubicBezierBoundaries)
{
    EXPECT_FLOAT_EQ(CubicBezierEval(0.25f, 0.1f, 0.25f, 1.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(CubicBezierEval(0.25f, 0.1f, 0.25f, 1.0f, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(CubicBezierEval(0.42f, 0.0f, 0.58f, 1.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(CubicBezierEval(0.42f, 0.0f, 0.58f, 1.0f, 1.0f), 1.0f);
}

TEST(MathInterpolation, LerpReturnsTheAuthoredEndpointAfterALargeDescent)
{
    EXPECT_EQ(Lerp(1e20f, 1.0f, 1.0f), 1.0f);
}

TEST(MathInterpolation, OppositeFiniteExtremesHaveAFiniteMidpoint)
{
    constexpr float kMax = std::numeric_limits<float>::max();
    EXPECT_EQ(Lerp(-kMax, kMax, 0.5f), 0.0f);
    EXPECT_EQ(InverseLerp(-kMax, kMax, 0.0f), 0.5f);
    EXPECT_EQ(SmoothStep(-kMax, kMax, 0.0f), 0.5f);
    EXPECT_EQ(SmootherStep(kMax, -kMax, 0.0f), 0.5f);
}

TEST(MathInterpolation, RemappingKeepsARepresentableExtrapolatedResult)
{
    EXPECT_FLOAT_EQ(Remap(0.0f, 1e-20f, 0.0f, 1e-20f, 1e30f), 1e30f);
}

TEST(MathInterpolation, TimingCurvesInvertAFlatStart)
{
    // With x control points at zero, x = u^3. With the chosen y controls, y = u.
    constexpr float x = 1e-9f;
    EXPECT_NEAR(CubicBezierEval(0, 1.0f / 3, 0, 2.0f / 3, x), 0.001f, 1e-8f);
    EXPECT_NEAR(EvalCubicBezier01(0, 1.0f / 3, 0, 2.0f / 3, x), 0.001f, 1e-8f);
}

TEST(MathInterpolation, AnchoredTimingCurvesReturnAuthoredEndpoints)
{
    EXPECT_EQ(EvalCubicBezierAnchored01(0.25f, 0.75f, 0, 1, 1, 0, 0), 0.25f);
    EXPECT_EQ(EvalCubicBezierAnchored01(0.25f, 0.75f, 0, 1, 1, 0, 1), 0.75f);
}

TEST(MathInterpolation, SubdivisionWithNoSegmentsLeavesTheDestinationIntact)
{
    std::vector<Vector2> points{{2, 3}};
    SubdivideCubicBezier({}, {}, {}, {}, points, 0);
    EXPECT_EQ(points.size(), 1u);
    EXPECT_NO_THROW(SubdivideCubicBezier({}, {}, {}, {}, points, -10));
    EXPECT_EQ(points.size(), 1u);
}

TEST(MathInterpolation, RemappingPreservesSmallValuesAcrossWideInputRanges)
{
    constexpr float kMax = std::numeric_limits<float>::max();
    constexpr float kIdentity = Remap(kMax, 0, kMax, 0, 1);
    EXPECT_EQ(kIdentity, 1);
    EXPECT_EQ(Remap(kMax, 0, kMax, 0, -1), -1);
    EXPECT_EQ(Remap(0, kMax, 0, kMax, 1), 1);
    EXPECT_EQ(Remap(-kMax, kMax, kMax, -kMax, 1), -1);
    EXPECT_EQ(Remap(kMax, 1, kMax, 0, 2), 1);
}
