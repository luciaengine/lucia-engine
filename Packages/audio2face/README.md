# Audio2Face

Clean-room C++20 audio-driven 52-channel facial animation package with formant viseme analysis, 6-axis emotion modulation, PGD-regularized blendshape solving, WAV decoding/resampling, live `MorphTargetWeights` ECS driving, and a native editor panel/inspector.

## License and Boundary

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All headers, source files, icons, layouts, and tests are original clean-room implementations.
- **No bundled weights or SDK:** Proprietary pretrained neural weights and external runtime inference SDKs are not bundled or downloaded here.

## Features

- **WAV Loader & Synthetic Cadence (`Audio2FaceWavLoader.{h,cpp}`)**: RIFF/WAVE reader supporting 8/16/24/32-bit PCM and 32-bit IEEE float, mono downmix, 16 kHz linear resampler, plus deterministic formant-rich synthetic speech generator for live preview without an external file or microphone.
- **Formant Viseme & PGD Solver (`Audio2FaceFormantSolver.{h,cpp}`)**:
  - Goertzel DFT filterbank across F1/F2/F3 bands + zero-crossing rate + RMS energy.
  - Full 52-channel standard facial blendshape mapping including periodic natural blinks and subtle gaze micro-saccades.
  - 6-axis emotion modulator (`Neutral`, `Joy`, `Anger`, `Sadness`, `Fear`, `Surprise`).
  - Projected gradient descent (PGD) solver enforcing `[0, 1]` bounds, L2 ridge shrinkage, bilateral symmetry coupling, and asymmetric attack/release temporal smoothing.
- **Microservice Bridge (`Audio2FaceBridge.{h,cpp}`)**: JSON request/response/stream serializers and pluggable `RemoteAudio2FaceProvider` with local formant fallback.
- **Live Runtime (`Audio2FaceComponent.h`, `Audio2FaceSystem.{h,cpp}`, `Audio2FaceSceneSchema.{h,cpp}`)**: Value-gated writes to `Components::MorphTargetWeights` (52 channels, bumping `version`) plus optional procedural child face-rig indicator animation.
- **Editor UI**: Custom inspector + `AssetBoundDockPanel` under **Tools -> Animation -> Audio2Face** with undo/redo, 6 emotion sliders, solver controls, live channel readouts, and **Spawn Talking Face Demo**.

## Upstream Parity Gap Notes

- Pretrained neural acoustic-to-expression inference networks are intentionally **not bundled** due to weight licensing and repository size boundaries. The local clean-room Goertzel formant analyzer + 6-axis emotion modulator + PGD blendshape solver drives all 52 channels immediately out of the box, while `RemoteAudio2FaceProvider` provides the pluggable microservice bridge seam (`TransportFn` + JSON protocol) for external user-run inference servers.
- `MorphTargetWeights::kMaxWeights` (64) accommodates all 52 standard channels; rigs combining 52 channels with extra corrective/expression shapes above 64 require a wider morph buffer in the core renderer.
