# Audio2Face

Clean-room C++20 audio-driven 52-channel facial animation package with full upstream `NVIDIA/Audio2Face-3D-SDK` parameter, solver, post-processing, editor UI, and Scene View gizmo parity, native to Lucia Engine's ECS and Editor design system.

## License and Boundary

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All headers, source files, icons, layouts, stylesheets, gizmos, and tests are original clean-room implementations. Parameter names, defaults, and ranges were verified against the MIT-licensed public headers of `NVIDIA/Audio2Face-3D-SDK`.
- **No bundled weights or proprietary binaries:** Proprietary pretrained neural weights and CUDA/TensorRT inference binaries are intentionally excluded.

## Features

- **WAV Loader & Synthetic Speech Cadence (`Audio2FaceWavLoader.{h,cpp}`)**: RIFF/WAVE reader supporting 8/16/24/32-bit PCM and 32-bit IEEE float, mono downmix, 16 kHz linear resampler, plus a deterministic formant-rich synthetic speech generator for live preview without an external file or microphone.
- **Audio2Emotion 10-Axis & Post-Processing (`Audio2FaceFormantSolver.{h,cpp}`)**:
  - Full 10-axis upstream emotion channels: `Amazement`, `Anger`, `Cheekiness`, `Disgust`, `Fear`, `Grief`, `Joy`, `OutOfBreath`, `Pain`, `Sadness`, mapped across the 52 standard ARKit blendshapes.
  - Real `EmotionPostProcessor` matching `nva2e::PostProcessParams`: power-curve `EmotionContrast`, top-K `MaxEmotions` pruning (1..10), `LiveBlendCoef` temporal inertia, `EnablePreferredEmotion` + `PreferredEmotionStrength` blending, `LiveTransitionTime` smoothing, and global `EmotionStrength`.
- **Upstream Skin, Tongue, Teeth & Eyes Post-Processing (`Audio2FaceFormantSolver.{h,cpp}`)**:
  - **Skin (`AnimatorSkinParams`)**: `SkinStrength`, `UpperFaceStrength`, `LowerFaceStrength`, `UpperFaceSmoothing`, `LowerFaceSmoothing`, `FaceMaskLevel`, `FaceMaskSoftness`, `BlinkStrength`, `BlinkOffset`, `EyelidOpenOffset`, `LipOpenOffset`.
  - **Tongue & Teeth (`AnimatorTongueParams`, `AnimatorTeethParams`)**: `TongueStrength`, `TongueHeightOffset`, `TongueDepthOffset`, `LowerTeethStrength`, `LowerTeethHeightOffset`, `LowerTeethDepthOffset`.
  - **Eyes (`AnimatorEyesParams`)**: `EyeballsStrength`, `SaccadeStrength`, per-eye `LeftEyeRotOffsetX/Y` and `RightEyeRotOffsetX/Y`, deterministic `SaccadeSeed`, `BlinkRatePerMin`, and `EnableMicroSaccades`.
- **PGD Blendshape Solver (`Audio2FaceFormantSolver.{h,cpp}`)**:
  - Proximal/projected gradient descent enforcing `[0, 1]` box bounds, `RegularizationL1` sparsity soft-thresholding, `RegularizationL2` ridge shrinkage, `TemporalSmoothing` (`TemporalReg`), `TemplateBBSize` scale normalization, `SymmetryCoupling`, `StrengthLiveliness`, and asymmetric `AttackSmoothing` / `ReleaseSmoothing`.
- **Audio Transport, Microservice Bridge & Curve Export (`Audio2FaceBridge.{h,cpp}`, `Audio2FaceSystem.{h,cpp}`)**:
  - `Playing` / `Looping` / `PlaybackTime` scrub transport, value-gated 52-channel `MorphTargetWeights` updates, and articulated child face-rig driving.
  - 52-channel animation curve export to **JSON** and **CSV** under `Assets/Exports/Audio2Face/`.
  - Pluggable `RemoteAudio2FaceProvider` JSON request/response microservice seam carrying all 10 emotion axes with automatic fallback to the local clean-room formant/PGD solver.
- **Native Lucia Editor UI & Scene View Gizmos (`Editor/`, `Assets/UI/`)**:
  - Both `Audio2FacePanel` (**Tools -> Animation -> Audio2Face**) and `Audio2FaceInspector` expose all six upstream sections (`Audio Input & Bridge`, `Audio2Emotion (10-Axis & Post-Process)`, `Skin & Face Post-Processing`, `Eyes, Tongue & Teeth`, `Blendshape Solver (PGD)`, and `Live 52-Channel Readout & Export`) with coalesced Undo/Redo, collapsible info cards, grouped live readouts, and JSON/CSV export actions.
  - **Scene View Gizmos (`Audio2FaceGizmo.{h,cpp}`)**: Live 3D face framing reticle, jaw-open arc and mouth aperture indicator, left/right eye gaze & micro-saccade rays, and RMS speech energy ring.
  - **Hierarchy Create Menu (`Audio2FaceEditorModuleInit.cpp`)**: Undoable **Create -> Animation -> Audio2Face Talking Face** entry spawning an articulated talking face rig.

## Upstream Parity Gap Notes

- Pretrained neural acoustic-to-expression inference networks and CUDA/TensorRT runtimes are intentionally **not bundled** due to weight licensing and binary distribution boundaries. The local clean-room Goertzel formant analyzer, 10-axis emotion post-processor, PGD blendshape solver, and Skin/Eyes/Tongue/Teeth post-processing drive all 52 channels immediately out of the box, while `RemoteAudio2FaceProvider` provides the pluggable microservice bridge seam (`TransportFn` + JSON protocol) for external user-run NVIDIA Audio2Face-3D servers.
- `MorphTargetWeights::kMaxWeights` (64) accommodates all 52 standard channels; rigs combining 52 channels with extra corrective shapes above 64 require a wider morph buffer in the core renderer.
