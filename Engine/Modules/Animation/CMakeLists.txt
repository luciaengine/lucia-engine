cmake_minimum_required(VERSION 3.20)
project(Animation LANGUAGES CXX)

# Public headers
file(GLOB_RECURSE ANIMATION_PUBLIC_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/Animation/*.h
)

set(ANIMATION_SOURCES
    Source/AnimationEvent.cpp
    Source/AnimationEventCollectorStore.cpp
    Source/AnimationController.cpp
    Source/AnimationGraph/AnimationGraphSerializer.cpp
    Source/AnimationGraph/AnimationGraphStore.cpp
    Source/AnimationLibrary.cpp
    Source/AnimationMontage.cpp
    Source/AnimationPlayer.cpp
    Source/AnimationPose.cpp
    Source/AnimationTimeline.cpp
    Source/SpriteAnimGraph.cpp
    Source/BoneEvaluationPlan.cpp
    Source/BoneSpringSolver.cpp
    Source/ProceduralSecondaryMotion.cpp
    Source/TimelineAsset.cpp
    Source/TimelineSerializer.cpp
    Source/BoneMask.cpp
    Source/Compression/AnimationClipArchive.cpp
    Source/Compression/AnimationClipData.cpp
    Source/Compression/AnimationClipStorage.cpp
    Source/Compression/QuantizedAnimationClip.cpp
    Source/ControlRig.cpp
    Source/Facial/FacialChannel.cpp
    Source/Facial/FacialPose.cpp
    Source/Facial/FacialRig.cpp
    Source/GpuMorphTargetBuffer.cpp
    Source/HumanBone.cpp
    Source/Humanoid/CanonicalHumanoidPose.cpp
    Source/Humanoid/HumanoidImport.cpp
    Source/Humanoid/HumanoidNameMatcher.cpp
    Source/Humanoid/HumanoidRig.cpp
    Source/Humanoid/HumanoidRigEdit.cpp
    Source/KHRHumanoid/KHRHumanoidImporter.cpp
    Source/KHRHumanoid/KHRHumanoidShared.cpp
    Source/LimbCapsuleFitter.cpp
    Source/MontageInstance.cpp
    Source/OpStackNode.cpp
    Source/OpStackRegistration.cpp
    Source/PoseToSkinMatrices.cpp
    Source/PoseUtilities.cpp
    Source/RbfPoseDriver.cpp
    Source/RetargetAssetWatcher.cpp
    Source/RetargetMap.cpp
    Source/RootMotion.cpp
    Source/RootMotionExtractor.cpp
    Source/Skeleton/ClipChannelBones.cpp
    Source/Skeleton/SkeletonData.cpp
    Source/Skeleton/SkeletonModifierStack.cpp
    Source/Skeleton/SkeletonProfile.cpp
    Source/TweenService.cpp
    Source/VatCrowdSystem.cpp
    Source/VertexAnimationTexture.cpp
    Source/VRM1Importer.cpp
    Source/Nodes/AdditiveBlendNode.cpp
    Source/Nodes/Blend2Node.cpp
    Source/Nodes/BlendSpace1DNode.cpp
    Source/Nodes/BlendSpace2DNode.cpp
    Source/Nodes/BoneSpringNode.cpp
    Source/Nodes/ClipPlayerNode.cpp
    Source/Nodes/FABRIKNode.cpp
    Source/Nodes/FootIKNode.cpp
    Source/Nodes/FullBodyIKNode.cpp
    Source/Nodes/InertializationNode.cpp
    Source/Nodes/LayeredBlendNode.cpp
    Source/Nodes/LookAtNode.cpp
    Source/Nodes/MontageSlotNode.cpp
    Source/Nodes/MotionMatchingNode.cpp
    ${CMAKE_SOURCE_DIR}/ThirdParty/MotionMatching/kd_tree.cpp
    Source/Nodes/MotionWarpingNode.cpp
    Source/Nodes/RetargetNode.cpp
    Source/Nodes/StateMachineNode.cpp
    Source/Nodes/TwoBoneIKNode.cpp
    Source/Ops/AttachmentPassthroughOp.cpp
    Source/Ops/FootLockOp.cpp
    Source/Ops/LookAtOp.cpp
)

set_source_files_properties(Source/Nodes/MotionMatchingNode.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ThirdParty/MotionMatching")
add_library(Animation OBJECT ${ANIMATION_PUBLIC_HEADERS} ${ANIMATION_SOURCES})

set_target_properties(Animation PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Animation"
)

target_include_directories(Animation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
        ${CMAKE_SOURCE_DIR}/Engine/Include
)

find_package(nlohmann_json CONFIG REQUIRED)
find_package(ZLIB REQUIRED)

target_link_libraries(Animation
    PUBLIC
        Mathematics
        Types
        ECS
        ECSComponents
        AssetCore
        GenerationalVector
        nlohmann_json::nlohmann_json
    PRIVATE
        Logger
        Serialization
        ZLIB::ZLIB
)

# cgltf is header-only via vcpkg. Animation only INCLUDES cgltf.h (no
# CGLTF_IMPLEMENTATION); the symbols are provided by Engine's
# `Source/ThirdParty/cgltf_impl.cpp` for runtime linkage. Animation tests
# link a per-test `cgltf_impl_test.cpp` for hermeticity (see
# Tests/CMakeLists.txt).
find_path(CGLTF_INCLUDE_DIRS "cgltf.h")
if(CGLTF_INCLUDE_DIRS)
    target_include_directories(Animation PRIVATE ${CGLTF_INCLUDE_DIRS})
    target_compile_definitions(Animation PRIVATE GE_HAVE_CGLTF)
endif()

if(BUILD_TESTING)
    add_subdirectory(Tests)
endif()
