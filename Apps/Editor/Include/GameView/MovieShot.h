#pragma once
// Camera moves adapted from xikhar/shadeland #2, ui/film.js (MIT, Shikhar 2026).
// See Packages/shadeland/Licenses/LICENSE.txt.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace GameEngine::Editor
{
struct MovieShot
{
    const char* Key;
    const char* Label;
    int Seconds;
    double Yaw0 = 0, Yaw1 = 0, Zoom0 = 1, Zoom1 = 1, Pitch0 = 0, Pitch1 = 0, Hour0 = -1, Hour1 = -1;

    struct Pose
    {
        double Yaw, Pitch, Distance, Travel, Hour;
    };

    Pose At(uint64_t index, uint64_t count, double pitch, double distance) const
    {
        const std::string_view key = Key;
        const double u = count <= 1 ? 0. : std::min(1., double(index) / double(key == "orbit" ? count : count - 1));
        const double t = u * u * u * (u * (u * 6 - 15) + 10);
        const double yaw = std::lerp(Yaw0, Yaw1, key == "orbit" || key == "day" ? u : t);
        double tilt = pitch;
        double travel = 0;
        if (key == "flyover")
        {
            tilt = std::lerp(9., 17., t);
            travel = std::lerp(-1., .3, t) * std::clamp(distance * 1.2, 24., 90.);
        }
        else if (key == "crane")
            tilt = std::lerp(6., std::max(pitch, 34.), t);
        else if (Pitch0 != 0 || Pitch1 != 0)
            tilt = std::clamp(pitch + std::lerp(Pitch0, Pitch1, t), 3., 86.);
        return {yaw, tilt, distance / std::lerp(Zoom0, Zoom1, t), travel, std::round(std::lerp(Hour0, Hour1, u) * 1000) / 1000};
    }
};
inline constexpr MovieShot kMovieShots[] = {
    {"none", "Scene camera", 0},
    {"drift", "Drift", 6, -5, 5, .94, 1.06},
    {"push", "Push in", 7, -7, 0, .6, 1.2, 7, -2},
    {"reveal", "Reveal", 8, 16, 0, 2.2, .8, -6, 6},
    {"crane", "Crane", 8, -18, 0, 1.35, .85},
    {"arc", "Arc", 9, -38, 38},
    {"orbit", "Orbit", 14, 0, 360},
    {"flyover", "Fly over", 10, 0, 0, 1.2, 1.2},
    {"golden", "Last light", 9, -9, 9, .94, 1.06, 0, 0, 16, 18.7},
    {"dusk", "Nightfall", 10, -8, 8, .92, 1.1, 0, 0, 18.2, 21},
    {"day", "A whole day", 14, -18, 18, 1, 1, 0, 0, 5.6, 19.6}};
inline const MovieShot& FindMovieShot(std::string_view key)
{
    for (const auto& shot : kMovieShots)
        if (key == shot.Key)
            return shot;
    return kMovieShots[0];
}
} // namespace GameEngine::Editor
