# Editor application target

set(EDITOR_SOURCES
    # 2D editing: tile maps, tile sets, the tile palette, sprite traits and sorting layers.
    Source/TileMap/TileLayer/TileLayerCommands.cpp
    Source/TileMap/TileLayer/TileLayerEdits.cpp
    Source/TileMap/TileLayer/TileLayerSelection.cpp
    Source/TileMap/TileMapAssetCreation.cpp
    Source/TileMap/TileMapEditCommand.cpp
    Source/TileMap/TileMapEditContext.cpp
    Source/TileMap/TileMapEditorIntegration.cpp
    Source/TileMap/TileMapSourceImport.cpp
    Source/TileMap/TileMapTerrainBrush.cpp
    Source/TileMap/TileReplaceEdit.cpp
    Source/TileMap/TileSetAtlasLookup.cpp
    Source/TileMap/TileSetDocument.cpp
    Source/Panels/TilePaletteBrushList.cpp
    Source/Panels/TilePaletteGrid.cpp
    Source/Panels/TilePaletteIntGridList.cpp
    Source/Panels/TilePaletteLayerList.cpp
    Source/Panels/TilePalettePanel.cpp
    Source/Panels/TilePaletteTerrainList.cpp
    Source/Panels/TileRulesEditorPanel.cpp
    Source/Panels/TileSetCollisionEditor.cpp
    Source/Panels/TileSetEditorPanel.cpp
    Source/Panels/SpriteFramesEditorPanel.cpp
    Source/Panels/TileSetTerrainBitEditor.cpp
    Source/SceneView/TileMapPaintOverlay.cpp
    Source/SceneView/TileMapPaintTool.cpp
    Source/SceneView/Moss/MossSurfacePaint.cpp
    Source/SceneView/Moss/MossBrush.cpp
    Source/SceneView/SurfaceAging/SurfaceAgingTool.cpp
    Source/SceneView/SurfaceBlend/SurfaceBlendTool.cpp
    Source/SceneView/Moss/MossTufts.cpp
    Source/SceneView/Moss/MossBakeQueue.cpp
    Source/SceneView/Moss/NativeMossField.cpp
    Source/SceneView/Moss/NativeMossGlb.cpp
    Source/SceneView/TileMapPaintToolStripEntry.cpp
    Source/Thumbnails/TileMapThumbnailComposite.cpp
    Source/Thumbnails/TileThumbnailHandler.cpp
    Source/Thumbnails/ThumbnailImageCache.cpp
    Source/Thumbnails/ThumbnailImageOps.cpp
    Source/Thumbnails/SpriteFramesThumbnailHandler.cpp
    Source/Inspectors/TileMapLayerInspector.cpp
    Source/Inspectors/Sprite2DComponentTraits.cpp
    Source/Rendering/Sorting/RenderSortingEditor.cpp
    Source/Rendering/Sorting/SortingLayerSettings.cpp
    Source/Rendering/Sorting/SortingLayerSettingsView.cpp
    Source/Rendering/Sorting/SortingLayerSettingsWriter.cpp
    Source/Rendering/Sorting/RenderSortingDiagnostic.cpp
    Source/Rendering/Sorting/RenderSortingEdit.cpp
    Source/Rendering/Sorting/RenderSortingFields.cpp
    Source/DebugServer/TileMapDebugHandlers.cpp
    Source/DebugServer/TileMapRulesCommands.cpp
    Source/DebugServer/TileMapRulesWindow.cpp
    Source/main.cpp
    Source/Editor/Application/BuildConfigStatus.cpp
    Source/Editor/Application/EditorVersion.cpp
    Source/Editor/Application/MainWindowTitle.cpp
    Source/Editor/Registries/EditorModuleRegistries.cpp
    Source/EditorApplication/EditorApplication.cpp
    Source/DeviceLossSurfacer.cpp
    Source/Diagnostics/MainThreadHangWatchdog.cpp
    Source/Diagnostics/ProfilingHints.cpp
    Source/Diagnostics/FramePhase/FramePhaseHistory.cpp
    Source/Diagnostics/FramePhase/FramePhaseRecorder.cpp
    Source/EditorTreeTitleIconVars.cpp
    Source/Editor/Settings/Render/RenderPipelineSettings.cpp
    Source/Editor/Assets/AssetRelativePath.cpp
    Source/Editor/BuildExporters/MobileBuildExporter.cpp
    Source/Editor/BuildExporters/SteamDeck/SteamDeckBuildExporter.cpp
    Source/Editor/BuildExporters/SteamDeck/SteamDeckToolLaunches.cpp
    Source/Editor/BuildExporters/WebBuildExporter.cpp
    Source/Editor/BuildExporters/StandaloneThreeBuildExporter.cpp
    Source/Editor/Settings/BuildRenderPipelineSettings.cpp
    Source/Editor/Settings/BuildSettingsPage.cpp
    Source/Editor/Settings/BuildSettingsStore.cpp
    Source/Editor/Settings/DirectionalShadowSettingsPage.cpp
    Source/Editor/Settings/ExperimentalRenderingSettingsPage.cpp
    Source/Editor/Settings/InterfaceSettingsPage.cpp
    Source/Editor/Settings/SearchBarSettingsPage.cpp
    Source/Editor/Settings/StartupSettingsPage.cpp
    Source/Editor/Settings/InputBindingsSettingsPage.cpp
    Source/Editor/Settings/AssetPreviewSettings.cpp
    Source/Editor/Settings/ControlAppearanceSettings.cpp
    Source/Editor/Settings/AudioEnabledSettings.cpp
    Source/Editor/Settings/LodProjectSettingsWriter.cpp
    Source/Editor/Settings/Physics/PhysicsSettingsPage.cpp
    Source/Editor/Settings/GameUIScaleSettingsPage.cpp
    Source/Editor/Settings/SceneViewExposureSettingsPage.cpp
    Source/Editor/Settings/GraphSettingsPage.cpp
    Source/Editor/Settings/LodSettingsPage.cpp
    Source/Editor/Settings/Render/AntiAliasingSettingsPage.cpp
    Source/Editor/Settings/Render/RenderLayersSettingsPage.cpp
    Source/Editor/Settings/Render/VirtualMaterialSettingsPage.cpp
    Source/Editor/Settings/Render/SurfaceBlendSettingsPage.cpp
    Source/Editor/Settings/ScriptPackages/ScriptPackagesSettingsPage.cpp
    Source/Editor/Settings/ScriptPackages/ScriptPackagesList.cpp
    Source/Editor/Settings/SettingsSectionBreak.cpp
    Source/Editor/Settings/SettingsTextFieldRow.cpp
    Source/Editor/Settings/SettingsTreeDataProvider.cpp
    Source/Editor/Settings/Physics/PhysicsProjectSettings.cpp
    Source/Editor/Settings/ProjectUIScaleBinding.cpp
    Source/Editor/Settings/Render/RenderProjectSettings.cpp
    Source/Editor/Settings/AutoLodImportSettings.cpp
    Source/Editor/Settings/SvgRasterSettings.cpp
    Source/Editor/Settings/UIScaleProjectSettingsWriter.cpp
	Source/Editor/RenderGraphTickRegistry.cpp
	Source/Editor/Hierarchy/HierarchySearch.cpp
	Source/Editor/Hierarchy/HierarchyEnableState.cpp
	Source/Editor/Hierarchy/HierarchyRowActivity.cpp
	Source/Editor/Hierarchy/HierarchyRowEye.cpp
	Source/Editor/Hierarchy/HierarchyLightIconTint.cpp
	Source/Editor/Hierarchy/HierarchyNavigationBar.cpp
	Source/Editor/Hierarchy/HierarchyRenderLayerEdit.cpp
	Source/Editor/Hierarchy/HierarchyLayerControls.cpp
	Source/Editor/Hierarchy/HierarchyDataProvider.cpp
	Source/Editor/Hierarchy/HierarchyReparentRules.cpp
	Source/Startup/BuiltinAssetSync.cpp
	Source/Startup/ChannelJobAfterLoad.cpp
	Source/Startup/EditorCommandLine.cpp
	Source/Startup/EditorPathPolicy.cpp
	Source/Startup/EditorSessionDescriptor.cpp
	Source/Startup/EditorStartup.cpp
	Source/Startup/StartupWindowShowGate.cpp
	Source/Startup/WindowForegroundRule.cpp
	Source/Automation/EditorSmokeHooks.cpp
	Source/Automation/UiReplayRunner.cpp
	Source/Telemetry/RGCsvSidecar.cpp
    Source/Assets/AssetCreation.cpp
    Source/Assets/CreatedFileSelectionJoin.cpp
    Source/Assets/AssetPipelineCommands.cpp
    Source/Assets/AssetRename.cpp
    Source/Assets/AssetRenameController.cpp
    Source/UndoRedo/GenericEditUndo.cpp
    Source/UndoRedo/EntityComponentsEdit.cpp
    Source/Inspectors/EntityHeader/InspectorEntityNameField.cpp
    Source/UndoRedo/RenameAssetCommand.cpp
    Source/UndoRedo/SetAssetMetaValueCommand.cpp
    Source/UndoRedo/Spline/SplinePointEdits.cpp
    Source/UndoRedo/Spline/SplineNetworkRecordCommand.cpp
    Source/Assets/AsyncAssetHelpers.cpp
    Source/Assets/TexturePreparingStatusItem.cpp
    Source/Editor/Registries/BuiltInStatusBarItems.cpp
    Source/Assets/EntityMaterialTextureAssign.cpp
    Source/Assets/SpriteEntityFactory.cpp
    Source/Editor/Entities/ComponentEnabledToggle.cpp
    Source/Editor/Entities/ComponentRemoval.cpp
    Source/Editor/Entities/SkyboxEntityFactory.cpp
    Source/Assets/AssetsBrowserController.cpp
    Source/Assets/AssetsDropDestination.cpp
    Source/Assets/SystemFileDrag.cpp
    Source/Assets/AssetsFolderDropRegistry.cpp
    Source/Editor/Assets/EditorAssetActionsInstall.cpp
    Source/Editor/Assets/ElementThumbnails.cpp
    Source/Assets/AssetPresetCategories.cpp
    Source/Assets/AssetsDataProviders.cpp
    Source/Assets/DownloadPillOverlay.cpp
    Source/Assets/Polyhaven/PolyhavenDownloadManager.cpp
    Source/Assets/Polyhaven/PolyhavenPlaceholderFactory.cpp
    Source/Assets/Polyhaven/PolyhavenService.cpp
    Source/UI/InlineRenameSession.cpp
    Source/UI/SmartFolder/SmartFolder.cpp
    Source/UI/SmartFolder/SmartFolderController.cpp
    Source/UI/SmartFolder/SmartFolderManager.cpp
    Source/UI/SmartFolder/SmartFolderCommands.cpp
    Source/UI/SmartFolder/SmartFolderFilterEvaluator.cpp
    Source/UI/SmartFolder/SmartFolderInspector.cpp
    Source/UI/EditorUIFontSettings.cpp
    Source/Panels/AssetsPanel.cpp
    Source/Panels/TodoPanel.cpp
    Source/Panels/BookmarksPanel.cpp
    Source/Panels/UndoHistory/UndoHistoryPanel.cpp
    Source/Panels/BuildPanel.cpp
    Source/Panels/BuildPanel/StatusText.cpp
    Source/Panels/BuildPanel/ExportRequirementsSection.cpp
    Source/Panels/BuiltInPanelTypes.cpp
    Source/Panels/LightTable/LightTablePanel.cpp
    Source/Panels/MovieRecorderPanel.cpp
    Source/Panels/HierarchyPanel.cpp
    Source/Editor/Hierarchy/HierarchyEntity/HierarchyEntityIcon.cpp
    Source/Editor/Hierarchy/SpritePreview/SpritePreview.cpp
    Source/Editor/Hierarchy/HierarchyOrdering.cpp
    Source/Editor/Hierarchy/HierarchyEmptyParent.cpp
    Source/Editor/Hierarchy/HierarchyEntity/HierarchyEntityCommands.cpp
    Source/Editor/Hierarchy/HierarchyEntity/HierarchyEntityDelete.cpp
    Source/Editor/Hierarchy/HierarchyEntity/HierarchyEntityRename.cpp
    Source/Editor/Hierarchy/HierarchyReparent.cpp
    Source/Panels/InspectorPanel.cpp
    Source/Inspectors/EntityHeader/InspectorEntityTagsRow.cpp
    Source/UI/PostedRefresh.cpp
    Source/Panels/AssetViewPanel.cpp
    Source/Panels/LogPanel/LogChannelPopover.cpp
    Source/Panels/LogModel.cpp
    Source/Panels/LogPanel.cpp
    Source/Panels/LogView.cpp
    Source/Panels/Script/ScriptDiagnosticsByAssembly.cpp
    Source/Panels/Script/ScriptErrorsPanel.cpp
    Source/Panels/ShaderErrors/ShaderErrorRows.cpp
    Source/Panels/ShaderErrors/ShaderErrorsPanel.cpp
    Source/Panels/Scribe/ScribeDocument.cpp
    Source/Panels/Scribe/ScribeEditCommand.cpp
    Source/Panels/Scribe/ScribePanel.cpp
    Source/Panels/Scribe/ScribeWorkspace.cpp
    Source/Panels/UIBuilder/UiBuilderDocument.cpp
    Source/Panels/UIBuilder/UiBuilderPanel.cpp
    Source/Panels/MonitorsPanel.cpp
    Source/Panels/RenderGraphPanel.cpp
    Source/Panels/CpuProfilerPanel.cpp
    Source/Panels/VisualProfilerPanel.cpp
    Source/Panels/VramPanel.cpp
    Source/Panels/ProjectPicker/ProjectCard.cpp
    Source/Panels/ProjectPicker/ProjectCard.h
    Source/Panels/ProjectPicker/ProjectPickerModal.cpp
    Source/Panels/ProjectPicker/ProjectPickerModal.h
    Source/Projects/ProjectCatalog.cpp
    Source/Projects/ProjectCatalogService.cpp
    Source/Projects/NewProjectLocation.cpp
    Source/Projects/Creator/ProjectBackupStore.cpp
    Source/Projects/Creator/ProjectRevisionStore.cpp
    Source/Projects/ProjectAcquisition.cpp
    Source/Projects/ProjectStartupScene.cpp
    Source/Projects/SubprocessStream.cpp
    Source/Panels/SaveSceneAsModal.cpp
    Source/Panels/DownloadInProgressModal.cpp
    Source/Panels/SaveSceneChangesModal.cpp
    Source/Panels/RestoreSceneBackupModal.cpp
    Source/Panels/RenameLayoutModal.cpp
    Source/Panels/CameraCustomAspectModal.cpp
    Source/Panels/AddTagModal.cpp
    Source/Panels/PlayModeChangeReviewModal.cpp
    Source/Panels/VideoPlayerModal.cpp
    Source/EditorVideoPlayerController.cpp
    Source/Panels/GameViewPanel.cpp
    Source/SceneView/SceneViewPanel.cpp
    Source/SceneView/SceneViewPanelMenus.cpp
    Source/SceneView/SceneViewPanelQuad.cpp
    Source/Panels/SettingsPanel.cpp
    Source/Panels/SettingsPanelTreeScaling.cpp
	Source/Panels/CompletionPopup.cpp
	Source/Panels/Script/ScriptEditorPanel.cpp
	Source/Panels/Script/ScriptSyntax.cpp
	Source/Panels/Script/ScriptTextArea.cpp
    Source/Panels/ColorPicker.cpp
    Source/Panels/ColorPickerPopup.cpp
    Source/Panels/SceneCameraSettingsPopup.cpp
    Source/ColorPicker/ColorPickerPresenter.cpp
    Source/ColorPicker/ColorPickerScope.cpp
    Source/ColorPicker/ColorPickerWindow/ColorPickerWindow.cpp
    Source/ColorPicker/ColorPickerEditorIntegration.cpp
    Source/ColorPicker/ColorPickerWindow/ColorPickerWindowInput.cpp
	Source/Panels/DiffPanel.cpp
    Source/Panels/Animation/AnimationWindowPanel.cpp
    Source/Panels/Animation/ElementInstanceLedger.cpp
    Source/Panels/MixerPanel.cpp
    Source/Panels/TimelineBarElement.cpp
    Source/Panels/DopeSheetView.cpp
    Source/Panels/CurvesGraphView.cpp
    Source/Panels/TimeComposite/TimeCompositeView.cpp
    Source/Panels/LaneClipEditorView.cpp
    Source/Panels/SequencerModelSerialization.cpp
    Source/Panels/TimeComposite/TimeCompositeTimelineBridge.cpp
    Source/Panels/UIDemoPanel.cpp
    Source/Panels/MissingAssetsPanel.cpp
    Source/Panels/PackageManagerPanel.cpp
    Source/MissingAssetTracker.cpp
    Source/Panels/WebPanel.cpp
    Source/PlayMode/PlayModeEntryGate.cpp
    Source/PlayMode/PlayModeEntryModal.cpp
    Source/PlayMode/PlayModeManager.cpp
    Source/PlayMode/PlayModeGameViewFocus.cpp
    Source/PlayMode/ModelAnimationPlayMode.cpp
    Source/PlayMode/AnimationPlayModeHelpers.cpp
    Source/PlayMode/RuntimeInputConnection.cpp
    Source/PlayMode/PlayButtonMenu.cpp
    Source/PlayMode/PlayButtonState.cpp
    Source/PlayMode/GameViewPointerLock.cpp
    Source/PlayMode/WindowCursorLock.cpp
    Source/Scene/DefaultSceneEntities.cpp
    Source/Scene/SceneAutoSaveSettings.cpp
    Source/Scene/SceneBackupRecovery.cpp
    Source/Scene/SceneDocumentManager.cpp
    Source/DrivenFields/DrivenLinesLeftOutLog.cpp
    Source/Scene/SceneLoadProgressOverlay.cpp
    Source/Scene/SceneEditorController.cpp
    Source/Scene/SceneThumbnailCapture.cpp
    Source/GameView/GameViewController.cpp
    Source/GameView/GameViewMovieCapture.cpp
    Source/GameView/GameViewRenderCoordinator.cpp
    Source/MovieRecorderController.cpp
    Source/MovieRecorderToolbarMenu.cpp
    Source/SceneView/SceneViewController.cpp
    Source/EditorComponentInstantiations.cpp
    Source/Scripting/EditorScriptMenuRegistry.cpp
    Source/Scripting/ScriptStatusIndicator.cpp
    Source/Scripting/ScriptStatusIndicator.h
	Source/Thumbnails/FolderBakeReport.cpp
	Source/Thumbnails/FolderBakeStatus.cpp
	Source/Thumbnails/SimpleThumbnailProvider.cpp
	Source/Thumbnails/ThumbnailService.cpp
	Source/Thumbnails/ThumbnailMenuItems.cpp
	Source/Thumbnails/ShaderGraphThumbnailMaterial.cpp
	Source/Inspectors/CubeLut/CubeLutStripBands.cpp
	Source/Inspectors/CubeLut/CubeLutStripRequest.cpp
	Source/Inspectors/CubeLut/CubeLutThumbnailHandler.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailHandler.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailBakeQueue.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailBakedImages.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailCacheFiles.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailImports.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailPngPersistence.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailPreviewScene.cpp
	Source/Thumbnails/ModelThumbnail/ModelThumbnailRenderLanes.cpp
	Source/Thumbnails/TextureThumbnailHandler.cpp
	Source/Thumbnails/VideoThumbnailHandler.cpp
	Source/UI/UniversalSearchProvider.cpp
	Source/Search/UniversalSearchController.cpp
	Source/Packages/PackageManagerController.cpp
	Source/Display/HdrOutputController.cpp
	Source/Docking/LayoutPresetController.cpp
	Source/Docking/WorkingLayoutPersistence.cpp
	Source/EditorDockNodeJson.cpp
	Source/Display/HdrOutputMatch.cpp
	Source/Display/WindowSwapchainResize.cpp
	Source/Docking/FloatingFrameHost.cpp
	Source/Docking/WindowDockingController.cpp
	Source/UI/EditorTags.cpp
	Source/UI/GameplayTagAppearance.cpp
	Source/Editor/Settings/ComponentTag/ComponentTagSettingsSection.cpp
	Source/Editor/Settings/ComponentTag/ComponentTagRename.cpp
	Source/UI/ToolbarDragDrop.cpp
	Source/UI/UIAccentStyleHelper.cpp
	Source/UI/UICursorHelper.cpp
	Source/UI/UILabelHelpers.cpp
	Source/UI/DragDropGhostRenderers.cpp
	Source/UI/MaterialTexturePreviewHost.cpp
	Source/UI/ViewOverlay/ViewOverlayHost.cpp
	Source/UI/ViewOverlay/ViewOverlayLayer.cpp
	Source/UI/BuiltInViewOverlays.cpp
	Source/Assets/PendingAssetLoadsOverlay.cpp
	Source/Editor/Materials/ShaderCompileProgressOverlay.cpp
	Source/Editor/Materials/MaterialFile.cpp
	Source/Editor/RenderPipeline/RenderPipelineStandInNotice.cpp
	Source/UI/Controls/SceneViewToolbar.cpp
	Source/UI/Controls/SceneViewLayersField.cpp
	Source/UI/Controls/ScenePostFxMenu.cpp
	# A pooled staging view shown in any panel, with its own orbit camera.
	Source/UI/Controls/StagingViewport.cpp
	Source/UI/Controls/LayoutPresetToolbar.cpp
	Source/UI/Controls/EditorTopToolbar.cpp
	Source/UI/Controls/EditorTitleBar.cpp
	Source/UI/Controls/EditorBuildStatus.cpp
	Source/UI/Controls/ListItemActions.cpp
	Source/UI/Controls/SeedField.cpp
	Source/UI/Controls/FloatRangeField.cpp
	Source/UI/Controls/TransientNotice.cpp
	Source/UI/Controls/SkyDayKeyGradientBar.cpp
	Source/UI/Controls/CurveField.cpp
	Source/UI/Controls/NineSliceField.cpp
	Source/UI/Controls/CubicBezierField.cpp
	Source/UI/Controls/CurveTangents.cpp
	Source/UI/Controls/CurvePresets.cpp
	Source/UI/Controls/CurvePresetPicker.cpp
	Source/UI/Controls/EntityMemberList/EntityMemberList.cpp
	Source/UI/Controls/EntityMemberList/EntityMemberList.h
	Source/UI/Controls/SplineJunctionList/SplineJunctionList.cpp
	Source/UI/Controls/SplineJunctionList/SplineJunctionList.h
	Source/UI/Layout/DockConfigElements.cpp
	Source/UI/Layout/EditorDockConfigParser.cpp
	Source/Inspectors/TransformInspector.cpp
	Source/Inspectors/Vector3Row.cpp
	Source/Inspectors/BuiltInComponentTraits.cpp
	Source/Inspectors/BuiltInInspectorRegistration.cpp
	Source/Inspectors/ComponentIconClass.cpp
	Source/Inspectors/ComponentPresets.cpp
	Source/Inspectors/ComponentSortOrder.cpp
	Source/Inspectors/DefaultComponentInspector.cpp
	Source/Inspectors/GeneratedEntityNotice.cpp
	Source/Inspectors/InspectorEntityActivity.cpp
	Source/Inspectors/InspectorOverrideRows.cpp
	Source/Inspectors/InspectorSectionHosts.cpp
	Source/Inspectors/PreservedFieldNotice.cpp
	Source/Inspectors/InspectorComponent/InspectorComponentSection.cpp
	Source/Inspectors/MeshRendererInspector.cpp
	Source/Inspectors/GeoloResolutionInspector.cpp
	Source/Inspectors/ThreeppFeatureInspectors.cpp
	Source/Inspectors/ShadowCastingRow.cpp
	Source/Inspectors/RenderLayers/RenderLayerField.cpp
	Source/Inspectors/Navigation/NavigationAgentInspector.cpp
	Source/Inspectors/Navigation/NavigationSurfaceInspector.cpp
	Source/Inspectors/SplineRecipe/SplineRecipeInspector.cpp
	Source/Inspectors/SplineRecipe/Paving/SplinePavingInspector.cpp
	Source/Inspectors/SplineRecipe/Paving/SplinePavingSettingRows.cpp
	Source/Inspectors/Spline/SplineExtrudeInspector.cpp
	Source/Inspectors/SkinnedMeshRendererInspector.cpp
	Source/Inspectors/AnimatorInspector.cpp
	Source/Inspectors/ValueCurveInspector.cpp
	Source/Inspectors/AnimationPreviewManager.cpp
	Source/Inspectors/CameraInspector.cpp
	Source/Inspectors/CameraPixelsPerUnitRows.cpp
	Source/Inspectors/ExposureCompensationCurveRow.cpp
	Source/Inspectors/LightInspector.cpp
	Source/Inspectors/LensFlareSourceInspector.cpp
	Source/Inspectors/Trail3DInspector.cpp
	Source/Inspectors/MeasureInspector.cpp
	Source/Editor/Hierarchy/HierarchyGameplayTags.cpp
	Source/Inspectors/Physics/PhysicsBodyInspector.cpp
	Source/Inspectors/Physics/PhysicsAdvancedInspectors.cpp
	Source/Inspectors/CharacterControllerInspector.cpp
	Source/Inspectors/Physics/PhysicsColliderInspector.cpp
	Source/Inspectors/MaterialInheritance/MaterialInheritanceInspector.cpp
	Source/Inspectors/LiveMaterialInspector.cpp
	Source/Inspectors/MaterialInspector.cpp
	Source/Inspectors/MaterialInspectorSections.cpp
	Source/Inspectors/MaterialKeyNotices/UndeclaredKeysNotice.cpp
	Source/Inspectors/MaterialKeyNotices/UnusedValuesNotice.cpp
	Source/Inspectors/ModelInspector.cpp
	Source/Inspectors/BoneLOD/BoneLODTreeProvider.cpp
	Source/Inspectors/BoneLOD/ModelBoneLODSection.cpp
	Source/Inspectors/ModelInspectorTabs.cpp
	Source/Inspectors/Model/ModelRigButtons.cpp
	Source/Inspectors/Model/ModelRigFile.cpp
	Source/Inspectors/ModelSettingsReload.cpp
	Source/Inspectors/SubmeshLodProvenance.cpp
	Source/Inspectors/Texture/TextureCoveragePolicyRows.cpp
	Source/Inspectors/Texture/TextureLoadingSuffix.cpp
	Source/Inspectors/PendingAssetHeader.cpp
	Source/Inspectors/Texture/TextureInspector.cpp
	Source/Inspectors/ShaderInspector.cpp
	Source/Inspectors/ScriptInspector.cpp
	Source/Inspectors/NativeSourceInspector.cpp
	Source/Inspectors/RenderPipeline/RenderPipelineInspector.cpp
	Source/Inspectors/RenderPipeline/ShadowMapPassFields.cpp
	Source/Sky/SkyEnvironment/SkyEnvironmentInspector.cpp
	Source/Inspectors/DayOfYearText.cpp
	Source/Sky/SkyDayCurveRow.cpp
	Source/Inspectors/LuxText.cpp
	Source/Sky/SkySun/SkySunCurveReference.cpp
	Source/Sky/SkySun/SkySunDriveRows.cpp
	Source/Sky/SkySun/SkySunIlluminanceRow.cpp
	Source/Sky/SkySun/SkySunLightCard.cpp
	Source/Sky/SkyStarLookRow.cpp
	Source/Sky/SkyStarSeenByRow.cpp
	Source/Sky/SkySun/SkySunPathRows.cpp
	Source/Sky/SkySun/SkySunPathCaptions.cpp
	Source/Sky/SkySun/SkySunReadoutCard.cpp
	Source/Sky/SkySun/SkySunReadoutText.cpp
	Source/Inspectors/AmbientLightInspector.cpp
	Source/Inspectors/SkyboxInspector.cpp
	Source/Inspectors/OceanWaveSpectrumInspector.cpp
	Source/Inspectors/WaterRippleInspector.cpp
	Source/Inspectors/OceanDepthCacheSourceInspector.cpp
	Source/Inspectors/LakeSurfaceInspector.cpp
	Source/Inspectors/ShallowWaterInspector.cpp
	Source/Inspectors/ProceduralGraphInspector.cpp
	Source/Ocean/OceanDepthCacheSave.cpp
	Source/Inspectors/Particles/ParticleInspector.cpp
	Source/Inspectors/Particles/Controls/ParticlePreviewControls.cpp
	Source/Inspectors/Particles/ParticleStack/ParticleStackInspector.cpp
	Source/Inspectors/Particles/ParticleStack/ParticleStackEditor.cpp
	Source/Inspectors/Particles/ParticleParameterFields.cpp
	Source/Inspectors/Particles/ParticleProcessorSearchProvider.cpp
	Source/Inspectors/Particles/ParticleEmitterStackSection.cpp
	Source/Inspectors/Particles/ParticleStack/ParticleStackReference.cpp
	Source/Inspectors/Particles/ParticleRendererInspector.cpp
	Source/Inspectors/PostProcessVolumeInspector.cpp
	Source/Inspectors/WindVolumeInspector.cpp
	Source/Inspectors/SurfaceAging/SurfaceAgingInspector.cpp
	Source/Inspectors/ForestStandInspector.cpp
	Source/Inspectors/PostProcessEffects/BloomEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ChromaticAberrationEffectInspector.cpp
    Source/Inspectors/PostProcessEffects/DepthPixelationEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/DepthOfFieldEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/FilmSimulation/FilmSimulationEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/FilmSimulation/FilmStockPicker.cpp
	Source/Inspectors/PostProcessEffects/AmbientOcclusionEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ScreenSpaceReflectionsEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ContrastAdaptiveSharpenEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ExposureAdjustmentEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/CrtEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ComicOutlineEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/FastBlurEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/HeatDistortionEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/PostProcessAdvancedEffectInspectors.cpp
    Source/Inspectors/PostProcessEffects/SnowEffectInspector.cpp
    Source/Inspectors/PostProcessEffects/RainSettingsEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/VhsEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/HeightFogEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ColorFilterEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ColorGradeEffectInspector.cpp
	Source/Inspectors/CubeLut/CubeLutAssetInspector.cpp
	Source/Inspectors/CubeLut/CubeLutEffectInspector.cpp
	Source/Inspectors/CubeLut/CubeLutPreview.cpp
	Source/Inspectors/CubeLut/CubeLutStageNotice.cpp
	Source/Inspectors/CubeLut/CubeLutPreviewPopover.cpp
	Source/Inspectors/PostProcessEffects/DebandEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/VignetteEffectInspector.cpp
	Source/Inspectors/PostProcessEffects/ShadowSettingsEffectInspector.cpp
	Source/Inspectors/AtmosphericCloudLayerInspector.cpp
	Source/Inspectors/VolumetricCloudsInspector.cpp
	Source/Inspectors/ContactShadowReceiverInspector.cpp
	Source/Inspectors/SurfaceBlendInspector.cpp
	Source/Inspectors/PostProcessEffects/VolumetricFogEffectInspector.cpp
	Source/Inspectors/AudioInspector.cpp
	Source/Inspectors/ShipRules/SetShipRuleCommand.cpp
	Source/Inspectors/ShipRules/ShipRuleRow.cpp
	Source/Inspectors/ShipRules/ShipRuleSelection.cpp
	Source/Inspectors/FarRepresentation/FarForm/FarFormList.cpp
	Source/Inspectors/FarRepresentation/FarForm/FarFormRow.cpp
	Source/Inspectors/FarRepresentation/FarForm/FarFormStatusView.cpp
	Source/Inspectors/FarRepresentation/ModelImpostor/ModelImpostorList.cpp
	Source/Inspectors/FarRepresentation/ModelImpostor/ModelImpostorSection.cpp
	Source/Inspectors/AudioEmitterInspector.cpp
	Source/Inspectors/SkeletonProfileInspector.cpp
	Source/Inspectors/HumanoidRigInspector.cpp
	Source/Inspectors/RetargetMapInspector.cpp
	Source/Terrain/TerrainEntityProvisioning.cpp
	Source/Terrain/TerrainBaseSourceSection.cpp
	Source/Terrain/TerrainHeightmapCandidates.cpp
	Source/Terrain/TerrainHeightmapInspector.cpp
	Source/Terrain/RawHeightmapSettingsCommit.cpp
	Source/Terrain/TerrainInspector.cpp
	Source/Terrain/Planet/PlanetEditsNotice.cpp
	Source/Terrain/Planet/PlanetAtmosphereRows.cpp
	Source/Terrain/TerrainDrawnNotice.cpp
	Source/Terrain/TerrainSizingNotice.cpp
	Source/Terrain/TerrainPageCookOverlay.cpp
	Source/Terrain/TerrainInView/NewPlanetFrame.cpp
	Source/Terrain/TerrainInView/TerrainGroundWatch.cpp
	Source/Terrain/TerrainInView/TerrainInViewOverlay.cpp
	Source/Terrain/TerrainModifier/GeneratedNoiseNoticeHost.cpp
	Source/Terrain/TerrainModifier/TerrainModifierInspectors.cpp
	Source/Terrain/TerrainVolumeNotices.cpp
	Source/Terrain/TerrainGrass/TerrainGrassPresetRow.cpp
	Source/Terrain/TerrainGrass/TerrainGrassRecipeRow.cpp
	Source/Terrain/TerrainGrass/TerrainGrassRegionRows.cpp
	Source/Terrain/TerrainColorZoneInspector.cpp
	Source/Terrain/TerrainMaterialLibraryMint.cpp
	Source/Terrain/TerrainMaterialDropModal.cpp
	Source/Terrain/TerrainMaterialLibraryInspector.cpp
	Source/Navigation/NavigationBakedDataSave.cpp
	Source/Terrain/TerrainGrass/TerrainGrassVocabulary.cpp
	Source/Terrain/TerrainRoleMaterials.cpp
	Source/Terrain/TerrainRule/TerrainRuleConditionVocabulary.cpp
	Source/Terrain/TerrainRule/TerrainRuleWeightProfileStrip.cpp
	Source/Terrain/TerrainRule/TerrainRuleRows.cpp
	Source/Terrain/TerrainRule/TerrainRuleNotices.cpp
	Source/Terrain/TerrainRule/TerrainRuleAddPicker.cpp
	Source/Terrain/TerrainRule/TerrainRuleAddSearchProvider.cpp
	Source/Terrain/TerrainRule/TerrainRuleEdit.cpp
	Source/Terrain/TerrainInteractiveModifierEdit.cpp
	Source/Terrain/Planet/PlanetHeightLayerSaver.cpp
	Source/Terrain/TerrainZonePayloadSaver.cpp
	Source/Sky/SkyEnvironment/SkyEnvironmentComponentTraits.cpp
	Source/Sky/SkyEnvironment/SkyEnvironmentCreation.cpp
	Source/Sky/SkySun/SkySunLinkUndo.cpp
	Source/Sky/SkyPathGizmo.cpp
	Source/Sky/SkySun/SkySunDayKind.cpp
	Source/Sky/StarLookPresets.cpp
	Source/Sky/SkySun/SkySunIlluminanceSwitch.cpp
	Source/Sky/SkySun/SkySunPathSwitch.cpp
	Source/Sky/SkyEnvironment/SkyEnvironmentEdit.cpp
	Source/Inspectors/Spline/SplineInspector.cpp
	Source/Inspectors/SplineFence/SplineFenceInspector.cpp
	Source/Inspectors/SplineFence/SplineFencePartRow.cpp
	Source/Inspectors/SplineFence/SplineFencePreview.cpp
	Source/Inspectors/SplineRecipe/SplineRecipePreviewCanvas.cpp
	Source/Inspectors/SplineFence/SplineFenceSpanPieceInspector.cpp
	Source/Inspectors/SplineFence/SplineFenceOverrideFields.cpp
	Source/Inspectors/SplineFence/SplineFenceOverrideRow.cpp
	Source/Inspectors/Spline/SplinePlacementInspector.cpp
	Source/ExternalScriptEditorLauncher.cpp
	Source/ScriptEditor/SourceLocation.cpp
	Source/ScriptEditor/SourceLocationOpener.cpp
	Source/Editor/Assets/ShaderGlslOpen.cpp
	Source/Editor/Assets/BuiltInAssetOpeners.cpp

	Modules/EditorToolbar/EditorToolbar.cpp
	Modules/EditorToolbar/EditorMenuBarBuilder.cpp
	Modules/EditorContextMenu/ContextMenuBackendPolicy.cpp
	Modules/EditorContextMenu/DirectoryMenuEditItems.cpp
	Modules/EditorContextMenu/EditorContextMenu.cpp
	Modules/EditorContextMenu/MenuIconPreload.cpp
	Modules/EditorContextMenu/InterceptableContextMenu.cpp
	Modules/EditorContextMenu/UIContextMenu.cpp
	Modules/CssInspector/CssInspector.cpp

	Source/EditorPanelManager.cpp
	Source/EditorPanelIds.cpp
	Source/EditorDebugMetrics.cpp
	Source/Assets/EditorAssetRegistrations.cpp
	Source/Graph/NodeColorSettings.cpp
	Source/Graph/GraphNode/GraphNodeRegistry.cpp
	Source/Graph/AnimationGraphNodeTypes.cpp
	Source/ShaderGraph/GraphPreview/GraphPreviewMaterialRuntime.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphNodePreviewMaterials.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphPreviewModel.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphPreviews.cpp
	Source/Graph/GraphKindChrome.cpp
	Source/Graph/GraphSubgraphStore.cpp
	Source/Graph/GraphNest.cpp
	Source/Graph/GraphBlendSpace1DStore.cpp
	Source/Graph/GraphBlendSpace2DStore.cpp
	Source/Graph/GraphTransitionStore.cpp
	Source/Graph/GraphAnimationRuntimeDebug.cpp
	Source/Graph/BlendSpace1DEditor.cpp
	Source/Graph/BlendSpace2DEditor.cpp
	Source/Graph/GraphCanvas.cpp
	Source/Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.cpp
	Source/Panels/LucAiCanvas/CanvasBoard/CanvasBoardMerge.cpp
	Source/Panels/LucAiCanvas/CanvasBoard/CanvasBoardTransfer.cpp
	Source/Panels/LucAiCanvas/CanvasBoard/CanvasBoardCollaboration.cpp
	Source/Panels/LucAiCanvas/CanvasBoard/OhMyGameBoardBridge.cpp
	Source/Panels/LucAiCanvas/Generation/CanvasImageGenerator.cpp
	Source/Panels/LucAiCanvas/Generation/CanvasModelGenerator.cpp
	Source/Panels/LucAiCanvas/Generation/CanvasVideoGenerator.cpp
	Source/Panels/LucAiCanvas/Generation/CanvasLocalVideoGenerator.cpp
	Source/Panels/LucAiCanvas/Generation/CanvasOhMyGameGenerator.cpp
	Source/Panels/LucAiCanvas/LucAiCanvasPanel.cpp
	Source/Panels/LucAiCanvas/LucAiGraphNode.cpp
	Source/Panels/LucAiCanvas/BoardAudioMedia.cpp
	Source/Panels/LucAiCanvas/SubtitleTrack.cpp
	Source/Graph/GraphRouteSolver.cpp
	Source/Graph/GraphNode/GraphNode.cpp
	Source/Graph/GraphNode/GraphNodeIcons.cpp
	Source/Graph/GraphPort/GraphPort.cpp
	Source/Graph/GraphPortedNode.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphController.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphDiagnosticsSummary.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphVariables.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphNodeTypes.cpp
	Source/ShaderGraph/MaterialGraph/MaterialGraphNode.cpp
	Source/ShaderGraph/GraphPreview/GraphPreviewAtlas.cpp
	Source/ShaderGraph/GraphPreview/GraphPreviewAtlasLayout.cpp
	Source/Graph/GraphPort/GraphPortDropSlot.cpp
	Source/Graph/GraphCanvasEditKeys.cpp
	Source/Graph/GraphNode/GraphNodePool.cpp
	Source/Graph/GraphOverlay.cpp
	Source/Graph/GraphNode/GraphNodeSummary.cpp
	Source/Graph/GraphVariableValues.cpp
	Source/Graph/GraphInspectorRows.cpp
	Source/Graph/GraphPanelFactory.cpp
	Source/Panels/GraphPanel.cpp
	Source/ShaderGraph/ShaderGraphPanel.cpp
	Source/Panels/Animation/AnimationGraphPanel.cpp
	Source/Panels/GameLogicGraphPanel.cpp
	Source/Panels/ProceduralGraphPanel.cpp
	Source/Panels/VfxGraph/VfxGraphPanel.cpp
	Source/Panels/VfxGraph/VfxGraphPreviewHost.cpp
		Source/ShaderGraph/MaterialGraph/MaterialGraphPreviewHost.cpp

	# VCS glue (provider-agnostic; providers live in Packages/*-vcs)
	Source/VersionControl/EditorVersionControlService.cpp
	Source/VersionControl/EditorVersionControlUi.cpp
	Source/VersionControl/SceneDiff/SceneDiff.cpp
	Source/VersionControl/SceneDiff/SceneDiffLiveOverlay.cpp
	Source/VersionControl/SceneDiff/SceneDiffVcs.cpp
	Source/VersionControl/Ui/HierarchyVcsController.cpp
	Source/VersionControl/Ui/InspectorVcsController.cpp
	Source/VersionControl/Ui/VcsCommitDialog.cpp
	Source/VersionControl/Ui/VcsLogViewer.cpp

	# Scene View tools + gizmos (GridGizmo, GizmoRenderContext-backed line/mesh accumulation, etc.).
	Source/SceneView/SceneViewGizmoThickLines.cpp
	Source/SceneView/SceneViewTransformTool.cpp
	Source/SceneView/SceneViewSelectionTool.cpp
	Source/SceneView/NavDebugGizmo.cpp
	Source/SceneView/ScriptDebugDrawGizmo.cpp
	Source/SceneView/PostProcessVolumeGizmo.cpp
	Source/SceneView/Gizmos/NavigationSurfaceGizmo.cpp
	Source/SceneView/Gizmos/ParticleEmitterGizmo.cpp
	Source/SceneView/Gizmos/PlanarBoundsGizmos.cpp
	Source/SceneView/Gizmos/ProceduralWorldGizmos.cpp
	Source/SceneView/WindVolumeGizmo.cpp
	Source/SceneView/LocalVolumeGizmo.cpp
	Source/SceneView/ComponentGizmos.cpp
	Source/SceneView/ReflectionProbeGizmo.cpp
	Source/SceneView/Gizmos/DDGIVolumeGizmo.cpp
	Source/Terrain/TerrainModifier/TerrainModifierGizmo.cpp
	Source/SceneView/LightGizmo.cpp
	Source/SceneView/CameraFrameGizmo.cpp
	Source/SceneView/NavGridBrushTool.cpp
	Source/Terrain/TerrainBrush/TerrainBrushTool.cpp
	Source/Terrain/TerrainBrush/TerrainBrushSettings.cpp
	Source/Terrain/TerrainBrush/TerrainBrushPointerHold.cpp
	Source/Terrain/TerrainBrush/TerrainHandZones.cpp
	Source/Terrain/TerrainBrush/TerrainHandZoneStroke.cpp
	Source/Terrain/TerrainBrush/TerrainBrushBar.cpp
	Source/Terrain/TerrainBrush/TerrainBrushBarOverlay.cpp
	Source/SceneView/MeasureSceneGizmo.cpp
	Source/SceneView/SplineTool/SplineTool.cpp
	Source/SceneView/SplineTool/SplineOwnerQuery.cpp
	Source/SceneView/SplineTool/SplineStrokeCapture.cpp
	Source/SceneView/SplineTool/SplineSceneGizmo.cpp
	Source/SceneView/SplineTool/SplineJunctionMarkers.cpp
	Source/SceneView/SplineTool/SplineDrapePolylines.cpp
	Source/SceneView/SceneViewDropPlacement.cpp
	Source/SceneView/SceneViewCollisionSnap.cpp
	Source/SceneView/CameraPreviewSettingsSync.cpp
	Source/Editor/Assets/ShaderMaterialCreation.cpp
	Source/Docking/FloatingWindowFullscreen.cpp
	Source/SceneView/SceneViewport/SceneViewHoverPill.cpp
	Source/SceneView/SceneViewport/SceneViewGamepadNavigation.cpp
	Source/SceneView/SceneViewport/SceneViewport.cpp
	Source/Collaboration/SceneCollaborationSession.cpp
	Source/SceneView/SceneViewport/SceneViewportDrop.cpp
	Source/SceneView/SceneViewport/SceneViewportDrop.h
	Source/SceneView/SceneViewport/SceneViewportEdits.cpp
	Source/SceneView/SceneViewport/SceneViewportRegistry.cpp
	Source/SceneView/SceneViewNoticeOverlay.cpp
	Source/SceneView/ForestStageOverlay.cpp
	Source/SceneView/SceneViewExposureHintOverlay.cpp
	Source/SceneView/SceneViewCameraPoseForms.cpp
	Source/SceneView/SceneViewFraming.cpp
	Source/SceneView/SceneViewLayerFilter.cpp
	Source/Markups/ConvertMarkupShapeCommand.cpp
	Source/Markups/MarkupEditorBridge.cpp
	Source/Markups/MarkupRequestGate.cpp
	Source/Markups/MarkupCommentText.cpp
	Source/Markups/MarkupDrawList.cpp
	Source/Markups/MarkupEditorSurfaces.cpp
	Source/Markups/MarkupGizmo.cpp
	Source/Markups/MarkupInspector.cpp
	Source/Markups/MarkupKind.cpp
	Source/Markups/MarkupLabelOverlay.cpp
	Source/Markups/MarkupNotesEditCommand.cpp
	Source/Markups/MarkupPresentation.cpp
	Source/Markups/MarkupRenderFeature.cpp
	Source/Markups/MarkupPathPort.cpp
	Source/Markups/MarkupRegion/MarkupRegionDisplay.cpp
	Source/Markups/MarkupInspectorRows.cpp
	Source/Markups/MarkupPathInspector.cpp
	Source/Markups/MarkupRegion/MarkupRegionInspector.cpp
	Source/Markups/MarkupRegion/MarkupRegionPort.cpp
	Source/Markups/MarkupRequests.cpp
	Source/Markups/MarkupTool.cpp
	Source/Markups/MarkupsPanel.cpp
	Source/DayCycle/DayCycleAxis.cpp
	Source/DayCycle/DayCycleDescriptionField.cpp
	Source/DayCycle/DayCycleEditorServices.cpp
	Source/DayCycle/DayCycleProfile/DayCycleProfileControls.cpp
	Source/DayCycle/DayCycleProfile/DayCycleProfileInspector.cpp
	Source/DayCycle/DayCycleProfile/DayCycleProfileSave.cpp
	Source/DayCycle/DayCycleRowsHost.cpp
	Source/DayCycle/DayCycleScrub.cpp
	Source/DayCycle/DayCycleShippedProfiles.cpp
	Source/DayCycle/DayCycleTrackRows.cpp
	Source/DayCycle/DayCycleWindow/DayCycleWindow.cpp
	Source/DayCycle/DayCycleWindow/DayCycleWindowRegistration.cpp
	Source/DayCycle/DayCycleWorkingCopy.cpp
	Source/PerformanceBudget/PerformanceBudgetModel.cpp
	Source/PerformanceBudget/PerformanceBudgetPanel.cpp
	Source/PerformanceBudget/PerformanceBudgetSampler.cpp
	Source/PerformanceBudget/PerformanceBudgetState.cpp
	Source/PerformanceBudget/ScenePerformanceBudgetWidget.cpp
	Source/Markups/MarkupsPanelRows.cpp
	Source/Markups/MarkupActionMenuItems.h
	Source/SceneView/SceneViewToolStrip.cpp
	Source/SceneView/BuiltInSceneViewTools.cpp
	Source/SceneView/SplineTool/SplineToolStripEntry.cpp
	Source/SceneView/SplatRegionTool/SplatRegionTool.cpp
	Source/SceneView/SemanticMapBrush/SemanticMapBrushTool.cpp
	Source/Terrain/TerrainBrush/TerrainBrushToolStripEntry.cpp
	Source/Terrain/TerrainPanel/TerrainModifierRow.cpp
	Source/Terrain/TerrainPanel/TerrainPanel.cpp
	Source/Terrain/TerrainPresence.cpp
	Source/SceneView/SceneViewProjection.cpp
	Source/SceneView/PixelPerfect2D/PixelPerfect2DGrid.cpp
	Source/SceneView/SceneViewAutoExposure.cpp
	Source/SceneView/SceneViewPostProcessSwitches.cpp
	Source/SceneView/EditorSceneViewDropWiring.cpp
	Source/SceneView/SceneViewEntityLinks.cpp
	Source/SceneView/GizmoSettingsWiring.cpp
	Source/SceneView/SceneViewGridPushBlock.cpp
	Source/SceneView/SceneViewGridRenderer.cpp
	Source/SceneView/SceneViewEvents.cpp
	Source/SceneView/SceneViewOverlayShared.cpp
	Source/SceneView/SceneViewOverlaysRG.cpp
	Source/SceneView/SceneViewEye.cpp
	Source/SceneView/SelectionOutlineContributors.cpp
	Source/SceneView/SceneViewRenderCoordinator.cpp
	Source/SceneView/MountedViewPanels.cpp
	Source/SceneView/ViewPresentationSnapshot.cpp
	Source/SceneView/ViewSnapshotTexture.cpp
	Source/Editor/Registries/EditorServiceRegistry.cpp
	# The editor's side of the spline recipes (SplineRecipes): the undo journal and the fence override remap.
	Source/Placement/FenceSpanOverrideRemap.cpp
	Source/Placement/PhysicsPlacementCommand.cpp
	Source/Placement/RecipeEditorHooks.cpp
	# The editor's pick over the engine's scene raycast: the eye, the pick providers, the root.
	Source/Picking/ScenePick.cpp
	Source/Picking/PickRootResolver.cpp
	# Prefabs: placing, creating and unpacking instances of .prefab assets.
	Source/Prefabs/ApplyRevert/ApplyPrefabOverrideCommand.cpp
	Source/Prefabs/ApplyRevert/PrefabOverrideMenu.cpp
	Source/Prefabs/CreatePrefab/CreatePrefabCommand.cpp
	Source/Prefabs/CreatePrefab/CreatePrefabDialog.cpp
	Source/Prefabs/PrefabOverridesList/DiscardStaleOverrideCommand.cpp
	Source/Prefabs/PrefabOverridesList/PrefabOverridesList.cpp
	Source/Prefabs/PrefabOverridesList/PrefabOverridesListModel.cpp
	Source/Prefabs/PrefabBar.cpp
	Source/Prefabs/PrefabEditorRegistration.cpp
	Source/Prefabs/PrefabHierarchyRows.cpp
	Source/Prefabs/PrefabInstanceDescriptions.cpp
	Source/Prefabs/PrefabOverrideRecordsCommand.cpp
	Source/Prefabs/PrefabRemovedComponents.cpp
	Source/Prefabs/PrefabService.cpp
	Source/Prefabs/PrefabThumbnailHandler.cpp
	Source/Prefabs/UnpackPrefabCommand.cpp
	Source/EditorApplication/EditorApplication_InspectorSettings.cpp
	Source/Editor/Settings/EditorHiDpiPlatformSettings.cpp
	Source/EditorApplication/EditorApplication_Fullscreen.cpp
	Source/EditorApplication/EditorApplication_Boot.cpp
	Source/EditorApplication/EditorApplication_AssetPreview.cpp
	Source/EditorApplication/EditorApplication_LayoutPresets.cpp
	Source/EditorApplication/EditorApplication_Windows.cpp
	Source/EditorApplication/EditorApplication_Shortcuts.cpp
	Source/Editor/Shortcuts/DiagnosticShortcuts.cpp
	Source/DebugServer/EditorDebugServer.cpp
	Source/DebugServer/BenchSceneHandlers.cpp
	Source/DebugServer/RenderedViewReport.cpp
	Source/DebugServer/Terrain/TerrainStatsReport.cpp
	Source/DebugServer/SceneHierarchyReport.cpp
	Source/DebugServer/LogQueryReport.cpp
	Source/DebugServer/BuildStatusReport.cpp
	Source/DebugServer/Components/ComponentValueReader.cpp
	Source/DebugServer/Components/FieldValueReaders.cpp
	Source/DebugServer/Components/SchemaComponentApply.cpp
	Source/DebugServer/AI/AiDebugHandlers.cpp
	Source/DebugServer/AI/AiTraceReport.cpp
	Source/DebugServer/DebugHandlers.cpp
	Source/DebugServer/ElementPointerTarget.cpp
	Source/DebugServer/AssistantSessionHandlers.cpp
	Source/DebugServer/GpuToolingHandlers.cpp
	Source/DebugServer/GroundQueryDebugHandlers.cpp
    Source/DebugServer/PlacementHandlers.cpp
    Source/DebugServer/SceneLintHandlers.cpp
    Source/Projects/Creator/CreatorMediaJobs.cpp
    Source/Projects/Creator/CreatorBackups.cpp
    Source/Projects/Creator/CreatorProjectCommands.cpp
    Source/DebugServer/CreatorProjectHandlers.cpp
    Source/DebugServer/JasperToolHandlers.cpp
    Source/DebugServer/SemanticMap/SemanticMapHandlers.cpp
    Source/DebugServer/SplatDemo/SplatDemoHandlers.cpp
    Source/DebugServer/SplatDemo/StormMeadowSceneBuilder.cpp
    Source/Placement/PlacementGizmos.cpp
	Source/DebugServer/ReflectionProbeDebugHandlers.cpp
	Source/DebugServer/FarRepresentation/FarRepresentationDebugHandlers.cpp
	Source/DebugServer/FarRepresentation/FarFormFrameSizeRequest.cpp
	Source/FarRepresentation/FarBuild/FarBuildSceneRead.cpp
	Source/FarRepresentation/FarBuild/FarBuildBake.cpp
	Source/FarRepresentation/FarFormPreviews.cpp
	Source/FarRepresentation/FarRepresentationBakeService.cpp
	Source/FarRepresentation/FarRepresentationEditorService.cpp
	Source/FarRepresentation/FarPlacementTracker.cpp
	Source/FarRepresentation/FarNeedSweep.cpp
	Source/FarRepresentation/FarRefusal.cpp
	Source/DebugServer/WindDebugHandlers.cpp
	Source/DebugServer/JobSystem/JobSystemDebugHandlers.cpp
	Source/DebugServer/JobSystem/JobSystemReport.cpp
	Source/DebugServer/MaterialMipStreamDebugHandlers.cpp
	Source/DebugServer/MemoryDebugHandlers.cpp
	Source/DebugServer/NavigationDebugHandlers.cpp
	Source/DebugServer/SystemWaveTraceReport.cpp
	Source/DebugServer/EcsSystemTimesReport.cpp
	Source/DebugServer/FramePhase/FramePhaseDebugHandlers.cpp
	Source/DebugServer/FramePhase/FramePhaseReport.cpp
	Source/DebugServer/GpuProfiler/GpuProfilerReport.cpp
	Source/DebugServer/MarkupDebugHandlers.cpp
	Source/DebugServer/SkyDebugHandlers.cpp
	Source/DebugServer/SunGlareDebugHandlers.cpp
	Source/DebugServer/ThumbnailDebugHandlers.cpp
	Source/DebugServer/Parallax/ParallaxDebugHandlers.cpp
	Source/DebugServer/Parallax/ParallaxStepsViewRequest.cpp
	Source/DebugServer/InjectedInput.cpp
	Source/DebugServer/KeyRequest.cpp
	Source/DebugServer/KeyTapSequence.cpp
	Source/DebugServer/OpenAssetPath.cpp
	Source/DebugServer/Physics/PhysicsDebugHandlers.cpp
	Source/DebugServer/Physics/PhysicsRaycastRequest.cpp
	Source/DebugServer/PlayModeRequest.cpp
	Source/DebugServer/Preview/PreviewGameplay.cpp
	Source/DebugServer/Preview/PreviewScripts.cpp
	Source/DebugServer/PerformDropRequest.cpp
	Source/DebugServer/PointerCoordsRequest.cpp
	Source/DebugServer/SceneDegradedReport.cpp
	Source/DebugServer/RenderGraphResourceFilter.cpp
	Source/DebugServer/ScreenshotCaptureWait.cpp
	Source/DebugServer/Scroll/ScrollSequence.cpp
	Source/DebugServer/Scroll/ScrollTargetResolution.cpp
	Source/DebugServer/Terrain/PlanetPageOverlayHandler.cpp
	Source/DebugServer/Terrain/TerrainDebugHandlers.cpp
	Source/DebugServer/Terrain/TerrainStrokeTarget.cpp
	Source/DebugServer/UITreeDump.cpp
	Source/DebugServer/ViewFocusRequest.cpp
	Source/DebugServer/Capture/RenderDocCapture.cpp
	Source/DebugServer/Capture/NsightGraphicsCapture.cpp
	Source/DebugServer/Capture/WindowPrintCapture.cpp
	Source/DebugServer/Capture/ScreenshotUtils.cpp
	Source/DebugServer/Capture/FrameSequence/FrameSequenceRecorder.cpp
	Source/DebugServer/Capture/FrameSequence/FrameSequenceRecording.cpp
)

set(EDITOR_HEADERS
    Source/EditorApplication/EditorApplication.h
    Source/EditorDockNodeJson.h
	Source/DebugServer/EditorDebugServer.h
	Source/DebugServer/BenchSceneHandlers.h
	Source/DebugServer/RenderedViewReport.h
	Source/DebugServer/Terrain/TerrainStatsReport.h
	Source/DebugServer/SceneHierarchyReport.h
	Source/DebugServer/LogQueryReport.h
	Source/DebugServer/BuildStatusReport.h
	Source/DebugServer/Components/ComponentValueReader.h
	Source/DebugServer/Components/SchemaComponentApply.h
	Source/DebugServer/AI/AiDebugHandlers.h
	Source/DebugServer/DebugHandlers.h
	Source/DebugServer/ElementPointerTarget.h
	Source/DebugServer/GpuToolingHandlers.h
	Source/DebugServer/GroundQueryDebugHandlers.h
	Source/DebugServer/ReflectionProbeDebugHandlers.h
	Source/FarRepresentation/FarBuild/FarBuildSceneRead.h
	Source/FarRepresentation/FarBuild/FarBuildBake.h
	Source/FarRepresentation/FarRepresentationBakeService.h
	Source/FarRepresentation/FarRepresentationEditorService.h
	Source/FarRepresentation/FarPlacementTracker.h
	Source/FarRepresentation/FarNeedSweep.h
	Source/FarRepresentation/FarRefusal.h
	Source/Inspectors/FarRepresentation/ModelImpostor/ModelImpostorList.h
	Source/DebugServer/JobSystem/JobSystemDebugHandlers.h
	Source/DebugServer/JobSystem/JobSystemReport.h
	Source/DebugServer/MaterialMipStreamDebugHandlers.h
	Source/DebugServer/MemoryDebugHandlers.h
	Source/DebugServer/NavigationDebugHandlers.h
	Source/DebugServer/SystemWaveTraceReport.h
	Source/DebugServer/EcsSystemTimesReport.h
	Source/DebugServer/FramePhase/FramePhaseDebugHandlers.h
	Source/DebugServer/FramePhase/FramePhaseReport.h
	Source/DebugServer/GpuProfiler/GpuProfilerReport.h
	Source/DebugServer/SkyDebugHandlers.h
	Source/DebugServer/Parallax/ParallaxDebugHandlers.h
	Source/DebugServer/Parallax/ParallaxStepsViewRequest.h
	Source/DebugServer/InjectedInput.h
	Source/DebugServer/KeyRequest.h
	Source/DebugServer/KeyTapSequence.h
	Source/DebugServer/OpenAssetPath.h
	Source/DebugServer/Physics/PhysicsDebugHandlers.h
	Source/DebugServer/Physics/PhysicsRaycastRequest.h
	Source/DebugServer/FarRepresentation/FarFormFrameSizeRequest.h
	Source/DebugServer/PlayModeRequest.h
	Source/DebugServer/Preview/PreviewGameplay.h
	Source/DebugServer/Preview/PreviewScripts.h
	Source/DebugServer/PointerCoordsRequest.h
	Source/DebugServer/SceneDegradedReport.h
	Source/DebugServer/RenderGraphResourceFilter.h
	Source/DebugServer/Scroll/ScrollSequence.h
	Source/DebugServer/Terrain/TerrainDebugHandlers.h
	Source/DebugServer/Terrain/TerrainStrokeTarget.h
	Source/DebugServer/UITreeDump.h
	Source/DebugServer/ViewFocusRequest.h
	Source/DebugServer/Capture/RenderDocCapture.h
	Source/DebugServer/Capture/NsightGraphicsCapture.h
	Source/DebugServer/Capture/WindowPrintCapture.h
	Source/DebugServer/Capture/ScreenshotUtils.h
	Source/DebugServer/Capture/FrameSequence/FrameSequenceRecorder.h
	Source/DebugServer/Capture/FrameSequence/FrameSequenceRecording.h
	Source/Startup/ChannelJobAfterLoad.h
	Source/Startup/EditorCommandLine.h
	Source/Startup/EditorPathPolicy.h
	Source/Startup/EditorSessionDescriptor.h
	Source/Startup/EditorStartup.h
	Source/Startup/StartupWindowShowGate.h
	Source/Startup/WindowForegroundRule.h
	Source/Telemetry/RGCsvSidecar.h
	Source/Automation/EditorSmokeHooks.h
	Source/Automation/UiReplayRunner.h
	Include/Automation/UiReplayCommandIds.h
	Include/Editor/EditorPaths.h
	Include/Editor/Registries/EditorPluginRegistry.h
	Include/Editor/Registries/EditorService.h
	Include/Editor/Registries/EditorServiceRegistry.h
	Include/Editor/Registries/AssetOpenerRegistry.h
	Include/Editor/Registries/BuiltInStatusBarItems.h
	Include/Editor/Registries/StatusBarItemRegistry.h
	Include/Editor/Settings/EditorHiDpiPlatformSettings.h
	Include/Editor/Settings/CurveEditorSettings.h
	Include/Editor/Settings/SettingsStore.h
	Include/Editor/Settings/AudioEnabledSettings.h
    Include/EditorInputActions.h
    Include/UndoRedo/CreateTextFileCommand.h
    Include/UndoRedo/GenericEditUndo.h
    Include/UndoRedo/RenameAssetCommand.h
    Include/UndoRedo/SetAssetMetaValueCommand.h
    Source/Inspectors/Model/ModelRigButtons.h
    Source/Inspectors/Model/ModelRigFile.h
    Include/Inspectors/ShipRules/SetShipRuleCommand.h
    Include/Inspectors/ShipRules/ShipRuleRow.h
    Include/Inspectors/ShipRules/ShipRuleSelection.h
    Include/Inspectors/FarRepresentation/FarForm/FarFormList.h
    Include/Inspectors/FarRepresentation/FarForm/FarFormRow.h
    Include/Inspectors/FarRepresentation/FarForm/FarFormStatusView.h
    Include/Inspectors/FarRepresentation/FarRepresentationInspectors.h
    Include/UndoRedo/DeleteAssetPathsCommand.h
    Include/PlayMode/PlayModeManager.h
    Source/PlayMode/PlayModeGameViewFocus.h
    Include/PlayMode/RuntimeInputConnection.h
    Include/PlayMode/PlayButtonMenu.h
    Include/PlayMode/PlayButtonState.h
    Include/PlayMode/GameViewPointerLock.h
    Include/PlayMode/WindowCursorLock.h
    Source/PlayMode/GameViewPointerLockRule.h
    Include/UndoRedo/VcsRevertCommand.h
    Include/UndoRedo/TagCommands.h
    Source/Inspectors/TransformInspector.h
    Source/Inspectors/EntityHeader/InspectorEntityNameField.h
	Include/Inspectors/MeshRendererInspector.h
	Include/Inspectors/ThreeppFeatureInspectors.h
	Include/Inspectors/Navigation/NavigationAgentInspector.h
	Include/Inspectors/Navigation/NavigationSurfaceInspector.h
	Include/Inspectors/SkinnedMeshRendererInspector.h
	Include/Inspectors/ValueCurveInspector.h
	Include/Inspectors/CameraInspector.h
	Include/Inspectors/ExposureCompensationCurveRow.h
	Include/Inspectors/LightInspector.h
	Include/Inspectors/MeasureInspector.h
	Include/Inspectors/Physics/PhysicsBodyInspector.h
	Include/Inspectors/CharacterControllerInspector.h
	Include/Inspectors/Physics/PhysicsColliderInspector.h
	Include/Inspectors/MaterialInspector.h
	Include/Inspectors/ShaderInspector.h
	Include/Inspectors/ScriptInspector.h
	Include/Inspectors/RenderPipeline/RenderPipelineInspector.h
	Include/Inspectors/RenderPipeline/ShadowMapPassFields.h
	Include/Sky/SkyEnvironment/SkyEnvironmentInspector.h
	Include/Inspectors/DayOfYearText.h
	Include/Sky/SkyDayCurveRow.h
	Include/Inspectors/LuxText.h
	Include/Sky/SkySun/SkySunCurveReference.h
	Include/Sky/SkySun/SkySunDriveRows.h
	Include/Sky/SkySun/SkySunIlluminanceRow.h
	Include/Sky/SkySun/SkySunLightCard.h
	Include/Sky/SkyStarLookRow.h
	Include/Sky/SkyStarSeenByRow.h
	Include/Sky/SkySun/SkySunPathRows.h
	Include/Sky/SkySun/SkySunPathCaptions.h
	Include/Sky/SkySun/SkySunReadoutCard.h
	Include/Sky/SkySun/SkySunReadoutText.h
	Include/Inspectors/SkyboxInspector.h
	Include/Sky/SkyEnvironment/SkyEnvironmentComponentTraits.h
	Include/Sky/SkyEnvironment/SkyEnvironmentCreation.h
	Include/Sky/SkySun/SkySunLinkUndo.h
	Include/Sky/SkyPathGizmo.h
	Include/Sky/StarLookPresets.h
	Include/Sky/SkySun/SkySunDayKind.h
	Include/Sky/SkySun/SkySunIlluminanceSwitch.h
	Include/Sky/SkySun/SkySunPathSwitch.h
	Include/Sky/SkyEnvironment/SkyEnvironmentEdit.h
	Include/Inspectors/OceanWaveSpectrumInspector.h
	Include/Inspectors/WaterRippleInspector.h
	Include/Inspectors/Particles/ParticleInspector.h
	Include/Inspectors/Particles/Controls/ParticlePreviewControls.h
	Include/Inspectors/Particles/ParticleStack/ParticleStackEditor.h
	Include/Inspectors/Particles/ParticleParameterFields.h
	Include/Inspectors/Particles/ParticleProcessorSearchProvider.h
	Include/Inspectors/Particles/ParticleStack/ParticleStackInspector.h
	Include/Inspectors/Particles/ParticleEmitterStackSection.h
	Include/Inspectors/Particles/ParticleStack/ParticleStackReference.h
	Include/Inspectors/Particles/ParticleRendererInspector.h
	Include/Inspectors/WindVolumeInspector.h
	Include/Inspectors/SurfaceAging/SurfaceAgingInspector.h
	Include/SceneView/SurfaceAging/SurfaceAgingTool.h
	Include/Inspectors/ForestStandInspector.h
	Include/Inspectors/AudioInspector.h
	Include/Inspectors/AudioEmitterInspector.h
	Include/Inspectors/SkeletonProfileInspector.h
	Include/Inspectors/HumanoidRigInspector.h
	Include/Inspectors/RetargetMapInspector.h
	Include/UI/ActivateOnRelease.h
	Include/UI/ControlLayoutLoader.h
	Include/UI/InspectorSection.h
	Include/UI/EditorSearchBars.h
	Include/UI/InlineRenameSession.h
	Include/UI/UniversalSearchProvider.h
	Include/Search/UniversalSearchController.h
	Include/Packages/PackageManagerController.h
	Include/Display/HdrOutputController.h
	Include/Display/HdrOutputMatch.h
	Source/Display/WindowSwapchainResize.h
	Include/Docking/FloatingFrameHost.h
	Include/Docking/WindowDockingController.h
	Include/UI/DragDropGhostRenderers.h
	Include/UI/SyntaxHighlightSettings.h
	Include/UI/ToolbarDragDrop.h
	Include/UI/Controls/SceneViewToolbar.h
	Include/UI/Controls/LayoutPresetToolbar.h
	Include/UI/Controls/DraggableModal.h
	Include/UI/Controls/EditorTopToolbar.h
	Include/UI/Controls/SkyDayKeyGradientBar.h
	Include/UI/Controls/CurveField.h
	Include/UI/Controls/ReorderableSectionList.h
	Include/UI/Controls/InspectorActionButton.h
	Include/UI/Controls/InspectorPickerButton.h
	Include/UI/Controls/CubicBezierField.h
	Include/UI/Controls/CurveTangents.h
	Include/UI/Controls/CurvePresets.h
	Include/UI/Controls/CurvePresetPicker.h
	Include/EditorPanelManager.h
	Include/UI/Layout/DockConfigElements.h
	Source/UI/Layout/EditorDockConfigParser.h
    Include/Assets/AssetDeletePathGuard.h
    Include/Assets/CreatedFileSelectionJoin.h
    Include/Assets/AssetPipelineCommands.h
    Include/Assets/AssetRename.h
    Include/Assets/AssetRenameController.h
    Include/Assets/AssetsBrowserController.h
    Include/Assets/AssetsDropDestination.h
    Include/Assets/AssetsFolderDropRegistry.h
    Include/SceneView/SceneViewport/SceneViewportDropRegistry.h
    Include/Editor/Assets/EditorAssetActionsInstall.h
    Include/Assets/AssetsDataProviders.h
	Include/ExternalScriptEditorLauncher.h
	Include/ScriptEditor/SourceLocation.h
	Include/ScriptEditor/SourceLocationOpener.h
	Include/Editor/Assets/ShaderGlslOpen.h
	Include/Editor/Assets/BuiltInAssetOpeners.h
	Include/Editor/Assets/EditorAssetActions.h
	Include/Editor/CaptureOutputDirectory.h
    Include/Panels/AssetsPanel.h
    Include/Panels/TodoPanel.h
    Include/Panels/BookmarksPanel.h
    Include/Panels/BuiltInPanelTypes.h
    Include/Panels/UndoHistory/UndoHistoryPanel.h
    Include/Panels/UIBuilder/UiBuilderDocument.h
    Include/Panels/UIBuilder/UiBuilderPanel.h
		Include/Panels/HierarchyPanel.h
		Include/Editor/Entities/CopiedEntityRuntimeRefs.h
		Include/Editor/Entities/EntityDuplicate.h
		Include/Editor/Hierarchy/HierarchyEntity/HierarchyEntityIcon.h
		Include/Editor/Hierarchy/SpritePreview/SpritePreview.h
    Include/Panels/LogPanel/LogChannelPopover.h
    Include/Panels/LogPanel.h
    Include/Panels/LogView.h
    Include/Panels/Script/ScriptDiagnosticsByAssembly.h
    Include/Panels/Script/ScriptErrorsPanel.h
    Include/Panels/SaveSceneAsModal.h
    Include/Panels/ConfirmActionModal.h
    Include/Panels/SaveSceneChangesModal.h
    Include/Panels/RestoreSceneBackupModal.h
    Include/Panels/RenameLayoutModal.h
    Include/Panels/CameraCustomAspectModal.h
    Include/Panels/AddTagModal.h
    Include/Scripting/EditorScriptMenuRegistry.h
	Include/Panels/InspectorPanel.h
	Include/UI/PostedRefresh.h
    Include/Panels/PlayModeChangeReviewModal.h
    Include/Panels/VideoPlayerModal.h
    Include/EditorVideoPlayerController.h
    Include/Panels/GameViewPanel.h
	Include/SceneView/SceneViewPanel.h
	Include/Panels/SettingsPanel.h
	Include/Panels/CompletionPopup.h
	Include/Panels/Script/ScriptEditorPanel.h
	Include/Panels/Script/ScriptSyntax.h
	Include/Panels/Script/ScriptTextArea.h
	Include/Panels/GraphKindHooks.h
	Include/Panels/GraphPanel.h
	Include/Panels/ColorPicker.h
	Include/Graph/NodeColorSettings.h
	Include/Graph/GraphNode/GraphNodeRegistry.h
	Include/Graph/GraphKindChrome.h
	Include/Graph/GraphSubgraphStore.h
	Include/Graph/GraphNest.h
	Include/Graph/GraphBlendSpace1DStore.h
	Include/Graph/BlendSpace1DEditor.h
	Include/Graph/GraphCanvas.h
	Include/Graph/GraphNode/GraphNode.h
	Include/Graph/GraphNode/GraphNodeIcons.h
	Include/Graph/GraphPort/GraphPort.h
	Include/Graph/GraphPortedNode.h
	Include/ShaderGraph/MaterialGraph/MaterialGraphController.h
	Include/ShaderGraph/MaterialGraph/MaterialGraphVariables.h
	Include/ShaderGraph/MaterialGraph/MaterialGraphNodeTypes.h
	Include/ShaderGraph/MaterialGraph/MaterialGraphNode.h
	Include/ShaderGraph/MaterialGraph/MaterialGraphPreviews.h
	Include/ShaderGraph/MaterialGraph/MaterialGraphPreviewHost.h
	Include/ShaderGraph/GraphNodePreviewBinding.h
	Include/ShaderGraph/GraphPreview/GraphPreviewAtlas.h
	Include/ShaderGraph/GraphPreview/GraphPreviewAtlasLayout.h
	Include/Graph/GraphPort/GraphPortDropSlot.h
	Include/Graph/GraphCanvasEditKeys.h
	Include/Graph/GraphNode/GraphNodePool.h
	Include/Graph/GraphOverlay.h
	Include/Graph/GraphNode/GraphNodeSummary.h
	Include/Graph/GraphInspectorRows.h
	Include/Panels/ColorPickerPopup.h
	Include/Panels/SceneCameraSettingsPopup.h
	Include/ColorPicker/ColorPickerPresenter.h
	Include/ColorPicker/ColorPickerScope.h
	Include/ColorPicker/ColorPickerWindow/ColorPickerWindow.h
	Include/ColorPicker/ColorPickerContext.h
	Source/ColorPicker/ColorPickerWindow/ColorPickerWindowInput.h
	Include/Panels/DiffPanel.h
	Include/Panels/Animation/AnimationWindowPanel.h
	Include/Panels/Animation/ElementInstanceLedger.h
	Include/Panels/TimelineBarElement.h
	Include/Panels/DopeSheetView.h
	Include/Panels/CurvesGraphView.h
	Include/Panels/TimeComposite/TimeCompositeModel.h
	Include/Panels/TimeComposite/TimeCompositeView.h
	Include/Panels/LaneClipModel.h
	Include/Panels/LaneClipEditorView.h
	Include/Panels/UIDemoPanel.h
	Include/Panels/MissingAssetsPanel.h
	Include/MissingAssetTracker.h
	Include/Panels/WebPanel.h
    Include/Scene/DefaultSceneEntities.h
    Include/Scene/SceneBackupRecovery.h
    Include/Scene/SceneDocumentManager.h
    Include/Scene/SceneEditorController.h
    Include/Scene/SceneThumbnailCapture.h
    Include/Scene/SceneWorldSnapshot.h
    Include/GameView/GameViewController.h
    Include/GameView/GameViewMovieCapture.h
    Include/GameView/GameViewRenderCoordinator.h
    Include/MovieRecorderToolbarMenu.h
	Include/SceneView/SceneViewController.h
	Include/SceneView/GizmoSettingsWiring.h
	Include/SceneView/SceneViewGridPushBlock.h
	Include/SceneView/SceneViewGridRenderer.h
	Include/SceneView/SceneViewport/SceneViewCameraGesture.h
	Include/SceneView/SceneViewport/SceneViewHoverPill.h
	Include/SceneView/SceneViewport/SceneViewport.h
	Include/SceneView/SceneViewport/SceneViewportBinding.h
	Include/SceneView/SceneViewport/SceneViewportDropServices.h
	Include/SceneView/SceneViewport/SceneViewportEdits.h
	Include/SceneView/SceneViewport/SceneViewportHost.h
	Include/SceneView/SceneViewport/SceneViewportMeasureSettings.h
	Include/SceneView/SceneViewport/SceneViewportRegistry.h
	Include/SceneView/SceneViewDropPlacement.h
	Include/SceneView/SceneViewCollisionSnap.h
	Include/SceneView/CameraPreviewSettingsSync.h
	Include/Editor/Assets/ShaderMaterialCreation.h
	Include/Docking/FloatingWindowFullscreen.h
	Include/UI/SharedAssetHighlight.h
	Include/SceneView/SceneViewNoticeOverlay.h
	Include/SceneView/ForestStageOverlay.h
	Include/SceneView/SceneViewExposureHintOverlay.h
	Include/SceneView/SceneViewRenderCoordinator.h
	Include/SceneView/MountedViewPanels.h
	Include/SceneView/ViewPresentationSnapshot.h
	Include/SceneView/ViewSnapshotTexture.h
	Include/SceneView/ReflectionProbeGizmo.h
	Include/SceneView/ComponentGizmoRegistry.h
	Include/SceneView/ComponentGizmos.h
	Include/SceneView/PostProcessVolumeGizmo.h
	Include/SceneView/WindVolumeGizmo.h
	Include/SceneView/LocalVolumeGizmo.h
	Include/Editor/Assets/AsyncAssetHelpers.h
	Include/Editor/Entities/ComponentEnabledToggle.h
	Include/Editor/Entities/ComponentRemoval.h
	Include/Editor/Entities/EntityMaterialTextureAssign.h
	Include/Editor/Entities/SkyboxEntityFactory.h
	Include/Editor/Entities/SpriteEntityFactory.h
	Include/SceneView/EditorSceneViewDropWiring.h
	Include/SceneView/SceneViewEntityLinks.h
	Modules/EditorToolbar/EditorToolbar.h
	Modules/EditorToolbar/EditorMenuBarBuilder.h
	Modules/EditorContextMenu/ContextMenuBackendPolicy.h
	Modules/EditorContextMenu/DirectoryMenuEditItems.h
	Modules/EditorContextMenu/EditMenuGroup.h
	Modules/EditorContextMenu/EditorContextMenu.h
	Modules/EditorContextMenu/InterceptableContextMenu.h
	Modules/EditorContextMenu/MenuIconPreload.h
	Modules/EditorContextMenu/UIContextMenu.h
	Modules/CssInspector/CssInspector.h
        Include/UI/Controls/Widgets/CameraBookmarksWidget.h
		Source/UI/Controls/Widgets/CameraBookmarksWidget.cpp
        Include/UI/Controls/Widgets/ViewportRotationGizmo.h
		Source/UI/Controls/Widgets/ViewportRotationGizmo.cpp
        Include/UI/Controls/Widgets/SceneView/SceneViewRulerOverlay.h
		Source/UI/Controls/Widgets/SceneView/SceneViewRulerOverlay.cpp
		Source/UI/Controls/Widgets/SceneView/SceneViewRulerLabels.h
		Source/UI/Controls/Widgets/SceneView/SceneViewRulerLabels.cpp
        Include/UI/Controls/Widgets/SceneView/SceneViewMeasureOverlay.h
		Source/UI/Controls/Widgets/SceneView/SceneViewMeasureOverlay.cpp
        Include/UI/Controls/Widgets/SceneView/SceneViewToolOverlay.h
		Source/UI/Controls/Widgets/SceneView/SceneViewToolOverlay.cpp
	Include/VersionControl/EditorVersionControlService.h
	Include/VersionControl/EditorVersionControlUi.h
	Include/VersionControl/Ui/VcsCommitDialog.h
	Include/VersionControl/Ui/VcsLogViewer.h
)

# EditorSDK source list. On desktop these become a SHARED library (see the
# block below); in a single static wasm binary they compile straight into the
# executable, because every reason that library exists — one process-wide
# registry instance across plugin DLLs, headless module hosting, a curated
# export ABI — presupposes dynamic linking the target does not have.
set(EDITOR_SDK_SOURCES
	# Controls that the editor packages use as well as the editor panels.
	Source/UI/InspectorSection.cpp
	Source/UI/Controls/DraggableModal.cpp
	Source/Panels/ConfirmActionModal.cpp
	Source/Editor/Registries/AssetOpenerRegistry.cpp
	Source/UndoRedo/History/HistoryComponentTargets.cpp
	Source/UndoRedo/History/HistoryGraph.cpp
	Source/UndoRedo/History/HistoryValueFormatter.cpp
	Source/UndoRedo/History/HistoryWorldRef.cpp
	Source/GameView/GameViewSnapshots.cpp
	Source/GameView/GameImage.cpp
	Source/GameView/GamePicture.cpp
	Source/GameView/GameCameraLens.cpp
	Source/Collaboration/CursorLabels.cpp
	Source/Collaboration/Session/SessionInk.cpp
	Source/Collaboration/Session/SessionDirections.cpp
	Source/GameView/GameFieldEdit.cpp
	Source/UndoRedo/UndoRedoService.cpp
	Source/Editor/Registries/BuildExporterRegistry.cpp
	Source/Editor/Registries/DebugRequestGateRegistry.cpp
	Source/Editor/Registries/EditorAssistantBridge.cpp
	Source/Editor/Registries/EditorAssetsVirtualLibraryRegistry.cpp
	Source/Editor/Registries/EditorModelGeneratorRegistry.cpp
	# The debug-server reply format: package debug methods refuse with it too.
	Source/DebugServer/DebugServerReply.cpp
	Source/Editor/Registries/EditorPluginRegistry.cpp
	Source/Editor/Entities/EditorComponentTraits.cpp
	Source/Editor/Registries/EditorModuleActivation.cpp
	Source/Editor/Registries/EditorPanelRegistry.cpp
	Source/Editor/Registries/EditorMenuRegistry.cpp
	Source/Editor/Registries/EditorSceneCommands.cpp
	# Scene View gizmo rendering and tool/gizmo registries, shared with package editor modules.
	Source/SceneView/SceneViewGizmos.cpp
	Source/SceneView/ComponentGizmoRegistry.cpp
	Source/SceneView/SceneViewToolStripRegistry.cpp
	Source/SceneView/SceneViewport/SceneViewportDropRegistry.cpp
	# The mark-up requests and actions package modules reach mark-ups through; the editor
	# installs the requests (Markups/MarkupEditorSurfaces) and renders the actions.
	Source/Editor/Registries/EditorMarkupRequests.cpp
	Source/Editor/Registries/MarkupActionRegistry.cpp
	Source/Editor/Registries/StatusBarItemRegistry.cpp
	Source/Editor/Settings/EditorSettingsRegistry.cpp
	Source/Editor/Settings/SettingsRowVisibility.cpp
	# Info-card look (background/outline/shadow/visibility): in the SDK because
	# UI/InfoCard.h reads it, and package modules build cards through that.
	Source/Editor/Settings/InfoCardAppearanceSettings.cpp
	Source/Editor/Vcs/EditorVcsProviderRegistry.cpp
	# Inspector row rules that are pure functions of a material document, and
	# the by-name hand-off of its textures to the runtime material — in the SDK
	# so a headless test target can link and assert them.
	Source/Editor/Materials/EmissiveMapAssignment.cpp
	Source/Editor/Materials/MaterialBlendMode.cpp
	Source/Editor/Materials/MaterialRows.cpp
	Source/Editor/Materials/MaterialRuntimeTextures.cpp
	Source/Editor/Vcs/VcsStatusUi.cpp
	Source/Editor/Vcs/VcsSettingsUi.cpp
	# Scripting-host bridge for the unity-import package's hosted converter:
	# lives in the SDK (not the package module) because its TU compiles against
	# NETHOST-layout-sensitive scripting headers the staged-SDK module build
	# shape does not define. The header is std-only.
	Source/Editor/Assets/UnityImportHostedConverter.cpp
	Source/Editor/Assets/EditorAssetActions.cpp
	Source/Editor/CaptureOutputDirectory.cpp
	Source/Editor/OhMyGame/OhMyGameClient.cpp
	# The zip reader, in the SDK so package modules can list and extract archives too.
	Source/Editor/ZipArchiveReader.cpp
	Source/EditorPaths.cpp
	# The layout loader and its text cache, in the SDK so every control that loads a layout shares one cache.
	Source/UI/ControlLayoutLoader.cpp
	Source/Editor/Settings/SettingsStore.cpp
	Source/InspectorRegistry.cpp
	Source/Picking/EditorPickProviders.cpp
	Source/Assets/AssetSearch/AssetSearchProvider.cpp
	Source/Assets/AssetSearch/AssetSearchRows.cpp
	Source/Assets/AssetSearch/AssetSearchCounts.cpp
	Source/Assets/AssetSearch/AssetListingJob.cpp
	Source/UI/AssetBoundDockPanel.cpp
	Source/UI/ReferenceFieldBase.cpp
	Source/UI/AssetField.cpp
	Source/UI/SharedAssetHighlight.cpp
	Source/UI/ActivateOnRelease.cpp
	Source/UI/Controls/CollapsibleInfoCard.cpp
	# The inspector notice, in the SDK so a package's settings row shows a finding and its fix.
	Source/UI/Controls/InspectorNotice.cpp
	# The picture choice tiles and the setup step list, in the SDK so a package's settings page
	# offers choices as tiles and lists its setup steps.
	Source/UI/Controls/PictureChoiceField.cpp
	Source/UI/Controls/SetupStepList.cpp
	# The item size slider and the Resize Items gesture binding it reads, in the SDK so a
	# package panel sizes its items with the same control and gesture as the built-in views.
	Source/UI/Controls/ItemSizeSlider.cpp
	Source/Editor/Shortcuts/EditorShortcuts.cpp
	Source/EditorInputActions.cpp
	Source/UI/Controls/ReorderableSectionList.cpp
	Source/UI/Controls/InspectorActionButton.cpp
	Source/UI/Controls/InspectorPickerButton.cpp
	Source/UI/Controls/EntityLink.cpp
	Source/UI/EntityField.cpp
	Source/Editor/Entities/EntityDisplayName.cpp
	Source/UI/EditorSearchBars.cpp
)

# Vendored miniz, behind Editor/ZipArchiveReader.h: one static library, compiled quietly like
# the engine's other vendored libraries. EditorSDK links it privately, so the SDK exports none
# of it: WINDOWS_EXPORT_ALL_SYMBOLS exports only the SDK's own objects, and hidden visibility
# keeps it out of the ELF export table, so a package module that vendors its own miniz never
# binds to this copy.
add_library(EditorMiniz STATIC
	${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz/miniz.c
	${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz/miniz_tdef.c
	${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz/miniz_tinfl.c
	${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz/miniz_zip.c
)
target_include_directories(EditorMiniz PUBLIC ${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz)
set_target_properties(EditorMiniz PROPERTIES
	POSITION_INDEPENDENT_CODE ON
	C_VISIBILITY_PRESET hidden
	FOLDER "ThirdParty"
)
if(MSVC)
	target_compile_options(EditorMiniz PRIVATE /w)
endif()

# The vcpkg ports' license texts are part of the notices of both editors.
if(DEFINED VCPKG_INSTALLED_DIR)
	set(_GE_VCPKG_INSTALLED_DIR "${VCPKG_INSTALLED_DIR}")
elseif(DEFINED _VCPKG_INSTALLED_DIR)
	set(_GE_VCPKG_INSTALLED_DIR "${_VCPKG_INSTALLED_DIR}")
else()
	message(FATAL_ERROR "Third-party notice staging requires VCPKG_INSTALLED_DIR")
endif()
if(NOT DEFINED VCPKG_TARGET_TRIPLET)
	message(FATAL_ERROR "Third-party notice staging requires VCPKG_TARGET_TRIPLET")
endif()

# ---------------------------------------------------------------------------
# Web Editor (wasm): the editor as one static binary on a single canvas.
#
# Everything below this block is desktop shape that has no wasm equivalent —
# a SHARED EditorSDK, MODULE package plugins, runtime-dependency and SDK
# staging built around import libs, .app bundles and codesigning. The wasm
# target therefore stops here rather than reusing that machinery with a dozen
# guards threaded through it.
#
# Surfaces the browser has no answer for are not silently dropped: they are
# implemented as web stubs at the Platform seam that log once and report
# failure (Shell, WebView, subprocess), so a caller sees "unavailable on web"
# instead of a no-op that looks like success.
# ---------------------------------------------------------------------------
if(EMSCRIPTEN)
	# At -O0 the browser's ~1 MB native call stack holds about 16 Yoga layout
	# levels, so a Debug wasm editor throws RangeError inside its first frame's
	# layout pass, before anything is drawn (the mechanism is documented at the
	# root CMakeLists' GE_WASM link budget). The expensive frames are Yoga's
	# and the engine's, and yogacore comes from vcpkg at the triplet's level,
	# so no per-target optimisation flag can raise the floor: the editor is a
	# non-Debug target on wasm, and refuses here rather than in the browser.
	if(CMAKE_BUILD_TYPE STREQUAL "Debug")
		add_custom_target(WebEditor
			COMMAND ${CMAKE_COMMAND} -E echo
				"WebEditor is not built in the Debug config on wasm: at -O0 the editor's first UI layout pass exhausts the browser's ~1MB call stack. Build it from the wasm-release preset instead: cmake --preset wasm-release, then cmake --build build/wasm-release --target WebEditor."
			COMMAND ${CMAKE_COMMAND} -E false
			VERBATIM)
		return()
	endif()

	set(_ge_web_shell_template "${CMAKE_SOURCE_DIR}/Tools/Web/shell.html")
	set(_ge_web_loading_logo "${CMAKE_SOURCE_DIR}/Tools/Web/lucia-editor-logo.webp")
	set(GE_WEB_SHELL "${CMAKE_CURRENT_BINARY_DIR}/WebEditorShell.html")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ge_web_shell_template}")
	file(READ "${_ge_web_shell_template}" _ge_web_shell_html)
	string(REGEX REPLACE "<svg[^>]*>[^~]*</svg>"
		"<img src=\"lucia-editor-logo.webp\" alt=\"Lucia Engine\" width=\"72\" height=\"72\">"
		_ge_web_shell_html "${_ge_web_shell_html}")
	string(REPLACE "<title>GameEngine wasm</title>" "<title>Lucia Engine</title>"
		_ge_web_shell_html "${_ge_web_shell_html}")
	file(CONFIGURE OUTPUT "${GE_WEB_SHELL}" CONTENT "${_ge_web_shell_html}" @ONLY)
	# main.cpp is a desktop host (SEH crash dumps, per-process log file, the
	# GameEngine.Native ABI handshake, device-loss relaunch args); WebMain.cpp
	# drives the same EditorApplication from the browser's rAF instead.
	set(WEB_EDITOR_SOURCES ${EDITOR_SOURCES})
	list(REMOVE_ITEM WEB_EDITOR_SOURCES
		Source/main.cpp
		Source/Editor/BuildExporters/MobileBuildExporter.cpp)
	list(APPEND WEB_EDITOR_SOURCES Source/WebMain.cpp)
	add_executable(WebEditor
		${WEB_EDITOR_SOURCES}
		${EDITOR_HEADERS}
		${EDITOR_SDK_SOURCES}
		$<TARGET_OBJECTS:VCSIntegration>
	)
	# The preview host or EditorVersion.cpp reads the build commit.
	add_dependencies(WebEditor BuildCommit)
	target_include_directories(WebEditor PRIVATE "${GE_BUILD_COMMIT_INCLUDE_DIR}")
	# ProcThreeTree compiles pure C++23 treegen-native + treegen_pbr into WebEditor
	# (GE_PROCTHREETREE_HAS_JS_RUNTIME=0); its JS studio bundle and model stay out.
	set(_GE_PROCTHREETREE_CORE ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Core)
	set(_GE_PROCTHREETREE_NATIVE ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Native)
	set(_GE_PROCTHREETREE_EDITOR ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Editor)
	file(GLOB_RECURSE _ge_procthreetree_native_sources CONFIGURE_DEPENDS
		"${_GE_PROCTHREETREE_NATIVE}/*.cpp")
	file(GLOB_RECURSE _ge_procthreetree_editor_sources CONFIGURE_DEPENDS
		"${_GE_PROCTHREETREE_EDITOR}/*.cpp")
	target_sources(WebEditor PRIVATE
		${_ge_procthreetree_native_sources}
		${_ge_procthreetree_editor_sources}
		${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/Core/ThreeJsSceneDataStore.cpp
		${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/Core/ThreeJsSceneSchema.cpp
		${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/Web/ThreeJsWebEditorPlugin.cpp)
	if(NOT GE_WASM_SINGLE_THREAD)
		set(_ge_ai_assistant_package "${CMAKE_SOURCE_DIR}/Packages/ai-assistant")
		file(GLOB_RECURSE _ge_ai_assistant_sources CONFIGURE_DEPENDS
			"${_ge_ai_assistant_package}/Editor/*.cpp")
		target_sources(WebEditor PRIVATE ${_ge_ai_assistant_sources})
		target_include_directories(WebEditor PRIVATE "${_ge_ai_assistant_package}/Editor")
	endif()
	target_include_directories(WebEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Engine/Include
		${CMAKE_SOURCE_DIR}/Engine/Modules/Audio/Include
		${CMAKE_SOURCE_DIR}/Engine/Modules/VCSIntegration/Include
		${CMAKE_CURRENT_SOURCE_DIR}/Source
		${CMAKE_CURRENT_SOURCE_DIR}/Include
		${CMAKE_CURRENT_SOURCE_DIR}/Modules
		${_GE_PROCTHREETREE_CORE}
		${_GE_PROCTHREETREE_NATIVE}
		${_GE_PROCTHREETREE_EDITOR}
		${CMAKE_SOURCE_DIR}/Packages/threejs-runtime
		${CMAKE_SOURCE_DIR}/Engine/Modules/NativeScripting/Include
		${CMAKE_SOURCE_DIR}/Engine/Modules/NativeScripting/GameSDK/Include
	)
	target_compile_features(WebEditor PRIVATE cxx_std_20)
	target_link_libraries(WebEditor PRIVATE Engine Types Mathematics Noise Events AssetDatabaseSqlite EditorMiniz)
	target_link_libraries(WebEditor PRIVATE ProcThreeTreeCore)
	if(TARGET nlohmann_json::nlohmann_json)
		target_link_libraries(WebEditor PRIVATE nlohmann_json::nlohmann_json)
	endif()
	set_target_properties(WebEditor PROPERTIES
		SUFFIX ".html"
		UNITY_BUILD OFF
		LINK_DEPENDS "${GE_WEB_SHELL};${_ge_web_loading_logo}")
	add_custom_command(TARGET WebEditor POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_ge_web_loading_logo}"
			"$<TARGET_FILE_DIR:WebEditor>/lucia-editor-logo.webp"
		VERBATIM)
	if(GE_WASM_SINGLE_THREAD)
		set(_ge_webeditor_env "SHELL:-s ENVIRONMENT=web")
	else()
		set(_ge_webeditor_env "SHELL:-s ENVIRONMENT=web,worker")
	endif()
	# The browser ingests WGSL, never SPIR-V, and this build compiles no
	# shaders: GLSLC_EXECUTABLE comes from the vcpkg shaderc port, which the
	# wasm triplet has no host tools for, and .shaderpkg reflection metadata is
	# produced by a host-native ShaderReflect. So the WGSL cook reads a desktop
	# build's Shaders/ directory, exactly as the Player's export does, and
	# writes the editor's set here for the preload below.
	option(GE_WEB_MANAGED_EDITOR "Host C# GameSystems in the web editor" OFF)
	option(GE_WEB_EDITOR_PREVIEW_LINK "Use faster native links in a dedicated local WebEditor preview build" OFF)
	set(GE_WEB_EDITOR_SHADER_DIR ${CMAKE_BINARY_DIR}/WebEditorShaders)
	set(GE_WEB_SHADERPKG_DIR "" CACHE PATH
		"Desktop build's Shaders/ directory, read by the web editor's WGSL cook")
	# This input is another build tree's output, so no file-level dependency can
	# catch it going missing or going stale. Both are checked here, where the
	# message can state the fix. A cache entry pointing at a deleted build
	# otherwise fails deep inside the cook, and one pointing at a *foreign*
	# checkout is worse than a failure: it silently cooks the editor's shaders
	# from a commit other than the one being linked.
	if(GE_WEB_SHADERPKG_DIR)
		if(NOT IS_DIRECTORY "${GE_WEB_SHADERPKG_DIR}")
			message(FATAL_ERROR
				"GE_WEB_SHADERPKG_DIR is '${GE_WEB_SHADERPKG_DIR}', which is not a directory. "
				"Build the desktop shader set (cmake --build <desktop build> --target CompileShaderPkgs) "
				"and reconfigure with -DGE_WEB_SHADERPKG_DIR=<that build>/Shaders.")
		endif()
		file(GLOB _ge_webeditor_shaderpkgs "${GE_WEB_SHADERPKG_DIR}/*.shaderpkg")
		if(NOT _ge_webeditor_shaderpkgs)
			message(FATAL_ERROR
				"GE_WEB_SHADERPKG_DIR '${GE_WEB_SHADERPKG_DIR}' holds no .shaderpkg files. "
				"Build the CompileShaderPkgs target in that desktop build before configuring this one.")
		endif()
		cmake_path(IS_PREFIX CMAKE_SOURCE_DIR "${GE_WEB_SHADERPKG_DIR}" NORMALIZE
			_ge_webeditor_shaderpkg_in_tree)
		if(NOT _ge_webeditor_shaderpkg_in_tree)
			message(WARNING
				"GE_WEB_SHADERPKG_DIR '${GE_WEB_SHADERPKG_DIR}' is outside this source tree "
				"(${CMAKE_SOURCE_DIR}): WebEditor will cook its shaders from another checkout, which "
				"can be a different commit than the sources it links, and which this tree does not "
				"keep alive. Point it at a desktop build of this tree unless the skew is intended.")
		endif()
	endif()
	find_program(GE_PYTHON3 NAMES python3 python)
	set(_ge_webeditor_cook_stamp ${CMAKE_BINARY_DIR}/WebEditorShaders.stamp)
	file(GLOB _ge_webeditor_desktop_shaderpkgs CONFIGURE_DEPENDS
		"${GE_WEB_SHADERPKG_DIR}/*.shaderpkg")
	# Every module root ResolveShaderSource searches, not just Rendering/Shaders:
	# a package whose sources another module owns (VolumetricClouds) would
	# otherwise cook once and never again, and that staleness surfaces only as
	# a shader whose behaviour no longer matches its GLSL.
	file(GLOB_RECURSE _ge_webeditor_shader_sources CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/Engine/Modules/*/Shaders/*.vert
		${CMAKE_SOURCE_DIR}/Engine/Modules/*/Shaders/*.frag
		${CMAKE_SOURCE_DIR}/Engine/Modules/*/Shaders/*.comp
		${CMAKE_SOURCE_DIR}/Engine/Modules/*/Shaders/*.glsl)
	set(_ge_webeditor_material_sources ${_ge_webeditor_shader_sources})
	set(_ge_webeditor_cook_options)
	set(_ge_webeditor_cook_dependencies)
	if(GE_WEB_MANAGED_EDITOR AND GE_WEB_EDITOR_PREVIEW_LINK)
		# ComputeProgramRows omits standalone compute kernels on the web.
		# Retain shared GLSL includes and both material stages.
		list(FILTER _ge_webeditor_material_sources EXCLUDE REGEX "[.]comp$")
		set(_ge_webeditor_cook_options --preview-cache "${CMAKE_BINARY_DIR}/WebEditorShaders.json")
		set(_ge_webeditor_cook_dependencies "${CMAKE_SOURCE_DIR}/Tools/Web/preview_shader_cook.py")
		# Changes to the search set (including a removed include) must run the
		# preprocessor even when every remaining file predates the last cook.
		set(_ge_shader_list "${CMAKE_CURRENT_BINARY_DIR}/WebEditorShaderSources.txt")
		file(GENERATE OUTPUT "${_ge_shader_list}" CONTENT "${_ge_webeditor_shader_sources};${_ge_webeditor_desktop_shaderpkgs}")
		list(APPEND _ge_webeditor_cook_dependencies "${_ge_shader_list}")
	endif()
	if(GE_WEB_SHADERPKG_DIR AND GE_PYTHON3)
		add_custom_command(OUTPUT ${_ge_webeditor_cook_stamp}
			COMMAND ${GE_PYTHON3} ${CMAKE_SOURCE_DIR}/Tools/Web/builtin_shader_cook.py
				--editor
				--shaderpkg-dir ${GE_WEB_SHADERPKG_DIR}
				--out ${GE_WEB_EDITOR_SHADER_DIR} ${_ge_webeditor_cook_options}
			COMMAND ${CMAKE_COMMAND} -E touch ${_ge_webeditor_cook_stamp}
			DEPENDS
				${CMAKE_SOURCE_DIR}/Tools/Web/builtin_shader_cook.py
				${CMAKE_SOURCE_DIR}/Tools/ShaderCook/shadercook.py
				# The desktop packages this cook transcodes. Without them the
				# stamp outlives its inputs: regenerate a package with new
				# reflection and the web build keeps shipping the old cook.
				${_ge_webeditor_desktop_shaderpkgs} ${_ge_webeditor_cook_dependencies}
				${_ge_webeditor_shader_sources}
			COMMENT "Cooking the web editor's built-in shader set to WGSL"
			VERBATIM)
	else()
		if(NOT GE_PYTHON3)
			set(_ge_webeditor_cook_reason "no python3 on PATH")
		else()
			set(_ge_webeditor_cook_reason "GE_WEB_SHADERPKG_DIR is not set")
		endif()
		add_custom_command(OUTPUT ${_ge_webeditor_cook_stamp}
			COMMAND ${CMAKE_COMMAND} -E echo
				"WebEditor cannot cook its shaders: ${_ge_webeditor_cook_reason}. Build the desktop Shaders/ set once (cmake --build build/macos-arm64-ninja --target CompileShaderPkgs) and reconfigure this build with -DGE_WEB_SHADERPKG_DIR=<that build>/Shaders."
			COMMAND ${CMAKE_COMMAND} -E false
			VERBATIM)
	endif()
	add_custom_target(WebEditorShaders DEPENDS ${_ge_webeditor_cook_stamp})
	add_dependencies(WebEditor WebEditorShaders)

	# Cooked material variants. This runtime ships no shader compiler, so a
	# material draws only what MaterialVariantCook --web already put in the
	# content-addressed cache the runtime probes at <workspace>/.Cache/Shaders
	# — the same cook and cache layout the Player's export_web_player.py ships.
	# Without it the editor's default scene has gizmos, UI and sky but no
	# meshes: the built-in default PBR misses on every variant. The cook is a
	# native tool, so like GE_WEB_SHADERPKG_DIR it comes from a desktop build
	# and is checked here, where the message can state the fix.
	set(GE_WEB_MATERIAL_COOK "" CACHE FILEPATH
		"Desktop build's MaterialVariantCook, cooks the web editor's material variants")
	if(GE_WEB_MATERIAL_COOK)
		if(NOT EXISTS "${GE_WEB_MATERIAL_COOK}" OR IS_DIRECTORY "${GE_WEB_MATERIAL_COOK}")
			message(FATAL_ERROR
				"GE_WEB_MATERIAL_COOK is '${GE_WEB_MATERIAL_COOK}', which is not a file. "
				"Build the tool in a desktop build of this tree (cmake --build <desktop build> "
				"--target MaterialVariantCook, with -DBUILD_TOOLS=ON) and reconfigure with "
				"-DGE_WEB_MATERIAL_COOK=<that build>/bin/<config>/Tools/MaterialVariantCook.")
		endif()
		cmake_path(IS_PREFIX CMAKE_SOURCE_DIR "${GE_WEB_MATERIAL_COOK}" NORMALIZE
			_ge_webeditor_material_cook_in_tree)
		if(NOT _ge_webeditor_material_cook_in_tree)
			message(WARNING
				"GE_WEB_MATERIAL_COOK '${GE_WEB_MATERIAL_COOK}' is outside this source tree "
				"(${CMAKE_SOURCE_DIR}): the variants will be cooked by a tool built from another "
				"checkout, which can address different cache keys than the runtime being linked. "
				"Point it at a desktop build of this tree unless the skew is intended.")
		endif()
	endif()
	set(GE_WEB_EDITOR_MATERIAL_CACHE ${CMAKE_BINARY_DIR}/WebEditorMaterialCache)
	set(_ge_webeditor_material_stamp ${CMAKE_BINARY_DIR}/WebEditorMaterialCache.stamp)
	file(GLOB_RECURSE _ge_webeditor_seed_materials CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/Assets/*.material)
	file(GLOB_RECURSE _ge_webeditor_ddgi_materials CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/Assets/*.material)
	file(GLOB_RECURSE _ge_webeditor_procthreetree_shaders CONFIGURE_DEPENDS
		${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders/*)
	if(GE_WEB_MATERIAL_COOK AND GE_PYTHON3)
		# A single build rule launches a pool of external shader compilers.
		# Limit that pool independently of the build system's parallelism.
		set(GE_WEB_EDITOR_MATERIAL_JOBS "" CACHE STRING "Concurrent web editor material cooks (empty uses tool default)")
		set(_ge_webeditor_cook_jobs)
		set(_ge_webeditor_stage_dependency)
		if(GE_WEB_MANAGED_EDITOR AND GE_WEB_EDITOR_PREVIEW_LINK)
			list(APPEND _ge_webeditor_cook_jobs --web-stage-cache ${CMAKE_BINARY_DIR}/WebEditorStageCache)
			# A removed material or include can change the lookup result even
			# when none of the remaining files have a newer timestamp.
			set(_ge_material_list "${CMAKE_CURRENT_BINARY_DIR}/WebEditorMaterialSources.txt")
			file(GENERATE OUTPUT "${_ge_material_list}" CONTENT
				"${_ge_webeditor_material_sources};${_ge_webeditor_seed_materials};${_ge_webeditor_ddgi_materials};${_ge_webeditor_procthreetree_shaders}")
			set(_ge_webeditor_stage_dependency ${CMAKE_SOURCE_DIR}/Tools/ShaderCook/preview_material_stages.py
				"${_ge_material_list}")
		endif()
		if(NOT GE_WEB_EDITOR_MATERIAL_JOBS STREQUAL "")
			list(APPEND _ge_webeditor_cook_jobs --jobs "${GE_WEB_EDITOR_MATERIAL_JOBS}")
		endif()
		add_custom_command(OUTPUT ${_ge_webeditor_material_stamp}
			# Rebuilt from nothing: the cache is content-addressed, so stale
			# siblings never collide — they ship as dead weight in the preload.
			COMMAND ${CMAKE_COMMAND} -E rm -rf ${GE_WEB_EDITOR_MATERIAL_CACHE}
			COMMAND ${GE_WEB_MATERIAL_COOK}
				${_ge_webeditor_cook_jobs}
				--project ${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project
				--scan ${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/Assets
				--scan-alias ddgi-sponza-project
				--engine-shaders ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders
				# Package shader roots: engine-module surfaces that live outside the
				# Rendering tree. Rendering/Shaders/Surfaces/gpu_fog_particles.glsl is a
				# one-line forward to this root, and without it the include resolves to
				# nothing — the composed fragment then has no EvaluateSurface and the
				# particle material cannot cook at all.
				--package-shaders ${CMAKE_SOURCE_DIR}/Engine/Modules/GPUFogParticles/Shaders
				# CBT terrain owns its surface + vertex modifier (CBT/cbt_surface.glsl,
				# CBT/cbt_vertex_modifier.glsl) and the includes they pull by bare name.
				--package-shaders ${CMAKE_SOURCE_DIR}/Engine/Modules/CBTTerrain/Shaders
				# Grass owns its surface + vertex modifier the same way
				# (TerrainGrass/terrain_grass_surface.glsl and its vertex modifier).
				--package-shaders ${CMAKE_SOURCE_DIR}/Engine/Modules/TerrainGrass/Shaders
				# TreeGen Studio (ProcThreeTree) runtime materials attach Mask foliage
				# + the wind vertex modifier (synthesized in CollectTargets).
				--package-shaders ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders
				--cache ${GE_WEB_EDITOR_MATERIAL_CACHE}
				--web --shadercook ${CMAKE_SOURCE_DIR}/Tools/ShaderCook/shadercook.py
				--verify
			COMMAND ${CMAKE_COMMAND} -E touch ${_ge_webeditor_material_stamp}
			DEPENDS
				${GE_WEB_MATERIAL_COOK}
				${CMAKE_SOURCE_DIR}/Tools/ShaderCook/shadercook.py
				${_ge_webeditor_stage_dependency}
				${_ge_webeditor_material_sources}
				${_ge_webeditor_seed_materials} ${_ge_webeditor_ddgi_materials}
				${_ge_webeditor_procthreetree_shaders}
			COMMENT "Cooking the web editor's material variants (seed project + built-in default PBR)"
			VERBATIM)
	else()
		if(NOT GE_PYTHON3)
			set(_ge_webeditor_material_reason "no python3 on PATH")
		else()
			set(_ge_webeditor_material_reason "GE_WEB_MATERIAL_COOK is not set")
		endif()
		add_custom_command(OUTPUT ${_ge_webeditor_material_stamp}
			COMMAND ${CMAKE_COMMAND} -E echo
				"WebEditor cannot cook its material variants: ${_ge_webeditor_material_reason}. Without them the editor draws no meshes. Build MaterialVariantCook in a desktop build of this tree (-DBUILD_TOOLS=ON) and reconfigure this build with -DGE_WEB_MATERIAL_COOK=<that build>/bin/<config>/Tools/MaterialVariantCook."
			COMMAND ${CMAKE_COMMAND} -E false
			VERBATIM)
	endif()
	add_custom_target(WebEditorMaterialVariants DEPENDS ${_ge_webeditor_material_stamp})
	add_dependencies(WebEditor WebEditorMaterialVariants)
	set_property(TARGET WebEditor APPEND PROPERTY LINK_DEPENDS ${_ge_webeditor_material_stamp})

	# Every third-party shader port the cooked variants compose has its notice in the list the
	# web editor ships. Each --source-root maps a source alias of the cook above to its folder.
	set(_ge_webeditor_notice_stamp ${CMAKE_BINARY_DIR}/WebEditorNoticeCheck.stamp)
	add_custom_command(OUTPUT ${_ge_webeditor_notice_stamp}
		COMMAND ${GE_PYTHON3} ${CMAKE_SOURCE_DIR}/Tools/Web/test_engine_pack.py
			--program-index ${GE_WEB_EDITOR_MATERIAL_CACHE}/program-index.bin
			--source-root project=${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project
			--source-root ddgi-sponza-project=${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/Assets
			--source-root procthreetree=${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets
		COMMAND ${CMAKE_COMMAND} -E touch ${_ge_webeditor_notice_stamp}
		DEPENDS
			${_ge_webeditor_material_stamp}
			${CMAKE_SOURCE_DIR}/Tools/Web/test_engine_pack.py
			${CMAKE_SOURCE_DIR}/Tools/Web/test_build_web_package.py
			${CMAKE_SOURCE_DIR}/Tools/Web/build_web_package.py
		COMMENT "Checking the notices of the shader ports the web editor's variants compose"
		VERBATIM)
	add_custom_target(WebEditorNoticeCheck DEPENDS ${_ge_webeditor_notice_stamp})
	add_dependencies(WebEditor WebEditorNoticeCheck)
	# The notices of the third-party code and content in WebEditor.wasm and WebEditor.data.
	set_property(TARGET WebEditor APPEND PROPERTY LINK_DEPENDS
		${CMAKE_SOURCE_DIR}/Tools/Web/build_web_package.py)
	add_custom_command(TARGET WebEditor POST_BUILD
		COMMAND ${GE_PYTHON3} ${CMAKE_SOURCE_DIR}/Tools/Web/build_web_package.py
			--editor-notices $<TARGET_FILE_DIR:WebEditor>
			--vcpkg-share ${_GE_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share
		COMMENT "Writing the third-party notices of the web editor"
		VERBATIM)
	set_property(TARGET WebEditor APPEND PROPERTY LINK_DEPENDS ${_ge_tree_albedo_stamp})

	# Editor chrome (UI xml/css, icons, themes, default rendergraphs), the
	# cooked WGSL set, and the engine shader sources the material pipeline
	# composes against, preloaded into MEMFS at the same next-to-exe layout
	# StageEditorAssets produces on desktop. These are the application's own
	# resources, not project content: unlike the Player — whose dist is fetched
	# at runtime so one binary serves any project — an editor without its
	# chrome is not an editor.
	set(_ge_webeditor_preload
		"SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/Assets@/Assets"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/UI/Assets/UI@/Assets/UI"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Assets/Textures/Moss/Brush.png@/Assets/Textures/Moss/Brush.png"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Assets/SkeletonProfiles@/Assets/SkeletonProfiles"
		# The UI faces ship cut down here, and only here: full Roboto is ten
		# faces of ~2770 codepoints each, 1.9 MB of the compressed payload,
		# where the editor's chrome draws ASCII plus about sixty symbols. The
		# subsets carry the same filenames and mount at the same path, so the
		# font resolver is none the wiser. Regenerate with
		# Tools/Web/subset-web-fonts.py. Desktop keeps the full faces.
		"SHELL:--exclude-file ${CMAKE_CURRENT_SOURCE_DIR}/Assets/Fonts/*"
		"SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/WebFonts@/Assets/Fonts"
		# The engine's render pipeline assets. Without a project the orchestrator
		# resolves RenderPipelines/ForwardPlus.rendergraph by default, and when
		# that lookup fails nothing is drawn.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Assets/RenderPipelines@/Assets/RenderPipelines"
		"SHELL:--preload-file ${GE_WEB_EDITOR_SHADER_DIR}@/Assets/Shaders"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Adapters@/Assets/Shaders/Adapters"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Includes@/Assets/Shaders/Includes"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Surfaces@/Assets/Shaders/Surfaces"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/VertexModifiers@/Assets/Shaders/VertexModifiers"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Particles@/Assets/Shaders/Particles"
		# Shader-graph node library: reflection for the editor palette and the
		# helper includes a materialized graph surface pulls in.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Graph/Nodes@/Assets/Shaders/Graph/Nodes"
		# Ocean surface + vertex-modifier GLSL: the runtime composes them to
		# derive the cooked-variant cache key (same staging desktop does via the
		# Editor's ocean-shader stage step). The FFT/sim .comp kernels in the same
		# directory ride along but stay inert - their runtime compile declines on web.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Ocean@/Assets/Shaders/Ocean"
		# The shared water shading the ocean surface includes.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Water@/Assets/Shaders/Water"
		# CBT terrain's surface + vertex-modifier GLSL and their includes, at the same
		# Assets/Shaders/CBT the desktop StageEditorAssets step produces: the runtime
		# composes them to derive the cooked-variant cache key. The cooked WGSL kernels
		# land in this same directory from the shader cook above (which writes them under
		# CBT/), so the loader's probe finds one directory holding both halves. The .comp
		# sources ride along inert — this runtime compiles nothing.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/CBTTerrain/Shaders/CBT@/Assets/Shaders/CBT"
		# Terrain grass's authored surface, same contract as CBT above: the
		# runtime composes it for the cooked-variant cache key, and an authored
		# surface never falls back to the default surface — absent staging is a
		# compose error, not a cosmetic downgrade.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/TerrainGrass/Shaders/TerrainGrass@/Assets/Shaders/TerrainGrass"
		# GPU fog / ocean-spray surfaces. Desktop StageEditorAssets copies these
		# to Shaders/GPUFogParticles/Surfaces so intern hashes the same file the
		# cook keyed through --package-shaders GPUFogParticles/Shaders. Without
		# this mount the web adapter tree only has the one-line Surfaces/
		# forwarder, intern misses every cooked smoke-particles row, and Shader
		# Errors reads "no cooked program".
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Modules/GPUFogParticles/Shaders/Surfaces@/Assets/Shaders/GPUFogParticles/Surfaces"
		# TreeGen Studio (ProcThreeTree) surfaces + wind modifier. Cook keys them
		# through --package-shaders Packages/procthreetree/Assets/Shaders. Staging
		# under Shaders/ProcThreeTree and adapter-relative paths lets
		# AppendStagedModuleShaderDirs and intern's include-closure scan match
		# the cooked program keys.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders@/Assets/Shaders/ProcThreeTree"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders/Surfaces/procthreetree_bark.glsl@/Assets/Shaders/Surfaces/procthreetree_bark.glsl"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders/Surfaces/procthreetree_foliage.glsl@/Assets/Shaders/Surfaces/procthreetree_foliage.glsl"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders/VertexModifiers/procthreetree_wind.glsl@/Assets/Shaders/VertexModifiers/procthreetree_wind.glsl"
		# First-party post-effect packages, at the next-to-exe root the
		# PackageResolver probes implicitly (<exe dir>/Packages). Ship
		# exactly the packages whose stages builtin_shader_cook.py cooks for
		# web — a mounted package whose shaders cannot load is a degraded pass
		# at best.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/chromatic-aberration@/Packages/chromatic-aberration"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/film-simulation@/Packages/film-simulation"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/depth-of-field@/Packages/depth-of-field"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/package.json@/Packages/procthreetree/package.json"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Editor@/Packages/procthreetree/Assets/Editor"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders@/Packages/procthreetree/Assets/Shaders"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/package.json@/Packages/threejs-runtime/package.json"
		"SHELL:--exclude-file *_normal_1k.jpg"
		"SHELL:--exclude-file *_ao_1k.jpg"
		"SHELL:--exclude-file *_roughness_1k.jpg"
		# Matches the editor example materials' normal maps
		# (Assets/Examples/Materials/OpenPBR, .../Water) and nothing else in the
		# packaged trees; they stay out of the payload.
		"SHELL:--exclude-file *_normal.png"
		# Only the program index and cook record ship in startup WasmFS; individual cooked programs
		# fetch on demand via CookedProgramFetches from shader-programs/<key>.shaderpkg.
		"SHELL:--preload-file ${GE_WEB_EDITOR_MATERIAL_CACHE}/program-index.bin@/.Cache/Shaders/program-index.bin"
		"SHELL:--preload-file ${GE_WEB_EDITOR_MATERIAL_CACHE}/cook-record.txt@/.Cache/Shaders/cook-record.txt"
		# A project to open on a browser that has never run this editor. Unlike
		# the chrome above this is not a mount: WebMain copies it into the OPFS
		# projects tree once, and the copy is what the user edits. EngineCore
		# reads the bundled shader cache directly for every project; copying
		# it into OPFS would add unused persistent files and startup writes.
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project@/SeedProject/WebSmoke"
		# A desktop editor run on the seed project leaves desktop-compiled
		# programs in its .Cache; they are dead weight here and push the
		# preload over the host's 25 MiB static-asset limit.
		"SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/.Cache/*"
		# The same run also writes the seed's GUID store; the web editor builds
		# its own on first open, so a desktop-written one must not ship.
		"SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/AssetDatabase.assetdb"
		# Built-in project templates. installTemplatesRoot resolves to
		# <exe>/../ProjectTemplates == /ProjectTemplates on web (exe dir is "/"),
		# so the picker reads manifest.json and Basic3D/thumbnail.png from here;
		# without this the template cards fall back to the placeholder. ~164 KB.
		"SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/ProjectTemplates@/ProjectTemplates"
		"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Assets/DayCycles@/Assets/DayCycles"
		# The editor's sample videos are dead weight on this target: the web
		# build has the Null video backend, and logo.mov is referenced by
		# nothing. A third of the data payload for files that cannot play.
		"SHELL:--exclude-file *Assets/Sample/*")
	if(NOT GE_WASM_SINGLE_THREAD)
		list(APPEND _ge_webeditor_preload
			"SHELL:--preload-file ${_ge_ai_assistant_package}/package.json@/Packages/ai-assistant/package.json"
			"SHELL:--preload-file ${_ge_ai_assistant_package}/Assets@/Packages/ai-assistant/Assets")
	endif()
	# DDGI Sponza parity project: a ~100 MB glTF seed that pushes WebEditor.data
	# well past the deploy site's 25 MiB static-asset cap. Off for shipping builds;
	# enable for local parity work with -DGE_WEB_PARITY_SEEDS=ON.
	option(GE_WEB_PARITY_SEEDS
		"Preload the DDGISponza parity project into the web data payload (local only; exceeds the deploy size cap)"
		OFF)
	if(GE_WEB_PARITY_SEEDS)
		list(APPEND _ge_webeditor_preload
			"SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project@/SeedProject/DDGISponza"
			"SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/.Cache/*")
	endif()
	# Scene View references these brushes by their install-relative paths.
	foreach(_ge_brush IN ITEMS Feather Gold Silver Star)
		set(_ge_texture "Textures/Moss/${_ge_brush}.png")
		list(APPEND _ge_webeditor_preload "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/Engine/Assets/${_ge_texture}@/Assets/${_ge_texture}")
	endforeach()
	list(REMOVE_DUPLICATES _ge_webeditor_preload)
	# Track additions and removals as well as file edits. Managed previews
	# package these trees independently of the WebAssembly link.
	file(GLOB_RECURSE _ge_webeditor_preload_files CONFIGURE_DEPENDS
		"${CMAKE_CURRENT_SOURCE_DIR}/Assets/*"
		"${CMAKE_SOURCE_DIR}/Engine/Modules/UI/Assets/UI/*"
		"${CMAKE_CURRENT_SOURCE_DIR}/WebFonts/*"
		"${CMAKE_CURRENT_SOURCE_DIR}/ProjectTemplates/*"
		"${CMAKE_SOURCE_DIR}/Engine/Assets/SkeletonProfiles/*"
		"${CMAKE_SOURCE_DIR}/Engine/Assets/Textures/Moss/*"
		"${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/Assets/*"
		"${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/game.config"
		"${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/ASSET_PROVENANCE.md"
		"${CMAKE_SOURCE_DIR}/Tools/Web/smoke-project/.seed-revision"
		"${CMAKE_SOURCE_DIR}/Engine/Assets/RenderPipelines/*"
		"${CMAKE_SOURCE_DIR}/Engine/Assets/DayCycles/*"
		"${CMAKE_SOURCE_DIR}/Packages/procthreetree/package.json"
		"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Editor/*"
		"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Assets/Shaders/*"
		"${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/package.json")
	if(NOT GE_WASM_SINGLE_THREAD)
		file(GLOB_RECURSE _ge_webeditor_assistant_preload_files CONFIGURE_DEPENDS
			"${_ge_ai_assistant_package}/package.json"
			"${_ge_ai_assistant_package}/Assets/*")
		list(APPEND _ge_webeditor_preload_files ${_ge_webeditor_assistant_preload_files})
	endif()
	if(GE_WEB_PARITY_SEEDS)
		file(GLOB_RECURSE _ge_webeditor_parity_preload_files CONFIGURE_DEPENDS
			"${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/Assets/*"
			"${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/game.config"
			"${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/ASSET_PROVENANCE.md"
			"${CMAKE_SOURCE_DIR}/Tools/Web/ddgi-sponza-project/.seed-revision")
		list(APPEND _ge_webeditor_preload_files ${_ge_webeditor_parity_preload_files})
	endif()
	# A removal changes the manifest even if the remaining files are unchanged.
	list(SORT _ge_webeditor_preload_files)
	set(_ge_webeditor_preload_manifest "${CMAKE_CURRENT_BINARY_DIR}/WebEditorPreloads.txt")
	string(REPLACE ";" "\n" _ge_webeditor_preload_list "${_ge_webeditor_preload_files}")
	file(GENERATE OUTPUT "${_ge_webeditor_preload_manifest}" CONTENT "${_ge_webeditor_preload_list}\n")
	if(GE_WEB_MANAGED_EDITOR AND GE_WEB_EDITOR_PREVIEW_LINK)
		set(_ge_preview_assets "${CMAKE_CURRENT_BINARY_DIR}/PreviewAssets")
		set(_ge_preview_spec "${CMAKE_CURRENT_BINARY_DIR}/PreviewPreloads.txt")
		string(REPLACE ";" "\n" _ge_preview_options "${_ge_webeditor_preload}")
		file(GENERATE OUTPUT "${_ge_preview_spec}" CONTENT "${_ge_preview_options}\n")
		set(_ge_packager "${CMAKE_SOURCE_DIR}/Tools/Web/link_managed_editor.py")
		add_custom_command(OUTPUT "${_ge_preview_assets}/ready"
			BYPRODUCTS "${_ge_preview_assets}/assets.js" "${_ge_preview_assets}/dotnet.native.data" "${_ge_preview_assets}/assets.js.metadata"
			COMMAND "${GE_PYTHON3}" "${_ge_packager}" --pack-preview-assets "${_ge_preview_spec}"
				"${CMAKE_CXX_COMPILER}" "${_ge_preview_assets}" "$<TARGET_FILE_DIR:WebEditor>/_framework"
			COMMAND ${CMAKE_COMMAND} -E touch "${_ge_preview_assets}/ready"
			DEPENDS "${_ge_preview_spec}" "${_ge_packager}" "${_ge_webeditor_preload_manifest}"
				${_ge_webeditor_preload_files} ${_ge_webeditor_material_stamp} ${_ge_webeditor_cook_stamp} ${_ge_tree_albedo_stamp}
			COMMENT "Packaging WebEditor preview assets" VERBATIM)
		add_custom_target(WebEditorPreviewAssets DEPENDS "${_ge_preview_assets}/ready")
		add_dependencies(WebEditor WebEditorPreviewAssets)
		# Keep the SDK's WasmFS loader, but give it only a one-byte bootstrap.
		# The independently packaged archive, paths and offsets are installed
		# in the staged framework after publish and on each asset-only build.
		file(GENERATE OUTPUT "${_ge_preview_assets}/loader.txt" CONTENT "1")
		set(_ge_webeditor_preload "SHELL:--preload-file ${_ge_preview_assets}/loader.txt@/Preview/loader.txt")
	else()
		set_property(TARGET WebEditor APPEND PROPERTY
			LINK_DEPENDS "${_ge_webeditor_preload_files};${_ge_webeditor_preload_manifest};${_ge_webeditor_cook_stamp}")
	endif()

	if(GE_WEB_SHADER_COMPILER_DIR)
		include("${CMAKE_SOURCE_DIR}/cmake/BrowserShaderCompiler.cmake")
		ge_stage_browser_shader_compiler(WebEditor)
	endif()
	target_link_options(WebEditor PRIVATE
		${_ge_webeditor_env}
		${_ge_webeditor_preload}
		# Function names in the wasm name section: stacks from the field are
		# $funcNNNNN without this, and a hang report becomes actionable only
		# when the frame names are readable. Costs binary size, no runtime.
		"SHELL:--profiling-funcs"
		# WASMFS + the forced JS library symbols: the editor keeps its projects
		# on OPFS.
		${GE_WASM_OPFS_LINK_OPTIONS}
		# ASYNCIFY for the renderer, not for storage: WebGPU device bring-up
		# pumps browser promises from a stack that has to unwind, and without it
		# the editor aborts on emscripten_sleep before its first frame.
		# Classic asyncify, NOT JSPI (ASYNCIFY=2): JSPI cannot suspend inside
		# WasmFS's OPFS proxying on this emscripten pin (SuspendError at
		# OPFSBackend::createDirectory). The asyncify<->mailbox rewind race is
		# instead closed by the checkMailbox defer patch the build applies to
		# WebEditor.js after link (see the patch step below).
		"SHELL:-s ASYNCIFY"
		"SHELL:-s ASYNCIFY_STACK_SIZE=1048576"
		# The headless gate (Tools/Web/browser_gate.py --eval) reads MEMFS dumps
		# such as /.Cache/Shaders/Failed/* through Module.FS.
		"SHELL:-s EXPORTED_RUNTIME_METHODS=FS"
		"SHELL:-s INITIAL_MEMORY=512MB"
		"SHELL:--shell-file ${GE_WEB_SHELL}")
	if(GE_WEB_MANAGED_EDITOR)
		if(GE_WASM_SINGLE_THREAD OR NOT CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
			message(FATAL_ERROR "The managed web editor requires a threaded wasm build with Ninja or Make.")
		endif()
		target_link_options(WebEditor PRIVATE
			"-Wl,--wrap=emscripten_proxy_sync_with_ctx"
			"-Wl,--wrap=emscripten_proxy_sync"
			"-Wl,--wrap=emscripten_futex_wait")
		target_sources(WebEditor PRIVATE Source/DebugServer/WebPreview/WebPreview.cpp)
		set_property(SOURCE Source/PlayMode/PlayModeManager.cpp APPEND PROPERTY COMPILE_DEFINITIONS GE_WEB_MANAGED_EDITOR=1)
		find_program(GE_WEB_DOTNET NAMES dotnet REQUIRED)
		set(_ge_managed_web_root "${CMAKE_SOURCE_DIR}/Managed/Scripting.Web")
		set(_ge_managed_web_host "${_ge_managed_web_root}/EditorHost")
		set(_ge_managed_web_linker "${CMAKE_SOURCE_DIR}/Tools/Web/link_managed_editor.py")
		set(_ge_managed_web_sources "${CMAKE_SOURCE_DIR}/Managed/Directory.Build.props")
		foreach(source_dir Scripting.Web Scripting.Runtime Scripting.ABI Scripting.Bindings
			ECS.ABI Platform.ABI Common SourceGenerators/EntitySystemGenerator)
			set(source_dir "${CMAKE_SOURCE_DIR}/Managed/${source_dir}")
			file(GLOB_RECURSE managed_sources CONFIGURE_DEPENDS "${source_dir}/*.cs" "${source_dir}/*.csproj")
			list(FILTER managed_sources EXCLUDE REGEX "/(bin|obj)/")
			list(APPEND _ge_managed_web_sources ${managed_sources})
		endforeach()
		add_library(WebEditorEcsAbi STATIC "${CMAKE_SOURCE_DIR}/Engine/Source/Scripting/ECSABI.cpp")
		target_compile_features(WebEditorEcsAbi PRIVATE cxx_std_20)
		target_link_libraries(WebEditorEcsAbi PRIVATE Engine)
		target_compile_definitions(WebEditorEcsAbi PRIVATE GE_SCRIPTING_BUILD)
		set_target_properties(WebEditorEcsAbi PROPERTIES PREFIX "" OUTPUT_NAME "GameEngine.ECS.ABI")
		target_link_libraries(WebEditor PRIVATE WebEditorEcsAbi WebScriptAbi)
		set_property(SOURCE Source/WebMain.cpp Source/Scripting/ScriptStatusIndicator.cpp
			Source/Panels/ProjectPicker/ProjectPickerModal.cpp
			APPEND PROPERTY COMPILE_DEFINITIONS GE_WEB_MANAGED_EDITOR=1)
		set(_ge_managed_symbol_option)
		if(GE_WASM_SYMBOL_NAMES)
			set(_ge_managed_symbol_option "--keep-symbols;")
		endif()
		if(GE_WEB_EDITOR_PREVIEW_LINK)
			# Cache stable third-party and standard headers across individual editor
			# edits. Keep project headers out so a game change cannot rebuild the PCH.
			target_precompile_headers(WebEditor PRIVATE
				"$<$<COMPILE_LANGUAGE:CXX>:<nlohmann/json.hpp$<ANGLE-R>>"
				"$<$<COMPILE_LANGUAGE:CXX>:<span$<ANGLE-R>>"
				"$<$<COMPILE_LANGUAGE:CXX>:<unordered_set$<ANGLE-R>>"
				"$<$<COMPILE_LANGUAGE:CXX>:<filesystem$<ANGLE-R>>")
			string(APPEND _ge_managed_symbol_option "--preview-link;--preview-assets;${_ge_preview_assets};")
		endif()
		set_property(TARGET WebEditor PROPERTY CXX_LINKER_LAUNCHER
			"${GE_PYTHON3};${_ge_managed_web_linker};${_ge_managed_symbol_option}--dotnet;${GE_WEB_DOTNET};--project;${_ge_managed_web_host}/Lucia.Web.Editor.csproj;--shaderpkg-dir;${GE_WEB_SHADERPKG_DIR};--material-cache;${GE_WEB_EDITOR_MATERIAL_CACHE};--")
		# The browser imports this module directly. An edit must refresh the staged file
		# without invoking dotnet publish or relinking the WebAssembly engine.
		set(_ge_stage_host ${CMAKE_COMMAND} -E copy_if_different)
		if(GE_WEB_EDITOR_PREVIEW_LINK)
			# Commit and dirty-state changes refresh the host without changing the native object.
			set_property(SOURCE Source/Editor/Application/EditorVersion.cpp
				APPEND PROPERTY COMPILE_DEFINITIONS GE_WEB_PREVIEW_BUILD_COMMIT=1)
			set(_ge_stage_host "${GE_PYTHON3}" "${_ge_managed_web_linker}" --stage-preview-host
				"${GE_BUILD_COMMIT_INCLUDE_DIR}/BuildInfo/BuildCommit.h")
		endif()
		add_custom_target(WebEditorHostModule
			COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:WebEditor>"
			COMMAND ${_ge_stage_host}
				"${_ge_managed_web_host}/main.mjs" "$<TARGET_FILE_DIR:WebEditor>/WebEditorManaged.mjs"
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
				"${_ge_managed_web_host}/recovery.mjs" "$<TARGET_FILE_DIR:WebEditor>/recovery.mjs"
			VERBATIM)
		if(GE_WEB_EDITOR_PREVIEW_LINK)
			add_dependencies(WebEditorHostModule BuildCommit)
		endif()
		add_dependencies(WebEditor WebEditorHostModule)
		set_property(TARGET WebEditor APPEND PROPERTY LINK_DEPENDS
			"${_ge_managed_web_linker};${CMAKE_SOURCE_DIR}/Tools/Web/builtin_shader_cook.py;${_ge_managed_web_sources};${CMAKE_SOURCE_DIR}/VERSION")
	else()
		# The checkMailbox defer patch (see the ASYNCIFY note above): classic
		# asyncify's rewind window must not run the pthread mailbox pump.
		# A patch revision must regenerate the linked JS before applying it.
		set_property(TARGET WebEditor APPEND PROPERTY LINK_DEPENDS
			${CMAKE_SOURCE_DIR}/Tools/Web/patch_check_mailbox.py)
		add_custom_command(TARGET WebEditor POST_BUILD
			COMMAND ${GE_PYTHON3} ${CMAKE_SOURCE_DIR}/Tools/Web/patch_check_mailbox.py
				$<TARGET_FILE_DIR:WebEditor>/WebEditor.js
			COMMAND ${GE_PYTHON3} ${CMAKE_SOURCE_DIR}/Tools/Web/link_managed_editor.py
				--stage-shader-programs ${GE_WEB_EDITOR_MATERIAL_CACHE} $<TARGET_FILE_DIR:WebEditor>/shader-programs
			COMMENT "Patching checkMailbox and staging on-demand shader programs")
	endif()
	if(NOT GE_WASM_SINGLE_THREAD)
		# Match the root wasm pool. Each worker maps the whole wasm
		# SharedArrayBuffer, so the pool stays small and background work
		# shares the JobSystem rather than spawning more pthreads.
		target_link_options(WebEditor PRIVATE "SHELL:-s PTHREAD_POOL_SIZE=8")
	endif()
	return()
endif()

# Platform-specific application icon resources
set(EDITOR_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Icon")

if(WIN32)
	# Windows: embed .ico via resource file for executable icon
	set(EDITOR_RESOURCES ${EDITOR_ICON_DIR}/Editor.rc)
elseif(APPLE)
	# macOS: bundle .icns file for app icon
	set(EDITOR_MACOS_ICON ${EDITOR_ICON_DIR}/AppIcon.icns)
	set_source_files_properties(${EDITOR_MACOS_ICON} PROPERTIES
		MACOSX_PACKAGE_LOCATION Resources
	)
	set(EDITOR_RESOURCES ${EDITOR_MACOS_ICON})
else()
	# Linux: no embedded icon support, runtime loading handled in code
	set(EDITOR_RESOURCES "")
endif()

# ---------------------------------------------------------------------------
# EditorSDK — the editor extension surface native Editor-kind package modules
# link against (EditorSDK phase 1). A real SHARED library rather than
# Editor.exe exports so (a) the registries are one process-wide instance
# shared by Editor.exe and every plugin DLL, (b) headless tests can host
# editor modules without a running editor (imports bind to EditorSDK.dll, not
# to an executable's name), and (c) this source list IS the curated ABI
# surface. ge_stage_engine_sdk stages its import lib + the editor headers;
# modules link it exactly like the Engine import lib, gated by the same
# toolchain-fingerprint and ABI-digest checks.
#
# Only Engine (SHARED) and header-only INTERFACE libs may be linked here —
# never engine OBJECT modules (that would clone their registry statics into
# this DLL; see the GE_ENGINE_MODULES PRIVATE-link note in Engine/CMakeLists).
# ---------------------------------------------------------------------------
add_library(EditorSDK SHARED ${EDITOR_SDK_SOURCES})
# The VCS contract (IVCSIntegration + VCSCommandExecutor) is part of the
# EditorSDK surface: provider modules — built-in or package — implement it,
# and the provider registry dispatches through it. Spliced as objects (not a
# target link) so the OBJECT lib's engine-module link interface is not
# replayed here (see the note above about registry statics).
target_sources(EditorSDK PRIVATE $<TARGET_OBJECTS:VCSIntegration>)
target_link_libraries(EditorSDK PRIVATE EditorMiniz)
ge_add_production_allocation_hook(EditorSDK)
# The engine-ABI digest of Editor-kind modules folds this binary's link stamp
# (ReadBinaryLinkStamp); an ELF link writes one only when asked.
if(UNIX AND NOT APPLE)
	target_link_options(EditorSDK PRIVATE -Wl,--build-id=sha1)
endif()
target_include_directories(EditorSDK PUBLIC
	${CMAKE_CURRENT_SOURCE_DIR}/Include
	${CMAKE_SOURCE_DIR}/Engine/Modules/VCSIntegration/Include
)
target_link_libraries(EditorSDK PUBLIC Engine Types Mathematics Events)
ge_windows_export_all_symbols(EditorSDK)
set_target_properties(EditorSDK PROPERTIES FOLDER "Apps/Editor")
if(MSVC)
	target_compile_options(EditorSDK PRIVATE /wd4100)
endif()

# ---------------------------------------------------------------------------
# Prebuilt native modules that link the Editor SDK.
# ---------------------------------------------------------------------------
ge_add_engine_package_module(GePkgModule_LightmapBakingEditor
	PACKAGE lightmap-baking
	MODULE_NAME LightmapBaking.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/lightmap-baking/Editor
	KIND editor
	PREBUILT_SUBDIR Binaries/Editor)
add_subdirectory(${CMAKE_SOURCE_DIR}/Packages/lightmap-baking
                 ${CMAKE_BINARY_DIR}/Packages/lightmap-baking)
ge_add_engine_package_module(GePkgModule_AiAssistantEditor
	PACKAGE ai-assistant
	MODULE_NAME AiAssistant.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/ai-assistant/Editor
	KIND editor
	PREBUILT_SUBDIR Binaries/Editor)
ge_add_engine_package_module(GePkgModule_HumanoidEditor
	PACKAGE humanoid
	MODULE_NAME Humanoid.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/humanoid/Editor
	KIND editor
	PREBUILT_SUBDIR Binaries/Editor)
ge_add_engine_package_module(GePkgModule_TripoStudioEditor
	PACKAGE tripo-studio
	MODULE_NAME TripoStudio.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/tripo-studio/Editor
	KIND editor
	PREBUILT_SUBDIR Binaries/Editor)
if(TARGET ThreeJsRuntimeCore)
	ge_add_engine_package_module(GePkgModule_ThreeJsEditor
		PACKAGE threejs-runtime
		MODULE_NAME ThreejsRuntime.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor)
	target_link_libraries(GePkgModule_ThreeJsEditor PRIVATE ThreeJsRuntimeCore)
	if(TARGET ThreeJsRuntimeTests)
		target_sources(ThreeJsRuntimeTests PRIVATE
			${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/Editor/ThreeJsDemoModal.cpp
			${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/Editor/ThreeJsEditorPlugin.cpp)
		target_include_directories(ThreeJsRuntimeTests PRIVATE
			${CMAKE_SOURCE_DIR}/Apps/Editor/Include)
		target_compile_definitions(ThreeJsRuntimeTests PRIVATE
			GE_THREEJS_HAS_EDITOR_SDK=1)
		target_link_libraries(ThreeJsRuntimeTests PRIVATE EditorSDK)
	endif()
endif()
if(TARGET ProcThreeTreeCore)
	ge_add_engine_package_module(GePkgModule_ProcThreeTreeEditor
		PACKAGE procthreetree
		MODULE_NAME Procthreetree.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/procthreetree/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/procthreetree/Core
			${CMAKE_SOURCE_DIR}/Packages/procthreetree/Native)
	target_link_libraries(GePkgModule_ProcThreeTreeEditor PRIVATE ProcThreeTreeCore)
endif()
if(TARGET FireSimulationCore AND NOT TARGET GePkgModule_FireSimulationEditor)
	ge_add_engine_package_module(GePkgModule_FireSimulationEditor
		PACKAGE fire-simulation
		MODULE_NAME FireSimulation.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/fire-simulation/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/fire-simulation/Native)
	target_link_libraries(GePkgModule_FireSimulationEditor PRIVATE FireSimulationCore)
endif()
if(TARGET FluidPhysicsCore AND NOT TARGET GePkgModule_FluidPhysicsEditor)
	ge_add_engine_package_module(GePkgModule_FluidPhysicsEditor
		PACKAGE fluid-physics
		MODULE_NAME FluidPhysics.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/fluid-physics/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/fluid-physics/Native)
	target_link_libraries(GePkgModule_FluidPhysicsEditor PRIVATE FluidPhysicsCore)
endif()
if(NOT TARGET GePkgModule_ActiveRagdollEditor)
	ge_add_engine_package_module(GePkgModule_ActiveRagdollEditor
		PACKAGE active-ragdoll
		MODULE_NAME ActiveRagdoll.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/active-ragdoll/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/active-ragdoll/Native)
	target_sources(GePkgModule_ActiveRagdollEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Packages/active-ragdoll/Native/ProceduralGait.cpp
		${CMAKE_SOURCE_DIR}/Packages/active-ragdoll/Native/BalanceRecovery.cpp
		${CMAKE_SOURCE_DIR}/Packages/active-ragdoll/Native/FallBracing.cpp)
endif()
if(NOT TARGET GePkgModule_AjianMotionEditor)
	ge_add_engine_package_module(GePkgModule_AjianMotionEditor
		PACKAGE ajian-motion
		MODULE_NAME AjianMotion.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/ajian-motion/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/ajian-motion/Native)
	target_sources(GePkgModule_AjianMotionEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Packages/ajian-motion/Native/AjianMotionBridge.cpp
		${CMAKE_SOURCE_DIR}/Packages/ajian-motion/Native/AjianGaitController.cpp
		${CMAKE_SOURCE_DIR}/Packages/ajian-motion/Native/AjianPoseReconstructor.cpp
		${CMAKE_SOURCE_DIR}/Packages/ajian-motion/Native/AjianExport.cpp)
endif()
if(NOT TARGET GePkgModule_NekoAnimatorEditor)
	ge_add_engine_package_module(GePkgModule_NekoAnimatorEditor
		PACKAGE neko-animator
		MODULE_NAME NekoAnimator.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/neko-animator/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/neko-animator/Native)
	target_sources(GePkgModule_NekoAnimatorEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Packages/neko-animator/Native/NekoAnimator.cpp
		${CMAKE_SOURCE_DIR}/Packages/neko-animator/Native/NekoLimbIK.cpp
		${CMAKE_SOURCE_DIR}/Packages/neko-animator/Native/NekoTimeline.cpp)
endif()
if(NOT TARGET GePkgModule_CrayonHumansEditor)
	ge_add_engine_package_module(GePkgModule_CrayonHumansEditor
		PACKAGE crayon-humans
		MODULE_NAME CrayonHumans.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/crayon-humans/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/crayon-humans/Native)
	target_sources(GePkgModule_CrayonHumansEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Packages/crayon-humans/Native/CrayonCharacterPreset.cpp)
endif()
if(NOT TARGET GePkgModule_KimodoMotionEditor)
	ge_add_engine_package_module(GePkgModule_KimodoMotionEditor
		PACKAGE kimodo-motion
		MODULE_NAME KimodoMotion.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/kimodo-motion/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/kimodo-motion/Native)
	target_sources(GePkgModule_KimodoMotionEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Packages/kimodo-motion/Native/KimodoSkeletonMap.cpp
		${CMAKE_SOURCE_DIR}/Packages/kimodo-motion/Native/KimodoConstraintSolver.cpp
		${CMAKE_SOURCE_DIR}/Packages/kimodo-motion/Native/KimodoBridge.cpp)
endif()
if(NOT TARGET GePkgModule_Audio2FaceEditor)
	ge_add_engine_package_module(GePkgModule_Audio2FaceEditor
		PACKAGE audio2face
		MODULE_NAME Audio2Face.Editor
		SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/audio2face/Editor
		KIND editor
		PREBUILT_SUBDIR Binaries/Editor
		EXTRA_INCLUDE_DIRS
			${CMAKE_SOURCE_DIR}/Packages/audio2face/Native)
	target_sources(GePkgModule_Audio2FaceEditor PRIVATE
		${CMAKE_SOURCE_DIR}/Packages/audio2face/Native/Audio2FaceBridge.cpp
		${CMAKE_SOURCE_DIR}/Packages/audio2face/Native/Audio2FaceWavLoader.cpp
		${CMAKE_SOURCE_DIR}/Packages/audio2face/Native/Audio2FaceFormantSolver.cpp)
endif()
if(NOT GE_MOBILE AND (APPLE OR WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    target_sources(EditorSDK PRIVATE
        Source/MediaWorkspaces/MediaWorkspacePanel.cpp
        Source/MediaWorkspaces/MediaWorkspacePlugin.cpp)
    set(_ge_workspace_modules Editroom Compositor)
    foreach(_ge_workspace IN LISTS _ge_workspace_modules)
        string(TOLOWER "${_ge_workspace}" _ge_workspace_package)
        ge_add_engine_package_module(GePkgModule_${_ge_workspace}Editor
            PACKAGE "${_ge_workspace_package}"
            MODULE_NAME "${_ge_workspace}.Editor"
            SOURCE_ROOT "${CMAKE_SOURCE_DIR}/Packages/${_ge_workspace_package}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor)
    endforeach()
endif()
ge_add_engine_package_module(GePkgModule_LocalizationEditor
	PACKAGE localization
	MODULE_NAME Localization.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/localization/Editor
	KIND editor
	PREBUILT_SUBDIR Binaries/Editor)
add_subdirectory(${CMAKE_SOURCE_DIR}/Packages/localization
                 ${CMAKE_BINARY_DIR}/Packages/localization)
# A localization asset edit re-stages the packages beside the editor.
file(GLOB_RECURSE _ge_localization_assets CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/Packages/localization/Assets/*")
ge_add_engine_package_module(GePkgModule_GitVcsEditor
	PACKAGE git-vcs
	MODULE_NAME GitVcs.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/git-vcs/Editor
	KIND editor)
ge_add_engine_package_module(GePkgModule_SvnVcsEditor
	PACKAGE svn-vcs
	MODULE_NAME SvnVcs.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/svn-vcs/Editor
	KIND editor)
ge_add_engine_package_module(GePkgModule_DiversionVcsEditor
	PACKAGE diversion-vcs
	MODULE_NAME DiversionVcs.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/diversion-vcs/Editor
	KIND editor)
ge_add_engine_package_module(GePkgModule_LoreVcsEditor
	PACKAGE lore-vcs
	MODULE_NAME LoreVcs.Editor
	SOURCE_ROOT ${CMAKE_SOURCE_DIR}/Packages/lore-vcs/Editor
	KIND editor)

# Create the Editor executable.
#
# - On macOS, build as a bundle so CMake generates an Info.plist and embeds
#   the AppIcon.icns into the .app bundle.
# - On Windows and other platforms, build as a console executable; the
#   Windows .rc file in EDITOR_RESOURCES still provides the executable icon.
if(APPLE)
	add_executable(Editor MACOSX_BUNDLE ${EDITOR_SOURCES} ${EDITOR_HEADERS} ${EDITOR_RESOURCES})
	# Re-run the bundle signer when the sealed icon changes.
	set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS "${EDITOR_MACOS_ICON}")
else()
	add_executable(Editor ${EDITOR_SOURCES} ${EDITOR_HEADERS} ${EDITOR_RESOURCES})
endif()
# EditorVersion.cpp reads the build commit.
add_dependencies(Editor BuildCommit)
target_include_directories(Editor PRIVATE "${GE_BUILD_COMMIT_INCLUDE_DIR}")
ge_add_production_allocation_hook(Editor)
ge_enable_release_mimalloc(Editor)

# Keep the Linux native executable behind a launcher so packaged builds use
# the stable descriptor-pool path unless a user explicitly opts into Vulkan
# descriptor buffers.
if(UNIX AND NOT APPLE)
	set_target_properties(Editor PROPERTIES OUTPUT_NAME "Editor.bin")
	configure_file(
		"${CMAKE_CURRENT_SOURCE_DIR}/launch-linux-editor.sh"
		"${CMAKE_CURRENT_BINARY_DIR}/Editor"
		COPYONLY)
	add_custom_command(TARGET Editor POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different
			"${CMAKE_CURRENT_BINARY_DIR}/Editor"
			"$<TARGET_FILE_DIR:Editor>/Editor"
		COMMAND chmod +x "$<TARGET_FILE_DIR:Editor>/Editor"
		COMMENT "Staging Linux Editor launcher"
		VERBATIM)
endif()

# GE_BUILD_CONFIG: this build's own configuration name ("Debug", "DebugFast", "Release", ...)
# as a string literal for the footer build tag, from the generator's per-config $<CONFIG>.
# That is the only source of the name: _DEBUG/NDEBUG classify CRT/assert mode, they cannot
# name a config (Release, RelWithDebInfo and MinSizeRel all define NDEBUG; DebugFast defines
# neither macro). Scoped to the Editor target, the sole consumer.
target_compile_definitions(Editor PRIVATE GE_BUILD_CONFIG="$<CONFIG>")
set_property(SOURCE Source/Editor/BuildExporters/MobileBuildExporter.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS GE_MOBILE_ENGINE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
find_path(RENDERDOC_APP_API_INCLUDE_DIR NAMES renderdoc_app.h REQUIRED)

# NVIDIA Nsight Graphics SDK — header-only, and distributed only inside the
# Nsight installer, so there is no vcpkg port and no pinnable URL to fetch. It is
# therefore discovered on the machine or skipped: found enables nsight_capture,
# absent leaves the handler reporting unavailable and changes nothing else.
# Set NSIGHT_GRAPHICS_SDK to a version directory or its include/ to override.
set(NGFX_SDK_HINTS "")
if(DEFINED ENV{NSIGHT_GRAPHICS_SDK})
	list(APPEND NGFX_SDK_HINTS "$ENV{NSIGHT_GRAPHICS_SDK}")
endif()
# find_path does not expand globs in PATHS, so enumerate the installed versions
# and offer them newest-first. NATURAL sorting keeps 2026.10 above 2026.3.
file(GLOB NGFX_SDK_CANDIDATES
	"C:/Program Files/NVIDIA Corporation/Nsight Graphics */SDKs/NsightGraphicsSDK/*/include")
list(SORT NGFX_SDK_CANDIDATES COMPARE NATURAL)
list(REVERSE NGFX_SDK_CANDIDATES)
list(APPEND NGFX_SDK_HINTS ${NGFX_SDK_CANDIDATES})

find_path(NGFX_SDK_INCLUDE_DIR
	NAMES NGFX_GraphicsCapture_Vulkan.h
	HINTS ${NGFX_SDK_HINTS}
	PATH_SUFFIXES "" "include"
	NO_DEFAULT_PATH)

if(NGFX_SDK_INCLUDE_DIR)
	target_compile_definitions(Editor PRIVATE GE_HAVE_NGFX_SDK=1)
	target_include_directories(Editor PRIVATE ${NGFX_SDK_INCLUDE_DIR})
	message(STATUS "Nsight Graphics SDK: ${NGFX_SDK_INCLUDE_DIR} (in-app capture enabled)")
else()
	message(STATUS "Nsight Graphics SDK: not found (nsight_capture will report unavailable)")
endif()

target_include_directories(Editor PRIVATE
	${CMAKE_SOURCE_DIR}/Engine/Include
	${CMAKE_SOURCE_DIR}/Engine/Modules/Audio/Include
	${RENDERDOC_APP_API_INCLUDE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/Source
	${CMAKE_CURRENT_SOURCE_DIR}/Include
	${CMAKE_CURRENT_SOURCE_DIR}/Modules
)

# Engine.dll bundles engine modules as OBJECT files spliced in at SHARED-link time,
# so Editor.exe must not link those modules directly. Doing so can duplicate
# singletons and, on macOS, can pull static GLFW into both Editor and libEngine.dylib.
target_link_libraries(Editor PRIVATE Engine EditorSDK)
if(TARGET ThreeJsStandaloneHostLib)
	target_link_libraries(Editor PRIVATE ThreeJsStandaloneHostLib)
	target_compile_definitions(Editor PRIVATE GE_HAS_THREEJS_STANDALONE_HOST=1)
endif()
# Header-only: the screenshot dither reads the shared interleaved gradient noise.
target_link_libraries(Editor PRIVATE Noise)

# The SQLite asset-cache implementation lives in a separate static library so
# Engine.dll (and the standalone Player) link no SQL engine. The editor opts
# back into the cache by linking it and injecting the factory at startup via
# AssetRegistry::SetAssetDbCacheFactory.
target_link_libraries(Editor PRIVATE AssetDatabaseSqlite)

if(MSVC)
	target_compile_options(Editor PRIVATE /bigobj /wd4100)
endif()

# CoreGraphics for native shift-key detection at startup (before GLFW poll)
# and AppKit for single-window capture of hosted native views (Editroom/Compositor).
if(APPLE)
    target_sources(Editor PRIVATE Source/DebugServer/Capture/WindowPrintCapture_mac.mm)
    target_link_libraries(Editor PRIVATE "-framework CoreGraphics" "-framework AppKit")
endif()

# Winsock2 for EditorDebugServer (MCP debug server)
if(WIN32)
    target_link_libraries(Editor PRIVATE ws2_32 $<$<CONFIG:Debug>:dbghelp>)
endif()

# Ensure the Editor build always produces up-to-date SPIR-V before staging/copying.
# Without an explicit dependency, building only the `Editor` target may skip the
# `CompileShaders` target (it is in ALL, but not a dependency of Editor).
if(TARGET CompileShaders)
	add_dependencies(Editor CompileShaders)
endif()
if(TARGET CompileShaderPkgs)
	add_dependencies(Editor CompileShaderPkgs)
endif()

if(TARGET GameEngine.Native)
    target_link_libraries(Editor PRIVATE GameEngine.Native)
endif()

set_target_properties(Editor PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Apps/Editor"
)

# macOS: configure app bundle properties. EditorInfo.plist.in is CMake's default bundle
# template plus the usage descriptions the editor's speech input needs
# (Platform/SpeechInput.h): macOS refuses microphone and speech recognition access to an app
# whose Info.plist does not say why it asks.
option(GE_STEAM_DISTRIBUTION "Build Editor for SteamPipe distribution (disables built-in self-updaters)" OFF)

if(APPLE)
	option(GE_ENABLE_EDITOR_UPDATES "Enable Sparkle updates in the macOS Editor bundle" OFF)
	if(GE_STEAM_DISTRIBUTION AND GE_ENABLE_EDITOR_UPDATES)
		message(FATAL_ERROR "GE_STEAM_DISTRIBUTION=ON cannot be combined with GE_ENABLE_EDITOR_UPDATES=ON; Steam handles updates.")
	endif()
	set(GE_EDITOR_UPDATE_PLIST "")
	if(GE_ENABLE_EDITOR_UPDATES)
		include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EditorUpdatesMac.cmake")
	endif()
	set_target_properties(Editor PROPERTIES
	    MACOSX_BUNDLE TRUE
	    MACOSX_BUNDLE_BUNDLE_NAME "Lucia Engine"
	    MACOSX_BUNDLE_ICON_FILE AppIcon.icns
	    MACOSX_BUNDLE_GUI_IDENTIFIER "com.luciaengine.editor"
	    MACOSX_BUNDLE_BUNDLE_VERSION "${GE_ENGINE_VERSION_NUMERIC}"
	    MACOSX_BUNDLE_SHORT_VERSION_STRING "${GE_ENGINE_VERSION_NUMERIC}"
	    MACOSX_BUNDLE_INFO_STRING "Lucia Engine ${GE_ENGINE_VERSION}"
	    MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2026 Lucia Engine contributors (MIT License)"
	    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/EditorInfo.plist.in"
	)

	# Standard macOS bundle runtime search path: load bundled dylibs from Contents/Frameworks.
	# We stage runtime dependencies into Contents/Frameworks via ge_stage_runtime_dependencies.
	# BUILD_WITH_INSTALL_RPATH keeps dev builds (from Finder) consistent with the staged layout.
	set_target_properties(Editor PROPERTIES
		BUILD_WITH_INSTALL_RPATH TRUE
		INSTALL_RPATH "@executable_path/../Frameworks"
		INSTALL_RPATH_USE_LINK_PATH FALSE
	)

	# Keep Xcode build setting and Info.plist CFBundleIdentifier consistent to avoid warnings.
	# (CMake sets the Info.plist key via MACOSX_BUNDLE_GUI_IDENTIFIER, but Xcode also expects
	# PRODUCT_BUNDLE_IDENTIFIER to be set.)
	set_target_properties(Editor PROPERTIES
	    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.luciaengine.editor"
	)

	# macOS signing ordering:
	# Xcode's built-in CodeSign phase can run at a point where subsequent post-build
	# staging steps (runtime deps, managed resources, install_name_tool fixups, etc.)
	# still modify the bundle. Finder/Dock launches are strict about signature validity.
	#
	# We disable Xcode's automatic signing for the Editor target and rely on the
	# explicit final POST_BUILD re-sign step (CodesignMacAppBundle.cmake) so signing
	# is always the very last mutation of the .app bundle.
	set_target_properties(Editor PROPERTIES
		XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
		XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
	)
endif()

# macOS packaging best practice:
# Use CMake's BundleUtilities at *install* time to produce a portable, relocatable
# Editor.app with fixed-up dylib dependencies and verified prerequisites.
# (BundleUtilities recommends using install(CODE)/install(SCRIPT), not configure time.)
if(APPLE)
	option(GE_INSTALL_EDITOR_BUNDLE "Install and fix up Editor.app using BundleUtilities at install time" ON)
	if(GE_INSTALL_EDITOR_BUNDLE)
		set(_ge_editor_install_fixup_in "${CMAKE_SOURCE_DIR}/cmake/InstallFixupEditorBundle.cmake.in")
		set(_ge_editor_install_fixup "${CMAKE_BINARY_DIR}/cmake/InstallFixupEditorBundle.cmake")
		configure_file("${_ge_editor_install_fixup_in}" "${_ge_editor_install_fixup}" @ONLY)

		# Install the built .app bundle to the install prefix (default: <prefix>/Editor.app).
		install(TARGETS Editor BUNDLE DESTINATION ".")

		# Fix up and verify the installed bundle in-place.
		install(SCRIPT "${_ge_editor_install_fixup}")

		# Convenience: a build target that runs the install+fixup step into the build tree.
		# This keeps the best-practice BundleUtilities flow (install-time), while allowing
		# a one-command "build+bundle" workflow:
		#   cmake --build <build> --target EditorBundle --config Debug
		#
		# Output:
		#   <build>/dist/<Config>/Editor.app
		option(GE_ADD_EDITOR_BUNDLE_TARGET "Add EditorBundle target (runs cmake --install to build/dist/<Config>)" ON)
		if(GE_ADD_EDITOR_BUNDLE_TARGET)
			add_custom_target(EditorBundle
				COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_BINARY_DIR}"
						--config $<CONFIG>
						--prefix "${CMAKE_BINARY_DIR}/dist/$<CONFIG>"
				DEPENDS Editor
				COMMENT "Installing + fixing up Editor.app into ${CMAKE_BINARY_DIR}/dist/$<CONFIG>"
				VERBATIM
			)
			set_target_properties(EditorBundle PROPERTIES FOLDER "Apps/Editor")
		endif()
	endif()
endif()

# Unity builds are enabled by the `*-fast` presets globally. The Editor target
# currently has many file-local helpers (especially in inspectors) that are not
# unity-safe and can collide when compiled into the same translation unit.
# Disable unity builds for the Editor target to keep `vs2022-*-local-fast` usable.
set_target_properties(Editor PROPERTIES UNITY_BUILD OFF)

# Output layout: bin/<Config>/Apps/Editor
ge_set_output_app(Editor "Editor")

# The Linux web view module loads from the folder libEngine.so is staged in (WebView_Linux.cpp).
if (TARGET PlatformWebViewGtk)
    ge_set_output_app(PlatformWebViewGtk "Editor")
    add_dependencies(Editor PlatformWebViewGtk)
endif()

# Stage runtime DLL dependencies (e.g. GameEngine.Native.dll, vcpkg DLLs) next to Editor.exe
ge_stage_runtime_dependencies(Editor USE_SYSTEM_FONTCONFIG)
ge_register_application_directory(Editor)
if(NOT GE_MOBILE)
    if(TARGET GePkgModule_ThreeJsEditor)
        include("${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/cmake/ThreeJsDemo.cmake")
    endif()
    set(_ge_three_export_source "${CMAKE_SOURCE_DIR}/Tools/Web/StandaloneThree")
    set(_ge_three_export_modules "${CMAKE_SOURCE_DIR}/Apps/WebLibrary/ts/node_modules")
    set(_ge_three_export_dest "$<TARGET_FILE_DIR:Editor>/Tools/StandaloneThree")
    if(APPLE)
        set(_ge_three_export_dest "$<TARGET_FILE_DIR:Editor>/../Resources/Tools/StandaloneThree")
    endif()
    set(_ge_three_export_files
        export.mjs browser.mjs project.mjs session.mjs scene-values.mjs
        game-logic-runtime.mjs
        simulation-project.mjs bake-navigation.mjs local-physics.mjs local-navigation.mjs
        JOLT-LICENSE.txt RECAST-LICENSE.txt)
    list(TRANSFORM _ge_three_export_files PREPEND "${_ge_three_export_source}/")
    file(GLOB _ge_three_dependency_manifests CONFIGURE_DEPENDS
        "${_ge_three_export_modules}/three/package.json"
        "${_ge_three_export_modules}/esbuild/package.json"
        "${_ge_three_export_modules}/@esbuild/*/package.json"
        "${_ge_three_export_modules}/jolt-physics/package.json"
        "${_ge_three_export_modules}/@recast-navigation/*/package.json")
    set(_ge_three_export_commands)
    if(EXISTS "${_ge_three_export_modules}/three/package.json" AND
       EXISTS "${_ge_three_export_modules}/esbuild/package.json" AND
       IS_DIRECTORY "${_ge_three_export_modules}/@esbuild")
        foreach(_ge_three_dependency IN ITEMS three esbuild @esbuild)
            list(APPEND _ge_three_export_commands
                COMMAND "${CMAKE_COMMAND}" -E copy_directory
                    "${_ge_three_export_modules}/${_ge_three_dependency}"
                    "${_ge_three_export_dest}/node_modules/${_ge_three_dependency}")
        endforeach()
    endif()
    set(_ge_three_jolt_src "${_ge_three_export_modules}/jolt-physics")
    set(_ge_three_jolt_dst "${_ge_three_export_dest}/node_modules/jolt-physics")
    if(EXISTS "${_ge_three_jolt_src}/dist/jolt-physics.wasm-compat.js")
        list(APPEND _ge_three_export_commands
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ge_three_jolt_dst}/dist"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_ge_three_jolt_src}/package.json" "${_ge_three_jolt_dst}/package.json"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_ge_three_jolt_src}/dist/jolt-physics.wasm-compat.js" "${_ge_three_jolt_dst}/dist/")
        list(APPEND _ge_three_dependency_manifests "${_ge_three_jolt_src}/dist/jolt-physics.wasm-compat.js")
    endif()
    foreach(_ge_three_recast_package IN ITEMS core generators wasm)
        set(_ge_three_recast_src "${_ge_three_export_modules}/@recast-navigation/${_ge_three_recast_package}")
        if(EXISTS "${_ge_three_recast_src}/package.json")
            list(APPEND _ge_three_export_commands
                COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_ge_three_recast_src}"
                    "${_ge_three_export_dest}/node_modules/@recast-navigation/${_ge_three_recast_package}")
        endif()
    endforeach()
    file(GLOB_RECURSE _ge_moss_tool_files CONFIGURE_DEPENDS "${_ge_three_export_source}/moss/*" "${_ge_three_export_source}/geolo/*")
    set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS ${_ge_three_dependency_manifests} ${_ge_moss_tool_files})
    set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS
        "$<TARGET_FILE:SceneSubsetCook>" ${_ge_three_export_files})
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:SceneSubsetCook>"
            "$<TARGET_FILE_DIR:Editor>/$<TARGET_FILE_NAME:SceneSubsetCook>"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ge_three_export_dest}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_ge_three_export_files} "${_ge_three_export_dest}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_ge_three_export_source}/moss" "${_ge_three_export_dest}/moss"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_ge_three_export_source}/geolo" "${_ge_three_export_dest}/geolo"
        ${_ge_three_export_commands}
        COMMENT "Staging the Standalone Three.js exporter"
        VERBATIM)
endif()

# First-party packages (Packages/procthreetree, ...) staged next to Editor.exe;
# the package resolver's implicit engine-package scan mounts them per project.
ge_stage_packages(Editor KINDS runtime editor)

if(NOT GE_MOBILE AND (APPLE OR WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(_ge_collaboration_source "${CMAKE_SOURCE_DIR}/Tools/SceneCollaboration")
    set(_ge_collaboration_dest "$<TARGET_FILE_DIR:Editor>/Tools/SceneCollaboration")
    if(APPLE)
        set(_ge_collaboration_dest "$<TARGET_FILE_DIR:Editor>/../Resources/Tools/SceneCollaboration")
    endif()
    set(_ge_collaboration_files call-media.mjs directions.mjs invite.mjs live-pen.mjs relay.mjs room.css room.html room.js)
    list(TRANSFORM _ge_collaboration_files PREPEND "${_ge_collaboration_source}/")
    set(_ge_collaboration_logo "${CMAKE_SOURCE_DIR}/Tools/Web/lucia-editor-logo.webp")
    set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS "${_ge_collaboration_files}" "${_ge_collaboration_logo}")
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ge_collaboration_dest}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_ge_collaboration_files} "${_ge_collaboration_dest}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ge_collaboration_dest}/../Web"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_ge_collaboration_logo}" "${_ge_collaboration_dest}/../Web/"
        COMMENT "Staging the local collaboration relay"
        VERBATIM)
endif()

if(APPLE AND NOT GE_MOBILE AND NOT CMAKE_CROSSCOMPILING AND VCPKG_TARGET_TRIPLET MATCHES "^arm64-osx($|-)")
	include(cmake/StageEditorMetal.cmake)
endif()

set(_ge_macos_media_workspaces OFF)
if(APPLE AND NOT GE_MOBILE AND VCPKG_TARGET_TRIPLET MATCHES "^arm64-osx($|-)" AND
   (NOT VCPKG_MANIFEST_NO_DEFAULT_FEATURES OR "editor-workspaces" IN_LIST VCPKG_MANIFEST_FEATURES))
    set(_ge_macos_media_workspaces ON)
endif()

if(APPLE AND NOT GE_MOBILE)
    foreach(_ge_workspace IN ITEMS Editroom Compositor)
        string(TOLOWER "${_ge_workspace}" _ge_workspace_package)
        set(_ge_workspace_host "$<TARGET_BUNDLE_DIR:Editor>/Contents/Resources/Packages/${_ge_workspace_package}/Host")
        if(_ge_macos_media_workspaces)
            set(_ge_workspace_app
                "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/lucia-${_ge_workspace_package}-workspace/${_ge_workspace}.app")
            if(NOT EXISTS "${_ge_workspace_app}/Contents/MacOS/${_ge_workspace}")
                message(FATAL_ERROR "The editor-workspaces feature requires the ${_ge_workspace} host bundle.")
            endif()
            set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS
                "${_ge_workspace_app}/Contents/MacOS/${_ge_workspace}")
            add_custom_command(TARGET Editor POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_ge_workspace_host}/${_ge_workspace}.app"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ge_workspace_host}"
                COMMAND /usr/bin/ditto "${_ge_workspace_app}" "${_ge_workspace_host}/${_ge_workspace}.app"
                COMMENT "Staging ${_ge_workspace} workspace")
        else()
            add_custom_command(TARGET Editor POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_ge_workspace_host}"
                COMMENT "Removing disabled ${_ge_workspace} workspace host")
        endif()
    endforeach()
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E rm -rf
            "$<TARGET_BUNDLE_DIR:Editor>/Contents/Resources/Packages/rapidraw"
            "$<TARGET_FILE_DIR:Editor>/Packages/rapidraw"
            "${CMAKE_BINARY_DIR}/PackagesPrebuilt/$<CONFIG>/rapidraw"
        VERBATIM)
    if(BUILD_TESTING AND _ge_macos_media_workspaces)
        add_test(NAME EditorMacCreativeWorkspaceBundle
            COMMAND "${CMAKE_COMMAND}" "-DEDITOR_EXECUTABLE_DIR=$<TARGET_FILE_DIR:Editor>"
                -P "${CMAKE_SOURCE_DIR}/cmake/Tests/EditorMacCreativeWorkspaceBundleTest.cmake")
    endif()
endif()
set(GE_MEDIA_WORKSPACE_HOST_ROOT "" CACHE PATH "Directory containing the portable media workspace hosts")
if(NOT GE_MOBILE AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    if(GE_MEDIA_WORKSPACE_HOST_ROOT AND
       NOT IS_DIRECTORY "${GE_MEDIA_WORKSPACE_HOST_ROOT}/Compositor" AND
       NOT IS_DIRECTORY "${GE_MEDIA_WORKSPACE_HOST_ROOT}/Editroom")
        message(FATAL_ERROR "GE_MEDIA_WORKSPACE_HOST_ROOT must contain a Compositor or Editroom host directory.")
    endif()
    set(_ge_media_stage)
    foreach(_ge_workspace IN ITEMS Editroom Compositor)
        string(TOLOWER "${_ge_workspace}" _ge_workspace_package)
        set(_ge_workspace_host "$<TARGET_FILE_DIR:Editor>/Packages/${_ge_workspace_package}/Host")
        list(APPEND _ge_media_stage COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_ge_workspace_host}")
        if(GE_MEDIA_WORKSPACE_HOST_ROOT AND IS_DIRECTORY "${GE_MEDIA_WORKSPACE_HOST_ROOT}/${_ge_workspace}")
            list(APPEND _ge_media_stage COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${GE_MEDIA_WORKSPACE_HOST_ROOT}/${_ge_workspace}" "${_ge_workspace_host}/${_ge_workspace}")
        endif()
    endforeach()
    add_custom_target(StageMediaWorkspaceHosts
        ${_ge_media_stage}
        COMMENT "Staging portable media workspace hosts"
        VERBATIM)
    set_target_properties(StageMediaWorkspaceHosts PROPERTIES FOLDER "Apps/Editor")
    add_dependencies(Editor StageMediaWorkspaceHosts)
endif()
# The host stages both package assets and the assistant prebuilt after linking.
# An order-only dependency builds the new module but leaves the old panel in the app.
file(GLOB_RECURSE _ge_assistant_assets CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/Packages/ai-assistant/Assets/*")
set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS
    "${_ge_localization_assets}" "${_ge_assistant_assets}" "$<TARGET_FILE:GePkgModule_AiAssistantEditor>")

# On Linux, the staging step above copies libGameEngine.Native.so into the exe
# directory, but the dynamic linker loads it from cmake-build/lib/ via RPATH.
# Those are two different files (different inodes), so when CoreCLR later calls
# dlopen() with the exe-directory path, Linux treats it as a second load and
# runs Jolt's static initializers a second time, tripping the SetEmbedded()
# assert in Reference.h. Replace the staged copy with a hard link so both paths
# resolve to the same canonical file and dlopen() returns the already-loaded
# handle without re-running any initializers. A hard link also remains valid
# when a container-built output directory is launched from the host.
if(UNIX AND NOT APPLE AND TARGET GameEngine.Native)
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND ln -f "$<TARGET_FILE:GameEngine.Native>"
                      "$<TARGET_FILE_DIR:Editor>/$<TARGET_FILE_NAME:GameEngine.Native>"
        COMMENT "Hard-linking libGameEngine.Native.so in Editor dir (prevents double dlopen)"
        VERBATIM
    )
endif()

# Directory trees staged next to the Editor are mirrors: copy_directory_if_different,
# then the orphan prune (cmake/PruneStagedMirrorOrphans.cmake). The copy never
# deletes, so without the prune a file deleted or renamed in its source keeps
# being served from the staged tree — and, on macOS, from the user copy seeded
# from it — until someone wipes the build output. The prune removes only files
# the same mirror staged before, so build products and runtime state written
# into the same tree, and the other mirrors' files, are never candidates. Two
# mirrors must not provide the same relative path: each would record it, and
# deleting it from one source would prune the other's copy. Records live under
# the build tree, not in the shipped output.
set(_GE_EDITOR_MIRROR_MANIFEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/stage-stamps/$<CONFIG>/mirror-manifests")
set(_GE_EDITOR_MIRROR_PRUNE_SCRIPT "${CMAKE_SOURCE_DIR}/cmake/PruneStagedMirrorOrphans.cmake")
macro(_ge_editor_mirror_commands out_list src dst)
	list(APPEND ${out_list}
		COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${src}" "${dst}"
		COMMAND ${CMAKE_COMMAND} "-DSRC=${src}" "-DDST=${dst}"
		        "-DMANIFEST_DIR=${_GE_EDITOR_MIRROR_MANIFEST_DIR}"
		        -P "${_GE_EDITOR_MIRROR_PRUNE_SCRIPT}")
endmacro()

# Stage managed assemblies next to Editor.exe (CoreBridge/HotReload/etc).
# These are built in their default `Managed/*/bin/<Config>/net11.0/` locations and
# then copied into the Editor's isolated output folder.
if(ENABLE_SCRIPTING)
	if(APPLE)
		# The central managed build setup calls this after defining its output
		# stamps. Staging is therefore a normal output command instead of an Xcode
		# POST_BUILD script, and managed-only edits no longer force an Editor relink.
		function(ge_add_editor_managed_staging)
			set(_editor_bundle
				"${CMAKE_BINARY_DIR}/bin/$<CONFIG>/Apps/Editor/Editor.app")
			set(_stage_stamp
				"${_editor_bundle}/Contents/Resources/Managed/.stage-managed.stamp")
			add_custom_command(OUTPUT "${_stage_stamp}"
				COMMAND ${CMAKE_COMMAND}
					"-DGE_SOURCE_DIR=${CMAKE_SOURCE_DIR}"
					"-DGE_MANAGED_DEST=${_editor_bundle}/Contents/Resources/Managed"
					"-DGE_CONFIG=$<CONFIG>"
					-P "${CMAKE_SOURCE_DIR}/cmake/StageEditorManagedAssemblies.cmake"
				COMMAND ${CMAKE_COMMAND} -E touch "${_stage_stamp}"
				DEPENDS ${ARGN}
					"${CMAKE_SOURCE_DIR}/cmake/StageEditorManagedAssemblies.cmake"
					"${CMAKE_SOURCE_DIR}/cmake/ScriptSurfaceAssemblies.cmake"
				COMMENT "Staging managed assemblies into Editor.app Resources"
				VERBATIM)
			add_custom_target(StageEditorManaged DEPENDS "${_stage_stamp}")
			set_target_properties(StageEditorManaged PROPERTIES FOLDER "Apps/Editor")

			# Resource staging targets can execute in parallel. Gate Editor on one
			# final signature stamp so a managed-, asset-, or shader-only update
			# leaves an existing app launchable. A clean build has no executable
			# yet and is signed by Editor's normal final POST_BUILD command.
			set(_sign_stamp
				"${_editor_bundle}/Contents/Resources/.stage-resources-signed.stamp")
			add_custom_command(OUTPUT "${_sign_stamp}"
				COMMAND ${CMAKE_COMMAND} -E touch "${_sign_stamp}"
				COMMAND ${CMAKE_COMMAND}
					"-DGE_APP_BUNDLE=${_editor_bundle}"
					"-DGE_APP_EXECUTABLE=${_editor_bundle}/Contents/MacOS/Editor"
					"-DGE_CODESIGN_ENTITLEMENTS=${CMAKE_CURRENT_SOURCE_DIR}/cmake/EditorCoreClr.entitlements"
					-P "${CMAKE_SOURCE_DIR}/cmake/CodesignMacAppBundle.cmake"
				DEPENDS "${_stage_stamp}" ${_ge_metal_files}
					"${_editor_bundle}/Contents/Resources/Assets/.stage-assets.stamp"
					"${_editor_bundle}/Contents/Resources/Assets/Shaders/.stage-shaders.stamp"
					"${CMAKE_CURRENT_SOURCE_DIR}/cmake/EditorCoreClr.entitlements"
					"${CMAKE_SOURCE_DIR}/cmake/CodesignMacAppBundle.cmake"
				COMMENT "Signing Editor.app after stamped resource staging"
				VERBATIM)
			add_custom_target(StageEditorBundleResources DEPENDS "${_sign_stamp}")
			add_dependencies(StageEditorBundleResources
				StageEditorManaged StageEditorAssets StageEditorShaders)
			if(TARGET StageEditorMetal)
				add_dependencies(StageEditorBundleResources StageEditorMetal)
			endif()
			set_target_properties(StageEditorBundleResources PROPERTIES FOLDER "Apps/Editor")
			add_dependencies(Editor StageEditorBundleResources)
		endfunction()
	else()
		# Non-mac platforms: also stage CompileServerHost next to Editor.exe so the
		# native client can discover it relative to the working directory.
		set(_ge_compile_server_host_mirror "")
		_ge_editor_mirror_commands(_ge_compile_server_host_mirror
			"${CMAKE_SOURCE_DIR}/Managed/CompileServerHost/bin/$<CONFIG>/net11.0"
			"$<TARGET_FILE_DIR:Editor>/Managed/CompileServerHost/bin/$<CONFIG>/net11.0")
		add_custom_command(TARGET Editor POST_BUILD
			# CoreBridge (runtimeconfig/deps are used for CoreCLR initialization)
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/CoreBridge/bin/$<CONFIG>/net11.0"
			        "$<TARGET_FILE_DIR:Editor>"
			# HotReload (may include additional dependencies like Roslyn)
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/HotReload/bin/$<CONFIG>/net11.0"
			        "$<TARGET_FILE_DIR:Editor>"
			# ABI surfaces and editor managed integration
			# Use copy_if_different for Scripting.ABI so the staged DLL timestamp
			# only changes when its content changes — the ScriptManager compares
			# Scripts.dll mtime against this file to detect stale assemblies.
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Scripting.ABI/bin/$<CONFIG>/GameEngine.Scripting.ABI.dll"
			        "$<TARGET_FILE_DIR:Editor>/GameEngine.Scripting.ABI.dll"
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Scripting.ABI/bin/$<CONFIG>/GameEngine.Scripting.ABI.deps.json"
			        "$<TARGET_FILE_DIR:Editor>/GameEngine.Scripting.ABI.deps.json"
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Scripting.Bindings/bin/$<CONFIG>"
			        "$<TARGET_FILE_DIR:Editor>"
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Platform.ABI/bin/$<CONFIG>"
			        "$<TARGET_FILE_DIR:Editor>"
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Editor.Scripting.ABI/bin/$<CONFIG>"
			        "$<TARGET_FILE_DIR:Editor>"
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/ECS.ABI/bin/$<CONFIG>"
			        "$<TARGET_FILE_DIR:Editor>"
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Editor.Managed/bin/$<CONFIG>"
			        "$<TARGET_FILE_DIR:Editor>"
			# Scripting.Runtime (GameSystemRunner + exports, ships in editor AND builds)
			COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/Scripting.Runtime/bin/$<CONFIG>"
			        "$<TARGET_FILE_DIR:Editor>"
			# EntitySystemGenerator (source generator for IEntitySystem, loaded by CompileServerHost)
			COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Editor>/SourceGenerators"
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
			        "${CMAKE_SOURCE_DIR}/Managed/SourceGenerators/EntitySystemGenerator/bin/$<CONFIG>/netstandard2.0/EntitySystemGenerator.dll"
			        "$<TARGET_FILE_DIR:Editor>/SourceGenerators/EntitySystemGenerator.dll"
			# CompileServerHost (Roslyn server used for script compilation in the Editor).
			# Canonical output lives under the repo root at
			#   Managed/CompileServerHost/bin/<Config>/net11.0/GameEngine.CompileServerHost.dll
			# Mirrored under the Editor's output so native clients can discover the
			# host relative to the working directory. The running host writes
			# CompileServerHost.log into the staged tree; the prune never touches a
			# file it did not stage, so the log survives a rebuild while an assembly
			# dropped from the build is removed. A log left in the source tree by
			# running the host in place is dropped first so it is never mirrored.
			COMMAND ${CMAKE_COMMAND} -E rm -f
			        "${CMAKE_SOURCE_DIR}/Managed/CompileServerHost/bin/$<CONFIG>/net11.0/CompileServerHost.log"
			${_ge_compile_server_host_mirror}
			COMMENT "Staging managed assemblies (CoreBridge/HotReload/ABI) and CompileServerHost next to Editor.exe"
			VERBATIM
		)
	endif()

	# The managed assemblies are runtime deps — CoreCLR loads them at startup, so
	# they must exist on disk before the editor launches, and the staging above
	# only runs once every dotnet build has completed.
	set(_ge_editor_managed_deps
		HotReloadAssembly CoreBridgeAssembly ScriptingAbiAssembly ScriptingBindingsAssembly
		EcsAbiAssembly PlatformAbiAssembly TileMapAbiAssembly ScriptingRuntimeAssembly
		EntitySystemGeneratorAssembly EditorManagedAssembly CompileServerHost)
	add_dependencies(Editor ${_ge_editor_managed_deps})

	# Bundle staging consumes the same stamps as file dependencies. On macOS
	# this avoids forcing a native Editor relink for a managed-only edit.
	set(_ge_editor_managed_stamps "")
	foreach(_dep IN LISTS _ge_editor_managed_deps)
		list(APPEND _ge_editor_managed_stamps "${_GE_MANAGED_STAMP_DIR}/${_dep}.$<CONFIG>.stamp")
	endforeach()
	if(APPLE)
		ge_add_editor_managed_staging(${_ge_editor_managed_stamps})
		add_dependencies(StageEditorManaged ${_ge_editor_managed_deps})
	else()
		# Other platforms stage managed files in the Editor POST_BUILD step above.
		# LINK_DEPENDS forces a relink — and so a re-stage — on a managed-only
		# change. Ninja and Makefile generators only; the Visual Studio generator
		# ignores the property.
		set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS ${_ge_editor_managed_stamps})
	endif()
endif()

# The staging stamps live inside the staged Assets root on every platform, so
# wiping that root (or the whole bundle) is enough to have the next build
# repair the complete tree. A custom command's OUTPUT may not use a
# target-dependent generator expression, so the stamp directory spells out the
# path $<TARGET_FILE_DIR:Editor> resolves to (ge_set_output_app puts the
# executable under bin/<Config>/Apps/Editor).
if(APPLE)
	set(_GE_EDITOR_ASSETS_DEST "$<TARGET_FILE_DIR:Editor>/../Resources/Assets")
	set(_GE_EDITOR_NOTICES_DEST "$<TARGET_FILE_DIR:Editor>/../Resources/ThirdPartyNotices")
	set(_GE_EDITOR_TEMPLATES_DEST "$<TARGET_FILE_DIR:Editor>/../Resources/ProjectTemplates")
	set(_GE_EDITOR_STAGE_STAMP_DIR
		"${CMAKE_BINARY_DIR}/bin/$<CONFIG>/Apps/Editor/Editor.app/Contents/Resources/Assets")
else()
	set(_GE_EDITOR_ASSETS_DEST "$<TARGET_FILE_DIR:Editor>/Assets")
	set(_GE_EDITOR_NOTICES_DEST "$<TARGET_FILE_DIR:Editor>/ThirdPartyNotices")
	set(_GE_EDITOR_TEMPLATES_DEST "$<TARGET_FILE_DIR:Editor>/ProjectTemplates")
	set(_GE_EDITOR_STAGE_STAMP_DIR "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/Apps/Editor/Assets")
endif()

# StageEditorAssets: stage source assets into the build output.
# Can be run independently without recompiling Editor:
#   cmake --build --preset <preset> --target StageEditorAssets
# Editor depends on this target so it also runs automatically after each build.
#
# The stamp lives inside the staged Assets directory (see _GE_EDITOR_STAGE_STAMP_DIR),
# so wiping that directory repairs the complete asset tree on the next build.
# CONFIGURE_DEPENDS picks up added and deleted source assets;
# the glob is also written to a list file the recipe depends on, because the
# inputs alone cannot signal a delete — the stamp stays newer than every input
# that remains — and the deleted file would keep being served until something
# else re-fired the staging. The installed triplet's share tree is globbed too,
# so an added or removed port restages the third-party notices.
file(GLOB_RECURSE _GE_STAGE_INPUTS CONFIGURE_DEPENDS
	"${CMAKE_SOURCE_DIR}/Tools/Mobile/*"
	"${_GE_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*"
	"${CMAKE_SOURCE_DIR}/Managed/licenses/*"
	"${CMAKE_CURRENT_SOURCE_DIR}/Assets/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/UI/Assets/UI/*"
	"${CMAKE_CURRENT_SOURCE_DIR}/ProjectTemplates/*"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/SkeletonProfiles/*"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/DayCycles/*"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/Materials/*"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/RenderPipelines/*"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/Textures/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Adapters/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Includes/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Surfaces/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/VertexModifiers/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Particles/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Ocean/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Water/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Slang/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Graph/Nodes/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/GPUFogParticles/Shaders/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/TerrainGrass/Shaders/*"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/CBTTerrain/Shaders/CBT/*"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/UI/UIDemoPanel.xml"
	"${CMAKE_SOURCE_DIR}/Engine/Assets/UI/UIDemoPanel.css"
)
list(FILTER _GE_STAGE_INPUTS EXCLUDE REGEX "/(\\.DS_Store|\\._[^/]+)$")
set(_GE_STAGE_INPUTS_LIST "${CMAKE_CURRENT_BINARY_DIR}/stage-stamps/editor-assets.list")
file(CONFIGURE OUTPUT "${_GE_STAGE_INPUTS_LIST}" CONTENT "${_GE_STAGE_INPUTS}" @ONLY)
list(APPEND _GE_STAGE_INPUTS
	"${_GE_STAGE_INPUTS_LIST}"
	"${_GE_EDITOR_MIRROR_PRUNE_SCRIPT}"
	"${CMAKE_SOURCE_DIR}/cmake/StageThirdPartyNotices.cmake"
	"${CMAKE_SOURCE_DIR}/Tools/Web/licenses/toolchain-notices.md"
	"${CMAKE_SOURCE_DIR}/Tools/Web/licenses/rust-dependency-notices.md"
	"${CMAKE_SOURCE_DIR}/Managed/THIRD_PARTY_NOTICES.md"
	"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Licenses/TreeGenNative-MIT.txt"
	"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Licenses/BERT-Tiny-Apache-2.0.txt"
	"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Licenses/BERT-Tiny-NOTICE.md"
	"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Licenses/Studies-NOTICE.md"
	"${CMAKE_SOURCE_DIR}/Packages/procthreetree/Licenses/ThreeJS-MIT.txt"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/VolumetricFog/ThirdParty/diharaw-volumetric-fog/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/HeightFog/ThirdParty/SanielX-Height-Fog/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/GPUFogParticles/ThirdParty/MirzaBeig-GPU-Fog-Particles/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Ocean/NOTICE"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Graph/ThirdParty/visual-shader-upstream/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/KhronosPbrNeutral/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/KhronosPbrNeutral/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/MinimalAgX/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/MinimalAgX/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/OpenColorIO/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/OpenColorIO/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/SpeedballGi/LICENSE.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/SpeedballGi/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz/LICENSE"
	"${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/miniz/VENDORED.md"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/VolumetricClouds/ThirdParty/Tailfin-Clouds/LICENSE"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/VolumetricClouds/ThirdParty/Tailfin-Clouds/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/GTAO/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/GTAO/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/metal-cpp/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/metal-cpp/VENDORED.md"
	"${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/ufbx/LICENSE"
	"${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/ufbx/UFBX_VERSION.txt"
	"${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/fbtBlend/LICENSE"
	"${CMAKE_SOURCE_DIR}/Engine/Source/ThirdParty/fbtBlend/UPDATE-NOTES.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/RunevisionErosionFilter/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/TerrainECS/Include/TerrainECS/Erosion/ErosionFilter.h"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/TerrainECS/Source/Erosion/ErosionFilter.cpp"
	"${CMAKE_SOURCE_DIR}/Engine/Modules/CBTTerrain/Shaders/CBT/erosion_filter.glsl"
	"${CMAKE_SOURCE_DIR}/ThirdParty/PunikontaVhs/LICENSE.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/PunikontaVhs/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/BendScreenSpaceShadows/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/BendScreenSpaceShadows/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/ThirdParty/fdlibm/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/fdlibm/UPSTREAM.md"
	"${CMAKE_SOURCE_DIR}/Packages/film-simulation/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/film-stocks/Licenses/SPEKTRAFILM_LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/film-stocks/Licenses/CHANGELOG.txt"
	"${CMAKE_SOURCE_DIR}/Packages/grounds-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/grounds-js/Licenses/NOTICE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/alltag-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/anima-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/anima-js/Licenses/THIRD_PARTY.md"
	"${CMAKE_SOURCE_DIR}/Packages/firey-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/geolo-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/konstrukt-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/konstrukt-js/Licenses/SPLIT-RAIL-LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/optimize-three/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/watery-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/weeds-js/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/Packages/afntc/Licenses/LICENSE.txt"
	"${CMAKE_SOURCE_DIR}/ThirdParty/Slug/LICENSE-MIT"
	"${CMAKE_SOURCE_DIR}/ThirdParty/Slug/NOTICE"
	"${CMAKE_SOURCE_DIR}/ThirdParty/Slug/UPSTREAM.md"
)

# The mirrors, in staging order. Vertex modifiers ship with their owning
# packages (e.g. Packages/procthreetree), not from the engine shader tree.
set(_GE_EDITOR_MIRROR_COMMANDS "")
# Editor-owned assets: icons, fonts, themes, UI, default graphs and scenes.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_CURRENT_SOURCE_DIR}/Assets" "${_GE_EDITOR_ASSETS_DEST}")
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Tools/Mobile" "${_GE_EDITOR_ASSETS_DEST}/Tools/Mobile")
if(GLSLC_EXECUTABLE)
	list(APPEND _GE_STAGE_INPUTS "${GLSLC_EXECUTABLE}")
	list(APPEND _GE_EDITOR_MIRROR_COMMANDS
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
			"${GLSLC_EXECUTABLE}" "${_GE_EDITOR_ASSETS_DEST}/Tools/glslc${CMAKE_EXECUTABLE_SUFFIX}")
endif()
# The UI module's control styles and layouts. They join the editor's UI tree at the same
# relative paths; the export collector ships them from UI/ControlAssetPaths.h.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/UI/Assets/UI" "${_GE_EDITOR_ASSETS_DEST}/UI")
# Project templates (manifest + payload folders), a sibling of Assets so
# template content never enters the editor asset mount.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_CURRENT_SOURCE_DIR}/ProjectTemplates" "${_GE_EDITOR_TEMPLATES_DEST}")
# Runtime humanoid profiles are shared by Editor and Player.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Assets/SkeletonProfiles" "${_GE_EDITOR_ASSETS_DEST}/SkeletonProfiles")
# The shipped Day Cycle profiles (Default, Clear day): read-only in the editor source; a save
# goes into the project as a copy.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Assets/DayCycles" "${_GE_EDITOR_ASSETS_DEST}/DayCycles")
# Engine-level Materials (Material v2 surfaces, templates, etc.) so `.material`
# assets can reference surface shaders that live under Engine/Assets.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Assets/Materials" "${_GE_EDITOR_ASSETS_DEST}/Materials")
# Engine-level textures used by built-in materials and native modules.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Assets/Textures" "${_GE_EDITOR_ASSETS_DEST}/Textures")
# Default render pipelines the Editor loads when the project names none.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Assets/RenderPipelines" "${_GE_EDITOR_ASSETS_DEST}/RenderPipelines")
# Shader adapter templates (Adapters, Includes, Surfaces) for runtime material
# compilation via MaterialBuildService / ShaderComposer.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Adapters" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Adapters")
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Includes" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Includes")
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Surfaces" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Surfaces")
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/VertexModifiers" "${_GE_EDITOR_ASSETS_DEST}/Shaders/VertexModifiers")
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Particles" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Particles")
# GPU fog particle surface implementation (included by Shaders/Surfaces/gpu_fog_particles.glsl).
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/GPUFogParticles/Shaders/Surfaces" "${_GE_EDITOR_ASSETS_DEST}/Shaders/GPUFogParticles/Surfaces")
# Terrain grass sources, compiled at runtime via shaderc.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/TerrainGrass/Shaders/TerrainGrass" "${_GE_EDITOR_ASSETS_DEST}/Shaders/TerrainGrass")
# Ocean sources, compiled at runtime via shaderc through the material adapter
# pipeline; ocean_common.glsl is shared by the vertex modifier + surface.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Ocean" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Ocean")
# The shared water shading (Water/water_shading.glsl and its includes), composed at runtime with
# the ocean surface and the ocean sims that include Water/water_optics.glsl.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Water" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Water")
# Slang-lane spike sources, compiled at runtime via slangc when
# GE_SHADER_SLANG_LANE=1 (see ShaderCompileService's SlangCompileLane).
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Slang" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Slang")
# CBT terrain sources. The vertex modifier, the surface and the GPU bake kernel
# (terrain_height_bake.comp, TerrainRenderFeature::EnsureGpuBakePipeline) are
# composed at runtime via shaderc and #include their siblings — cbt_layout,
# cbt_domain, cbt_atlas, terrain_surface_rules — so the
# whole directory ships as one tree. The compiled compute kernel is a build
# product and is staged beside them by StageEditorShaders.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/CBTTerrain/Shaders/CBT" "${_GE_EDITOR_ASSETS_DEST}/Shaders/CBT")
# Shader-graph node helper libraries for editor palette reflection.
_ge_editor_mirror_commands(_GE_EDITOR_MIRROR_COMMANDS
	"${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders/Graph/Nodes" "${_GE_EDITOR_ASSETS_DEST}/Shaders/Graph/Nodes")

set(_GE_PRUNE_STAGED_METADATA_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/PruneStagedEditorMetadata.cmake")
file(WRITE "${_GE_PRUNE_STAGED_METADATA_SCRIPT}" [=[
if(NOT DEFINED GE_STAGE_ROOT OR GE_STAGE_ROOT STREQUAL "" OR NOT IS_DIRECTORY "${GE_STAGE_ROOT}")
	return()
endif()

set(_ge_stage_dirs "${GE_STAGE_ROOT}")
file(GLOB_RECURSE _ge_stage_children LIST_DIRECTORIES true "${GE_STAGE_ROOT}/*")
foreach(_ge_stage_child IN LISTS _ge_stage_children)
	if(IS_DIRECTORY "${_ge_stage_child}")
		list(APPEND _ge_stage_dirs "${_ge_stage_child}")
	endif()
endforeach()

foreach(_ge_stage_dir IN LISTS _ge_stage_dirs)
	file(REMOVE "${_ge_stage_dir}/.DS_Store")
	file(GLOB _ge_appledouble_files LIST_DIRECTORIES false "${_ge_stage_dir}/._*")
	foreach(_ge_appledouble_file IN LISTS _ge_appledouble_files)
		file(REMOVE "${_ge_appledouble_file}")
	endforeach()
endforeach()
]=])

set(_GE_EDITOR_ASSETS_STAMP "${_GE_EDITOR_STAGE_STAMP_DIR}/.stage-assets.stamp")
add_custom_command(OUTPUT "${_GE_EDITOR_ASSETS_STAMP}"
	${_GE_EDITOR_MIRROR_COMMANDS}
	# Shared UI demo assets that live under Engine/Assets/UI,
	# staged as editor assets. Named files, not a mirror: the directory holds
	# more than ships.
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
	        "${CMAKE_SOURCE_DIR}/Engine/Assets/UI/UIDemoPanel.xml"
	        "${_GE_EDITOR_ASSETS_DEST}/UI/UIDemoPanel.xml"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
	        "${CMAKE_SOURCE_DIR}/Engine/Assets/UI/UIDemoPanel.css"
	        "${_GE_EDITOR_ASSETS_DEST}/UI/UIDemoPanel.css"
	# Stage third-party notices required by bundled engine modules/assets.
	COMMAND ${CMAKE_COMMAND}
	        "-DGE_SOURCE_DIR=${CMAKE_SOURCE_DIR}"
	        "-DGE_NOTICES_DEST=${_GE_EDITOR_NOTICES_DEST}"
	        "-DGE_VCPKG_INSTALLED_DIR=${_GE_VCPKG_INSTALLED_DIR}"
	        "-DGE_VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET}"
	        -P "${CMAKE_SOURCE_DIR}/cmake/StageThirdPartyNotices.cmake"
	COMMAND ${CMAKE_COMMAND}
	        "-DGE_STAGE_ROOT=${_GE_EDITOR_ASSETS_DEST}"
	        -P "${_GE_PRUNE_STAGED_METADATA_SCRIPT}"
	COMMAND ${CMAKE_COMMAND} -E touch "${_GE_EDITOR_ASSETS_STAMP}"
	DEPENDS ${_GE_STAGE_INPUTS}
	COMMENT "Staging Editor install Assets to output/bundle"
	VERBATIM
)
add_custom_target(StageEditorAssets DEPENDS "${_GE_EDITOR_ASSETS_STAMP}")
set_target_properties(StageEditorAssets PROPERTIES FOLDER "Apps/Editor")
add_dependencies(Editor StageEditorAssets)

# StageSteamDeckTools (macOS): the macOS Steam Deck export runs these scripts
# from the editor's Resources/Tools/SteamDeck (EditorGlobalPaths::installToolsRoot)
# instead of from an engine checkout. engine-source.fingerprint identifies the
# engine sources this editor was built from; a cached Deck runtime is used only
# when it was built from the same sources (Tools/Scripts/deck_template.py). The
# target runs on every build because the fingerprint covers the whole engine
# tree; the stamp is rewritten only when it changes.
if(APPLE)
	set(_GE_STEAMDECK_TOOLS_DEST "$<TARGET_FILE_DIR:Editor>/../Resources/Tools/SteamDeck")
	set(_GE_STEAMDECK_TOOLS_COMMANDS
		COMMAND ${CMAKE_COMMAND} -E make_directory "${_GE_STEAMDECK_TOOLS_DEST}"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
		        "${CMAKE_SOURCE_DIR}/Tools/Scripts/steamdeck-launch.sh"
		        "${CMAKE_SOURCE_DIR}/Tools/Scripts/deck_template.py"
		        "${CMAKE_SOURCE_DIR}/Tools/Scripts/build_deck.py"
		        "${CMAKE_SOURCE_DIR}/Tools/Scripts/publish_game.py"
		        "${_GE_STEAMDECK_TOOLS_DEST}")
	find_package(Python3 3.10 COMPONENTS Interpreter)
	if(Python3_FOUND)
		list(APPEND _GE_STEAMDECK_TOOLS_COMMANDS
			COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/Tools/Scripts/deck_template.py" stamp
			        --repo "${CMAKE_SOURCE_DIR}"
			        --output "${_GE_STEAMDECK_TOOLS_DEST}/engine-source.fingerprint")
	else()
		message(STATUS "Python 3.10+ not found: the macOS Steam Deck export will rebuild its runtime every time")
	endif()
	add_custom_target(StageSteamDeckTools
		${_GE_STEAMDECK_TOOLS_COMMANDS}
		COMMENT "Staging Steam Deck export tools"
		VERBATIM)
	set_target_properties(StageSteamDeckTools PROPERTIES FOLDER "Apps/Editor")
	add_dependencies(Editor StageSteamDeckTools)
endif()

# Stage compiled .shaderpkg and .spv into the same Assets/Shaders directory as the
# adapter templates. Depend directly on every generated package AND every raw
# .spv output so shader-only changes refresh the bundle without running the
# staging command on no-op builds — depending on the packages alone left the
# staged .spv stale when an edit changed only the raw SPIR-V (a shader fix
# would silently not reach the running editor).
get_property(_GE_EDITOR_SHADERPKG_OUTPUTS GLOBAL PROPERTY GE_SHADERPKG_OUTPUTS)
get_property(_GE_EDITOR_SHADER_SPV_OUTPUTS GLOBAL PROPERTY GE_SHADER_SPV_OUTPUTS)
# The CBT compute kernel (CBTCompileShaders, outside GE_SHADER_SPV_OUTPUTS) is
# loaded from Assets/Shaders/CBT beside its GLSL sources
# (CBTRenderFeature::FindCBTShaderDir), not from the flat Shaders/ the packages
# land in. Staged here with the other build products, so a kernel rebuild
# reaches the editor without an Editor relink.
set(_GE_EDITOR_CBT_KERNEL_COMMANDS "")
set(_GE_EDITOR_CBT_KERNEL_DEPENDS "")
if(TARGET CBTCompileShaders)
	# Both heap arms: CBTKernelSet opens the narrow one on a device without
	# 64-bit integers (and under GE_FORCE_COMPAT), the wide one everywhere else.
	set(_GE_EDITOR_CBT_KERNEL_DEPENDS
		"${CMAKE_BINARY_DIR}/Shaders/cbt_kernels.comp.spv"
		"${CMAKE_BINARY_DIR}/Shaders/cbt_kernels_heap32.comp.spv")
	set(_GE_EDITOR_CBT_KERNEL_COMMANDS
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
		        "${CMAKE_BINARY_DIR}/Shaders/cbt_kernels.comp.spv"
		        "${_GE_EDITOR_ASSETS_DEST}/Shaders/CBT/cbt_kernels.comp.spv"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
		        "${CMAKE_BINARY_DIR}/Shaders/cbt_kernels_heap32.comp.spv"
		        "${_GE_EDITOR_ASSETS_DEST}/Shaders/CBT/cbt_kernels_heap32.comp.spv")
endif()
set(_GE_EDITOR_SHADERS_STAMP "${_GE_EDITOR_STAGE_STAMP_DIR}/Shaders/.stage-shaders.stamp")
add_custom_command(OUTPUT "${_GE_EDITOR_SHADERS_STAMP}"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${_GE_EDITOR_ASSETS_DEST}/Shaders"
	COMMAND ${CMAKE_COMMAND}
			-DSRC_DIR=${CMAKE_BINARY_DIR}/Shaders
			-DDST_DIR=${_GE_EDITOR_ASSETS_DEST}/Shaders
			-P "${CMAKE_SOURCE_DIR}/cmake/StageShaderPkgs.cmake"
	${_GE_EDITOR_CBT_KERNEL_COMMANDS}
	COMMAND ${CMAKE_COMMAND} -E touch "${_GE_EDITOR_SHADERS_STAMP}"
	DEPENDS ${_GE_EDITOR_SHADERPKG_OUTPUTS} ${_GE_EDITOR_SHADER_SPV_OUTPUTS}
			${_GE_EDITOR_CBT_KERNEL_DEPENDS}
			"${CMAKE_SOURCE_DIR}/cmake/StageShaderPkgs.cmake"
	COMMENT "Staging compiled shaders (.shaderpkg/.spv) to Assets/Shaders"
	VERBATIM
)
add_custom_target(StageEditorShaders DEPENDS "${_GE_EDITOR_SHADERS_STAMP}")
set_target_properties(StageEditorShaders PROPERTIES FOLDER "Apps/Editor")
add_dependencies(StageEditorShaders StageEditorAssets)
if(TARGET CompileShaderPkgs)
	add_dependencies(StageEditorShaders CompileShaderPkgs)
endif()
if(TARGET CBTCompileShaders)
	add_dependencies(StageEditorShaders CBTCompileShaders)
endif()
add_dependencies(Editor StageEditorShaders)

# macOS: stage MoltenVK (Vulkan-on-Metal) into the Editor.app bundle at *build time*
# so Finder/Dock launches succeed even when VULKAN_SDK wasn't exported during CMake configure.
if(APPLE)
	option(GE_STAGE_MOLTENVK_IN_BUNDLE "Stage MoltenVK into Editor.app for Finder/Dock launches" ON)
	# Temporary bridge for local MoltenVK patches such as drawIndirectCount support.
	# Leave these empty for normal SDK/Homebrew discovery; remove the override once
	# official MoltenVK releases expose the required support.
	# Upstream PR: https://github.com/KhronosGroup/MoltenVK/pull/2740
	set(GE_MOLTENVK_SOURCE_LIB "" CACHE FILEPATH "Explicit libMoltenVK.dylib to stage into Editor.app before auto-detected SDK copies")
	set(GE_MOLTENVK_SOURCE_ICD "" CACHE FILEPATH "Explicit MoltenVK_icd.json to stage alongside GE_MOLTENVK_SOURCE_LIB (requires GE_MOLTENVK_SOURCE_LIB)")
	if(GE_STAGE_MOLTENVK_IN_BUNDLE)
		add_custom_command(TARGET Editor POST_BUILD
			COMMAND ${CMAKE_COMMAND}
					-DGE_APP_EXE=$<TARGET_FILE:Editor>
					-DGE_REQUIRE_MOLTENVK=ON
					-DGE_MOLTENVK_VERBOSE=OFF
					-DGE_MOLTENVK_SOURCE_LIB=${GE_MOLTENVK_SOURCE_LIB}
					-DGE_MOLTENVK_SOURCE_ICD=${GE_MOLTENVK_SOURCE_ICD}
					-P "${CMAKE_SOURCE_DIR}/cmake/StageMoltenVkAppBundle.cmake"
			COMMENT "Staging MoltenVK into Editor.app bundle (macOS)"
			VERBATIM
		)
	endif()

	# GLFW (especially < 3.4) may dlopen libvulkan.1.dylib / libvulkan.dylib by name.
	# Ensure these aliases exist inside Contents/Frameworks when vcpkg staged only a fully-versioned dylib.
	add_custom_command(TARGET Editor POST_BUILD
		COMMAND ${CMAKE_COMMAND}
				-DGE_APP_EXE=$<TARGET_FILE:Editor>
				-P "${CMAKE_SOURCE_DIR}/cmake/FixupVulkanLoaderNames.cmake"
		COMMENT "Fixing Vulkan loader dylib aliases in Editor.app bundle (macOS)"
		VERBATIM
	)
endif()

# Remove legacy/stale Shaders directories that can linger across incremental
# builds from older layouts. These shadow the current Assets/Shaders/ staging
# because ResolveShaderPkgPath may find them via the CWD before the asset
# resolver runs.
if(APPLE)
	add_custom_command(TARGET Editor POST_BUILD
		COMMAND /bin/sh -c "rm -rf \"$<TARGET_FILE_DIR:Editor>/Assets\" \"$<TARGET_FILE_DIR:Editor>/Shaders\" \"$<TARGET_FILE_DIR:Editor>/Packages\" \"$<TARGET_FILE_DIR:Editor>/SDK\" || true"
		COMMAND /bin/sh -c "rm -rf \"$<TARGET_FILE_DIR:Editor>/../Resources/Shaders\" || true"
		COMMENT "Removing legacy/stale bundle directories (Contents/MacOS/{Assets,Shaders,Packages,SDK}, Contents/Resources/Shaders)"
		VERBATIM
	)
else()
	add_custom_command(TARGET Editor POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:Editor>/Shaders"
		COMMENT "Removing legacy Shaders/ directory (shaders now staged in Assets/Shaders/)"
	)
endif()

# macOS: validate the produced Editor.app bundle layout and linkage.
# This runs as a final post-build check to catch non-portable dependency paths,
# missing Resources/Frameworks staging, or bad rpaths before shipping/running from Finder.
if(APPLE)
	# Best practice is to do bundle fixups/verification at install/package time.
	# Keep these post-build steps opt-in for developer convenience.
	# Validation is cheap compared to debugging Finder-only failures; enable by default.
	option(GE_VALIDATE_MAC_BUNDLE "Validate macOS app bundle layout after build" ON)
	option(GE_FIXUP_MAC_BUNDLE "Fix up macOS app bundle dylib install names/rpaths after build" ON)
	if(GE_FIXUP_MAC_BUNDLE)
		add_custom_command(TARGET Editor POST_BUILD
			COMMAND ${CMAKE_COMMAND}
					-DGE_APP_EXE=$<TARGET_FILE:Editor>
					-DGE_FIXUP_VERBOSE=OFF
					-P "${CMAKE_SOURCE_DIR}/cmake/FixupMacAppBundle.cmake"
			COMMENT "Fixing up Editor.app dylib install names/rpaths (macOS)"
			VERBATIM
		)
	endif()
	if(GE_VALIDATE_MAC_BUNDLE)
		add_custom_command(TARGET Editor POST_BUILD
			COMMAND ${CMAKE_COMMAND}
					-DGE_APP_EXE=$<TARGET_FILE:Editor>
					-DGE_VALIDATE_VERBOSE=OFF
					-P "${CMAKE_SOURCE_DIR}/cmake/ValidateMacAppBundle.cmake"
			COMMENT "Validating Editor.app bundle layout (macOS)"
			VERBATIM
		)
	endif()
endif()

# Linux: stage icon PNG for runtime loading via glfwSetWindowIcon.
# On Windows/macOS the embedded resource/bundle icon is used, but Linux has
# no standard way to embed icons in ELF executables.
if(NOT WIN32 AND NOT APPLE)
	add_custom_command(TARGET Editor POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
				"${EDITOR_ICON_DIR}/AppIcon.png"
				"$<TARGET_FILE_DIR:Editor>/AppIcon.png"
		COMMENT "Staging application icon for Linux runtime loading"
	)
endif()

# Stage Engine SDK alongside Editor for the build pipeline.
# The SDK contains headers, static libs, cmake config, and Player template sources
# so the Editor can compile Player executables without access to the engine source tree.
include(${CMAKE_SOURCE_DIR}/cmake/GameEngineSDK.cmake)
if(APPLE)
    ge_stage_engine_sdk(Editor "$<TARGET_BUNDLE_DIR:Editor>/Contents/Resources/SDK")
else()
    ge_stage_engine_sdk(Editor "$<TARGET_FILE_DIR:Editor>/SDK")
endif()

if(ENABLE_SCRIPTING)
    set(GE_EDITOR_DOTNET_ROOT "" CACHE PATH "Prepared .NET runtime tree to include with Editor")
    set(_dotnet_stage_input "${CMAKE_CURRENT_BINARY_DIR}/BundledEditorDotnet.txt")
    file(CONFIGURE OUTPUT "${_dotnet_stage_input}" CONTENT "${GE_EDITOR_DOTNET_ROOT}\n")
    set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS "${_dotnet_stage_input}")

    if(APPLE)
        set(_dotnet_destination "$<TARGET_BUNDLE_DIR:Editor>/Contents/Resources/Dotnet")
        set(_dotnet_hostfxr_glob "${GE_EDITOR_DOTNET_ROOT}/host/fxr/11.*/libhostfxr.dylib")
        set(_dotnet_coreclr_glob "${GE_EDITOR_DOTNET_ROOT}/shared/Microsoft.NETCore.App/11.*/libcoreclr.dylib")
    elseif(WIN32)
        set(_dotnet_destination "$<TARGET_FILE_DIR:Editor>/Dotnet")
        set(_dotnet_hostfxr_glob "${GE_EDITOR_DOTNET_ROOT}/host/fxr/11.*/hostfxr.dll")
        set(_dotnet_coreclr_glob "${GE_EDITOR_DOTNET_ROOT}/shared/Microsoft.NETCore.App/11.*/coreclr.dll")
    else()
        set(_dotnet_destination "$<TARGET_FILE_DIR:Editor>/Dotnet")
        set(_dotnet_hostfxr_glob "${GE_EDITOR_DOTNET_ROOT}/host/fxr/11.*/libhostfxr.so")
        set(_dotnet_coreclr_glob "${GE_EDITOR_DOTNET_ROOT}/shared/Microsoft.NETCore.App/11.*/libcoreclr.so")
    endif()

    set(_dotnet_stage COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_dotnet_destination}")
    if(GE_EDITOR_DOTNET_ROOT)
        file(GLOB _dotnet_hostfxr "${_dotnet_hostfxr_glob}")
        file(GLOB _dotnet_coreclr "${_dotnet_coreclr_glob}")
        if(NOT _dotnet_hostfxr OR NOT _dotnet_coreclr)
            message(FATAL_ERROR "GE_EDITOR_DOTNET_ROOT must contain a complete .NET 11 host and runtime tree.")
        endif()
        file(GLOB_RECURSE _dotnet_files CONFIGURE_DEPENDS "${GE_EDITOR_DOTNET_ROOT}/*")
        set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS "${_dotnet_files}")
        list(APPEND _dotnet_stage COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${GE_EDITOR_DOTNET_ROOT}" "${_dotnet_destination}")
    endif()
    add_custom_command(TARGET Editor POST_BUILD
        ${_dotnet_stage}
        COMMENT "Staging the private .NET runtime for Editor"
        VERBATIM)
endif()

# macOS: ensure the final on-disk Editor.app is codesigned *after* every
# post-build mutation, including Engine SDK staging above and the engine_abi
# markers below. Finder/Dock launches and strict verification reject bundles
# whose sealed contents change later. The markers hash the SDK libraries' size
# and modification time, and a library's first signature changes its size, so
# those libraries are signed before the markers are written; the final signature
# with the same identity keeps that size.
if(APPLE)
	option(GE_CODESIGN_MAC_BUNDLE_POST_BUILD "Re-sign Editor.app after post-build staging so Finder/Dock launches work" ON)
	set(GE_MAC_CODESIGN_IDENTITY "" CACHE STRING "Stable macOS codesign identity for Editor.app post-build signing; empty uses Xcode identity or ad-hoc")
	if(GE_CODESIGN_MAC_BUNDLE_POST_BUILD)
		add_custom_command(TARGET Editor POST_BUILD
			COMMAND ${CMAKE_COMMAND}
					-DGE_APP_BUNDLE=$<TARGET_BUNDLE_DIR:Editor>
					-DGE_CODESIGN_IDENTITY=${GE_MAC_CODESIGN_IDENTITY}
					-DGE_CODESIGN_SDK_LIBRARIES=ON
					-P "${CMAKE_SOURCE_DIR}/cmake/CodesignMacAppBundle.cmake"
			COMMENT "Signing the Editor SDK's libraries before the engine_abi markers (macOS)"
			VERBATIM
		)
	endif()
endif()

# engine_abi markers for the prebuilt engine-package modules — after BOTH the
# packages (DLLs) and the SDK (digest inputs) are staged and, on macOS, the SDK
# libraries signed; POST_BUILD commands run in call order.
ge_stage_engine_package_markers(Editor)

if(APPLE)
	if(GE_CODESIGN_MAC_BUNDLE_POST_BUILD)
		add_custom_command(TARGET Editor POST_BUILD
			COMMAND ${CMAKE_COMMAND}
					-DGE_APP_BUNDLE=$<TARGET_BUNDLE_DIR:Editor>
					-DGE_CODESIGN_IDENTITY=${GE_MAC_CODESIGN_IDENTITY}
					-DGE_CODESIGN_ENTITLEMENTS=${CMAKE_CURRENT_SOURCE_DIR}/cmake/EditorCoreClr.entitlements
					-P "${CMAKE_SOURCE_DIR}/cmake/CodesignMacAppBundle.cmake"
			COMMENT "Re-signing Editor.app after all post-build staging (macOS)"
			VERBATIM
		)
	endif()
endif()

# Editor-side unit tests (device-loss surfacing today). Uses the global switch.
if(BUILD_TESTING)
	enable_testing()
	add_subdirectory(Tests)
endif()
