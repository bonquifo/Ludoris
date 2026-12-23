// Builds the fixture twice, with Mono and with IL2CPP scripting (tools\build-unity-fixture.ps1).
using UnityEditor; using UnityEditor.Build; using UnityEditor.SceneManagement; using UnityEngine;
public static class FixtureBuild {
    public static void All() {
        var s = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        var g = new GameObject("root");
        g.AddComponent<LudorisFixture.Gameplay.EnemySpawner>(); g.AddComponent<LudorisFixture.Streaming.ChunkStreamer>();
        EditorSceneManager.SaveScene(s, "Assets/Main.unity");
        PlayerSettings.productName = "LudorisUnityFixture"; PlayerSettings.companyName = "Ludoris";
        foreach (var b in new[] { ScriptingImplementation.Mono2x, ScriptingImplementation.IL2CPP }) {
            PlayerSettings.SetScriptingBackend(NamedBuildTarget.Standalone, b);
            var r = BuildPipeline.BuildPlayer(new[] { "Assets/Main.unity" }, "../" + b + "/LudorisUnityFixture.exe",
                                              BuildTarget.StandaloneWindows64, BuildOptions.None);
            if (r.summary.totalErrors > 0) EditorApplication.Exit(1);
        }
    }
}
