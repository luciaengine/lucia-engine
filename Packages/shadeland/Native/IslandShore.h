#pragma once
// Adapted from xikhar/shadeland water/shore.js, water/ripples.js and water/caustics.js (MIT, Shikhar 2026).
// See ../Licenses/LICENSE.txt.
#include "IslandMath.h"
#include <glm/glm.hpp>

namespace GameEngine::Shadeland::World
{
// The tile is shared by the water surface and submerged receivers. Rebuild
// its 8 by 8 sites from the simulation clock so pauses and other views agree.
struct CausticTile
{
    std::array<glm::vec4, 64> Sites;
    float Clock;

    explicit CausticTile(float time)
        : Clock(std::floor(time * 20.f) / 20.f)
    {
        Random random{47};
        for (auto& site : Sites)
        {
            const double x = random(), z = random(), id = random(), fx = random(), fz = random(), a = random(), b = random();
            site = glm::vec4(.14 + .72 * x + .085 * std::sin(Clock * (.22 + .3 * fx) + a * 6.283),
                             .14 + .72 * z + .085 * std::sin(Clock * (.22 + .3 * fz) + b * 6.283),
                             id, .5 + .5 * std::sin(Clock * (.5 + .5 * a) + b * 6.283));
        }
    }
};

// The jump-flood shader measures distance to a bank. This map additionally
// distinguishes the open sea from sheltered coves and disconnected ponds.
class ShoreAccess
{
    static constexpr int N = 256, Wide = 3, Side = 5, Diagonal = 7;
    std::vector<uint8_t> Land = std::vector<uint8_t>(N * N, 2);
    std::vector<uint16_t> Room = std::vector<uint16_t>(N * N), Way = Room;

  public:
    bool Update(const Field& heights, double sea, std::vector<uint8_t>& output)
    {
        bool changed = false;
        int left = N, top = N, right = 0, bottom = 0;
        for (int z = 0; z < N; z++)
            for (int x = 0; x < N; x++)
            {
                const int i = z * N + x, h = (4 * z + 2) * 1024 + 4 * x + 2;
                const bool dry = double(heights[h]) + heights[h - 1025] >= 2 * sea;
                changed |= (Land[i] != 0) != dry;
                Land[i] = dry;
                if (!dry)
                    continue;
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, z);
                bottom = z;
            }
        if (!changed)
            return false;
        left = std::max(1, left - Wide);
        right = std::min(N - 2, right + Wide);
        top = std::max(1, top - Wide);
        bottom = std::min(N - 2, bottom + Wide);
        std::fill(Way.begin(), Way.end(), 0);
        std::fill(Room.begin(), Room.end(), Wide * Side);
        auto neighbor = [](auto& values, int i, int step)
        {
            return std::min({values[i - step] + Side, values[i - step * N] + Side,
                             values[i - step * (N + 1)] + Diagonal, values[i - step * (N - 1)] + Diagonal});
        };
        auto sweep = [&](int direction, auto visit)
        {
            for (int z = top; z <= bottom; z++)
            {
                int i = direction > 0 ? z * N + left : (top + bottom - z) * N + right;
                for (int x = left; x <= right; x++, i += direction)
                    visit(i);
            }
        };
        sweep(1, [&](int i)
              {
            Way[i]=60000;
            Room[i] = static_cast<uint16_t>(Land[i] ? 0 : std::min(Wide * Side, neighbor(Room, i, 1))); });
        sweep(-1, [&](int i)
              { Room[i] = static_cast<uint16_t>(std::min(int(Room[i]), neighbor(Room, i, -1))); });
        // Only connected, sufficiently wide water can reset the energy loss.
        for (int dir = 1;; dir = -dir)
        {
            bool moved = false;
            sweep(dir, [&](int i)
                  {
                if(!Way[i]||Land[i])return;
                int distance=neighbor(Way,i,dir);
                if(Room[i]>=Wide*Side&&(!Way[i-dir]||!Way[i-dir*N]||!Way[i-dir*(N+1)]||!Way[i-dir*(N-1)]))distance=0;
                if(distance<Way[i]){
                    Way[i] = static_cast<uint16_t>(distance);
                    moved=true;
                } });
            if (!moved)
                break;
        }
        output.assign(N * N * 2, 255);
        std::array<uint8_t, 256> energy{};
        for (int i = 0; i < 256; i++)
            energy[i] = uint8_t(255 * std::min(1., std::pow(5., (2 * Wide - double(i) / Side) / (8 - Wide))));
        sweep(1, [&](int i)
              {
            output[i*2]=energy[std::min(int(Way[i]),255)];
            if(Land[i])output[i*2+1]=0; });
        return true;
    }
};

struct Ripples
{
    struct Parameters
    {
        glm::vec4 From{}, To{};
        std::array<glm::vec4, 12> Drops{};
        int Count{};
    };
    Parameters Pending;
    glm::vec4 Window{};
    float Life{}, Owed{}, Clock{}, NextDrop{};
    bool Swap{};
    void Splash(const glm::vec4& cursor, bool rock)
    {
        if (Pending.Count >= 12 || (!rock && Clock < NextDrop))
            return;
        Pending.Drops[Pending.Count++] = {cursor.x, cursor.y, std::clamp(cursor.z * .3f, .3f, 3.f), rock ? .06f : .006f + .01f * cursor.w};
        NextDrop = Clock + .22f;
    }
    int Advance(float time, bool enabled)
    {
        float dt = time - Clock;
        Clock = time;
        if (!enabled || dt < 0 || dt > .25f)
        {
            *this = {};
            Clock = time;
            return 0;
        }
        if (!dt)
            return 0;
        if (Pending.Count)
            Life = 7;
        Life -= dt;
        if (Life <= 0)
        {
            Window = {};
            Owed = 0;
            return 0;
        }
        Owed = std::min(4.f, Owed + 60 * dt);
        int steps = int(Owed + .01f);
        Owed -= steps;
        return steps;
    }
    Parameters Step(glm::vec3 focus, float distance)
    {
        const float width = 40 * std::exp2(std::clamp(std::ceil(std::log2(distance / 26)), 0.f, 3.f)), cell = width / 64;
        Parameters step = Pending;
        Pending.Count = 0;
        step.From = Window.w > 0 ? Window : glm::vec4(1e6f, 1e6f, 1, 0);
        step.To = {std::round(focus.x / cell) * cell, std::round(focus.z / cell) * cell, width, 0};
        Window = {step.To.x, step.To.y, 1 / width, 1};
        return step;
    }
};
} // namespace GameEngine::Shadeland::World
