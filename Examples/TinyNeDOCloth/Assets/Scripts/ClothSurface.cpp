#include "ClothSurface.h"
#include "ClothGrid.h"
#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"
#include <algorithm>
#include <cmath>

using namespace GameEngine;

ClothSurface::ClothSurface()
{
    Read(ClothGrid::positions);
    Previous = Current;
    Mesh.Vertices.resize(Count);
    for (unsigned f=0; f<std::size(ClothGrid::faces); f+=4)
        Mesh.Indices.insert(Mesh.Indices.end(), ClothGrid::faces+f, ClothGrid::faces+f+3);
    for (int i=0; i<Count; ++i)
    {
        const int col=i%Side, row=i/Side;
        const bool hem = col<=1 || col>=11 || row<=1 || row==10;
        Mesh.Color0.insert(Mesh.Color0.end(), {hem?.055f:.025f,hem?.61f:.24f,hem?.68f:.46f,1.f});
        Mesh.Vertices[i].TexCoords[0]=col/12.f;
        Mesh.Vertices[i].TexCoords[1]=row/12.f;
    }
}

void ClothSurface::Read(const float* positions)
{
    for (int i=0; i<Count; ++i)
        Current[i]={positions[4*i],positions[4*i+1],positions[4*i+2]};
}

void ClothSurface::Upload(float blend)
{
    auto* services=EngineCore::GetInstance().GetRenderServices();
    if (!services) return;
    Normals.fill(glm::vec3(0));
    for (int i=0;i<Count;++i) Displayed[i]=glm::mix(Previous[i],Current[i],blend);
    for (size_t f=0;f<Mesh.Indices.size();f+=3)
    {
        const auto a=Mesh.Indices[f], b=Mesh.Indices[f+1], c=Mesh.Indices[f+2];
        const auto area=glm::cross(Displayed[b]-Displayed[a],Displayed[c]-Displayed[a]);
        Normals[a]+=area; Normals[b]+=area; Normals[c]+=area;
    }
    glm::vec3 low=Displayed.front(), high=low;
    for (int i=0;i<Count;++i)
    {
        low=glm::min(low,Displayed[i]); high=glm::max(high,Displayed[i]);
        auto n=Normals[i];
        n=glm::dot(n,n)>1e-15f?glm::normalize(n):glm::vec3(0,1,0);
        auto& vertex=Mesh.Vertices[i];
        for (int axis=0;axis<3;++axis)
        {
            vertex.Position[axis]=Displayed[i][axis];
            vertex.Normal[axis]=n[axis];
        }
    }
    for (int axis=0;axis<3;++axis) {Mesh.MinBounds[axis]=low[axis]; Mesh.MaxBounds[axis]=high[axis];}
    auto& registry=services->GetMeshGPURegistry();
    Rendering::MeshGPURegistry::TableScope scope(registry);
    if (!Handle.IsValid() || !registry.Find(Handle)) Handle=registry.RegisterSubmesh({Id,0},Mesh);
    else registry.RewriteSubmeshVertices(Handle,Mesh,Mesh.Vertices);
    if (const auto* entry=registry.Find(Handle)) Bounds=entry->bounds;
}

void ClothSurface::Release()
{
    if (auto* services=EngineCore::GetInstance().GetRenderServices(); services && Handle.IsValid())
        services->GetMeshGPURegistry().UnregisterSubmesh({Id,0});
}
