#!/usr/bin/env python3
"""export_web_player.py stages the project content the engine lists and nothing else: a
project's C# and C++ sources and its Editor/ folders sit beside its assets, and only the
files the engine's content list names (StageWebExportContent) reach the web build. The
player template's notices reach every game, and a template without them is refused.

    python Tools/Web/test_export_web_player.py
"""

from __future__ import annotations

import json
import os
import shutil
import sys
import tempfile
import argparse
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import export_web_player  # noqa: E402
from test_engine_pack import ProgramIndexFixture  # noqa: E402


def WriteFile(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


class ProjectContentTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="ge_web_export_content_"))
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)
        self.project = self.root / "project"
        for relative, text in {
            "game.config": "{}",
            "Assets/Scenes/Main.scene": "[scene name=\"Main\"]",
            "Assets/Textures/Rock.png": "PNGDATA",
            "Assets/Scripts/Player.cs": "class Player {}",
            "Assets/Scripts/Native/AI.cpp": "int Think();",
            "Assets/Editor/MyTool.cs": "class MyTool {}",
        }.items():
            WriteFile(self.project / relative, text)
        self.staging = self.root / "staging"
        self.staging.mkdir()
        self.contentList = self.root / "content.json"

    def WriteContentList(self, paths: list[str]) -> None:
        files = [{"source": str(self.project / path), "path": path} for path in paths]
        self.contentList.write_text(json.dumps({"files": files}))

    def testOnlyTheListedContentIsStaged(self):
        self.WriteContentList(["Assets/Scenes/Main.scene", "Assets/Textures/Rock.png"])
        export_web_player.CopyProjectContent(self.project, self.contentList, self.staging)
        self.assertEqual(export_web_player.StagedRelativePaths(self.staging),
                         ["Assets/Scenes/Main.scene", "Assets/Textures/Rock.png", "game.config"])

    def testAPathOutsideTheBuildIsRefused(self):
        outside = self.root / "outside.txt"
        forms = ["../outside.txt", "Assets/../../outside.txt", "Assets/..", outside.as_posix()]
        if os.name == "nt":
            # The host's own path rules: backslashes, drives, UNC shares and the drive root.
            drive, rest = os.path.splitdrive(str(outside))
            forms += ["..\\outside.txt", "Assets\\..\\..\\outside.txt", str(outside),
                      f"\\\\localhost\\{drive[0]}${rest}", "\\outside.txt", f"{drive}outside.txt"]
        for form in forms:
            with self.subTest(path=form):
                self.contentList.write_text(json.dumps(
                    {"files": [{"source": str(self.project / "Assets/Textures/Rock.png"), "path": form}]}))
                with self.assertRaisesRegex(export_web_player.ExportError, "outside the build"):
                    export_web_player.CopyProjectContent(self.project, self.contentList, self.staging)
                self.assertFalse(outside.exists())


class PostEffectPipelineTests(unittest.TestCase):
    def testWebGraphsCarryTheSharedPostEffectsFromTheBrowserColorProducer(self):
        root = export_web_player.kRepoRoot
        desktop = json.loads((root / "Engine/Assets/RenderPipelines/ForwardPlus.rendergraph").read_text())
        passes = desktop["passes"]
        start = next(index for index, row in enumerate(passes) if row["id"] == "AtmosphericCloudLayer")
        desktopOnlyColorStages = (
            "VisBufferDecal", "RestirDirectLighting", "WorldRadianceCache", "RestirSpecularGI",
            "SpatiotemporalDenoiser", "PathTracing", "SubsurfaceScattering", "VolumetricFroxelLighting",
        )
        self.assertEqual(passes[start]["inputs"]["uSceneColor"], "HDRSubsurface")
        for folder in ("Tools/Web/smoke-project", "Apps/WebLibrary"):
            with self.subTest(target=folder):
                graph = json.loads((root / folder / "Assets/RenderPipelines/Web.rendergraph").read_text())
                webPasses = graph["passes"]
                web = {row["id"]: row for row in webPasses}
                for stage in desktopOnlyColorStages:
                    self.assertNotIn(stage, web)
                reflections = web["ScreenSpaceReflections"]
                self.assertEqual(reflections["type"], "ScreenSpaceReflections")
                self.assertTrue(reflections["enabled"])
                self.assertTrue(web["World"]["enabled"])
                self.assertEqual(reflections["input"], web["World"]["colorResolveTarget"])
                self.assertEqual(reflections["output"], "HDRSSSR")
                self.assertEqual(graph["resources"][reflections["output"]]["kind"], "Texture")
                self.assertTrue(graph["resources"][reflections["output"]]["preExposed"])
                self.assertEqual(webPasses[webPasses.index(reflections) + 1]["id"], "AtmosphericCloudLayer")
                for row in passes[start:]:
                    actual = web[row["id"]]
                    if row["id"] == "FinalCopy":
                        bands = web["DepthPixelation"]
                        self.assertEqual(bands["type"], "DepthPixelation")
                        self.assertEqual(bands["source"], row["inputs"]["uTex"])
                        self.assertEqual(actual["inputs"]["uTex"], bands["output"])
                    elif row["id"] == "AtmosphericCloudLayer":
                        expectedInputs = {**row["inputs"], "uSceneColor": reflections["output"]}
                        self.assertEqual(actual["inputs"], expectedInputs, row["id"])
                    else:
                        self.assertEqual(actual.get("inputs"), row.get("inputs"), row["id"])
                    self.assertEqual(actual.get("output"), row.get("output"), row["id"])
                    self.assertEqual(actual.get("shaderPkg"), row.get("shaderPkg"), row["id"])
                    self.assertEqual(actual.get("enabled"), row.get("enabled"), row["id"])

    def testTheSmokeProjectRunsTheWebLibraryGraph(self):
        # The browser gates run the smoke project in the Player, so it draws with the graph that web games ship.
        root = export_web_player.kRepoRoot
        smoke = json.loads((root / "Tools/Web/smoke-project/Assets/RenderPipelines/Web.rendergraph").read_text())
        library = json.loads((root / "Apps/WebLibrary/Assets/RenderPipelines/Web.rendergraph").read_text())
        self.assertEqual({**smoke, "pipelineName": None}, {**library, "pipelineName": None})


class GameScriptTests(unittest.TestCase):
    def testOnlyRuntimeSourcesUnderProjectAssetsEnterTheAotCompilation(self):
        with tempfile.TemporaryDirectory() as directory:
            project = Path(directory)
            paths = ["Assets/Gameplay/Hero.cs", "Assets/UI/Hud.cs", "Assets/Gameplay/Editor/Panel.cs",
                     "Assets/Gameplay/obj/Generated.cs", "Assets/Scripts/bin/Old.cs", "Editor/Menu.cs"]
            for path in paths:
                WriteFile(project / path, "// script")
            scripts = export_web_player.web_player_aot.game_sources(project)
            self.assertEqual([path.relative_to(project.resolve()).as_posix() for path in scripts], paths[:2])


class TemplateTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="ge_web_export_template_"))
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)
        self.template = self.root / "template"
        for name in ("WebPlayer.html", "WebPlayer.js", "WebPlayer.wasm"):
            WriteFile(self.template / name, name)
        self.out = self.root / "dist"
        self.out.mkdir()

    def testTheExportCopiesTheTemplateNoticesBesideTheGame(self):
        WriteFile(self.template / "THIRD_PARTY_NOTICES.md", "# Third-party notices")
        export_web_player.CopyTemplate(self.template, self.out)
        self.assertEqual((self.out / "THIRD_PARTY_NOTICES.md").read_text(), "# Third-party notices")

    def testATemplateWithoutNoticesIsRefusedNamingTheBuild(self):
        with self.assertRaisesRegex(export_web_player.ExportError,
                                    "THIRD_PARTY_NOTICES.md missing. Build the WebPlayer target"):
            export_web_player.CopyTemplate(self.template, self.out)
        self.assertEqual(list(self.out.iterdir()), [])


class ShaderProgramFolderTests(unittest.TestCase):
    """The cooked programs ship as files beside the Player, which fetches each one when a material
    first needs it; the shader pack keeps the program index and the rest of the cache."""

    kProgram = "aa11/program.shaderpkg"

    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root)
        self.packed: dict[str, list[str]] = {}

    def StageProject(self, project, contentList, staging, gameConfig):
        WriteFile(staging / "game.config", "{}")

    def CookVariants(self, materialCook, project, engineShaders, shadercook, staging, meshLayouts, importedMaterials):
        self.cook_inputs = (meshLayouts, importedMaterials)
        cache = staging / export_web_player.kVariantCacheDir
        WriteFile(cache / self.kProgram, "program")
        WriteFile(cache / "bb22" / "reflection.json", "{}")
        (staging / export_web_player.kProgramIndexPath).write_bytes(
            ProgramIndexFixture(["engine/lit.glsl"], packages=(self.kProgram,)))

    def Pack(self, tool, staging, paths, pack):
        self.packed[pack.name] = list(paths)
        pack.write_bytes(b"")

    def Export(self) -> Path:
        out = self.root / "dist"
        args = argparse.Namespace(out=out, project=self.root / "project", content_list=None, game_config=None,
                                  engine_shaders=None, font=None, shaderpkg_dir=None,
                                  material_cook=self.root / "MaterialVariantCook", shadercook=None,
                                  template=self.root / "template", mesh_layouts=self.root / "mesh-layouts.txt",
                                  imported_materials=self.root / "imported-materials.json")
        module = export_web_player
        with mock.patch.object(module, "CopyProjectContent", self.StageProject), \
                mock.patch.object(module, "CopyEngineRuntimeAssets"), \
                mock.patch.object(module.builtin_shader_cook, "CookBuiltinPackages", return_value=[]), \
                mock.patch.object(module.builtin_shader_cook, "CookStageShaders", return_value=[]), \
                mock.patch.object(module, "CookMaterialVariants", self.CookVariants), \
                mock.patch.object(module.content_archive, "FindToolBeside", return_value=Path("tool")), \
                mock.patch.object(module.content_archive, "Pack", self.Pack), \
                mock.patch.object(module.content_archive, "Check"), \
                mock.patch.object(module.content_archive, "Paths", lambda tool, pack: self.packed[pack.name]), \
                mock.patch.object(module.web_player_aot, "game_sources", return_value=[]), \
                mock.patch.object(module, "CopyTemplate"):
            module.Export(args)
        return out

    def testTheCookedProgramsShipBesideThePlayerAndNotInTheShaderPack(self):
        out = self.Export()
        self.assertEqual(self.cook_inputs, (self.root / "mesh-layouts.txt", self.root / "imported-materials.json"))
        programs = out / export_web_player.kProgramFolder
        self.assertEqual(sorted(file.name for file in programs.iterdir()), ["aa11.shaderpkg"])
        self.assertEqual((programs / "aa11.shaderpkg").read_text(), "program")
        shaders = self.packed[export_web_player.kShaderPackName]
        self.assertIn(export_web_player.kProgramIndexPath, shaders)
        self.assertIn(f"{export_web_player.kVariantCacheDir}/bb22/reflection.json", shaders)
        self.assertEqual([path for path in shaders if "aa11" in path], [])


class ImportedMaterialCookInputTests(unittest.TestCase):
    def testWebCookReceivesBothFilesAndSurfacesFailure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            layouts = root / "mesh-layouts.txt"
            materials = root / "imported-materials.json"
            with mock.patch.object(export_web_player.subprocess, "run") as run:
                run.return_value.returncode = 1
                run.return_value.stdout = ""
                run.return_value.stderr = "embedded material shader failed"
                with self.assertRaisesRegex(export_web_player.ExportError, "embedded material shader failed"):
                    export_web_player.CookMaterialVariants(
                        root / "MaterialVariantCook", root, root, root / "shadercook.py", root, layouts, materials)
            command = run.call_args.args[0]
            self.assertEqual(command[command.index("--mesh-layouts") + 1], str(layouts.resolve()))
            self.assertEqual(command[command.index("--imported-materials") + 1], str(materials.resolve()))
            self.assertIn("--web", command)
            self.assertIn("--verify", command)


class ExternalStreamStoreTests(unittest.TestCase):
    kClusterPage = "Assets/Models/Rock.cluster/page_0001.bin"
    kLargeTexture = "Assets/Textures/Big.ktx2"
    kSmallTexture = "Assets/Textures/Small.ktx2"
    kScene = "Assets/Scenes/Main.scene"

    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="ge_web_stream_stores_"))
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)
        self.packed: dict[str, list[str]] = {}

    def StageProject(self, project, contentList, staging, gameConfig):
        WriteFile(staging / "game.config", '{"gameName": "StreamTest", "startupScene": "Scenes/Main.scene"}')
        WriteFile(staging / self.kClusterPage, "CLUSTER_PAGE_PAYLOAD")
        WriteFile(staging / self.kLargeTexture, "X" * 1024)
        WriteFile(staging / self.kSmallTexture, "TINY")
        WriteFile(staging / self.kScene, "[scene]")

    def CookVariants(self, materialCook, project, engineShaders, shadercook, staging, meshLayouts, importedMaterials):
        (staging / export_web_player.kVariantCacheDir).mkdir(parents=True, exist_ok=True)
        (staging / export_web_player.kProgramIndexPath).write_bytes(
            ProgramIndexFixture(["engine/lit.glsl"], packages=()))

    def Pack(self, tool, staging, paths, pack):
        self.packed[pack.name] = list(paths)
        pack.write_bytes(b"")

    def RunExport(self, streamExternal: bool, minBytes: int = 512) -> Path:
        out = self.root / ("dist_stream" if streamExternal else "dist_pack")
        args = argparse.Namespace(out=out, project=self.root / "project", content_list=None, game_config=None,
                                  engine_shaders=None, font=None, shaderpkg_dir=None,
                                  material_cook=self.root / "MaterialVariantCook", shadercook=None,
                                  template=self.root / "template", stream_external_stores=streamExternal,
                                  stream_min_bytes=minBytes, mesh_layouts=None, imported_materials=None)
        module = export_web_player
        with mock.patch.object(module, "CopyProjectContent", self.StageProject), \
                mock.patch.object(module, "CopyEngineRuntimeAssets"), \
                mock.patch.object(module.builtin_shader_cook, "CookBuiltinPackages", return_value=[]), \
                mock.patch.object(module.builtin_shader_cook, "CookStageShaders", return_value=[]), \
                mock.patch.object(module, "CookMaterialVariants", self.CookVariants), \
                mock.patch.object(module.content_archive, "FindToolBeside", return_value=Path("tool")), \
                mock.patch.object(module.content_archive, "Pack", self.Pack), \
                mock.patch.object(module.content_archive, "Check"), \
                mock.patch.object(module.content_archive, "Paths", lambda tool, pack: self.packed[pack.name]), \
                mock.patch.object(module.web_player_aot, "game_sources", return_value=[]), \
                mock.patch.object(module, "CopyTemplate"):
            module.Export(args)
        return out

    def testStreamExternalStoresMovesClusterAndLargeKtx2OutOfContentPack(self):
        out = self.RunExport(streamExternal=True, minBytes=512)
        streamDir = out / export_web_player.kStreamFolder
        self.assertEqual((streamDir / "Models/Rock.cluster/page_0001.bin").read_text(), "CLUSTER_PAGE_PAYLOAD")
        self.assertEqual((streamDir / "Textures/Big.ktx2").read_text(), "X" * 1024)
        self.assertFalse((streamDir / "Textures/Small.ktx2").exists())

        content = self.packed[export_web_player.kContentPackName]
        self.assertNotIn(self.kClusterPage, content)
        self.assertNotIn(self.kLargeTexture, content)
        self.assertIn(self.kSmallTexture, content)
        self.assertIn(self.kScene, content)

        manifest = json.loads((out / export_web_player.kManifestName).read_text())
        self.assertEqual(manifest["httpRangeStream"], {
            "folder": export_web_player.kStreamFolder,
            "files": 2,
            "bytes": len("CLUSTER_PAGE_PAYLOAD") + 1024,
        })

    def testWithoutFlagExternalStoresRemainInContentPack(self):
        out = self.RunExport(streamExternal=False, minBytes=512)
        self.assertFalse((out / export_web_player.kStreamFolder).exists())
        content = self.packed[export_web_player.kContentPackName]
        self.assertIn(self.kClusterPage, content)
        self.assertIn(self.kLargeTexture, content)
        manifest = json.loads((out / export_web_player.kManifestName).read_text())
        self.assertNotIn("httpRangeStream", manifest)


if __name__ == "__main__":
    unittest.main()
