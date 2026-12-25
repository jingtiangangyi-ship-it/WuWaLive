global using System;
global using System.Linq;
global using System.Collections.Generic;
global using System.Threading;
global using System.Threading.Tasks;
global using System.Net.Http;
using System.Text;
using Scene = WWPoser.Services.OwnedMmdPlaybackService;
namespace WWPoser.Services;

internal static class StudioSession
{
    private sealed record ActorWork(string Album, int Side, int Slot, int Bones, JsonObject Rig);

    static void Require(bool test, string why) { if (!test) throw new InvalidDataException(why); }
    static string Tag(BinaryReader r) => Encoding.ASCII.GetString(r.ReadBytes(4));
    static void SkipBodyBlock(BinaryReader r, int frames)
    {
        int bones = r.ReadInt32();
        Require(bones > 0 && bones <= 512, "Local rig mismatch");
        r.BaseStream.Seek(96L + 16L + 12L * bones + frames * (12L + 16L * bones), SeekOrigin.Current);
    }

    static int ValidateRigBlock(BinaryReader part, int frames, JsonObject rig, CharacterRegistry registry)
    {
        var profile = registry.GetProfile(Contract.S(rig, "profile"));
        int n = part.ReadInt32();
        Require(n == Contract.I(profile, "bone_count") && n > 0 && n <= 512, "Bone count");
        var body = rig["body"]!.Deserialize<int[]>()!;
        for (int i = 0; i < 24; i++) Require(part.ReadInt32() == body[i], "Motion rig");
        // F11 owns cast, audio and camera. Only the source VMD drives the native body.
        part.BaseStream.Seek(16L + 12L * n + frames * (12L + 16L * n), SeekOrigin.Current);
        return n;
    }

    static string SanitizeKey(string s)
    {
        var sb = new StringBuilder(s.Length);
        foreach (char c in s) sb.Append(char.IsLetterOrDigit(c) || c == '_' || c == '-' ? c : '_');
        return sb.ToString();
    }

    static JsonObject BuildActorConfig(int slot, string relative, OwnedCharacterSelection character, string model, JsonObject rig,
        string profileSha, string motionSha, int n, JsonObject clip)
    {
        var duration = Contract.D(clip, "duration_seconds");
        return JsonSerializer.SerializeToNode(new
        {
            slot = slot,
            enabled = true,
            actor_directory = relative,
            character_id = character.CharacterId,
            role_id = character.RoleId,
            skin_id = character.SkinId,
            model_id = character.ModelId,
            profile_id = character.ProfileId,
            mesh_asset_name = character.ModelAssetName,
            studio_mesh_asset = model,
            studio_profile = Contract.S(rig, "studio_profile"),
            character_profile_file = "character_profile.json",
            character_profile_sha256 = profileSha,
            character_skeleton_file = "character_skeleton.json",
            source_file = "source.vmd",
            local_clip_file = "motion.wwlocal",
            local_clip_sha256 = motionSha,
            bone_count = n,
            bone_names = clip["bone_names"],
            bone_parents = clip["parents"],
            frame_count = clip["frame_count"],
            fps = clip["fps"],
            canonical_position_mask = clip["canonical_position_mask"],
            canonical_local_positions = clip["canonical_local_positions"],
            canonical_rotation_mask = clip["canonical_rotation_mask"],
            canonical_local_rotations = clip["canonical_local_rotations"],
            clip_duration_seconds = duration,
            duration_seconds = duration,
            expression_enabled = false,
            camera_enabled = false,
            native_physics = true,
            physics_enabled = false
        })!.AsObject();
    }

    static async Task<JsonObject> CompileActorAsync(string root, string job, ActorWork work, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var registry = new CharacterRegistry(root);
        var profile = registry.GetProfile(Contract.S(work.Rig, "profile"));
        var model = Contract.S(work.Rig, "model");
        var character = new Scene(root).CharacterCatalog().Select(Contract.S(work.Rig, "character"));
        Require(character.ProfileId == Contract.S(work.Rig, "profile"), "Studio profile changed");

        string relative = "actors/" + work.Slot, dir = Path.Combine(job, relative);
        Directory.CreateDirectory(dir);
        string srcVmd = Path.Combine(work.Album, "source", work.Side == 0 ? "lead.vmd" : "partner.vmd");
        string source = Path.Combine(dir, "source.vmd"), skel = Path.Combine(dir, "character_skeleton.json");
        string profileDst = Path.Combine(dir, "character_profile.json");
        PlaybackAssets.LinkOrCopy(srcVmd, source);
        PlaybackAssets.LinkOrCopy(registry.ProfilePath(profile), profileDst);
        PlaybackAssets.LinkOrCopy(registry.SkeletonPath(profile), skel);

        string motion = Path.Combine(dir, "motion.wwlocal");
        string report = Path.Combine(dir, "body_report.json");
        string profileSha = JsonData.Digest(registry.ProfilePath(profile));
        string sourceSha = JsonData.Digest(source);

        // Cross-run hardlink body cache inside album\.native_body_cache (keyed by profile + profile_sha + source_vmd_sha)
        string cacheDir = Path.Combine(work.Album, ".native_body_cache");
        string cacheKey = $"{SanitizeKey(character.ProfileId)}_{profileSha[..12]}_{sourceSha[..16]}";
        string cacheMotion = Path.Combine(cacheDir, cacheKey + ".wwlocal");
        string cacheReport = Path.Combine(cacheDir, cacheKey + ".json");
        string cacheMeta = Path.Combine(cacheDir, cacheKey + ".sha256");

        if (File.Exists(cacheMotion) && File.Exists(cacheReport) && File.Exists(cacheMeta))
        {
            try
            {
                var metaParts = File.ReadAllText(cacheMeta, Encoding.UTF8).Trim().Split('|');
                if (metaParts.Length == 2 && long.TryParse(metaParts[0], out long expectLen) &&
                    new FileInfo(cacheMotion).Length == expectLen)
                {
                    PlaybackAssets.LinkOrCopy(cacheMotion, motion);
                    PlaybackAssets.LinkOrCopy(cacheReport, report);
                    var cachedClip = Contract.O(JsonData.ReadObject(report), "compiled_target_clip");
                    Require(Contract.I(cachedClip, "bone_count") == work.Bones, "Compiled rig mismatch");
                    var cachedCfg = BuildActorConfig(work.Slot, relative, character, model, work.Rig, profileSha, metaParts[1], work.Bones, cachedClip);
                    CompiledMotionValidation.Validate(dir, cachedCfg);
                    JsonData.Write(Path.Combine(dir, "owned_mmd_config.json"), cachedCfg);
                    return cachedCfg;
                }
            }
            catch
            {
                // Corrupt or stale cache: cleanly remove and fall back to fresh compile
                try { if (File.Exists(motion)) File.Delete(motion); } catch { }
                try { if (File.Exists(report)) File.Delete(report); } catch { }
                try { if (File.Exists(cacheMotion)) File.Delete(cacheMotion); } catch { }
                try { if (File.Exists(cacheReport)) File.Delete(cacheReport); } catch { }
                try { if (File.Exists(cacheMeta)) File.Delete(cacheMeta); } catch { }
            }
        }

        var compiler = Path.Combine(root, "mmd_body_compile.exe");
        var result = await ProcessRunner.RunAsync(compiler,
            ["--source", source, "--output", report, "--target-skeleton", skel, "--compiled", motion], dir, token);
        result.EnsureSuccess("身体动作编译失败");
        var clip = Contract.O(JsonData.ReadObject(report), "compiled_target_clip");
        Require(Contract.I(clip, "bone_count") == work.Bones, "Compiled rig mismatch");
        string motionSha = JsonData.Digest(motion);
        var cfg = BuildActorConfig(work.Slot, relative, character, model, work.Rig, profileSha, motionSha, work.Bones, clip);
        CompiledMotionValidation.Validate(dir, cfg);
        JsonData.Write(Path.Combine(dir, "owned_mmd_config.json"), cfg);

        // Atomically publish compiled artifacts into .native_body_cache via hardlink (0 extra disk / safe under parallel actors)
        try
        {
            Directory.CreateDirectory(cacheDir);
            string tag = $".{Environment.ProcessId}_{work.Slot}.tmp";
            string tmpM = cacheMotion + tag, tmpR = cacheReport + tag, tmpS = cacheMeta + tag;
            PlaybackAssets.LinkOrCopy(motion, tmpM);
            PlaybackAssets.LinkOrCopy(report, tmpR);
            File.WriteAllText(tmpS, $"{new FileInfo(motion).Length}|{motionSha}", Encoding.UTF8);
            File.Move(tmpM, cacheMotion, true);
            File.Move(tmpR, cacheReport, true);
            File.Move(tmpS, cacheMeta, true);
        }
        catch { /* Cache publish is best-effort; playback never fails if album is read-only */ }

        return cfg;
    }

    static void WriteScene(string job, JsonArray cast, int frames, ulong ticket)
    {
        var scene = new JsonObject
        {
            ["actors"] = cast,
            ["schema"] = 3,
            ["scope"] = "mixed_actor_mmd",
            ["actor_count"] = cast.Count,
            ["camera_anchor_slot"] = 1,
            ["duration_ms"] = 0,
            ["speed"] = 1,
            ["loop"] = false,
            ["clip_duration_seconds"] = (frames - 1) / 60.0,
            ["duration_seconds"] = (frames - 1) / 60.0,
            ["native_physics"] = true,
            ["physics_enabled"] = false,
            ["camera_mode"] = 0,
            ["camera_enabled"] = false,
            ["hide_scene_characters"] = false,
            ["wuwalive_body36"] = true,
            ["studio_ticket"] = ticket
        };
        Scene.ConfigureStage(scene, 0, true, 0);
        Scene.WriteActorsFile(job, scene);
        JsonData.Write(Path.Combine(job, "owned_mmd_config.json"), scene);
    }

    static async Task Prepare(string root, string job, string album, string file, int first, int second, ulong ticket, int mask, CancellationToken token)
    {
        var rigs = JsonData.ReadObject(Path.Combine(root, "rigs.json"));
        var registry = new CharacterRegistry(root);
        var works = new List<ActorWork>();
        int frames;
        using (var r = new BinaryReader(File.OpenRead(file)))
        {
            string magic = Tag(r); frames = r.ReadInt32();
            Require(frames >= 2 && frames <= 100000, "Invalid frame count");
            bool split = magic == "WLV1";
            if (!split) Require(magic == (second < 0 ? "WLS1" : "WLD1") && r.ReadInt32() == first && r.ReadInt32() == second, "Cast mismatch");
            else Require(second >= 0, "Solo slot mismatch");
            r.BaseStream.Seek(8L + 32L * frames, SeekOrigin.Current);
            Require(mask > 0 && mask <= (second < 0 ? 1 : 3), "Invalid native cast");
            for (int side = 0; side < (second < 0 ? 1 : 2); side++)
            {
                if ((mask & (1 << side)) == 0)
                {
                    if (!split) SkipBodyBlock(r, frames);
                    continue;
                }
                int id = side == 0 ? first : second;
                var rig = rigs[id.ToString()]?.AsObject() ?? throw new InvalidDataException("No native profile");
                int bones;
                if (split)
                {
                    using var part = new BinaryReader(File.OpenRead(Path.Combine(Path.GetDirectoryName(file)!, id + "-" + side + ".part")));
                    Require(Tag(part) == "WLP1" && part.ReadInt32() == id && part.ReadInt32() == side && part.ReadInt32() == frames, "Slot mismatch");
                    bones = ValidateRigBlock(part, frames, rig, registry);
                    Require(part.BaseStream.Position == part.BaseStream.Length, "Trailing part data");
                }
                else bones = ValidateRigBlock(r, frames, rig, registry);
                works.Add(new ActorWork(album, side, works.Count + 1, bones, rig));
            }
            Require(r.BaseStream.Position == r.BaseStream.Length, "Clip length");
        }
        var results = await Task.WhenAll(works.Select(w => CompileActorAsync(root, job, w, token)));
        var cast = new JsonArray();
        foreach (var cfg in results) cast.Add(cfg);
        WriteScene(job, cast, frames, ticket);
    }

    static async Task PrepareCast(string root, string job, string castFile, ulong ticket, CancellationToken token)
    {
        var rigs = JsonData.ReadObject(Path.Combine(root, "rigs.json"));
        var registry = new CharacterRegistry(root);
        var lines = File.ReadAllLines(castFile, Encoding.UTF8).Where(l => !string.IsNullOrWhiteSpace(l)).ToArray();
        Require(lines.Length >= 1 && lines.Length <= 6, "Invalid cast size");
        var works = new List<ActorWork>(lines.Length);
        int maxFrames = 0;
        for (int i = 0; i < lines.Length; i++)
        {
            var cols = lines[i].Split('\t');
            Require(cols.Length == 5, "Invalid cast row");
            int modelId = int.Parse(cols[0]);
            string album = cols[1];
            string clipFile = cols[2];
            int side = int.Parse(cols[3]);
            Require(side == 0 || side == 1, "Invalid clip side");
            var rig = rigs[modelId.ToString()]?.AsObject() ?? throw new InvalidDataException("No native profile");
            using var r = new BinaryReader(File.OpenRead(clipFile));
            string magic = Tag(r); int frames = r.ReadInt32();
            Require(frames >= 2 && frames <= 100000, "Invalid frame count");
            maxFrames = Math.Max(maxFrames, frames);
            bool split = magic == "WLV1";
            int first = -1, second = -1;
            if (!split)
            {
                first = r.ReadInt32(); second = r.ReadInt32();
                if (side == 0) Require((magic == "WLS1" && second < 0 || magic == "WLD1" && second >= 0) && first == modelId, "Cast mismatch");
                else Require(magic == "WLD1" && second >= 0 && second == modelId, "Cast mismatch");
            }
            r.BaseStream.Seek(8L + 32L * frames, SeekOrigin.Current);
            int bones;
            if (split)
            {
                using var part = new BinaryReader(File.OpenRead(Path.Combine(Path.GetDirectoryName(clipFile)!, modelId + "-" + side + ".part")));
                Require(Tag(part) == "WLP1" && part.ReadInt32() == modelId && part.ReadInt32() == side && part.ReadInt32() == frames, "Slot mismatch");
                bones = ValidateRigBlock(part, frames, rig, registry);
                Require(part.BaseStream.Position == part.BaseStream.Length, "Trailing part data");
            }
            else
            {
                if (side == 1) SkipBodyBlock(r, frames);
                bones = ValidateRigBlock(r, frames, rig, registry);
                if (side == 0 && second >= 0) SkipBodyBlock(r, frames);
                Require(r.BaseStream.Position == r.BaseStream.Length, "Clip length");
            }
            works.Add(new ActorWork(album, side, works.Count + 1, bones, rig));
        }
        var results = await Task.WhenAll(works.Select(w => CompileActorAsync(root, job, w, token)));
        var cast = new JsonArray();
        foreach (var cfg in results) cast.Add(cfg);
        WriteScene(job, cast, maxFrames, ticket);
    }

    static async Task Play(string root, string job, CancellationToken token)
    {
        var scene = new Scene(root);
        try
        {
            var state = await scene.LaunchAsync(job, token, true);
            Require(Contract.True(state, "loaded"), "The native scene did not open.");
            var live = Contract.S(state, "session_dir");
            while (!Scene.Finished(live) && !File.Exists(Path.Combine(live, "stop.flag")))
                await Task.Delay(100, token);
        }
        finally
        {
            await scene.FinishCurrentAsync();
        }
    }

    public static async Task<int> Main(string[] args)
    {
        if (args.Length < 1) return 2;
        bool isCast = args[0] is "check-cast" or "play-cast";
        bool isLegacy = args[0] is "check" or "play";
        if (isCast && args.Length != 5) return 2;
        if (isLegacy && args.Length != 8 && args.Length != 9) return 2;
        if (!isCast && !isLegacy) return 2;
        var root = Path.GetFullPath(args[1]); var job = Path.GetFullPath(args[2]);
        if (!string.Equals(Path.GetFullPath(AppContext.BaseDirectory).TrimEnd('\\'), root.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
            Environment.SetEnvironmentVariable("WWPOSER_REGION_OVERLAY", AppContext.BaseDirectory);
        var ticket = ulong.Parse(isCast ? args[4] : args[7]);
        try
        {
            using var cancelled = new CancellationTokenSource();
            using var watch = new Timer(_ =>
            {
                if (File.Exists(Path.Combine(job, "cancel.flag"))) cancelled.Cancel();
            }, null, 0, 100);
            if (isCast) await PrepareCast(root, job, args[3], ticket, cancelled.Token);
            else await Prepare(root, job, args[3], args[4], int.Parse(args[5]), int.Parse(args[6]), ticket, args.Length == 9 ? int.Parse(args[8]) : (int.Parse(args[6]) < 0 ? 1 : 3), cancelled.Token);
            if (args[0] is "check" or "check-cast")
            {
                new NativeGraphService(root).LoadEvidence(); var live = new Scene(root).StageScene(job, true, null);
                Require(File.Exists(Path.Combine(live, "wuwalive_body36.flag")), "Missing marker");
                Require(Scene.Config(live)["studio_ticket"]!.GetValue<ulong>() == ticket, "Ticket mismatch");
                Console.WriteLine(live);
                return 0;
            }
            cancelled.Token.ThrowIfCancellationRequested();
            await Play(root, job, cancelled.Token);
            return 0;
        }
        catch (Exception error)
        {
            File.WriteAllText(Path.Combine(job, "failure.txt"), error.ToString());
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }
}
