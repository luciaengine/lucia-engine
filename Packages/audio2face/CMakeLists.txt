# Audio2Face package: clean-room audio-driven 52-channel facial animation,
# formant viseme solver, 10-axis Audio2Emotion post-processor, upstream Skin/Eyes/Tongue/Teeth
# post-processing, PGD blendshape solver, Scene View gizmos, and live MorphTargetWeights driving.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT TARGET GePkgModule_Audio2Face)
        ge_add_engine_package_module(GePkgModule_Audio2Face
            PACKAGE audio2face
            MODULE_NAME Audio2Face
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            KIND runtime
            PREBUILT_SUBDIR Binaries/Runtime)
    endif()

    if(TARGET EditorSDK AND NOT TARGET GePkgModule_Audio2FaceEditor)
        ge_add_engine_package_module(GePkgModule_Audio2FaceEditor
            PACKAGE audio2face
            MODULE_NAME Audio2Face.Editor
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor
            EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
        target_sources(GePkgModule_Audio2FaceEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/Audio2FaceBridge.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/Audio2FaceWavLoader.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/Audio2FaceFormantSolver.cpp")
    endif()

    if(BUILD_TESTING AND NOT TARGET Audio2FaceTests)
        find_package(GTest REQUIRED)
        add_executable(Audio2FaceTests
            Tests/Audio2FaceTests.cpp
            Native/Audio2FaceBridge.cpp
            Native/Audio2FaceWavLoader.cpp
            Native/Audio2FaceFormantSolver.cpp
            Native/Audio2FaceSceneSchema.cpp
            Native/Audio2FaceSystem.cpp)
        set_target_properties(Audio2FaceTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_include_directories(Audio2FaceTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(Audio2FaceTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        target_compile_features(Audio2FaceTests PRIVATE cxx_std_20)
        ge_set_output_tests(Audio2FaceTests)
        ge_stage_runtime_dependencies(Audio2FaceTests)
        add_dependencies(Audio2FaceTests StageTestAssets)
        add_test(NAME Audio2FaceTests COMMAND $<TARGET_FILE:Audio2FaceTests>)
    endif()
endif()
