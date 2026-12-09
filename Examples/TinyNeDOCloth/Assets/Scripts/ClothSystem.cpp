#include "ClothSystem.h"
#include "ClothGrid.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include <algorithm>
#include "ClothSurface.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace GameEngine;

namespace
{
constexpr int Side = 13;
constexpr float FixedStep = 1.0f / 60.0f;
constexpr float SphereRadius = 0.22f;
glm::vec3 SphereCenter(unsigned step)
{
    const float phase = step * FixedStep * 1.6f;
    return {0.24f * std::sin(phase), 1.15f, 0.02f - 0.52f * std::cos(phase)};
}

glm::vec3 Point(const float* positions, int i)
{
    return {positions[4*i], positions[4*i+1], positions[4*i+2]};
}

void Measure(unsigned step, const float* positions, unsigned faces)
{
    float pinError = 0, drop = 0, maxStretch = 0;
    bool finite = true;
    for (int i=0; i<Side*Side; ++i)
    {
        const auto v = Point(positions, i);
        const auto rest = Point(ClothGrid::positions, i);
        finite &= std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        if (ClothGrid::pinned[i]) pinError = std::max(pinError, glm::length(v-rest));
        if (i<Side) drop += (rest.y-v.y)/Side;
    }
    for (unsigned i=0; i<std::size(ClothGrid::edges); i+=2)
    {
        const auto a=ClothGrid::edges[i], b=ClothGrid::edges[i+1];
        const float ratio = glm::distance(Point(positions,a),Point(positions,b)) /
            glm::distance(Point(ClothGrid::positions,a),Point(ClothGrid::positions,b));
        maxStretch=std::max(maxStretch,ratio);
    }
    std::fprintf(stderr,"CLOTH step=%u vertices=169 pins=13 faces=%u finite=%d pin_error_m=%.7f free_edge_mean_drop_m=%.6f max_edge_ratio=%.5f center_free_y=%.7f\n",step,faces,int(finite),pinError,drop,maxStretch,positions[6*4+1]);
}
}

void ClothSystem::OnUpdate(ECS::World& world, float dt)
{
    const bool starting = !Attempted;
    if (!Attempted)
    {
        unsigned sceneFaces = 0;
        world.Query<ECS::Read<Components::Name>>().Each([&](const Components::Name& name)
        {
            if (name.View() == "Cloth Surface") ++sceneFaces;
        });
        if (sceneFaces != 1) return;
        Attempted = true;
        Surface = new ClothSurface;
        const auto data = EngineCore::GetInstance().GetResolvedAssetRoot() / "TinyNeDO";
        auto mesh = ClothGrid::Mesh();
        Solver = tinynedo_metal_create(&mesh,(data/"Weights/tiny_nedo_v3_w32.f16.bin").c_str(),
                                            (data/"Metal/tiny_nedo_v2.metal").c_str());
        std::fprintf(stderr,"CLOTH solver=%s data=%s\n",Solver ? tinynedo_metal_device_name(Solver) : "FAILED",data.c_str());
    }
    if (!Solver) return;
    const unsigned before = Step;
    const char* capText = std::getenv("LUCIA_TEST_CLOTH_STOP_STEP");
    const unsigned cap = capText ? std::strtoul(capText,nullptr,10) : 0xffffffffu;
    Accumulated += std::clamp(dt,0.0f,0.10f);
    TinyNedoMetalStepParams params{};
    params.substeps=2; params.iterations=8; params.dt=FixedStep; params.gravity=9.81f;
    params.damping=3.0f; params.mu=30; params.ka=30; params.warp_scale=1; params.weft_scale=1;
    params.floor_y=0; params.contact_r=.012f; params.contact_k=18000; params.sdf_k=50000;
    params.friction=.35f; params.query_radius=.036f; params.use_mma=1;
    while (Accumulated>=FixedStep && Step<cap)
    {
        const auto center = SphereCenter(Step + 1);
        const auto velocity = (center - SphereCenter(Step)) / FixedStep;
        for (int axis = 0; axis < 3; ++axis)
        {
            params.sphere_pos[axis] = center[axis];
            params.sphere_vel[axis] = velocity[axis];
        }
        params.sphere_pos[3] = SphereRadius;
        Surface->Previous = Surface->Current;
        tinynedo_metal_step(Solver,&params);
        Surface->Read(tinynedo_metal_positions_ptr(Solver));
        Accumulated-=FixedStep;
        ++Step;
    }
    const float* positions=tinynedo_metal_positions_ptr(Solver);
    const float blend = Step == cap ? 1.f : std::clamp(float(Accumulated / FixedStep),0.f,1.f);
    Surface->Upload(blend);
    const auto sphere = glm::mix(SphereCenter(Step ? Step-1 : 0), SphereCenter(Step), blend);
    unsigned faces=0;
    world.Query<ECS::Read<Components::Name>, ECS::Write<Components::Transform>,
                ECS::Write<Components::MeshRenderer>, ECS::Write<Components::LocalBounds>>().Each(
        [&](const Components::Name& name, Components::Transform& xf,
            Components::MeshRenderer& renderer, Components::LocalBounds& bounds)
        {
            if (name.View()=="Moving Sphere") xf.Position={sphere.x,sphere.y,sphere.z};
            if (name.View()=="Cloth Surface" && Surface->Handle.IsValid())
            {
                renderer.meshGpuHandleId=static_cast<uint64_t>(Surface->Handle);
                bounds.Box=Surface->Bounds;
                faces=Surface->Mesh.Indices.size()/3;
            }
        });
    if ((starting || before/15!=Step/15 || (before!=Step && Step==cap)) && Step<=120)
    {
        Measure(Step,positions,faces);
        float nearest = 100.0f;
        for (int vertex = 0; vertex < Side * Side; ++vertex)
            nearest = std::min(nearest, glm::distance(Point(positions, vertex), SphereCenter(Step)));
        std::fprintf(stderr,"SPHERE step=%u x=%.3f z=%.3f cloth_clearance_m=%.4f\n",
                     Step, SphereCenter(Step).x, SphereCenter(Step).z, nearest - SphereRadius);
    }
}

void ClothSystem::OnDestroy(ECS::World&)
{
    if (Surface) { Surface->Release(); delete Surface; Surface=nullptr; }
    if(Solver) tinynedo_metal_destroy(Solver);
    Solver=nullptr; Step=0; Accumulated=0; Attempted=false;
}
