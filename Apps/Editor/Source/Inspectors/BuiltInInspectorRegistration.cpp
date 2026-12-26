#include "Inspectors/BuiltInInspectorRegistration.h"

#include "DayCycle/DayCycleProfile/DayCycleProfileInspector.h"
#include "Inspectors/ShipRules/ShipRuleRow.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Inspectors/AmbientLightInspector.h"
#include "Inspectors/PostProcessEffects/AmbientOcclusionEffectInspector.h"
#include "Inspectors/AnimatorInspector.h"
#include "Inspectors/AtmosphericCloudLayerInspector.h"
#include "Inspectors/VolumetricCloudsInspector.h"
#include "Inspectors/ContactShadowReceiverInspector.h"
#include "Inspectors/SurfaceBlendInspector.h"
#include "Inspectors/AudioEmitterInspector.h"
#include "Inspectors/AudioInspector.h"
#include "Inspectors/PostProcessEffects/BloomEffectInspector.h"
#include "Inspectors/CameraInspector.h"
#include "Inspectors/PostProcessEffects/ChromaticAberrationEffectInspector.h"
#include "Inspectors/PostProcessEffects/DepthPixelationEffectInspector.h"
#include "Inspectors/PostProcessEffects/ColorFilterEffectInspector.h"
#include "Inspectors/PostProcessEffects/ColorGradeEffectInspector.h"
#include "Inspectors/PostProcessEffects/ComicOutlineEffectInspector.h"
#include "Inspectors/PostProcessEffects/ContrastAdaptiveSharpenEffectInspector.h"
#include "Inspectors/PostProcessEffects/CrtEffectInspector.h"
#include "Inspectors/CubeLut/CubeLutAssetInspector.h"
#include "Inspectors/CubeLut/CubeLutEffectInspector.h"
#include "Inspectors/FarRepresentation/FarRepresentationInspectors.h"
#include "Inspectors/PostProcessEffects/DebandEffectInspector.h"
#include "Inspectors/PostProcessEffects/DepthOfFieldEffectInspector.h"
#include "Inspectors/PostProcessEffects/ExposureAdjustmentEffectInspector.h"
#include "Inspectors/PostProcessEffects/FastBlurEffectInspector.h"
#include "Inspectors/PostProcessEffects/FilmSimulationEffectInspector.h"
#include "Inspectors/PostProcessEffects/HeatDistortionEffectInspector.h"
#include "Inspectors/PostProcessEffects/PostProcessAdvancedEffectInspectors.h"
#include "Inspectors/PostProcessEffects/SnowEffectInspector.h"
#include "Inspectors/PostProcessEffects/RainSettingsEffectInspector.h"
#include "Inspectors/PostProcessEffects/HeightFogEffectInspector.h"
#include "Inspectors/HumanoidRigInspector.h"
#include "Inspectors/LensFlareSourceInspector.h"
#include "Inspectors/Trail3DInspector.h"
#include "Inspectors/LightInspector.h"
#include "Inspectors/MaterialInspector.h"
#include "Inspectors/MeasureInspector.h"
#include "Inspectors/Navigation/NavigationAgentInspector.h"
#include "Inspectors/Navigation/NavigationSurfaceInspector.h"
#include "Inspectors/MeshRendererInspector.h"
#include "Inspectors/ThreeppFeatureInspectors.h"
#include "Inspectors/ModelInspector.h"
#include "Inspectors/NativeSourceInspector.h"
#include "Inspectors/OceanDepthCacheSourceInspector.h"
#include "Inspectors/OceanWaveSpectrumInspector.h"
#include "Inspectors/WaterRippleInspector.h"
#include "Inspectors/Particles/ParticleInspector.h"
#include "Inspectors/Physics/PhysicsBodyInspector.h"
#include "Inspectors/CharacterControllerInspector.h"
#include "Inspectors/Physics/PhysicsColliderInspector.h"
#include "Inspectors/PostProcessVolumeInspector.h"
#include "Inspectors/RenderPipeline/RenderPipelineInspector.h"
#include "Inspectors/RetargetMapInspector.h"
#include "Inspectors/PostProcessEffects/ScreenSpaceReflectionsEffectInspector.h"
#include "Inspectors/ScriptInspector.h"
#include "Inspectors/ShaderInspector.h"
#include "Inspectors/PostProcessEffects/ShadowSettingsEffectInspector.h"
#include "Inspectors/SkeletonProfileInspector.h"
#include "Inspectors/SkinnedMeshRendererInspector.h"
#include "Sky/SkyEnvironment/SkyEnvironmentInspector.h"
#include "Inspectors/SkyboxInspector.h"
#include "Inspectors/SplineFence/SplineFenceInspector.h"
#include "Inspectors/SplineFence/SplineFenceSpanPieceInspector.h"
#include "Inspectors/Spline/SplineInspector.h"
#include "Inspectors/Spline/SplinePlacementInspector.h"
#include "Inspectors/SplineRecipe/Paving/SplinePavingInspector.h"
#include "Inspectors/Texture/TextureInspector.h"
#include "Inspectors/TransformInspector.h"
#include "Inspectors/ValueCurveInspector.h"
#include "Inspectors/PostProcessEffects/VhsEffectInspector.h"
#include "Inspectors/PostProcessEffects/VignetteEffectInspector.h"
#include "Inspectors/PostProcessEffects/VolumetricFogEffectInspector.h"
#include "Inspectors/WindVolumeInspector.h"
#include "Inspectors/SurfaceAging/SurfaceAgingInspector.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "Inspectors/ForestStandInspector.h"
#include "SceneView/SceneViewEye.h"
#include "Terrain/TerrainHeightmapInspector.h"
#include "Terrain/TerrainInspector.h"
#include "Terrain/TerrainColorZoneInspector.h"
#include "Terrain/TerrainMaterialLibraryInspector.h"
#include "Terrain/TerrainModifier/TerrainModifierInspectors.h"
#include "Inspectors/Sprite2DComponentTraits.h"
#include "Inspectors/TileMapLayerInspector.h"
#include "Rendering/Sorting/RenderSortingEditor.h"

namespace GameEngine
{

void RegisterBuiltInInspectors()
{
    RegisterTransformInspector();
    RegisterMeshRendererInspector();
    RegisterThreeppFeatureInspectors();
    Editor::RegisterFarRepresentationMark();
    RegisterSkinnedMeshRendererInspector();
    RegisterAnimatorInspector();
    RegisterValueCurveInspector();
    RegisterAudioEmitterInspector();
    RegisterCameraInspector();
    RegisterLightInspector();
    RegisterLensFlareSourceInspector();
    RegisterTrail3DInspector();
    RegisterMeasureInspector();
    RegisterSkyEnvironmentInspector();
    RegisterAmbientLightInspector();
    RegisterSkyboxInspector();
    RegisterOceanDepthCacheSourceInspector();
    RegisterOceanWaveSpectrumInspector();
    RegisterLakeSurfaceInspector();
    RegisterShallowWaterInspector();
    RegisterParticleInspector();
    Editor::RegisterSceneViewEyeTraits();
    RegisterPostProcessVolumeInspector();
    RegisterWindVolumeInspector();
    RegisterSurfaceAgingInspector();
    Editor::SceneTools::RegisterPlanarBoundsGizmos();
    RegisterForestStandInspector();
    RegisterNavigationAgentInspector();
    RegisterNavigationSurfaceInspector();
    RegisterSplineWallInspector();
    RegisterSplineExtrudeInspector();
    RegisterSplinePavingInspector();
    RegisterBuiltInComponentTraits();
    Editor::RegisterRenderSortingEditor();
    RegisterTileMapLayerInspector();
    RegisterSprite2DComponentTraits();
    RegisterBloomEffectInspector();
    RegisterChromaticAberrationEffectInspector();
    RegisterDepthPixelationEffectInspector();
    RegisterDepthOfFieldEffectInspector();
    RegisterFilmSimulationEffectInspector();
    RegisterAmbientOcclusionEffectInspector();
    RegisterScreenSpaceReflectionsEffectInspector();
    RegisterColorGradeEffectInspector();
    RegisterContrastAdaptiveSharpenEffectInspector();
    RegisterExposureAdjustmentEffectInspector();
    RegisterCrtEffectInspector();
    RegisterComicOutlineEffectInspector();
    RegisterFastBlurEffectInspector();
    RegisterHeatDistortionEffectInspector();
    RegisterMotionBlurEffectInspector();
    RegisterSnowEffectInspector();
    RegisterRainSettingsEffectInspector();
    RegisterVhsEffectInspector();
    RegisterHeightFogEffectInspector();
    RegisterColorFilterEffectInspector();
    RegisterCubeLutEffectInspector();
    RegisterDebandEffectInspector();
    RegisterVignetteEffectInspector();
    RegisterShadowSettingsEffectInspector();
    RegisterPathTracingEffectInspector();
    RegisterAtmosphericCloudLayerInspector();
    RegisterVolumetricCloudsInspector();
    RegisterContactShadowReceiverInspector();
    RegisterSurfaceBlendInspector();
    RegisterSurfaceBlendEffectInspector();
    RegisterSurfaceBlendBridgeInspector();
    RegisterVolumetricFogEffectInspector();
    RegisterPhysicsBodyInspector();
    RegisterPhysicsAdvancedInspectors();
    RegisterCharacterControllerInspector();
    RegisterPhysicsColliderInspectors();
    RegisterTerrainInspector();
    RegisterTerrainModifierInspectors();
    RegisterTerrainColorZoneInspector();
    RegisterProceduralGraphInspector();
    RegisterSplineInspectors();
    RegisterSplinePlacementInspector();
    RegisterSplineFenceInspector();
    RegisterSplineFenceSpanPieceInspector();
    RegisterWaterRippleInspectors();

    RegisterMaterialInspector();
    RegisterModelInspector();
    RegisterTextureInspector();
    RegisterAudioInspector();
    Editor::ShipRuleRow::Register();
    RegisterCubeLutAssetInspector();
    Editor::RegisterDayCycleProfileInspector();
    RegisterScriptInspector();
    RegisterNativeSourceInspector();
    RegisterShaderInspector();
    RegisterRenderPipelineInspector();
    RegisterTerrainMaterialLibraryInspector();
    RegisterTerrainHeightmapInspector();
    RegisterSkeletonProfileInspector();
    RegisterHumanoidRigInspector();
    RegisterRetargetMapInspector();

    Editor::EditorPluginRegistry::Get().RegisterInspectors();
}

} // namespace GameEngine
