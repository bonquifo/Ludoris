// Self-made test subject for the game code reader. The build is only read, never started.
using System.Collections; using System.Collections.Generic; using System.IO; using System.Threading; using UnityEngine;
namespace LudorisFixture.Memory {
    public sealed class ProjectilePool {
        readonly Stack<GameObject> free = new Stack<GameObject>();
        public GameObject Rent() { return free.Count > 0 ? free.Pop() : new GameObject("projectile"); }
        public void Return(GameObject o) { free.Push(o); }
    }
    public static class CacheTrimmer { public static void TrimNow() { Resources.UnloadUnusedAssets(); System.GC.Collect(); } }
}
namespace LudorisFixture.Streaming {
    public sealed class ChunkStreamer : MonoBehaviour {
        public IEnumerator LoadChunk(string p) { var r = AssetBundle.LoadFromFileAsync(p); yield return r; }
        public byte[] ReadBlocking(string p) { return File.ReadAllBytes(p); }
    }
}
namespace LudorisFixture.Threads {
    public sealed class PathfindingWorker {
        readonly object gate = new object(); Thread t;
        public void StartWorker() { t = new Thread(Loop); t.Start(); }
        void Loop() { lock (gate) { Thread.Sleep(1); } }
    }
}
namespace LudorisFixture.Gameplay {
    public sealed class EnemySpawner : MonoBehaviour {
        LudorisFixture.Memory.ProjectilePool pool = new LudorisFixture.Memory.ProjectilePool();
        LudorisFixture.Threads.PathfindingWorker w = new LudorisFixture.Threads.PathfindingWorker();
        void Start() { w.StartWorker(); Application.targetFrameRate = 60; }
        void Update() {
            var o = pool.Rent(); pool.Return(o);
            if (Time.frameCount % 600 == 0) LudorisFixture.Memory.CacheTrimmer.TrimNow();
        }
    }
}
