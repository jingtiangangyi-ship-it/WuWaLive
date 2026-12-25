using System;
using System.Collections.Generic;
using System.Globalization;
using System.Reflection;
using System.Reflection.Emit;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate long CrossBeginFn(IntPtr source, IntPtr sourceAsset, int sourceCount,
            IntPtr sourceIndices, IntPtr sourceParents, IntPtr sourcePose,
            IntPtr target, IntPtr targetAsset, int targetCount,
            IntPtr targetIndices, IntPtr targetParents, IntPtr targetPose, IntPtr sourceTips, IntPtr targetTips,
            int targetUpperNeck, int sourceUpperNeck);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int CrossControlFn(int operation, long generation);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int CrossSampleFn(long generation, IntPtr source, IntPtr asset, uint frame, IntPtr pose, int count);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int SoftRigFn(long generation, int count, IntPtr parents, IntPtr reference,
            IntPtr names, int nameBytes, int nativeCloth);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void SoftFrameFn(ref SoftFrame frame);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int SoftCompareFn(long generation, long serial, IntPtr pose, int count, IntPtr report);
        private static SoftCompareFn softCompare;

        [StructLayout(LayoutKind.Sequential)]
        private struct SoftFrame
        {
            internal long Generation, Serial;
            internal double X, Y, Z;
            internal float Qx, Qy, Qz, Qw, Sx, Sy, Sz, Delta;
            internal int Lod, Epoch, NativeCloth;
        }

        private static SoftRigFn softRig;
        private static SoftFrameFn softFrame;
        private static SoftBindings softApi;
        private static string softStatus = "UNBOUND";

        private static CrossBeginFn crossBegin;
        private static CrossControlFn crossControl;
        private static CrossSampleFn crossSample;
        private static CrossBindings crossApi;
        private static CrossIdleBindings crossIdleApi;
        private static CrossFaceBindings crossFaceApi;
        private static CrossFxBindings crossFxApi;
        private static string crossBindingStatus = "UNBOUND";
        private static string crossIdleStatus = "UNBOUND", crossFaceStatus = "UNBOUND", crossFxStatus = "UNBOUND";
        private static CrossPlayback cross;
        private static long crossFadeUntil;
        private static bool libraryNative;
        private static string crossExitReason;
        private static float libraryRate = 1f;

        public static void InitializeCrossAnim(IntPtr begin, IntPtr control, IntPtr sample)
        {
            crossBegin = (CrossBeginFn)Marshal.GetDelegateForFunctionPointer(begin, typeof(CrossBeginFn));
            crossControl = (CrossControlFn)Marshal.GetDelegateForFunctionPointer(control, typeof(CrossControlFn));
            crossSample = (CrossSampleFn)Marshal.GetDelegateForFunctionPointer(sample, typeof(CrossSampleFn));
        }

        public static void InitializeCrossSoftPhysics(IntPtr rig, IntPtr frame, IntPtr compare)
        {
            softCompare = (SoftCompareFn)Marshal.GetDelegateForFunctionPointer(compare, typeof(SoftCompareFn));
            softRig = (SoftRigFn)Marshal.GetDelegateForFunctionPointer(rig, typeof(SoftRigFn));
            softFrame = (SoftFrameFn)Marshal.GetDelegateForFunctionPointer(frame, typeof(SoftFrameFn));
        }

        public static string CrossSoftBindingStatus() { return softStatus; }

        public static string CrossAnimBindingStatus() { return crossBindingStatus; }
        public static string CrossIdleBindingStatus() { return crossIdleStatus; }
        public static string CrossFaceBindingStatus() { return crossFaceStatus; }
        public static string CrossFxBindingStatus() { return crossFxStatus; }

        public static string CrossEffectsBindingStatus()
        {
            if (crossIdleStatus == "PASS" && crossFaceStatus == "PASS" && crossPhysicsStatus == "PASS") return "PASS";
            return "Idle=" + crossIdleStatus + " Face=" + crossFaceStatus + " Physics=" + crossPhysicsStatus;
        }

        private static void BindCrossAnim(Assembly core, Assembly engine)
        {
            crossApi = null;
            try
            {
                crossApi = new CrossBindings(core, engine);
                crossBindingStatus = "PASS";
            }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                crossBindingStatus = Describe("CROSS_BIND_FAILED", error);
            }
            crossIdleApi = null;
            crossFaceApi = null;
            try { crossIdleApi = new CrossIdleBindings(engine, api.AnimationType.Assembly); crossIdleStatus = "PASS"; }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                crossIdleStatus = Describe("CROSS_IDLE_BIND_FAILED", error);
            }
            try { crossFaceApi = new CrossFaceBindings(engine); crossFaceStatus = "PASS"; }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                crossFaceStatus = Describe("CROSS_FACE_BIND_FAILED", error);
            }
            crossFxApi = null;
            try { crossFxApi = new CrossFxBindings(engine, core, api.AnimationType.Assembly); crossFxStatus = "PASS"; }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                crossFxStatus = Describe("CROSS_FX_BIND_FAILED", error);
            }
            BindCrossPhysics(api.AnimationType.Assembly, engine);
            softApi = null;
            try { softApi = new SoftBindings(engine); softStatus = "PASS"; }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                softStatus = Describe("CROSS_SOFT_BIND_FAILED", error);
            }
        }

        private static bool HandleCrossPlay(string path, Config config)
        {
            if (path == null || !path.StartsWith("X|", StringComparison.Ordinal)) return false;
            string[] parts = path.Substring(2).Split('\t');
            int role;
            if (parts.Length != 4 || !int.TryParse(parts[0], NumberStyles.None, CultureInfo.InvariantCulture, out role)
                || role <= 0 || !UsableAssetPath(parts[1]) || !UsableAssetPath(parts[2]))
            {
                lastError = "CROSS_INVALID_REQUEST";
                return true;
            }
            string asset = parts[3];
            bool restricted = asset.StartsWith("K|", StringComparison.Ordinal);
            bool sequence = restricted || asset.StartsWith("S|", StringComparison.Ordinal);
            if (sequence) asset = asset.Substring(2);
            if (restricted && !RestrictedIdles.Contains(asset, role))
            {
                lastError = "RESTRICTED_ASSET_DENIED";
                return true;
            }
            if (restricted && !api.CanValidateRestrictedIdle)
            {
                lastError = api.SetSkipNotifies == null ? "SKIP_NOTIFIES_UNAVAILABLE" : "ROOT_MOTION_VALIDATION_UNAVAILABLE";
                return true;
            }
            if (!UsableAssetPath(asset))
            {
                lastError = "CROSS_INVALID_ASSET";
                return true;
            }
            if (crossApi == null || crossBegin == null || crossControl == null || crossSample == null)
            {
                lastError = crossApi == null ? crossBindingStatus : "CROSS_BRIDGE_UNAVAILABLE";
                return true;
            }
            if (!UsableAssetPath(player.SkeletonPath)) { lastError = "CROSS_TARGET_SKELETON_UNAVAILABLE"; return true; }
            if (string.Equals(player.SkeletonPath, parts[1], StringComparison.OrdinalIgnoreCase))
            {
                lastError = "CROSS_REQUIRES_DIFFERENT_SKELETON";
                return true;
            }
            object resource = api.ResourceSystem();
            if (resource == null) { lastError = "RESOURCE_SYSTEM_UNAVAILABLE"; return true; }
            int fill = crossControl(19, 0);
            if (fill != 1)
            {
                lastError = fill == -1 ? "CROSS_UNLOADING" : fill == -2 ? "CROSS_FILL_SIG_UNAVAILABLE" :
                    fill == -3 ? "CROSS_FILL_PEERHOST_UNAVAILABLE" :
                    fill == -4 ? "CROSS_FILL_CAMERA_PENDING" : "CROSS_FILL_UNAVAILABLE";
                return true;
            }
            StopCross("SWITCH_ACTION", true, true);
            crossExitReason = null;
            libraryNative = false;
            CancelLoad(ref pending);
            ClearActionSource();
            StopBodyMontage();
            StopFace();
            SetCinemaRest(false);
            cross = new CrossPlayback(resource, role, parts[1], parts[2], asset, sequence, restricted, config.Loop, clockMs());
            cross.Target = player;
            cross.TargetEval = crossApi.AcquireTargetEval(player.MeshComponent);
            crossControl(5, 0);
            Trace("CROSS_START source=" + role + " target=" + player.Role + " asset=" + asset);
            if (crossIdleApi != null)
            {
                cross.Idle = crossIdleApi.Acquire(player);
                if (cross.Idle != null) cross.Idle.Suppress();
                else Trace("CROSS_IDLE_TARGET_UNAVAILABLE role=" + player.Role);
            }
            else Trace(crossIdleStatus);
            if (crossPhysicsApi != null) cross.Physics = new CrossPhysicsState(crossPhysicsApi, player);
            else Trace(crossPhysicsStatus);
            cross.Mesh.Start(crossApi, resource);
            cross.Animation.Start(crossApi, resource);
            return true;
        }

        private static void UpdateCross(bool crossFxEnabled, float deltaMs, bool automatic)
        {
            CrossPlayback state = cross;
            if (state == null) return;
            if (!TargetMatches(state.Target)) { CrossFail("CROSS_TARGET_CHANGED"); return; }
            if (state.TargetEval != null) state.TargetEval.Maintain();
            if (state.Idle != null) state.Idle.Suppress();
            if (state.Physics != null) state.Physics.Maintain(state.Idle != null && state.Idle.CleanupComplete, state.Generation);
            if (state.Generation == 0)
            {
                if (clockMs() - state.Started > LoadTimeoutMs) { CrossFail("CROSS_LOAD_TIMEOUT"); return; }
                if (state.Mesh.Failed || state.Animation.Failed) { CrossFail("CROSS_LOAD_FAILED"); return; }
                object mesh = state.Mesh.ReadyAsset, animation = state.Animation.ReadyAsset;
                if (mesh == null || animation == null || clockMs() < crossFadeUntil) return;
                if (!ValidObject(mesh) || !ValidObject(animation) || !crossApi.MeshType.IsInstanceOfType(mesh)
                    || !state.Animation.Type.IsInstanceOfType(animation))
                {
                    CrossFail("CROSS_INVALID_LOADED_ASSET");
                    return;
                }
                object skeleton = api.AssetSkeleton(animation);
                if (!ValidSkeleton(skeleton) || !SameObject(api.MeshSkeleton(mesh), skeleton)
                    || !string.Equals(api.SkeletonPathName(skeleton), state.Skeleton, StringComparison.OrdinalIgnoreCase))
                {
                    CrossFail("CROSS_SOURCE_SKELETON_MISMATCH");
                    return;
                }
                string reject = ValidateProxyAnimation(animation, state.Sequence, state.Restricted, state.Skeleton, skeleton);
                if (reject != null) { CrossFail(reject); return; }
                object context = api.NativeActor(player.Actor);
                if (!ValidObject(context)) { CrossFail("CROSS_WORLD_CONTEXT_UNAVAILABLE"); return; }
                state.Owner = crossApi.SpawnOwner(context);
                if (!ValidObject(state.Owner)) { CrossFail("CROSS_PROXY_CREATE_FAILED"); return; }
                state.Proxy = crossApi.ConfigureOwner(state.Owner, mesh);
                if (!ValidObject(state.Proxy)) { CrossFail("CROSS_PROXY_MESH_FAILED"); return; }
                string sourceError, targetError;
                CrossRigData source = crossApi.ReadRig(state.Proxy, out sourceError);
                CrossRigData target = crossApi.ReadRig(player.MeshComponent, out targetError);
                if (source == null || target == null)
                {
                    Trace("CROSS_RIG_REJECT source=" + sourceError + " target=" + targetError);
                    CrossFail("CROSS_RIG_UNAVAILABLE");
                    return;
                }
                state.SourceTipNames = source.TipNames;
                state.Generation = PublishCross(source, mesh, state.Proxy, target);
                if (state.Generation <= 0) { CrossFail("CROSS_RIG_UNAVAILABLE"); return; }
                if (softApi != null && softRig != null && softFrame != null)
                {
                    try { state.SoftPlanned = softApi.Configure(state, target); }
                    catch (TargetInvocationException error) { Trace(Describe("CROSS_SOFT_RIG_UNAVAILABLE", error)); }
                }
                Trace("CROSS_SOFT_RIG gen=" + state.Generation + " role=" + state.Target.Role
                    + " bones=" + target.Count + " planned=" + crossControl(21, state.Generation)
                    + " skipped=" + crossControl(22, state.Generation) + " binding=" + softStatus
                    + " bridge=" + (softRig != null && softFrame != null));
                Trace("CROSS_HAND_TOPOLOGY source="+state.Role+" target="+player.Role
                    +" source_distal="+source.DistalCount+" target_distal="+target.DistalCount+" sample_bones=62");
                state.Ratio = target.Height / source.Height;
                state.Launched = clockMs();
                state.Length = api.SequenceLength(animation);
                if (!(state.Length > 0f) || float.IsInfinity(state.Length))
                {
                    CrossFail("CROSS_INVALID_DURATION");
                    return;
                }
                state.PoseEnd = state.Sequence ? state.Length : api.BodyPoseEnd(animation, state.Length, state.Skeleton);
                state.EndWindow = state.Sequence ? .035f : Math.Max(.035f, crossApi.BlendOutTime(animation));
                state.Node = crossApi.StartAnimation(state.Proxy, animation, state.Mode == 1, libraryRate);
                if (!ValidObject(state.Node)) { CrossFail("CROSS_PROXY_PLAY_REJECTED"); return; }
                state.Asset = animation;
                state.SourceMesh = mesh;
                TraceCross(state, "LAUNCHED");
                return;
            }
            if (!ValidObject(state.Owner) || !ValidObject(state.Proxy) || !ValidObject(state.Node)
                || !crossApi.PlaybackMatches(state.Proxy, state.Node, state.Asset))
            {
                CrossFail("CROSS_PROXY_LOST");
                return;
            }
            if (state.SoftPlanned)
            {
                try { softApi.Publish(state, deltaMs); }
                catch (TargetInvocationException error)
                {
                    Trace(Describe("CROSS_SOFT_FRAME_UNAVAILABLE", error));
                    state.SoftPlanned = false;
                }
            }
            if (!state.Paused && !state.HeldEnd) crossApi.Sample(state);
            if(primaryFreeze==state){
                PauseCross(state,true);
                primaryFreeze=null;
            }
            int status = crossControl(4, state.Generation);
            if (status < 0) { StopCross("UNLOAD", false); return; }
            if (status == 0) { CrossFail("CROSS_GENERATION_LOST"); return; }
            float position = crossApi.GetPosition(state.Proxy);
            bool playing = crossApi.IsPlaying(state.Proxy);
            if (state.Mode != 1 && !state.Paused && (state.Sampled || status >= 2) && !playing
                && position >= state.PoseEnd - Math.Min(state.EndWindow, state.PoseEnd * 0.1f))
            {
                state.Paused = state.HeldEnd = true;
                // Automatic playback has 300 ms and 1800 ms cadences. Retain
                // the displayed pose until the next command, with a bounded timeout.
                state.HandoffUntil = clockMs() + (automatic ? 2300 : 400);
                crossControl(9, state.Generation);
                crossApi.Rate(state.Proxy, 0f);
                TraceCross(state, "HELD_END");
                status = crossControl(4, state.Generation);
            }
            if (state.HeldEnd && state.Mode == 0 && clockMs() >= state.HandoffUntil)
            {
                StopCross("FINISHED", true);
                return;
            }
            if (status == 4) { CrossFail("CROSS_SOURCE_STALE"); return; }
            if (status >= 2 && !state.Sampled)
            {
                state.Sampled = true;
                Trace("CROSS_PROXY_FIRST_SAMPLE source=" + state.Role + " engine_frame=" + state.SourceFrame
                    + " elapsed_ms=" + (clockMs() - state.Started));
            }
            if (status >= 3 && !state.Written)
            {
                state.Written = true;
                Trace("CROSS_TARGET_FIRST_WRITE source=" + state.Role + " target=" + player.Role
                    + " H_ratio=" + state.Ratio.ToString("F4", CultureInfo.InvariantCulture)
                    + " elapsed_ms=" + (clockMs() - state.Started));
            }
            if (!state.Written && clockMs() - state.Launched > 3000) { CrossFail("CROSS_FIRST_FRAME_TIMEOUT"); return; }
            if (!state.Written && !state.WaitLogged && clockMs() - state.Launched > 500)
            {
                state.WaitLogged = true;
                TraceCross(state, "TARGET_WAIT");
            }
            if (!state.Paused && !playing && state.Written)
            {
                CrossFail("CROSS_PROXY_STOPPED_EARLY");
                return;
            }
            if (state.Written)
            {
                if (crossFxEnabled && crossFxApi != null)
                {
                    if (state.Fx == null) state.Fx = crossFxApi.Acquire(state, player);
                    if (state.Fx != null) state.Fx.Tick(position, state.Length, state.Paused, state.HeldEnd, libraryRate);
                }
                else if (state.Fx != null)
                {
                    state.Fx.Dispose();
                    state.Fx = null;
                }
            }
        }

        private static void TraceCross(CrossPlayback state, string phase)
        {
            if (state.Generation <= 0 || !ValidObject(state.Proxy)) return;
            int rejected = crossControl(12, state.Generation);
            string detail = rejected >= 1000 && rejected < 1000+CrossBindings.BoneNames.Length
                ? "TARGET_ROTATION:"+CrossBindings.BoneNames[rejected-1000]
                : rejected > 0 && rejected <= CrossBindings.BoneNames.Length
                ? CrossBindings.BoneNames[rejected - 1] : rejected == -1 ? "ASSET" :
                  rejected == -2 ? "LOCAL_ARRAY" : rejected == -3 ? "COMPONENT_ARRAY" :
                  rejected == -4 ? "COLLAPSED_FINGER_SEGMENT" :
                  rejected == -5 ? "DISTAL_FINGER_SAMPLE" : rejected == -6 ? "TARGET_ASSET" :
                  rejected == -7 ? "TARGET_LOCAL_ARRAY" : rejected == -8 ? "TARGET_OUTPUT_DESCRIPTOR" :
                  rejected == -9 ? "TARGET_OUTPUT_NOT_FILLED" : rejected == -10 ? "TARGET_RETARGET_INPUT" : "NONE";
            Trace("CROSS_DIAG phase=" + phase + " gen=" + state.Generation + " role=" + state.Role + " "
                + crossApi.PlaybackDiagnostic(state.Proxy)
                + " length=" + state.Length + " pose_end=" + state.PoseEnd + " end_window=" + state.EndWindow
                + crossApi.TargetEvalDiagnostic(player.MeshComponent)
                + " source_fill=" + crossControl(10, state.Generation)
                + " samples=" + crossControl(11, state.Generation)
                + " source_pose_delta_mdeg=" + crossControl(14, state.Generation)
                + " target_fill=" + crossControl(13, state.Generation) + " reject=" + detail);
        }

        private static string ValidateProxyAnimation(object asset, bool sequence, bool restricted, string skeletonPath, object skeleton)
        {
            if (restricted)
            {
                if (api.ForcesFlight(asset)) return "ROOT_MOTION_FORCE_FLY";
                return null;
            }
            // Proxy and Studio actors always enforce KuroSkipAnimNotifies=true; allow harmless camera shake notifies.
            string notify = FindUnsafeNotify(asset, true);
            if (notify != null) return "UNSAFE_ANIM_NOTIFY: " + notify;
            if (sequence) return null;
            object tracks = api.SlotTracks(asset);
            int count = tracks == null ? 0 : api.TrackCount(tracks);
            if (count == 0) return "CROSS_EMPTY_MONTAGE";
            for (int i = 0; i < count; ++i)
            {
                object track = api.TrackAt(tracks, i);
                if (track == null) return "CROSS_INVALID_MONTAGE_TRACK";
                string slot = api.SlotName(track);
                if (slot != "DefaultSlot" && slot != "UpperLayerSlot") return "CROSS_UNSUPPORTED_MONTAGE_SLOT";
                object trackData = api.AnimTrack(track);
                object segments = trackData == null ? null : api.Segments(trackData);
                int length = segments == null ? 0 : api.SegmentCount(segments);
                if (length == 0) return "CROSS_EMPTY_MONTAGE_TRACK";
                for (int n = 0; n < length; ++n)
                {
                    object segment = api.SegmentAt(segments, n);
                    object clip = segment == null ? null : api.AnimReference(segment);
                    if (!ValidObject(clip) || !api.SimpleSequenceType.IsInstanceOfType(clip))
                        return "CROSS_INVALID_MONTAGE_SEGMENT";
                    if (!SameObject(api.AssetSkeleton(clip), skeleton) && !IsSharedTransition(clip, slot, skeletonPath))
                        return "CROSS_SEGMENT_SKELETON_MISMATCH";
                    notify = FindUnsafeNotify(clip, true);
                    if (notify != null) return "UNSAFE_ANIM_NOTIFY: " + notify;
                }
            }
            return null;
        }

        private static void PauseCross(CrossPlayback state, bool value)
        {
            if (!ValidObject(state.Proxy)) return;
            if (!value && state.HeldEnd)
            {
                crossApi.Restart(state.Proxy, state.Node);
                state.HeldEnd = false;
            }
            if (!value) ++state.SoftEpoch;
            state.Paused = value;
            crossApi.Rate(state.Proxy, value ? 0f : libraryRate);
            crossControl(value ? 2 : 3, state.Generation);
        }

        private static void SetLibraryRate(string value)
        {
            float rate;
            if (!float.TryParse(value, NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out rate)
                || !(rate >= 0.25f && rate <= 2f)) return;
            ApplyLibraryRate(rate);
        }

        private static void PollLibraryRate()
        {
            if (crossControl == null) return;
            int percent = crossControl(8, 0);
            if (percent < 25 || percent > 200) return;
            float rate = percent / 100f;
            if (libraryRate != rate) ApplyLibraryRate(rate);
        }

        private static void ApplyLibraryRate(float rate)
        {
            libraryRate = rate;
            if (cross != null && ValidObject(cross.Proxy) && !cross.Paused) crossApi.Rate(cross.Proxy, rate);
            if (crossApi != null && libraryNative && activeMontage != null)
                crossApi.MontageRate.Invoke(montageOwner, new object[] { activeMontage, rate });
        }

        private static void CrossFail(string reason)
        {
            if (cross != null) TraceCross(cross, reason);
            StopCross(reason, true);
            lastError = reason;
        }

        private static void StopCross(string reason, bool fade, bool nextProxy = false)
        {
            CrossPlayback state = cross;
            if (state == null) return;
            bool handoff = fade && state.Written && (reason == "SWITCH_ACTION" || reason == "FINISHED" ||
                (reason == "STOP" && state.HeldEnd));
            crossControl(handoff ? (nextProxy ? 35 : 34) : fade ? 1 : 7, state.Generation);
            crossFadeUntil = !handoff && fade && state.Written ? clockMs() + 150 : 0;
            cross = null;
            try
            {
                try
                {
                    try { state.Mesh.Cancel(state.Resource); }
                    finally { state.Animation.Cancel(state.Resource); }
                }
                finally
                {
                    try
                    {
                        if (state.Face != null) state.Face.Restore();
                        if (morphId == 0) RestoreBlink();
                    }
                    finally
                    {
                        try
                        {
                            try { if (state.Physics != null) state.Physics.Restore(); }
                            finally { if (state.TargetEval != null) state.TargetEval.Restore(); }
                        }
                        finally { if (state.Idle != null) state.Idle.Restore(); }
                    }
                }
            }
            finally
            {
                try
                {
                    if (state.Fx != null)
                    {
                        state.Fx.Dispose();
                        state.Fx = null;
                    }
                }
                finally
                {
                    try { crossApi.DestroyOwner(state.Owner, state.Proxy); }
                    finally
                    {
                        crossControl(6, 0);
                        crossExitReason = reason;
                        Trace("CROSS_EXIT source=" + state.Role + " target=" + player.Role + " reason=" + reason);
                    }
                }
            }
        }

        private static long PublishCross(CrossRigData source, object mesh, object proxy, CrossRigData target, object guestComponent=null, object guestMesh=null, CrossBeginFn pair=null)
        {
            if (source == null || target == null) return 0;
            // Each primitive array contains indices, parents and packed 48-byte FTransforms.
            GCHandle s = GCHandle.Alloc(source.Words, GCHandleType.Pinned);
            try
            {
                GCHandle t = GCHandle.Alloc(target.Words, GCHandleType.Pinned);
                try
                {
                    IntPtr sp = s.AddrOfPinnedObject(), tp = t.AddrOfPinnedObject();
                    int stride = CrossBindings.BoneNames.Length * sizeof(int);
                    return (pair??(guestComponent==null?crossBegin:guestBegin))(api.NativePointer(proxy), api.NativePointer(mesh), source.Count,
                        sp, IntPtr.Add(sp, stride), IntPtr.Add(sp, stride * 2),
                        api.NativePointer(guestComponent??player.MeshComponent), api.NativePointer(guestMesh??player.Mesh), target.Count,
                        tp, IntPtr.Add(tp, stride), IntPtr.Add(tp, stride * 2),
                        IntPtr.Add(sp, stride * 14), IntPtr.Add(tp, stride * 14), target.UpperNeck, source.UpperNeck);
                }
                finally { t.Free(); }
            }
            finally { s.Free(); }
        }

        private sealed class SoftBindings
        {
            private readonly MethodInfo localRef, world, frameCount;
            private readonly MethodInfo rotationDouble, translationDouble, scaleDouble;
            private readonly FieldInfo[] doubleXyz;
            private readonly Func<object, bool> clothEnabled;

            internal SoftBindings(Assembly engine)
            {
                Type mesh = BoneType(engine, "USkeletalMeshComponent"), boneName = BoneType(engine, "FName");
                Type transform = BoneType(engine, "FTransform"), transformDouble = BoneType(engine, "FTransformDouble");
                Type vector = BoneType(engine, "FVector"), vectorDouble = BoneType(engine, "FVectorDouble"), quaternion = BoneType(engine, "FQuat");
                localRef = CrossBindings.StaticMethod(BoneType(engine, "UKuroAnimLibrary"), "GetDefaultBoneLocalPoseByName",
                    transform, mesh, boneName.MakeByRefType());
                world = BoneMethod(mesh, "D_K2_GetComponentToWorld", transformDouble);
                frameCount = CrossBindings.StaticMethod(BoneType(engine, "UKismetSystemLibrary"), "GetFrameCount", typeof(long));
                clothEnabled = GameApi.Read<bool>(BoneProperty(mesh, "bEnableKuroClothSimulation", typeof(bool), false));
                rotationDouble = BoneMethod(transformDouble, "GetRotation", quaternion);
                translationDouble = BoneMethod(transformDouble, "GetLocation", vectorDouble);
                scaleDouble = BoneMethod(transformDouble, "GetScale3D", vector);
                doubleXyz = new[] { BoneField(vectorDouble, "X", typeof(double)), BoneField(vectorDouble, "Y", typeof(double)),
                    BoneField(vectorDouble, "Z", typeof(double)) };
            }

            internal HandWorld ReadHandWorld(object mesh)
            {
                object transform=world.Invoke(mesh,null);
                object pos=translationDouble.Invoke(transform,null),rot=rotationDouble.Invoke(transform,null);
                object sz=scaleDouble.Invoke(transform,null);
                return new HandWorld {
                    X=(double)doubleXyz[0].GetValue(pos),Y=(double)doubleXyz[1].GetValue(pos),Z=(double)doubleXyz[2].GetValue(pos),
                    Qx=(float)crossApi.xyzw[0].GetValue(rot),Qy=(float)crossApi.xyzw[1].GetValue(rot),
                    Qz=(float)crossApi.xyzw[2].GetValue(rot),Qw=(float)crossApi.xyzw[3].GetValue(rot),
                    Sx=(float)crossApi.xyz[0].GetValue(sz),Sy=(float)crossApi.xyz[1].GetValue(sz),Sz=(float)crossApi.xyz[2].GetValue(sz)
                };
            }

            internal bool Configure(CrossPlayback state, CrossRigData target)
            {
                object mesh = state.Target.MeshComponent;
                int n = (int)crossApi.count.Invoke(mesh, null);
                if (n != target.Count || n <= 0 || n > 4096) return false;
                var names = new StringBuilder();
                var parents = new int[n];
                var refs = new float[n * 12];
                state.ReadbackNames = new object[n];
                state.ReadbackPose = new float[n * 12];
                for (int i = 0; i < n; ++i)
                {
                    object bone = crossApi.boneName.Invoke(mesh, new object[] { i });
                    state.ReadbackNames[i] = bone;
                    string text = bone.ToString();
                    if (text.Length == 0 || text.IndexOf((char)0) >= 0) return false;
                    names.Append(text.ToLowerInvariant()).Append((char)0);
                    parents[i] = i == 0 ? -1 : (int)crossApi.index.Invoke(mesh, new[] { crossApi.parent.Invoke(mesh, new[] { bone }) });
                    if (i != 0 && (parents[i] < 0 || parents[i] >= i)) return false;
                    object pose = localRef.Invoke(null, new[] { mesh, bone });
                    CrossBindings.CopyValues(crossApi.xyzw, crossApi.rotation.Invoke(pose, null), refs, i * 12);
                    CrossBindings.CopyValues(crossApi.xyz, crossApi.location.Invoke(pose, null), refs, i * 12 + 4);
                    CrossBindings.CopyValues(crossApi.xyz, crossApi.scale.Invoke(pose, null), refs, i * 12 + 8);
                }
                // Compare reference translations on stable body landmarks before sharing the index domain.
                var component = new float[CrossBindings.BoneNames.Length * 12];
                Buffer.BlockCopy(target.Words, CrossBindings.BoneNames.Length * 2 * sizeof(int), component, 0, component.Length * sizeof(float));
                foreach (int slot in new[] { 2, 6, 9, 16 })
                {
                    int bone = target.Words[slot], p = target.Words[CrossBindings.BoneNames.Length + slot];
                    if (p < 0 || parents[bone] != target.Words[p] || !ReferencePositionMatches(refs, bone, component, slot, p))
                    {
                        Trace("CROSS_SOFT_REF_MISMATCH slot=" + slot);
                        return false;
                    }
                }
                byte[] encoded = Encoding.UTF8.GetBytes(names.ToString());
                var a = GCHandle.Alloc(parents, GCHandleType.Pinned);
                var b = GCHandle.Alloc(refs, GCHandleType.Pinned);
                var c = GCHandle.Alloc(encoded, GCHandleType.Pinned);
                try
                {
                    return softRig(state.Generation, n, a.AddrOfPinnedObject(), b.AddrOfPinnedObject(),
                        c.AddrOfPinnedObject(), encoded.Length, clothEnabled(mesh) ? 1 : 0) > 0;
                }
                finally { c.Free(); b.Free(); a.Free(); }
            }

            private static bool ReferencePositionMatches(float[] locals, int bone, float[] cs, int slot, int parent)
            {
                int b = bone * 12, p = parent * 12, c = slot * 12;
                float x = locals[b + 4] * cs[p + 8], y = locals[b + 5] * cs[p + 9], z = locals[b + 6] * cs[p + 10];
                float qx = cs[p], qy = cs[p + 1], qz = cs[p + 2], w = cs[p + 3];
                float tx = 2f * (qy * z - qz * y), ty = 2f * (qz * x - qx * z), tz = 2f * (qx * y - qy * x);
                x += cs[p + 4] + w * tx + qy * tz - qz * ty - cs[c + 4];
                y += cs[p + 5] + w * ty + qz * tx - qx * tz - cs[c + 5];
                z += cs[p + 6] + w * tz + qx * ty - qy * tx - cs[c + 6];
                return x * x + y * y + z * z < 0.0625f;
            }

            private static void ReadBack(CrossPlayback state, object mesh, long serial)
            {
                uint frame = crossApi.readPoseFrame(mesh);
                for (int i = 0; i < state.ReadbackNames.Length; ++i)
                    crossApi.readSocket(mesh, state.ReadbackNames[i], state.ReadbackPose, i * 12);
                if (crossApi.readPoseFrame(mesh) != frame) return;
                var report = new int[23];
                var data = GCHandle.Alloc(state.ReadbackPose, GCHandleType.Pinned);
                var result = GCHandle.Alloc(report, GCHandleType.Pinned);
                int status;
                try
                {
                    status = softCompare(state.Generation, serial, data.AddrOfPinnedObject(),
                        state.ReadbackNames.Length, result.AddrOfPinnedObject());
                }
                finally { result.Free(); data.Free(); }
                string prefix = "CROSS_SOFT_READBACK gen=" + state.Generation + " serial=" + serial
                    + " target_frame=" + frame + " status=" + status;
                if (status != 1) { Trace(prefix); return; }
                Trace(prefix + " lag=" + report[0] + " body_error_milli=" + report[1]
                    + " changed/fillMiss/invalid/kept/reverted/other/peak_mdeg"
                    + " hair=" + Group(report, 2) + " skirt=" + Group(report, 9) + " ribbon_tail=" + Group(report, 16));
            }

            private static string Group(int[] report, int offset)
            {
                var values = new StringBuilder();
                for (int j = 0; j < 7; ++j)
                {
                    if (j > 0) values.Append('/');
                    values.Append(report[offset + j]);
                }
                return values.ToString();
            }

            internal void Publish(CrossPlayback state, float deltaMs)
            {
                // The head-rotation hook also receives zero from SnapSightToTarget.
                // The pinned mscorlib does not expose Single.IsFinite.
                if (float.IsNaN(deltaMs) || float.IsInfinity(deltaMs) || deltaMs <= 0.001f) return;
                float deltaSeconds = deltaMs * 0.001f;
                long serial = (long)frameCount.Invoke(null, null);
                if (serial <= state.SoftSerial) return;
                object mesh = state.Target.MeshComponent;
                long elapsed = clockMs() - state.Launched;
                if (softCompare != null && state.Written && !state.Paused && elapsed >= state.NextReadback && elapsed < 3000)
                {
                    // Keep only a few startup samples. Each poll reads every bone socket.
                    state.NextReadback = elapsed + 1000;
                    ReadBack(state, mesh, serial);
                }
                object transform = world.Invoke(mesh, null);
                object pos = translationDouble.Invoke(transform, null), rot = rotationDouble.Invoke(transform, null);
                object sz = scaleDouble.Invoke(transform, null);
                var frame = new SoftFrame {
                    Generation = state.Generation, Serial = serial, Delta = deltaSeconds, Epoch = state.SoftEpoch,
                    X = (double)doubleXyz[0].GetValue(pos), Y = (double)doubleXyz[1].GetValue(pos), Z = (double)doubleXyz[2].GetValue(pos),
                    Qx = (float)crossApi.xyzw[0].GetValue(rot), Qy = (float)crossApi.xyzw[1].GetValue(rot),
                    Qz = (float)crossApi.xyzw[2].GetValue(rot), Qw = (float)crossApi.xyzw[3].GetValue(rot),
                    Sx = (float)crossApi.xyz[0].GetValue(sz), Sy = (float)crossApi.xyz[1].GetValue(sz), Sz = (float)crossApi.xyz[2].GetValue(sz),
                    Lod = (int)crossApi.predictedLod.Invoke(mesh, null), NativeCloth = clothEnabled(mesh) ? 1 : 0
                };
                softFrame(ref frame);
                state.SoftSerial = serial;
                state.SoftDeltaMs = deltaMs;
            }
        }

        private sealed class CrossRigData
        {
            internal readonly int Count;
            internal readonly int[] Words;
            internal float Height;
            internal int DistalCount;
            internal int UpperNeck = -1;
            internal readonly object[] TipNames = new object[8];
            internal CrossRigData(int count)
            {
                Count = count;
                Words = new int[CrossBindings.BoneNames.Length * 14 + 8 * 13];
            }
        }

        private sealed class CrossPlayback
        {
            internal readonly object Resource;
            internal readonly int Role;
            internal readonly string Skeleton, Path;
            internal readonly bool Sequence, Restricted;
            internal readonly long Started;
            internal readonly CrossLoad Mesh, Animation;
            internal int Mode;
            internal long Generation, Launched, HandoffUntil;
            internal float Length, Ratio, PoseEnd, EndWindow;
            internal bool Paused, HeldEnd, Sampled, Written, WaitLogged;
            internal object Owner, Proxy, Node, Asset, SourceMesh;
            // A standalone presentation actor has no gameplay entity or player animation controller.
            internal object StudioOwner;
            internal long GripTicket { get { return StudioOwner == null ? Generation : -Generation; } }
            internal uint SourceFrame;
            internal readonly float[] SamplePose = new float[(CrossBindings.BoneNames.Length + 8) * 12];
            internal object[] SourceTipNames;
            internal Player Target;
            internal CrossTargetEvalState TargetEval;
            internal CrossIdleState Idle;
            internal CrossPhysicsState Physics;
            internal bool SoftPlanned;
            internal long SoftSerial;
            internal long NextReadback = 500;
            internal object[] ReadbackNames;
            internal float[] ReadbackPose;
            internal int SoftEpoch;
            internal float SoftDeltaMs;
            internal CrossFaceState Face;
            internal CrossFxState Fx;

            internal CrossPlayback(object resource, int role, string skeleton, string mesh, string path,
                bool sequence, bool restricted, int mode, long started)
            {
                Resource = resource; Role = role; Skeleton = skeleton; Path = path;
                Sequence = sequence; Restricted = restricted; Mode = mode; Started = started;
                Mesh = new CrossLoad(crossApi.MeshType, mesh);
                Animation = new CrossLoad(sequence ? api.SimpleSequenceType : api.MontageType, path);
            }
        }

        private sealed class CrossTargetEvalState
        {
            private readonly object mesh;
            private readonly IntPtr meshPointer;
            private readonly PropertyInfo enableShear, forceShears, maybeShear;
            private readonly bool hadEnable, origEnable, hadForce, origForce, hadMaybe, origMaybe;
            private bool restored;
            private int users=1;
            internal CrossTargetEvalState Share(){++users;return this;}

            internal CrossTargetEvalState(object mesh, PropertyInfo enableShear, PropertyInfo forceShears, PropertyInfo maybeShear)
            {
                this.mesh = mesh;
                meshPointer = api.NativePointer(mesh);
                this.enableShear = enableShear;
                this.forceShears = forceShears;
                this.maybeShear = maybeShear;
                if (enableShear != null) { hadEnable = true; origEnable = (bool)enableShear.GetValue(mesh, null); }
                if (forceShears != null) { hadForce = true; origForce = (bool)forceShears.GetValue(mesh, null); }
                if (maybeShear != null) { hadMaybe = true; origMaybe = (bool)maybeShear.GetValue(mesh, null); }
                Maintain();
            }

            internal void Maintain()
            {
                if (restored || !ValidObject(mesh) || api.NativePointer(mesh) != meshPointer) return;
                if (hadEnable && (bool)enableShear.GetValue(mesh, null)) enableShear.SetValue(mesh, false, null);
                if (hadForce && (bool)forceShears.GetValue(mesh, null)) forceShears.SetValue(mesh, false, null);
                if (hadMaybe && (bool)maybeShear.GetValue(mesh, null)) maybeShear.SetValue(mesh, false, null);
            }

            internal void Restore()
            {
                if (restored || --users!=0) return;
                restored = true;
                if (!ValidObject(mesh) || api.NativePointer(mesh) != meshPointer) return;
                if (hadEnable && (bool)enableShear.GetValue(mesh, null) != origEnable) enableShear.SetValue(mesh, origEnable, null);
                if (hadForce && (bool)forceShears.GetValue(mesh, null) != origForce) forceShears.SetValue(mesh, origForce, null);
                if (hadMaybe && (bool)maybeShear.GetValue(mesh, null) != origMaybe) maybeShear.SetValue(mesh, origMaybe, null);
            }
        }

        private sealed class CrossLoad
        {
            private static readonly object Closed = new object(), Invalid = new object();
            internal readonly Type Type;
            private readonly string path;
            private int id;
            private object result;

            internal CrossLoad(Type type, string path)
            {
                Type = type; this.path = path; id = api.InvalidLoadId;
            }

            internal void Start(CrossBindings binding, object resource, MethodInfo loader = null)
            {
                Type callbackType = typeof(Action<,>).MakeGenericType(Type, typeof(string));
                MethodInfo complete = typeof(CrossLoad).GetMethod("Complete").MakeGenericMethod(Type);
                var callback = Delegate.CreateDelegate(callbackType, this, complete);
                id = binding.LoadAsset(Type, resource, path, callback, loader);
                if (id == api.InvalidLoadId) Interlocked.CompareExchange(ref result, Invalid, null);
            }

            public void Complete<T>(T value, string callbackPath) where T : class
            {
                object installed = value == null || !string.Equals(path, callbackPath, StringComparison.OrdinalIgnoreCase)
                    ? Invalid : (object)value;
                Interlocked.CompareExchange(ref result, installed, null);
            }

            internal bool Failed { get { return ReferenceEquals(Read(), Invalid); } }
            internal object ReadyAsset
            {
                get
                {
                    object value = Read();
                    return ReferenceEquals(value, Invalid) || ReferenceEquals(value, Closed) ? null : value;
                }
            }
            private object Read() { return Interlocked.CompareExchange(ref result, null, null); }

            internal void Cancel(object resource)
            {
                object previous = Interlocked.Exchange(ref result, Closed);
                if (previous == null && id != api.InvalidLoadId) api.Cancel(resource, id);
            }
        }

        private static bool TargetMatches(Player target)
        {
            return ReferenceEquals(target.Actor, player.Actor) && target.Role == player.Role && target.Skin == player.Skin
                && SameObject(target.MeshComponent, player.MeshComponent)
                && SameObject(target.Mesh, player.Mesh) && SameObject(target.Animation, player.Animation)
                && ValidObject(target.MeshComponent) && SameObject(api.SkeletalMesh(target.MeshComponent), target.Mesh);
        }

        private static bool CrossFaceActive()
        {
            return cross != null && cross.Face != null && cross.Face.Active;
        }

        private static void MaintainCrossFace()
        {
            CrossPlayback state = cross;
            if (state == null || !state.Written || state.HeldEnd || crossFaceApi == null
                || !TargetMatches(state.Target) || !ValidObject(state.Node)) return;
            if (state.Face == null) state.Face = new CrossFaceState(crossFaceApi, state.Target);
            state.Face.Sample(state.Node);
        }

        private sealed class CrossFaceBindings
        {
            internal readonly object MorphCurve;
            internal readonly ConstructorInfo CurveArray;
            internal readonly MethodInfo ActiveNames, CurveValue, MeshNames, Read, Write, CurveAt, StringAt;
            internal readonly MethodInfo DisposeCurves, DisposeStrings;
            internal readonly PropertyInfo CurveCount, StringCount;

            internal CrossFaceBindings(Assembly engine)
            {
                Type instance = BoneType(engine, "UAnimInstance"), mesh = BoneType(engine, "USkeletalMeshComponent");
                Type name = BoneType(engine, "FName"), kind = BoneType(engine, "EAnimCurveType");
                Type array = BoneType(engine, "TArray`1");
                Type curves = array.MakeGenericType(name), strings = array.MakeGenericType(typeof(string));
                FieldInfo morph = kind.GetField("MorphTargetCurve", BindingFlags.Public | BindingFlags.Static);
                if (morph == null) throw new MissingFieldException(kind.FullName, "MorphTargetCurve");
                MorphCurve = morph.GetValue(null);
                CurveArray = curves.GetConstructor(Type.EmptyTypes);
                if (CurveArray == null) throw new MissingMethodException(curves.FullName, ".ctor()");
                ActiveNames = BoneMethod(instance, "GetActiveCurveNames", typeof(void), kind, curves.MakeByRefType());
                CurveValue = BoneMethod(instance, "GetCurveValue", typeof(float), name);
                MeshNames = BoneMethod(mesh, "GetMorphTargetNames", strings);
                Read = BoneMethod(mesh, "GetMorphTarget", typeof(float), name);
                Write = BoneMethod(mesh, "SetMorphTarget", typeof(void), name, typeof(float), typeof(bool));
                CurveCount = BoneProperty(curves, "Count", typeof(int), false);
                StringCount = BoneProperty(strings, "Count", typeof(int), false);
                CurveAt = BoneMethod(curves, "get_Item", name, typeof(int));
                StringAt = BoneMethod(strings, "get_Item", typeof(string), typeof(int));
                DisposeCurves = BoneMethod(curves, "Dispose", typeof(void));
                DisposeStrings = BoneMethod(strings, "Dispose", typeof(void));
            }
        }

        private sealed class CrossFaceState
        {
            private readonly CrossFaceBindings binding;
            private readonly Player target;
            private readonly bool studioTarget;
            private readonly Dictionary<string, bool> supported = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
            private readonly Dictionary<string, MorphChannel> owned =
                new Dictionary<string, MorphChannel>(StringComparer.OrdinalIgnoreCase);
            private readonly List<string> removed = new List<string>();
            private readonly object[] curveArgs = new object[2], indexArgs = new object[1], nameArgs = new object[1];
            private readonly object[] writeArgs = new object[3];
            private int frame;
            internal bool Active { get { return owned.Count != 0; } }

            private sealed class MorphChannel
            {
                internal object Name;
                internal float Original;
                internal int Frame;
            }

            internal CrossFaceState(CrossFaceBindings binding, Player target, bool studioTarget=false)
            {
                this.studioTarget=studioTarget;
                this.binding = binding;
                this.target = target;
                object names = binding.MeshNames.Invoke(target.MeshComponent, null);
                if (names != null)
                {
                    try
                    {
                        int count = (int)binding.StringCount.GetValue(names, null);
                        for (int i = 0; i < count; ++i)
                        {
                            indexArgs[0] = i;
                            string name = (string)binding.StringAt.Invoke(names, indexArgs);
                            if (!string.IsNullOrEmpty(name)) supported[name] = true;
                        }
                    }
                    finally { binding.DisposeStrings.Invoke(names, null); }
                }
                curveArgs[0] = binding.MorphCurve;
                curveArgs[1] = binding.CurveArray.Invoke(null);
                writeArgs[2] = true;
            }

            internal bool Owns(object name) { return owned.ContainsKey(name.ToString()); }

            internal void Sample(object node)
            {
                ++frame;
                object old = curveArgs[1];
                try { binding.ActiveNames.Invoke(node, curveArgs); }
                finally { if (!ReferenceEquals(old, curveArgs[1])) binding.DisposeCurves.Invoke(old, null); }
                object names = curveArgs[1];
                int count = names == null ? 0 : (int)binding.CurveCount.GetValue(names, null);
                for (int i = 0; i < count; ++i)
                {
                    indexArgs[0] = i;
                    object name = binding.CurveAt.Invoke(names, indexArgs);
                    string key = name.ToString();
                    if (!supported.ContainsKey(key)) continue;
                    nameArgs[0] = name;
                    float weight = (float)binding.CurveValue.Invoke(node, nameArgs);
                    if (float.IsNaN(weight) || float.IsInfinity(weight) || Math.Abs(weight) <= 0.0001f) continue;
                    MorphChannel channel;
                    if (!owned.TryGetValue(key, out channel))
                    {
                        channel = new MorphChannel { Name = name,
                            Original = (float)binding.Read.Invoke(target.MeshComponent, nameArgs) };
                        owned.Add(key, channel);
                    }
                    channel.Frame = frame;
                    SetWeight(name, weight);
                }
                removed.Clear();
                foreach (KeyValuePair<string, MorphChannel> pair in owned)
                {
                    if (pair.Value.Frame == frame) continue;
                    SetWeight(pair.Value.Name, pair.Value.Original);
                    removed.Add(pair.Key);
                }
                foreach (string key in removed) owned.Remove(key);
            }

            private void SetWeight(object name, float weight)
            {
                if (!studioTarget && ManualMorphOwns(name)) return;
                writeArgs[0] = name;
                writeArgs[1] = weight;
                binding.Write.Invoke(target.MeshComponent, writeArgs);
            }

            internal void Restore()
            {
                try
                {
                    if (studioTarget ? ValidObject(target.MeshComponent) && SameObject(api.SkeletalMesh(target.MeshComponent),target.Mesh) : TargetMatches(target))
                        foreach (MorphChannel channel in owned.Values) SetWeight(channel.Name, channel.Original);
                }
                finally
                {
                    if (curveArgs[1] != null) binding.DisposeCurves.Invoke(curveArgs[1], null);
                    owned.Clear();
                }
            }
        }

        private sealed partial class CrossBindings
        {
            internal static readonly string[] BoneNames = {
                "Root", "Bip001", "Bip001Pelvis", "Bip001Spine", "Bip001Spine1", "Bip001Spine2", "Bip001Neck", "Bip001Head",
                "Bip001LClavicle", "Bip001LUpperArm", "Bip001LForearm", "Bip001LHand",
                "Bip001RClavicle", "Bip001RUpperArm", "Bip001RForearm", "Bip001RHand",
                "Bip001LThigh", "Bip001LCalf", "Bip001LFoot", "Bip001LToe0",
                "Bip001RThigh", "Bip001RCalf", "Bip001RFoot", "Bip001RToe0",
                "Bip001LFinger0", "Bip001LFinger01", "Bip001LFinger02", "Bip001LFinger1", "Bip001LFinger11", "Bip001LFinger12",
                "Bip001LFinger2", "Bip001LFinger21", "Bip001LFinger22", "Bip001LFinger3", "Bip001LFinger31", "Bip001LFinger32",
                "Bip001LFinger4", "Bip001LFinger41", "Bip001LFinger42",
                "Bip001RFinger0", "Bip001RFinger01", "Bip001RFinger02", "Bip001RFinger1", "Bip001RFinger11", "Bip001RFinger12",
                "Bip001RFinger2", "Bip001RFinger21", "Bip001RFinger22", "Bip001RFinger3", "Bip001RFinger31", "Bip001RFinger32",
                "Bip001RFinger4", "Bip001RFinger41", "Bip001RFinger42"
            };

            internal readonly Type MeshType;
            internal readonly MethodInfo MontageRate;
            private readonly Type nodeType;
            private readonly MethodInfo spawn, finish, actorClass, toSubclass, getComponent, destroyActor;
            private readonly MethodInfo actorHidden, actorCollision, actorReplicates, componentReplicates, tick;
            private readonly MethodInfo visible, hidden, shadow, mainPass, collision, overlap, physics, cloth, skip, setMesh;
            private readonly MethodInfo play, stop, setRate, setPosition, getPosition, isPlaying, setLooping, getInstance, lod;
            internal readonly MethodInfo setRootMotion, getAsset, setPlaying, forcedLod, predictedLod;
            private readonly MethodInfo useProxyBuffer;
            private readonly PropertyInfo delayComplete, kuroParallel, parallelSkelControl;
            private readonly PropertyInfo enableShearAnim, forceShears, maybeShearingPose;
            private readonly MethodInfo socketTransform;
            private readonly PropertyInfo poseFrame, requireHiddenBones;
            private readonly FieldInfo sampleRotation, sampleTranslation, sampleScale;
            private readonly object componentSpace;
            private readonly object[] sampleNames;
            internal readonly Func<object, uint> readPoseFrame;
            internal readonly Action<object> completeEvaluation;
            internal readonly Action<object, object, float[], int> readSocket;
            internal readonly MethodInfo count, index, boneName, parent, refPose, rotation, location, scale;
            private readonly MethodInfo loadMesh, loadSequence, loadMontage;
            private readonly PropertyInfo disableCloth, visibilityTick, optimize, noSkeleton, paused, lodModel, autonomousOnly;
            private readonly FieldInfo identity;
            internal readonly FieldInfo[] xyz, xyzw;
            private readonly ConstructorInfo nameConstructor;
            private readonly object alwaysSpawn, alwaysRefresh, noCollision, keepRootMotionInPose;

            private readonly PropertyInfo blendOut, blendTime;
            internal float BlendOutTime(object montage)
            {
                return (float)blendTime.GetValue(blendOut.GetValue(montage, null), null);
            }

            internal CrossBindings(Assembly core, Assembly engine)
            {
                Type component = BoneType(engine, "USkeletalMeshComponent");
                MeshType = BoneType(engine, "USkeletalMesh");
                Type alpha = BoneType(engine, "FAlphaBlend");
                blendOut = BoneProperty(BoneType(engine, "UAnimMontage"), "BlendOut", alpha, false);
                blendTime = BoneProperty(alpha, "BlendTime", typeof(float), false);
                Type actor = BoneType(engine, "AActor"), owner = BoneType(engine, "ASkeletalMeshActor");
                Type gameplay = BoneType(engine, "UGameplayStatics"), uobject = BoneType(engine, "UObject");
                Type transform = BoneType(engine, "FTransform"), vector = BoneType(engine, "FVector");
                Type quaternion = BoneType(engine, "FQuat"), name = BoneType(engine, "FName");
                Type animation = BoneType(engine, "UAnimationAsset"), instance = BoneType(engine, "UAnimInstance");
                nodeType = BoneType(engine, "UAnimSingleNodeInstance");
                Type stackClass = BoneType(engine, "UClassStackOnlyPtr");
                Type subclass = BoneType(engine, "TSubclassOf`1").MakeGenericType(actor);
                Type spawnCollision = BoneType(engine, "ESpawnActorCollisionHandlingMethod");
                Type visibility = BoneType(engine, "EVisibilityBasedAnimTickOption");
                Type collisionMode = BoneType(engine, "ECollisionEnabled");
                actorClass = StaticMethod(owner, "StaticClass", stackClass);
                toSubclass = StaticMethod(subclass, "op_Implicit", subclass, stackClass);
                spawn = StaticMethod(gameplay, "BeginDeferredActorSpawnFromClass", actor,
                    uobject, subclass, transform.MakeByRefType(), spawnCollision, actor);
                finish = StaticMethod(gameplay, "FinishSpawningActor", actor, actor, transform.MakeByRefType());
                getComponent = BoneMethod(owner, "GetSkeletalMeshComponent", component);
                destroyActor = BoneMethod(actor, "K2_DestroyActor", typeof(void));
                actorHidden = BoolMethod(actor, "SetActorHiddenInGame");
                actorCollision = BoolMethod(actor, "SetActorEnableCollision");
                actorReplicates = BoolMethod(actor, "SetReplicates");
                componentReplicates = BoolMethod(component, "SetIsReplicated");
                tick = BoolMethod(component, "SetComponentTickEnabled");
                visible = BoneMethod(component, "SetVisibility", typeof(void), typeof(bool), typeof(bool));
                hidden = BoneMethod(component, "SetHiddenInGame", typeof(void), typeof(bool), typeof(bool));
                shadow = BoolMethod(component, "SetCastShadow");
                mainPass = BoolMethod(component, "SetRenderInMainPass");
                overlap = BoolMethod(component, "SetGenerateOverlapEvents");
                physics = BoolMethod(component, "SetSimulatePhysics");
                collision = BoneMethod(component, "SetCollisionEnabled", typeof(void), collisionMode);
                cloth = BoneMethod(component, "SuspendClothingSimulation", typeof(void));
                skip = BoolMethod(component, "SetKuroSkipAnimNotifies");
                setMesh = BoneMethod(component, "SetSkeletalMesh", typeof(void), MeshType, typeof(bool));
                lod = BoneMethod(component, "SetForcedLOD", typeof(void), typeof(int));
                lodModel = BoneProperty(component, "ForcedLodModel", typeof(int), true);
                forcedLod = BoneMethod(component, "GetForcedLOD", typeof(int));
                predictedLod = BoneMethod(component, "GetPredictedLODLevel", typeof(int));
                autonomousOnly = BoneProperty(component, "bOnlyAllowAutonomousTickPose", typeof(bool), true);
                Type space = BoneType(engine, "ERelativeTransformSpace");
                componentSpace = Enum.Parse(space, "RTS_Component");
                socketTransform = BoneMethod(component, "GetSocketTransform", transform, name, space);
                poseFrame = BoneProperty(component, "LastPoseTickFrame", typeof(uint), false);
                readPoseFrame = GameApi.Read<uint>(poseFrame);
                completeEvaluation = GameApi.Call<Action<object>>(BoneMethod(component, "DealCompleteParallelEvaluation", typeof(void)));
                requireHiddenBones = BoneProperty(component, "bRequireHiddenBonesCalculation", typeof(bool), true);
                sampleRotation = BoneField(transform, "Rotation", quaternion);
                sampleTranslation = BoneField(transform, "Translation", vector);
                sampleScale = BoneField(transform, "Scale3D", vector);
                useProxyBuffer = BoolMethod(component, "SetUseProxyDataBuffer");
                delayComplete = BoneProperty(component, "bUseDelayComplete", typeof(bool), true);
                kuroParallel = BoneProperty(component, "bUseKuroParallel", typeof(bool), true);
                parallelSkelControl = BoneProperty(component, "bUseParallelSkelCtrlNodeEval", typeof(bool), true);
                enableShearAnim = OptionalBoolProperty(component, "bEnableShearAnim");
                forceShears = OptionalBoolProperty(component, "bKuroForceShears");
                maybeShearingPose = OptionalBoolProperty(component, "bMaybeShearingPose");
                disableCloth = BoneProperty(component, "bDisableClothSimulation", typeof(bool), true);
                optimize = BoneProperty(component, "bEnableUpdateRateOptimizations", typeof(bool), true);
                noSkeleton = BoneProperty(component, "bNoSkeletonUpdate", typeof(bool), true);
                paused = BoneProperty(component, "bPauseAnims", typeof(bool), true);
                visibilityTick = BoneProperty(component, "VisibilityBasedAnimTickOption", visibility, true);
                alwaysRefresh = Enum.Parse(visibility, "AlwaysTickPoseAndRefreshBones");
                if (Convert.ToInt32(alwaysRefresh) != 0) throw new ArgumentException("Unexpected visibility tick value");
                alwaysSpawn = Enum.Parse(spawnCollision, "AlwaysSpawn");
                noCollision = Enum.Parse(collisionMode, "NoCollision");
                play = BoneMethod(component, "PlayAnimation", typeof(void), animation, typeof(bool));
                stop = BoneMethod(component, "Stop", typeof(void));
                setRate = BoneMethod(component, "SetPlayRate", typeof(void), typeof(float));
                setPosition = BoneMethod(component, "SetPosition", typeof(void), typeof(float), typeof(bool));
                getPosition = BoneMethod(component, "GetPosition", typeof(float));
                isPlaying = BoneMethod(component, "IsPlaying", typeof(bool));
                setLooping = BoolMethod(nodeType, "SetLooping");
                setPlaying = BoolMethod(nodeType, "SetPlaying");
                getAsset = BoneMethod(nodeType, "GetAnimationAsset", animation);
                getInstance = BoneMethod(component, "GetAnimInstance", instance);
                Type rootMode = BoneType(engine, "ERootMotionMode");
                setRootMotion = BoneMethod(instance, "SetRootMotionMode", typeof(void), rootMode);
                keepRootMotionInPose = Enum.Parse(rootMode, "NoRootMotionExtraction");
                Type montage = BoneType(engine, "UAnimMontage"), sequence = BoneType(engine, "UAnimSequence");
                MontageRate = BoneMethod(instance, "Montage_SetPlayRate", typeof(void), montage, typeof(float));
                count = BoneMethod(component, "GetNumBones", typeof(int));
                index = BoneMethod(component, "GetBoneIndex", typeof(int), name);
                boneName = BoneMethod(component, "GetBoneName", name, typeof(int));
                parent = BoneMethod(component, "GetParentBone", name, name);
                refPose = StaticMethod(BoneType(engine, "UKuroAnimLibrary"), "GetDefaultBoneComponentPoseByName",
                    transform, component, name.MakeByRefType());
                rotation = BoneMethod(transform, "GetRotation", quaternion);
                location = BoneMethod(transform, "GetLocation", vector);
                scale = BoneMethod(transform, "GetScale3D", vector);
                xyz = ReadFields(vector, "X", "Y", "Z");
                xyzw = ReadFields(quaternion, "X", "Y", "Z", "W");
                identity = transform.GetField("Identity", BindingFlags.Public | BindingFlags.Static);
                nameConstructor = name.GetConstructor(new[] { typeof(string) });
                if (identity == null || identity.FieldType != transform || nameConstructor == null)
                    throw new MissingMemberException("CrossAnim transform or name construction");
                sampleNames = new object[BoneNames.Length];
                readSocket = BuildSocketReader(transform,name);
                Type resource = core.GetType("ResourceSystem", false) ?? core.GetType("Aki.Core.ResourceSystem", true);
                loadMesh = LoadMethod(resource, MeshType);
                loadSequence = LoadMethod(resource, sequence);
                loadMontage = LoadMethod(resource, montage);
            }

            private static MethodInfo BoolMethod(Type type, string name) { return BoneMethod(type, name, typeof(void), typeof(bool)); }
            private static PropertyInfo OptionalBoolProperty(Type type, string name)
            {
                PropertyInfo prop = type.GetProperty(name, BindingFlags.Public | BindingFlags.Instance);
                return prop != null && prop.PropertyType == typeof(bool) && prop.CanRead && prop.CanWrite ? prop : null;
            }
            internal CrossTargetEvalState AcquireTargetEval(object targetMesh)
            {
                if (!ValidObject(targetMesh)) return null;
                if (enableShearAnim == null && forceShears == null && maybeShearingPose == null) return null;
                var pair=StudioPairEvaluation(targetMesh);
                if(pair!=null)return pair.Share();
                return new CrossTargetEvalState(targetMesh, enableShearAnim, forceShears, maybeShearingPose);
            }
            internal string TargetEvalDiagnostic(object targetMesh)
            {
                if (!ValidObject(targetMesh) || (enableShearAnim == null && forceShears == null && maybeShearingPose == null))
                    return string.Empty;
                string e = enableShearAnim != null ? enableShearAnim.GetValue(targetMesh, null).ToString() : "-";
                string f = forceShears != null ? forceShears.GetValue(targetMesh, null).ToString() : "-";
                string m = maybeShearingPose != null ? maybeShearingPose.GetValue(targetMesh, null).ToString() : "-";
                return " target_shear=" + e + "/" + f + "/" + m;
            }
            internal static MethodInfo StaticMethod(Type owner, string name, Type result, params Type[] arguments)
            {
                MethodInfo method = owner.GetMethod(name, BindingFlags.Public | BindingFlags.Static |
                    BindingFlags.ExactBinding, null, arguments, null);
                if (method == null || method.ReturnType != result) throw new MissingMethodException(owner.FullName, name);
                return method;
            }
            private static FieldInfo[] ReadFields(Type type, params string[] names)
            {
                var fields = new FieldInfo[names.Length];
                for (int i = 0; i < names.Length; ++i)
                {
                    fields[i] = type.GetField(names[i]);
                    if (fields[i] == null || fields[i].FieldType != typeof(float))
                        throw new MissingFieldException(type.FullName, names[i]);
                }
                return fields;
            }
            internal static MethodInfo LoadMethod(Type owner, Type asset)
            {
                Type action = typeof(Action<,>).MakeGenericType(asset, typeof(string));
                foreach (var candidate in owner.GetMethods())
                {
                    if (candidate.Name != "LoadAsync" || !candidate.IsGenericMethodDefinition
                        || candidate.GetGenericArguments().Length != 1 || candidate.ReturnType != typeof(int)) continue;
                    MethodInfo method = candidate.MakeGenericMethod(asset);
                    ParameterInfo[] p = method.GetParameters();
                    if (p.Length == 4 && p[0].ParameterType == typeof(string) && p[1].ParameterType == action
                        && p[2].ParameterType == typeof(int) && p[3].ParameterType == typeof(string)) return method;
                }
                throw new MissingMethodException(owner.FullName, "LoadAsync<" + asset.Name + ">");
            }

            internal int LoadAsset(Type asset, object resource, string path, Delegate callback, MethodInfo loader = null)
            {
                MethodInfo method = loader ?? (asset == MeshType ? loadMesh : asset == api.MontageType ? loadMontage : loadSequence);
                var priority = method.GetParameters()[2];
                return (int)method.Invoke(resource, new object[] { path, callback,
                    priority.HasDefaultValue ? priority.DefaultValue : 100, "WuWaLive.CrossAnim" });
            }
            internal object SpawnOwner(object context)
            {
                object cls = toSubclass.Invoke(null, new[] { actorClass.Invoke(null, null) });
                return spawn.Invoke(null, new[] { context, cls, identity.GetValue(null), alwaysSpawn, null });
            }
            internal object ConfigureOwner(object owner, object mesh)
            {
                actorReplicates.Invoke(owner, new object[] { false });
                actorHidden.Invoke(owner, new object[] { true });
                actorCollision.Invoke(owner, new object[] { false });
                object proxy = getComponent.Invoke(owner, null);
                if (!ValidObject(proxy)) return null;
                componentReplicates.Invoke(proxy, new object[] { false });
                visible.Invoke(proxy, new object[] { false, true });
                hidden.Invoke(proxy, new object[] { true, true });
                shadow.Invoke(proxy, new object[] { false });
                mainPass.Invoke(proxy, new object[] { false });
                collision.Invoke(proxy, new[] { noCollision });
                overlap.Invoke(proxy, new object[] { false });
                physics.Invoke(proxy, new object[] { false });
                disableCloth.SetValue(proxy, true, null);
                skip.Invoke(proxy, new object[] { true });
                if (!ValidObject(finish.Invoke(null, new[] { owner, identity.GetValue(null) }))) return null;
                // Load the visual asset only after the registered component has no rendering or physics.
                setMesh.Invoke(proxy, new[] { mesh, (object)true });
                cloth.Invoke(proxy, null);
                ConfigureEvaluation(proxy);
                return proxy;
            }

            internal object ConfigureVisibleProp(object owner, object mesh)
            {
                actorReplicates.Invoke(owner, new object[] { false });
                actorHidden.Invoke(owner, new object[] { true });
                actorCollision.Invoke(owner, new object[] { false });
                object component = getComponent.Invoke(owner, null);
                if (!ValidObject(component)) return null;
                componentReplicates.Invoke(component, new object[] { false });
                collision.Invoke(component, new[] { noCollision });
                overlap.Invoke(component, new object[] { false });
                skip.Invoke(component, new object[] { true });
                if (!ValidObject(finish.Invoke(null, new[] { owner, identity.GetValue(null) }))) return null;
                setMesh.Invoke(component, new[] { mesh, (object)true });
                tick.Invoke(component, new object[] { false });
                return component;
            }

            internal void SetPropHidden(object owner, bool hide)
            {
                actorHidden.Invoke(owner, new object[] { hide });
            }
            private void ConfigureEvaluation(object proxy)
            {
                // This private actor is outside UeSkeletalTickController. Match DeleteManager's
                // configuration so evaluation cannot wait for that manager's completion/unlock.
                useProxyBuffer.Invoke(proxy, new object[] { false });
                delayComplete.SetValue(proxy, false, null);
                kuroParallel.SetValue(proxy, false, null);
                parallelSkelControl.SetValue(proxy, false, null);
                if (enableShearAnim != null) enableShearAnim.SetValue(proxy, false, null);
                if (forceShears != null) forceShears.SetValue(proxy, false, null);
                if (maybeShearingPose != null) maybeShearingPose.SetValue(proxy, false, null);
                visibilityTick.SetValue(proxy, alwaysRefresh, null);
                requireHiddenBones.SetValue(proxy, true, null);
                optimize.SetValue(proxy, false, null);
                noSkeleton.SetValue(proxy, false, null);
                paused.SetValue(proxy, false, null);
                autonomousOnly.SetValue(proxy, false, null);
                lodModel.SetValue(proxy, 1, null);
                lod.Invoke(proxy, new object[] { 1 });
                tick.Invoke(proxy, new object[] { true });
            }
            internal void Sample(CrossPlayback state, bool guest=false)
            {
                uint frame = readPoseFrame(state.Proxy);
                if (frame == 0 || frame == state.SourceFrame) return;
                // Join any pending source evaluation before reading the full component-space pose.
                completeEvaluation(state.Proxy);
                frame = readPoseFrame(state.Proxy);
                for (int i = 0; i < sampleNames.Length; ++i)
                {
                    readSocket(state.Proxy, sampleNames[i], state.SamplePose, i * 12);
                }
                for (int i=0;i<state.SourceTipNames.Length;++i)
                    readSocket(state.Proxy,state.SourceTipNames[i],state.SamplePose,(BoneNames.Length+i)*12);
                if (readPoseFrame(state.Proxy) != frame) return;
                // A source frame is published once, with its own component/asset identities.
                GCHandle pinned = GCHandle.Alloc(state.SamplePose, GCHandleType.Pinned);
                try
                {
                    if ((guest?guestSample:crossSample)(state.Generation, api.NativePointer(state.Proxy), api.NativePointer(state.SourceMesh),
                        frame, pinned.AddrOfPinnedObject(), sampleNames.Length + 8) != 0)
                        state.SourceFrame = frame;
                }
                finally { pinned.Free(); }
            }
            private Action<object, object, float[], int> BuildSocketReader(Type transform, Type name)
            {
                var method = new DynamicMethod("WuWaLive_SourceSocket", typeof(void),
                    new[] { typeof(object), typeof(object), typeof(float[]), typeof(int) }, typeof(LiveHost), true);
                ILGenerator il = method.GetILGenerator();
                LocalBuilder value = il.DeclareLocal(transform);
                il.Emit(OpCodes.Ldarg_0);
                il.Emit(OpCodes.Castclass,socketTransform.DeclaringType);
                il.Emit(OpCodes.Ldarg_1);
                il.Emit(name.IsValueType ? OpCodes.Unbox_Any : OpCodes.Castclass,name);
                il.Emit(OpCodes.Ldc_I4,Convert.ToInt32(componentSpace));
                il.Emit(OpCodes.Callvirt,socketTransform);
                il.Emit(OpCodes.Stloc,value);
                FieldInfo[] parts = { sampleRotation, sampleTranslation, sampleScale };
                for (int part = 0; part < parts.Length; ++part)
                {
                    FieldInfo[] coordinates = part == 0 ? xyzw : xyz;
                    for (int axis = 0; axis < coordinates.Length; ++axis)
                    {
                        il.Emit(OpCodes.Ldarg_2);
                        il.Emit(OpCodes.Ldarg_3);
                        il.Emit(OpCodes.Ldc_I4,part*4+axis);
                        il.Emit(OpCodes.Add);
                        il.Emit(OpCodes.Ldloca,value);
                        il.Emit(OpCodes.Ldflda,parts[part]);
                        il.Emit(OpCodes.Ldfld,coordinates[axis]);
                        il.Emit(OpCodes.Stelem_R4);
                    }
                }
                il.Emit(OpCodes.Ret);
                return (Action<object, object, float[], int>)method.CreateDelegate(typeof(Action<object, object, float[], int>));
            }
            internal void PlayTear(object component, object animation)
            {
                tick.Invoke(component,new object[]{true});
                play.Invoke(component,new object[]{animation,true});
            }
            internal object StartAnimation(object proxy, object animation, bool loop, float rate)
            {
                play.Invoke(proxy, new[] { animation, (object)loop });
                object instance = getInstance.Invoke(proxy, null);
                if (!PlaybackMatches(proxy, instance, animation)) return null;
                ConfigureEvaluation(proxy);
                setRootMotion.Invoke(instance, new[] { keepRootMotionInPose });
                Rate(proxy, rate);
                return instance;
            }
            internal bool PlaybackMatches(object proxy, object node, object asset)
            {
                return nodeType.IsInstanceOfType(node) && ValidObject(node)
                    && SameObject(getInstance.Invoke(proxy, null), node)
                    && SameObject(getAsset.Invoke(node, null), asset);
            }
            internal string PlaybackDiagnostic(object proxy)
            {
                return "forced_lod=" + forcedLod.Invoke(proxy, null) + " predicted_lod=" + predictedLod.Invoke(proxy, null)
                    + " pose_frame=" + poseFrame.GetValue(proxy, null) + " sampling=SOCKET_COMPONENT"
                    + " kuro_parallel=" + kuroParallel.GetValue(proxy, null)
                    + " delay_complete=" + delayComplete.GetValue(proxy, null)
                    + " position=" + GetPosition(proxy).ToString("F3", CultureInfo.InvariantCulture)
                    + " playing=" + IsPlaying(proxy);
            }
            internal void Seek(object proxy,float time) { setPosition.Invoke(proxy,new object[]{time,false}); }
            internal void Rate(object proxy, float value) { setRate.Invoke(proxy, new object[] { value }); }
            internal float GetPosition(object proxy) { return (float)getPosition.Invoke(proxy, null); }
            internal bool IsPlaying(object proxy) { return (bool)isPlaying.Invoke(proxy, null); }
            internal void Restart(object proxy, object node)
            {
                setPosition.Invoke(proxy, new object[] { 0f, false });
                setPlaying.Invoke(node, new object[] { true });
            }
            internal void SetLoop(object proxy, bool loop)
            {
                object node = getInstance.Invoke(proxy, null);
                if (nodeType.IsInstanceOfType(node)) setLooping.Invoke(node, new object[] { loop });
            }
            internal void DestroyOwner(object owner, object proxy)
            {
                try
                {
                    if (ValidObject(proxy))
                    {
                        try { stop.Invoke(proxy, null); }
                        finally { tick.Invoke(proxy, new object[] { false }); }
                    }
                }
                finally { if (ValidObject(owner)) destroyActor.Invoke(owner, null); }
            }
            internal void RegisterPhysicsProbes(object component, long generation)
            {
                int total = (int)count.Invoke(component, null);
                var groups = new[] { new List<int>(), new List<int>(), new List<int>(), new List<int>() };
                var names = new Dictionary<int, string>();
                for (int i = 0; i < total; ++i)
                {
                    string value = boneName.Invoke(component, new object[] { i }).ToString();
                    string lower = value.ToLowerInvariant();
                    int group = lower.Contains("skirt") || lower.Contains("dress") ? 0
                        : lower.Contains("piao") || lower.Contains("ribbon") ? 1
                        : lower.Contains("hair") ? 2
                        : lower.Contains("cloth") || lower.Contains("tail") ? 3 : -1;
                    if (group < 0) continue;
                    groups[group].Add(i);
                    names[i] = value;
                }
                var selected = new StringBuilder();
                foreach (var group in groups)
                {
                    int take = Math.Min(4, group.Count);
                    for (int i = 0; i < take; ++i)
                    {
                        int bone = group[take == 1 ? 0 : i * (group.Count - 1) / (take - 1)];
                        if (crossControl(10000 + bone, generation) == 0) continue;
                        if (selected.Length != 0) selected.Append(',');
                        selected.Append(bone).Append(':').Append(names[bone]);
                    }
                }
                Trace("CROSS_PHYSICS_PROBES gen=" + generation + " bones=" + selected);
            }

            internal CrossRigData ReadRig(object component, out string error)
            {
                error = null;
                int total = (int)count.Invoke(component, null);
                int slots = BoneNames.Length;
                if (total < slots || total > 4096) { error = "COUNT:" + total; return null; }
                var rig = new CrossRigData(total);
                var packed = new float[slots * 12];
                for (int i = 0; i < slots; ++i)
                {
                    object name = nameConstructor.Invoke(new object[] { BoneNames[i] });
                    sampleNames[i] = name;
                    int bone = (int)index.Invoke(component, new[] { name });
                    if (bone < 0 || bone >= total) { error = "INDEX:" + BoneNames[i]; return null; }
                    rig.Words[i] = bone;
                    object actual = boneName.Invoke(component, new object[] { bone });
                    if (!string.Equals(actual.ToString(), BoneNames[i], StringComparison.OrdinalIgnoreCase))
                    { error = "NAME:" + BoneNames[i] + ":" + actual; return null; }
                    object parentBone = parent.Invoke(component, new[] { name });
                    string parentName = parentBone.ToString();
                    int joint = Array.FindIndex(BoneNames, delegate(string value) {
                        return string.Equals(value, parentName, StringComparison.OrdinalIgnoreCase);
                    });
                    // A second neck joint may sit between the mapped neck and head.
                    // Source samples already include it in component space.
                    if (i == 7 && joint < 0 && string.Equals(parent.Invoke(component, new[] { parentBone }).ToString(),
                        BoneNames[6], StringComparison.OrdinalIgnoreCase))
                    {
                        int intermediate = (int)index.Invoke(component, new[] { parentBone });
                        if (intermediate > rig.Words[6] && intermediate < bone)
                        {
                            rig.UpperNeck = intermediate;
                            joint = 6;
                        }
                    }
                    if ((i == 0 && joint != -1) || (i != 0 && (joint < 0 || joint >= i)))
                    { error = "PARENT:" + BoneNames[i] + ":" + parentName; return null; }
                    rig.Words[slots + i] = joint;
                    object reference = refPose.Invoke(null, new[] { component, name });
                    CopyValues(xyzw, rotation.Invoke(reference, null), packed, i * 12);
                    CopyValues(xyz, location.Invoke(reference, null), packed, i * 12 + 4);
                    CopyValues(xyz, scale.Invoke(reference, null), packed, i * 12 + 8);
                    int offset = i * 12;
                    float norm = 0f;
                    for (int k = 0; k < 4; ++k) norm += packed[offset + k] * packed[offset + k];
                    bool valid = norm > 0.9f && norm < 1.1f;
                    for (int k = 4; k <= 10; ++k)
                        if (float.IsNaN(packed[offset + k]) || float.IsInfinity(packed[offset + k])
                            || (k >= 8 && packed[offset + k] <= 0.001f)) valid = false;
                    if (!valid) { error = "REF_POSE:" + BoneNames[i]; return null; }
                }
                var tipPose = new float[8 * 12];
                for (int i=0;i<8;++i) {
                    string tipName="Bip001"+(i<4?"L":"R")+"Finger"+(i%4+1)+"3";
                    object name=nameConstructor.Invoke(new object[] { tipName });
                    int bone=(int)index.Invoke(component,new[] { name });
                    rig.Words[slots*14+i]=bone;
                    if(bone<0) {
                        rig.TipNames[i]=sampleNames[24+(i/4)*15+(i%4+1)*3+2];
                        continue;
                    }
                    if(bone>=total || !string.Equals(boneName.Invoke(component,new object[] { bone }).ToString(),tipName,StringComparison.OrdinalIgnoreCase)
                        || !string.Equals(parent.Invoke(component,new[] { name }).ToString(),tipName.Substring(0,tipName.Length-1)+"2",StringComparison.OrdinalIgnoreCase)) {
                        error="TIP_PARENT:"+tipName; return null;
                    }
                    ++rig.DistalCount;
                    rig.TipNames[i]=name;
                    object reference=refPose.Invoke(null,new[] { component,name });
                    CopyValues(xyzw,rotation.Invoke(reference,null),tipPose,i*12);
                    CopyValues(xyz,location.Invoke(reference,null),tipPose,i*12+4);
                    CopyValues(xyz,scale.Invoke(reference,null),tipPose,i*12+8);
                }
                Buffer.BlockCopy(tipPose,0,rig.Words,(slots*14+8)*sizeof(int),tipPose.Length*sizeof(float));
                Buffer.BlockCopy(packed, 0, rig.Words, slots * 2 * sizeof(int), packed.Length * sizeof(float));
                rig.Height = packed[2 * 12 + 6] - packed[6];
                return rig;
            }
            internal static void CopyValues(FieldInfo[] fields, object value, float[] packed, int start)
            {
                for (int i = 0; i < fields.Length; ++i) packed[start + i] = (float)fields[i].GetValue(value);
            }
        }
    }
}
