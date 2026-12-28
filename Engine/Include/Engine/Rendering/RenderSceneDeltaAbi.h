#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GE_RENDER_SCENE_DELTA_ABI_VERSION 1u

typedef struct GeRenderTransformDelta
{
    uint64_t entityId;
    int32_t sector[3];
    uint32_t flags;
    float modelMatrix[16];
} GeRenderTransformDelta;

typedef struct GeRenderMeshInstanceDelta
{
    uint64_t entityId;
    uint8_t modelGuid[16];
    uint8_t materialGuid[16];
    uint32_t meshIndex;
    uint32_t renderLayers;
    uint32_t flags;
    uint32_t reserved;
} GeRenderMeshInstanceDelta;

typedef struct GeRenderSpriteDelta
{
    uint64_t entityId;
    uint8_t textureGuid[16];
    float pos[3];
    float scale[2];
    float rotationZ;
    float uv[4];
    float tint[4];
    float pivot[2];
    float pixelsPerUnit;
    int32_t sortingOrder;
    uint32_t flags;
} GeRenderSpriteDelta;

typedef struct GeRenderLightDelta
{
    uint64_t entityId;
    uint32_t type;
    float intensity;
    float range;
    float color[3];
    float pos[3];
    float dir[3];
    float innerCos;
    float outerCos;
    uint32_t flags;
} GeRenderLightDelta;

typedef struct GeRenderCameraDelta
{
    uint64_t entityId;
    float viewMatrix[16];
    float projMatrix[16];
    float pos[3];
    float nearPlane;
    float farPlane;
    uint32_t flags;
} GeRenderCameraDelta;

typedef struct GeRenderSceneDeltaPacket
{
    uint32_t abiVersion;
    uint32_t fullSync;
    uint64_t frameIndex;
    uint64_t worldId;
    uint32_t transformCount;
    uint32_t meshInstanceCount;
    uint32_t spriteCount;
    uint32_t lightCount;
    uint32_t cameraCount;
    uint32_t removedEntityCount;
    const GeRenderTransformDelta* transforms;
    const GeRenderMeshInstanceDelta* meshInstances;
    const GeRenderSpriteDelta* sprites;
    const GeRenderLightDelta* lights;
    const GeRenderCameraDelta* cameras;
    const uint64_t* removedEntityIds;
} GeRenderSceneDeltaPacket;

typedef struct GeRenderSceneDeltaExtractor GeRenderSceneDeltaExtractor;

GeRenderSceneDeltaExtractor* ge_render_delta_create_extractor(void);
void ge_render_delta_destroy_extractor(GeRenderSceneDeltaExtractor* extractor);
void ge_render_delta_force_full_sync(GeRenderSceneDeltaExtractor* extractor);
int ge_render_delta_extract_world(GeRenderSceneDeltaExtractor* extractor,
                                  void* ecsWorld,
                                  uint64_t frameIndex,
                                  GeRenderSceneDeltaPacket* outPacket);
uint64_t ge_render_delta_packet_digest(const GeRenderSceneDeltaPacket* packet);

#ifdef __cplusplus
} // extern "C"
#endif
