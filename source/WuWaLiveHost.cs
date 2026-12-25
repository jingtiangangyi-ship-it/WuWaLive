using System;
using System.Collections.Generic;
using System.Globalization;
using System.Reflection;
using System.Reflection.Emit;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int PollConfigFn(out int enabled, out int lookAtCamera, out int linkIdleCinema,
            out int camValid, out int idleCinemaActive, out int firstPersonActive,
            out float camX, out float camY, out float camZ, out IntPtr cameraPawn, out long cmdSeq, out int cmdKind,
            out int cmdLoop, IntPtr assetPathUtf8Buf, int assetPathBufBytes,
            out long faceSeq, IntPtr faceBuf, int faceBufBytes, out int autoClearFace, out int pauseBlink);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void ReportStateFn(int inWorld, int roleId, int skinId, int modelId,
            int playing, int paused, int loading, int lookAtActive, int lookAtYielded,
            IntPtr meshPathUtf8, IntPtr skeletonPathUtf8, IntPtr activeAssetUtf8, IntPtr stageUtf8, IntPtr lastErrorUtf8,
            int faceCapabilities, int morphCount, int expressionId);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate long ClockMsFn();

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void LogEventFn(IntPtr messageUtf8);

        private delegate void ReadKuroRootMotion(object sequence, out bool forceFly);

        private const float BlendSeconds = 0.25f;
        private const double MovementSpeed = 5.0;
        private const long LoadTimeoutMs = 60000;
        private static readonly string[] BlockedNotifyClasses = {
            "Camera", "GameplayTag", "Sync", "Skill", "WeaponSpawn",
            "SceneInteract", "OpenSimpleGameplay", "ResponseSignal", "AddBuff", "SendGamePlayEvent", "StareDetect"
        };

        private static GameApi api;
        private static PollConfigFn pollConfig;
        private static ReportStateFn reportState;
        private static ClockMsFn clockMs;
        private static LogEventFn logEvent;
        private static Action<object, float> originalUpdateHead;
        private const int HeadRunning = 0, HeadShutdownRequested = 1, HeadCleaning = 2, HeadClosed = 3;
        private static int headPhase, headInFlight, headOwnerThread;
        private static string coreAnimBindingStatus = "UNBOUND";
        private static Utf8Buffers buffers;

        // Owned state is used on the head-update thread. The asset callback only publishes a result.
        private static Player player;
        private static long lastCommand, lastFaceCommand;
        private static object skipNotifyOwner;
        private static bool savedSkipNotifies, restrictedAction;
        private static long playSequence;
        private static LoadRequest pending, pendingFace;
        private static object faceMontage, faceOwner;
        private static FaceSlot faceSlotState;
        private enum FaceSlot { Missing, Shared, Separate }
        private static int pendingMode, activeMode;
        private static float holdPosition, holdTrigger;
        private static object sourceMontage;
        private static object sourceSequence;
        private static object activeNativeAnim;
        private static NativeMediaState activeNativeMedia;
        private static object activeMontage;
        private static object montageOwner;
        private static string activeAsset;
        private static bool paused;
        private static bool loop;
        private static bool holdEnd;
        private static bool inPhotoMode;
        private static bool photoUiHidden;
        private static long photoRecoverUntilMs;
        private static float lastKnownNativePos, photoSavedPosition;
        private static bool photoSavedPaused;
        private static string stage = "NO_PLAYER";
        private static string lastError;
        private static string reportedStage, reportedError;
        private static Dictionary<string, object> morphNames;
        private static int morphCount, faceCapabilities, morphId, activeMorphCount;
        private static object[] activeMorphNames = new object[256], recipeMorphNames = new object[256];
        private static float[] activeMorphWeights = new float[256], recipeMorphWeights = new float[256];
        private static readonly Dictionary<string, bool> manualMorphKeys = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void FaceSchemaFn(int role, int skin, IntPtr mesh, IntPtr channels);
        private static FaceSchemaFn reportFaceSchema;

        public static void InitializeFaceEditor(IntPtr report)
        {
            reportFaceSchema = (FaceSchemaFn)Marshal.GetDelegateForFunctionPointer(report, typeof(FaceSchemaFn));
            PublishFaceSchema();
        }

        private static void PublishFaceSchema()
        {
            if (reportFaceSchema == null || buffers == null || morphNames == null || player.MeshPath == null) return;
            var names = new string[morphNames.Count];
            morphNames.Keys.CopyTo(names, 0);
            Array.Sort(names, StringComparer.Ordinal);
            string schema = string.Join("\n", names);
            if (names.Length > 256 || schema.Length >= Utf8Buffers.Capacity) { Trace("FACE_SCHEMA_TOO_LARGE"); return; }
            reportFaceSchema(player.Role, player.Skin, buffers.Write(7, player.MeshPath), buffers.Write(8, schema));
        }

        private static bool ManualMorphOwns(object name)
        {
            return morphId != 0 && manualMorphKeys.ContainsKey(name.ToString());
        }

        private static void NeutralMorph(Dictionary<string,object> morphNames,Dictionary<string,bool> keys,string key,ref int count)
        {
            object name;
            if(keys.ContainsKey(key)||!morphNames.TryGetValue(key,out name)) return;
            if(count==recipeMorphNames.Length) throw new InvalidOperationException("Face recipe exceeds supported channel count");
            keys.Add(key,true); recipeMorphNames[count]=name; recipeMorphWeights[count++]=0f;
        }
        private static bool recipePausesBlink, blinkOwned, savedDisableBlink;
        private static float morphFade;

        public static string BindAssemblies(Assembly gameAssembly, Assembly coreAssembly, Assembly engineAssembly)
        {
            try
            {
                if (api != null && api.AnimationType.Assembly == gameAssembly &&
                    api.CoreAssembly == coreAssembly && api.MontageType.Assembly == engineAssembly)
                    return "PASS";

                if (api != null)
                {
                    try { LeaveWorld(); }
                    finally { api = null; }
                }
                api = new GameApi(gameAssembly, coreAssembly, engineAssembly);
                coreAnimBindingStatus = "PASS";
                BindBoneProbes(engineAssembly);
                BindPoseStudio(engineAssembly);
                BindCrossAnim(coreAssembly, engineAssembly);
                BindCinema(gameAssembly,engineAssembly);
                BindStudio(gameAssembly, coreAssembly, engineAssembly);
                BindStandaloneCursor(gameAssembly, engineAssembly);
                stage = "NO_PLAYER";
                lastError = null;
                LogCapabilities();
                return "PASS";
            }
            catch (Exception error)
            {
                api = null;
                coreAnimBindingStatus = lastError = Describe("BIND_FAILED", error);
                return lastError;
            }
        }

        public static string CoreAnimBindingStatus() { return coreAnimBindingStatus; }
        public static string MorphBindingStatus() { return api == null ? "UNBOUND" : api.MorphStatus; }

        private static bool IsBindingFailure(Exception error)
        {
            return error is MissingMemberException || error is TypeLoadException || error is ArgumentException ||
                error is InvalidOperationException || error is AmbiguousMatchException ||
                error is System.IO.FileNotFoundException || error is BadImageFormatException;
        }

        private static void LogCapabilities()
        {
            Trace("CAPABILITY CoreAnim " + CoreAnimBindingStatus());
            Trace("CAPABILITY Morph " + MorphBindingStatus());
            Trace("CAPABILITY Cinema " + CinemaBindingStatus());
            Trace("CAPABILITY Studio " + StudioBindingStatus());
            Trace("CAPABILITY CrossAnim " + CrossAnimBindingStatus());
            Trace("CAPABILITY CrossEffects " + CrossEffectsBindingStatus());
            Trace("CAPABILITY CrossFx " + CrossFxBindingStatus());
            Trace("CAPABILITY StandaloneCursor " + StandaloneCursorBindingStatus());
        }

        public static void Initialize(IntPtr pollConfigFn, IntPtr reportStateFn, IntPtr clockMsFn, IntPtr logEventFn)
        {
            var poll = (PollConfigFn)Marshal.GetDelegateForFunctionPointer(pollConfigFn, typeof(PollConfigFn));
            var report = (ReportStateFn)Marshal.GetDelegateForFunctionPointer(reportStateFn, typeof(ReportStateFn));
            var clock = (ClockMsFn)Marshal.GetDelegateForFunctionPointer(clockMsFn, typeof(ClockMsFn));
            if (buffers == null) buffers = new Utf8Buffers();
            pollConfig = poll;
            reportState = report;
            clockMs = clock;
            logEvent = (LogEventFn)Marshal.GetDelegateForFunctionPointer(logEventFn, typeof(LogEventFn));
            LogCapabilities();
        }

        public static void SetOriginalUpdateHeadRotation(IntPtr trampoline)
        {
            if (trampoline == IntPtr.Zero)
            {
                Volatile.Write(ref originalUpdateHead, null);
                return;
            }
            Type[] arguments = { typeof(object), typeof(float) };
            var method = new DynamicMethod("WuWaLiveOriginalUpdateHead", typeof(void), arguments, typeof(LiveHost), true);
            ILGenerator il = method.GetILGenerator();
            il.Emit(OpCodes.Ldarg_0);
            il.Emit(OpCodes.Ldarg_1);
            il.Emit(OpCodes.Ldc_I8, trampoline.ToInt64());
            il.Emit(OpCodes.Conv_I);
            il.EmitCalli(OpCodes.Calli, CallingConventions.Standard, typeof(void), arguments, null);
            il.Emit(OpCodes.Ret);
            Volatile.Write(ref originalUpdateHead, (Action<object, float>)method.CreateDelegate(typeof(Action<object, float>)));
        }

        // Close mod admission first. The owner thread restores game objects in its next update.
        public static void RequestHeadShutdown()
        {
            Interlocked.CompareExchange(ref headPhase, HeadShutdownRequested, HeadRunning);
            if (Volatile.Read(ref headInFlight) == 0) TryFinishHeadShutdown(player.Self);
        }

        private static void TryFinishHeadShutdown(object self)
        {
            if (self == null || !ReferenceEquals(self, player.Self) ||
                headOwnerThread != Thread.CurrentThread.ManagedThreadId ||
                Interlocked.CompareExchange(ref headPhase, HeadCleaning, HeadShutdownRequested) != HeadShutdownRequested)
                return;
            try { LeaveWorld("UNLOAD"); }
            finally { Volatile.Write(ref headPhase, HeadClosed); }
        }

        // 1 means cleanup acknowledged, 2 means cleanup and every admitted trampoline call drained.
        public static int HeadShutdownStatus()
        {
            if (Volatile.Read(ref headInFlight) == 0 &&
                Volatile.Read(ref headPhase) == HeadShutdownRequested && player.Self == null)
                Interlocked.CompareExchange(ref headPhase, HeadClosed, HeadShutdownRequested);
            if (Volatile.Read(ref headPhase) != HeadClosed) return 0;
            return Volatile.Read(ref headInFlight) == 0 ? 2 : 1;
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        public static void OnUpdateHeadRotation(object self, float delta)
        {
            Interlocked.Increment(ref headInFlight);
            try
            {
                Action<object, float> original = Volatile.Read(ref originalUpdateHead);
                int phase = Volatile.Read(ref headPhase);
                // The native stop flag closes admission even if the installer worker
                // has not joined and the unload caller cannot yet invoke managed code.
                if (phase == HeadRunning && self != null && ReferenceEquals(self, player.Self) &&
                    crossControl != null && crossControl(0, 0) < 0)
                {
                    RequestHeadShutdown();
                    phase = Volatile.Read(ref headPhase);
                }
                if (phase != HeadRunning)
                {
                    if (phase == HeadShutdownRequested) TryFinishHeadShutdown(self);
                    if (original != null) original(self, delta);
                    return;
                }
                RunHeadUpdate(self, delta, original);
            }
            finally { Interlocked.Decrement(ref headInFlight); }
        }

        private static void RunHeadUpdate(object self, float delta, Action<object, float> original)
        {
            bool ownsUpdate = self != null && ReferenceEquals(self, player.Self);
            try
            {
                if (original != null && api != null && pollConfig != null && api.AnimationType.IsInstanceOfType(self)
                    && (ownsUpdate || api.IsPlayer(self))) UpdatePlayer(self, ref ownsUpdate, delta);
            }
            catch (Exception error)
            {
                if (ownsUpdate) Recover("UPDATE_FAILED", error);
                else lastError = Describe("PLAYER_FILTER_FAILED", error);
            }

            // The stock update runs at most once, outside the mod update's exception handler.
            try
            {
                if (original != null) original(self, delta);
                if (ownsUpdate && ReferenceEquals(self, player.Self))
                {
                    MaintainMorph(delta);
                    MaintainCrossFace();
                    MaintainStudioEyes();
                }
                TickBoneProbe(self);
            }
            catch (Exception error)
            {
                if (self != null && ReferenceEquals(self, player.Self))
                    Recover("ORIGINAL_UPDATE_FAILED", error);
                else
                    lastError = Describe("ORIGINAL_UPDATE_FAILED", error);
            }
        }

        private static void UpdatePlayer(object self, ref bool ownsUpdate, float deltaMs)
        {
            object actor = api.ActorComponent(self);
            object entity = actor == null ? null : api.ActorEntity(actor);
            object team = api.Team();
            if (team != null)
            {
                object selected = api.CurrentEntity(team);
                if (selected == null || !api.EntityValid(selected))
                {
                    if (player.Self != null) ReportWorldExit();
                    return;
                }
                if (entity == null || !ReferenceEquals(entity, selected))
                {
                    if (ReferenceEquals(self, player.Self)) ReportWorldExit();
                    return;
                }
            }
            else if (player.Team != null || entity == null || !api.Autonomous(actor))
            {
                if (ReferenceEquals(self, player.Self)) ReportWorldExit();
                return;
            }

            ownsUpdate = true;
            headOwnerThread = Thread.CurrentThread.ManagedThreadId;
            object world = api.World == null ? null : api.World();
            if (api.World != null && (world == null || !api.MapReady(world)))
            {
                ReportWorldExit();
                return;
            }

            Player next = ReadPlayer(self, actor, entity, team, world);
            if (next.Self == null)
            {
                ReportWorldExit();
                return;
            }
            bool changed = PlayerChanged(next);
            bool hadPlayer = player.Self != null;
            if (changed)
            {
                LeaveWorld("PLAYER_CHANGED",next.World!=null && ReferenceEquals(player.World,next.World));
                next.MeshPath = api.PathName(next.Mesh);
                next.SkeletonPath = ValidSkeleton(next.Skeleton) ? api.SkeletonPathName(next.Skeleton) : null;
                next.Role = TrialRoles.Resolve(next.RuntimeRole, next.SkeletonPath);
                if (next.Role != next.RuntimeRole)
                    Trace("TRIAL_ROLE runtime=" + next.RuntimeRole + " catalog=" + next.Role);
                faceSlotState = next.SkeletonPath == null ? FaceSlot.Missing : api.ReadFaceSlot(next.Skeleton);
                lastError = null;
                object meshAnim = api.MeshAnimation(next.MeshComponent);
                if (ValidObject(meshAnim) && !SameObject(next.Animation, meshAnim))
                    Trace("PLAYER_ANIM_DIFF role=" + next.Role + " main=" + next.Animation.GetType().Name + " mesh=" + meshAnim.GetType().Name);
            }
            else
            {
                next.MeshPath = player.MeshPath;
                next.SkeletonPath = player.SkeletonPath;
                next.Role = player.Role;
            }
            player = next;
            if (changed) CacheMorphNames();

            Config config;
            if (!ReadConfig(out config))
            {
                SetBoneProbePlayerReady(false);
                ResetPoseStudio();
                CloseStudio("CONFIG_UNAVAILABLE");
                InterruptAction("CONFIG_UNAVAILABLE");
                ClearMorph();
                stage = "CONFIG_UNAVAILABLE";
                Report();
                return;
            }

            bool newCommand = config.Command != 0 && unchecked((ulong)config.Sequence > (ulong)lastCommand);
            if (newCommand) lastCommand = config.Sequence;

            bool enabled = config.Enabled == 1;
            SetBoneProbePlayerReady(enabled);
            object photo = api.Photograph();
            bool photoOpen = photo != null && api.PhotoOpen(photo);
            bool photoRestricted = photoOpen && IsRestrictedPhoto(photo);
            bool photoAllowed = photoOpen && !photoRestricted;
            long nowMs = clockMs != null ? clockMs() : 0;
            if (activeMontage != null && ValidObject(montageOwner) && ValidObject(activeMontage) && api.IsPlaying(montageOwner, activeMontage))
                lastKnownNativePos = api.GetPosition(montageOwner, activeMontage);
            bool wasInPhotoMode = inPhotoMode;
            if (photoAllowed && !inPhotoMode)
            {
                photoRecoverUntilMs = nowMs + 800;
                photoSavedPaused = paused;
                photoSavedPosition = (activeMontage != null && ValidObject(montageOwner) && ValidObject(activeMontage) && api.IsPlaying(montageOwner, activeMontage))
                    ? api.GetPosition(montageOwner, activeMontage) : lastKnownNativePos;
                Trace("PHOTO_ENTER_ALLOWED active=" + (activeMontage != null ? "native" : cross != null ? "cross" : "none") +
                    " paused=" + (paused ? "1" : "0") + " pos=" + photoSavedPosition.ToString("0.00", CultureInfo.InvariantCulture));
            }
            else if (!photoAllowed && inPhotoMode)
            {
                photoRecoverUntilMs = 0;
                Trace("PHOTO_EXIT");
            }
            inPhotoMode = photoAllowed;
            bool nextPhotoUiHidden = photoAllowed && IsPhotoUiHidden();
            if (photoAllowed && (nextPhotoUiHidden != photoUiHidden || !wasInPhotoMode))
            {
                Trace("PHOTO_UI_STATE hidden=" + (nextPhotoUiHidden ? "1" : "0") + " view=" + ActivePhotoViewTag());
            }
            photoUiHidden = nextPhotoUiHidden;
            string hardBlock = !enabled ? "DISABLED" : IsInPlot(self) ? "PLOT" :
                photoRestricted ? "PHOTO" : api.InFight(player.State) ? "COMBAT" : null;
            bool keepCast = false;
            if (hardBlock != null) stationaryMesh = null;
            string blocked = hardBlock ?? MovementBlock(photoAllowed, nowMs, out keepCast);
            if (blocked != null && cross != null) StopCross(blocked, true);
            bool posing = UpdatePoseStudio(enabled, blocked, newCommand && config.Command >= 1 && config.Command <= 4);
            bool handInterrupted=layouts[0]!=null&&layouts[0].Hand!=0&&
                ((wasInPhotoMode&&!photoAllowed)||(newCommand&&(config.Command==1||config.Command==2)));
            // The free stage is world anchored. Movement gates still apply to player-linked sessions.
            if (hardBlock == null && blocked != null && !keepCast)
                for (int i = FirstActor; i < MaxStudios; ++i)
                    if (studios[i] != null) { keepCast = true; break; }
            bool walking = blocked != null && keepCast;
            string studioBlock=walking?null:blocked;
            UpdateStudio(nowMs, (config.LinkIdleCinema & 4)==0, studioBlock ?? (posing ? "POSE" : config.FirstPerson != 0 ? "FIRST_PERSON" :
                config.IdleCinema != 0 || cinemaActor != null ? "CINEMA" : null),walking,handInterrupted);
            bool allowMorph = hardBlock == null && (blocked == null || config.AutoClearFace == 0);
            if (!allowMorph) ClearMorph();
            bool newFace = unchecked((ulong)config.FaceSequence > (ulong)lastFaceCommand);
            bool faceAllowed = allowMorph && !(changed && hadPlayer);
            if (newFace && newCommand && config.Command == 2 &&
                unchecked((ulong)config.FaceSequence < (ulong)config.Sequence))
            {
                ApplyFaceCommand(config.FaceSequence, faceAllowed);
                newFace = false;
            }
            if (newCommand)
            {
                reportedError = null;
                string path = config.Command == 1 || config.Command == 5 || config.Command == 6 ? buffers.ReadInput() : null;
                Trace("COMMAND " + CommandName(config.Command) + " seq=" + config.Sequence +
                    (path == null ? "" : " asset=" + path));
                if ((config.Command != 1 && config.Command != 5) || blocked == null) ApplyCommand(config, path);
                else lastError = "PLAYER_BUSY: " + blocked;
            }
            if (newFace) ApplyFaceCommand(config.FaceSequence, faceAllowed);
            UpdateBlink(config.PauseBlink != 0);
            if (cross != null || libraryNative) PollLibraryRate();
            if (blocked == null)
            {
                if (photoAllowed && photoRecoverUntilMs > 0 && nowMs <= photoRecoverUntilMs && !posing && cross == null
                    && activeMontage != null && (sourceMontage != null || sourceSequence != null)
                    && !api.IsPlaying(montageOwner, activeMontage))
                {
                    photoRecoverUntilMs = 0;
                    if (StartMontage(sourceMontage, sourceSequence, activeAsset, activeMode, photoSavedPosition, restrictedAction))
                    {
                        if (photoSavedPaused && activeMontage != null && ValidObject(montageOwner))
                        {
                            api.Pause(montageOwner, activeMontage);
                            paused = true;
                        }
                        Trace("PHOTO_NATIVE_RECOVERED pos=" + photoSavedPosition.ToString("0.00", CultureInfo.InvariantCulture) +
                            " paused=" + (paused ? "1" : "0"));
                    }
                }
                if (posing) StopCross("POSE_STUDIO", false);
                else if (cross != null) UpdateCross((config.LinkIdleCinema & 4) == 0, deltaMs, (config.LinkIdleCinema & 8) != 0);
                else UpdateAction();
                if (!CrossFaceActive()) UpdateFace();
                try { TickExprFx(); }
                catch (Exception fxErr) { Trace("EXPR_FX_TICK_ERR " + fxErr.ToString().Replace('\r', ' ').Replace('\n', ' ')); }
            }
            else InterruptAction(blocked);

            UpdateCinema(config, blocked ?? (photoOpen ? "PHOTO" : null));
            bool editing=(config.LinkIdleCinema & 16)!=0 || HasActiveStudio();
            bool rest=blocked==null && !posing && cross==null && enabled;
            SetCinemaRest(rest && (editing || ((config.LinkIdleCinema & 8)!=0 && !photoOpen)),editing);
            UpdateStandaloneCursor((config.LinkIdleCinema & 2) != 0, photoOpen);
            UpdatePanelLook((config.LinkIdleCinema & (32 | 2)) != 0 && !photoOpen && hardBlock == null);
            stage = photoRestricted ? "PHOTO" : !enabled ? "DISABLED" : posing ? "POSE_STUDIO" : cross != null ?
                (cross.Generation == 0 ? "CROSS_LOADING" : !cross.Written ? "CROSS_WAIT_FRAME" :
                    cross.HeldEnd ? "CROSS_HELD_END" : cross.Paused ? "CROSS_PAUSED" : "CROSS_PLAYING") : pending != null ? "LOADING" :
                activeMontage != null ? (paused ? "PAUSED" : libraryNative ? "LIBRARY_NATIVE" : "PLAYING") :
                pendingFace != null ? "FACE_LOADING" : faceMontage != null ? "FACE_PLAYING" :
                crossExitReason != null ? "CROSS_EXIT_" + crossExitReason : lastError != null ? "ERROR" : "IDLE";
            Report();
        }

        private static void ApplyFaceCommand(long sequence, bool allowed)
        {
            lastFaceCommand = sequence;
            if (!allowed) return;
            try
            {
                string command = buffers.ReadFaceInput();
                if (command != null && command.StartsWith("FX|", StringComparison.Ordinal))
                    HandleExprFx(command);
                else if (!CrossFaceActive() || (command != null && command.StartsWith("M|", StringComparison.Ordinal)))
                    RequestFace(command, sequence);
            }
            catch (Exception error)
            {
                Trace("FACE_CMD_ERR " + error.ToString().Replace('\r', ' ').Replace('\n', ' '));
            }
        }

        private static Player ReadPlayer(object self, object actor, object entity, object team, object world)
        {
            Player next = new Player();
            if (!api.EntityValid(entity)) return next;
            object creature = api.CreatureData(actor);
            object move = api.MoveComponent(self);
            object state = api.UnifiedState(entity);
            object component = api.ActorMesh(actor);
            if (!ValidObject(component)) component = api.AnimationMesh(self);
            object mesh = ValidObject(component) ? api.SkeletalMesh(component) : null;
            object animation = api.MainAnimation(self);
            if (!ValidObject(animation) && mesh != null) animation = api.MeshAnimation(component);
            if (creature == null || move == null || state == null || !ValidObject(mesh) || !ValidObject(animation))
                return next;
            next.Self = self;
            next.Actor = actor;
            next.Entity = entity;
            next.Team = team;
            next.World = world;
            next.Move = move;
            next.State = state;
            next.Mesh = mesh;
            next.MeshComponent = component;
            next.Animation = animation;
            next.Skeleton = api.MeshSkeleton(mesh);
            next.PerformModel = api.PerformModel == null ? null : api.PerformModel();
            next.RuntimeRole = api.RoleId(creature);
            next.Skin = api.SkinId(creature);
            next.Model = api.ModelId(creature);
            return next;
        }

        private static bool PlayerChanged(Player next)
        {
            return !ReferenceEquals(player.Self, next.Self) || !ReferenceEquals(player.Entity, next.Entity)
                || !ReferenceEquals(player.Actor, next.Actor) || !ReferenceEquals(player.World, next.World)
                || !ReferenceEquals(player.PerformModel, next.PerformModel)
                || player.RuntimeRole != next.RuntimeRole || player.Skin != next.Skin || player.Model != next.Model
                || !SameObject(player.Mesh, next.Mesh) || !SameObject(player.MeshComponent, next.MeshComponent)
                || !SameObject(player.Animation, next.Animation)
                || !SameObject(player.Skeleton, next.Skeleton);
        }

        private static bool IsInPlot(object self)
        {
            object plot = api.Plot();
            object sequence = api.SequenceController();
            object sequenceModel = sequence == null ? null : api.SequenceModel(sequence);
            object perform = api.PerformComponent(self);
            return (plot != null && (api.InPlot(plot) || api.InTemplate(plot)))
                || (sequenceModel != null && api.SequencePlaying(sequenceModel))
                || (perform != null && api.PerformInPlot(perform));
        }

        private static bool IsRestrictedPhoto(object photo)
        {
            if (photo == null || api == null) return false;
            try
            {
                return (api.PhotoInMission != null && api.PhotoInMission(photo))
                    || (api.PhotoInFight != null && api.PhotoInFight(photo))
                    || (api.PhotoInTogether != null && api.PhotoInTogether(photo))
                    || (api.PhotoInEntity != null && api.PhotoInEntity(photo));
            }
            catch { return false; }
        }

        private static string ActivePhotoViewTag()
        {
            if (api == null || api.UiManagerInstance == null || api.UiGetViewByName == null) return "unbound";
            try
            {
                object uiMgr = api.UiManagerInstance();
                if (uiMgr == null) return "no_uimgr";
                if (api.PhotoMainViewName != null && api.UiGetViewByName(uiMgr, api.PhotoMainViewName) != null) return "PhotoMainView";
                if (api.PhotoViewName != null && api.UiGetViewByName(uiMgr, api.PhotoViewName) != null) return "PhotographView";
                return "none";
            }
            catch { return "err"; }
        }

        private static bool IsPhotoUiHidden()
        {
            if (api == null || api.UiManagerInstance == null) return false;
            try
            {
                object uiMgr = api.UiManagerInstance();
                if (uiMgr == null) return false;
                if (api.UiIsViewShow != null && api.PhotoSaveViewName != null && api.UiIsViewShow(uiMgr, api.PhotoSaveViewName))
                    return true;
                if (api.UiGetViewByName == null) return false;
                if (api.PhotoMainViewName != null)
                {
                    object pm = api.UiGetViewByName(uiMgr, api.PhotoMainViewName);
                    if (pm != null)
                    {
                        if (api.PhotoMainIsShow != null && !api.PhotoMainIsShow(pm)) return true;
                        if (api.PhotoMainVisibleMode != null && !api.PhotoMainVisibleMode(pm)) return true;
                        if (api.PhotoMainInCapture != null && api.PhotoMainInCapture(pm)) return true;
                        return false;
                    }
                }
                if (api.PhotoViewName != null)
                {
                    object pv = api.UiGetViewByName(uiMgr, api.PhotoViewName);
                    if (pv != null)
                    {
                        if (api.PhotoViewIsShow != null && !api.PhotoViewIsShow(pv)) return true;
                        if (api.PhotoViewVisibleMode != null && !api.PhotoViewVisibleMode(pv)) return true;
                        return false;
                    }
                }
                // Fail-open when neither view instance is returned so future view renames never hide the icon.
                return false;
            }
            catch { return false; }
        }

        private static object stationaryMesh;
        private static Coordinates stationaryPoint;
        private static long stationaryStart, stationaryLast;
        private static bool Stationary(object mesh, Coordinates point, long now)
        {
            double x=point.X-stationaryPoint.X, y=point.Y-stationaryPoint.Y, z=point.Z-stationaryPoint.Z;
            if (!point.IsFinite || now<=0) { stationaryMesh=null; return false; }
            if (!ReferenceEquals(mesh,stationaryMesh) || now<stationaryLast || now-stationaryLast>250 ||
                x*x+y*y+z*z>0.25)
            {
                stationaryPoint=point;
                stationaryStart=now;
                stationaryMesh=mesh;
            }
            stationaryLast=now;
            return now-stationaryStart>=200;
        }

        private static string MovementBlock(bool inPhoto, long now, out bool keepCast)
        {
            int position = api.PositionState(player.State);
            keepCast = position == api.Ground || position == api.Air;
            bool input=api.HasMoveInput(player.Move);
            if (input || position!=api.Ground) stationaryMesh=null;
            if (!inPhoto && input) return "MOVE_INPUT";
            if (position != api.Ground) return "POSITION_STATE";
            double speed = api.Speed(player.Move);
            int move = api.MoveState(player.State);
            if (double.IsNaN(speed) || double.IsInfinity(speed)) { stationaryMesh=null; return "MOVE_SPEED"; }
            if (Math.Abs(speed)>MovementSpeed)
            {
                if (input || move!=api.Stand) { stationaryMesh=null; return "MOVE_SPEED"; }
                if (!Stationary(player.MeshComponent,api.MeshLocation(player.MeshComponent),now)) return "MOVE_SPEED";
            }
            else stationaryMesh=null;
            if (!inPhoto && move != api.Stand && activeMontage == null && pending == null) return "MOVE_STATE";
            return null;
        }

        private static string CommandName(int command)
        {
            switch (command)
            {
                case 1: return "PLAY";
                case 2: return "STOP";
                case 3: return "TOGGLE_PAUSE";
                case 4: return "SET_LOOP";
                case 6: return "SET_RATE";
            case 5: return "FACE";
                default: return "UNKNOWN";
            }
        }

        private static void ApplyCommand(Config config, string path)
        {
            lastError = null;
            switch (config.Command)
            {
                case 1:
                    photoRecoverUntilMs = 0;
                    if (inPhotoMode && api.PhotoResetMontage != null)
                    {
                        try
                        {
                            object activePhoto = api.Photograph();
                            if (activePhoto != null) api.PhotoResetMontage(activePhoto);
                        }
                        catch { }
                    }
                    // Cinema can deliver body and face in one poll (for both native and cross-role motions).
                    string pairedFace = null;
                    int separator = path == null ? -1 : path.IndexOf('\n');
                    if (separator >= 0)
                    {
                        pairedFace = path.Substring(separator + 1);
                        path = path.Substring(0, separator);
                    }
                    if (HandleCrossPlay(path, config))
                    {
                        if (pairedFace != null) RequestFace(pairedFace, config.Sequence);
                        break;
                    }
                    StopCross("SWITCH_ACTION", true);
                    crossExitReason = null;
                    libraryNative = path != null && path.StartsWith("N|", StringComparison.Ordinal);
                    if (libraryNative) path = path.Substring(2);
                    CancelLoad(ref pending);
                    if (pairedFace != null) RequestFace(pairedFace, config.Sequence);
                    pendingMode = config.Loop;
                    pending = BeginLoad(path, config.Sequence);
                    break;
                case 5:
                    RequestFace(path, config.Sequence);
                    break;
                case 2:
                    StopAction();
                    if (config.AutoClearFace != 0 && buffers.ReadInput() != "KEEP_MORPH") ClearMorph();
                    break;
                case 3:
                    if (cross != null && cross.Generation > 0) { PauseCross(cross, !cross.Paused); break; }
                    if (activeMontage == null) break;
                    if (paused) api.Resume(montageOwner, activeMontage);
                    else api.Pause(montageOwner, activeMontage);
                    paused = !paused;
                    Trace(paused ? "ACTION_PAUSED" : "ACTION_RESUMED");
                    break;
                case 4:
                    if (cross != null)
                    {
                        cross.Mode = config.Loop;
                        if (ValidObject(cross.Proxy)) crossApi.SetLoop(cross.Proxy, config.Loop == 1);
                        if (cross.HeldEnd && config.Loop == 1) PauseCross(cross, false);
                        break;
                    }
                    pendingMode = config.Loop;
                    if (activeMontage != null && activeMode != config.Loop)
                        ChangePlayMode(config.Loop);
                    break;
                case 6:
                    SetLibraryRate(path);
                    break;
            }
        }

        private static LoadRequest BeginLoad(string path, long sequence)
        {
            bool restricted = path != null && path.StartsWith("K|", StringComparison.Ordinal);
            bool isSequence = restricted || (path != null && path.StartsWith("S|", StringComparison.Ordinal));
            if (isSequence) path = path.Substring(2);
            if (restricted && !RestrictedIdles.Contains(path, player.Role))
            {
                lastError = "RESTRICTED_ASSET_DENIED";
                return null;
            }
            if (restricted && !api.CanValidateRestrictedIdle)
            {
                lastError = api.SetSkipNotifies == null ? "SKIP_NOTIFIES_UNAVAILABLE" : "ROOT_MOTION_VALIDATION_UNAVAILABLE";
                return null;
            }
            if (!UsableAssetPath(path))
            {
                lastError = "INVALID_ASSET_PATH";
                return null;
            }
            object resource = api.ResourceSystem();
            if (resource == null)
            {
                lastError = "RESOURCE_SYSTEM_UNAVAILABLE";
                return null;
            }
            var request = new LoadRequest(resource, path, sequence, player, clockMs(), isSequence, restricted);
            Delegate callback = isSequence
                ? Delegate.CreateDelegate(api.LoadSequenceCallback, request, api.CompleteSequenceLoad)
                : Delegate.CreateDelegate(api.LoadCallback, request, api.CompleteLoad);
            Trace("LOAD_BEGIN seq=" + sequence + " asset=" + path + (isSequence ? " kind=SEQ" : ""));
            request.Id = isSequence ? api.LoadSequence(resource, path, callback) : api.Load(resource, path, callback);
            if (request.Id == api.InvalidLoadId && !request.Ready)
            {
                lastError = "LOAD_REQUEST_FAILED";
                return null;
            }
            return request;
        }

        private static void RequestFace(string path, long sequence)
        {
            if (path == "M|CLEAR") ClearMorph();
            else if (path == "M|FADE") { if (morphId != 0) morphFade = BlendSeconds; }
            else if (path != null && path.StartsWith("M|", StringComparison.Ordinal)) SetMorphRecipe(path);
            else if (path == "STOP") { StopFace(); ClearMorph(); }
            else
            {
                CancelLoad(ref pendingFace);
                if (faceSlotState == FaceSlot.Missing) lastError = "FACE_SLOT_UNAVAILABLE";
                else if (faceSlotState == FaceSlot.Shared && (activeMontage != null || pending != null))
                    lastError = "FACE_SLOT_CONFLICT";
                else pendingFace = BeginLoad(path, sequence);
            }
        }

        private static void CacheMorphNames()
        {
            morphNames=ReadChannels(player.Mesh);
            if(morphNames==null)return;
            morphCount=morphNames.Count;
            faceCapabilities=Capabilities(morphNames);
            PublishFaceSchema();
        }

        private static Dictionary<string,object> ReadChannels(object model)
        {
            if (api.MeshMorphNames == null) return null;
            object names = api.MeshMorphNames(model);
            if (names == null) return null;
            var cache = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);
            try
            {
                int count = api.MorphNameCount(names);
                for (int i = 0; i < count; ++i)
                {
                    string name = api.MorphNameAt(names, i);
                    if (!string.IsNullOrEmpty(name) && !cache.ContainsKey(name))
                        cache.Add(name, api.CreateName(name));
                }
            }
            finally { api.DisposeMorphNames(names); }
            return cache;
        }

        private static int Capabilities(Dictionary<string,object> cache)
        {
            return (cache.ContainsKey("E_Close_L") || cache.ContainsKey("E_Smile_L") ? 1 : 0)
                | (cache.ContainsKey("E_Close_R") || cache.ContainsKey("E_Smile_R") ? 2 : 0)
                | (cache.ContainsKey("B_Puzzled_L") && cache.ContainsKey("B_Puzzled_R") ? 4 : 0);
        }

        private static void SetMorphRecipe(string command)
        {
            if (morphNames == null)
            {
                lastError = api.MeshMorphNames == null ? api.MorphStatus : "MORPH_UNAVAILABLE";
                return;
            }
            int id;
            bool pause;
            Dictionary<string,bool> keys;
            int count=BuildRecipe(command,morphNames,faceCapabilities,out id,out pause,out keys);
            if(count==0)return;
            StopFace();
            for (int i = 0; i < activeMorphCount; ++i)
                if (Array.IndexOf(recipeMorphNames, activeMorphNames[i], 0, count) < 0)
                    WriteMorph(activeMorphNames[i], 0f);
            object[] oldNames = activeMorphNames;
            float[] oldWeights = activeMorphWeights;
            activeMorphNames = recipeMorphNames;
            activeMorphWeights = recipeMorphWeights;
            recipeMorphNames = oldNames;
            recipeMorphWeights = oldWeights;
            Array.Clear(recipeMorphNames, 0, recipeMorphNames.Length);
            activeMorphCount = count;
            morphId = id;
            manualMorphKeys.Clear();
            foreach (string key in keys.Keys) if (morphNames.ContainsKey(key)) manualMorphKeys.Add(key, true);
            morphFade = 0f;
            recipePausesBlink = pause;
            lastError = null;
        }

        private static int BuildRecipe(string command,Dictionary<string,object> morphNames,int faceCapabilities,
            out int id,out bool pause,out Dictionary<string,bool> keys)
        {
            id=0;pause=false;keys=null;
            string[] fields = command.Split('|');
            int scale;
            if (fields.Length != 5 || !int.TryParse(fields[1], out id) || id < 1 || (id > 63 && id != 1000) ||
                !int.TryParse(fields[2], out scale) || scale < 0 || scale > 130 ||
                (fields[3] != "0" && fields[3] != "1"))
            {
                lastError = "INVALID_MORPH_RECIPE";
                return 0;
            }
            if ((id == 5 && (faceCapabilities & 1) == 0) || (id == 6 && (faceCapabilities & 2) == 0)) return 0;
            int count = 0;
            keys = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
            var mappedKeys = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
            bool independentClosure = false;
            Array.Clear(recipeMorphNames, 0, recipeMorphNames.Length);
            string[] channels = fields[4].Split(',');
            if (channels.Length > recipeMorphNames.Length)
            {
                lastError = "INVALID_MORPH_RECIPE";
                return 0;
            }
            foreach (string channel in channels)
            {
                int equal = channel.IndexOf('=');
                float weight;
                if (equal < 1 || !float.TryParse(channel.Substring(equal + 1), NumberStyles.Float,
                    CultureInfo.InvariantCulture, out weight) || float.IsNaN(weight) || float.IsInfinity(weight))
                {
                    lastError = "INVALID_MORPH_RECIPE";
                    return 0;
                }
                object name;
                string key = channel.Substring(0, equal);
                if (keys.ContainsKey(key)) { lastError = "INVALID_MORPH_RECIPE"; return 0; }
                keys.Add(key, true);
                if(key=="E_Close_L"||key=="E_Close_R"){
                    independentClosure=true;
                    if(!morphNames.ContainsKey(key))key=key=="E_Close_L"?"E_Smile_L":"E_Smile_R";
                }
                if (!morphNames.TryGetValue(key, out name)) continue;
                int mappedIndex;
                float mappedWeight=Math.Max(0f,Math.Min(1.35f,weight*(scale/100f)));
                if(mappedKeys.TryGetValue(key,out mappedIndex)){recipeMorphWeights[mappedIndex]=Math.Max(recipeMorphWeights[mappedIndex],mappedWeight);continue;}
                mappedKeys.Add(key,count);
                recipeMorphNames[count] = name;
                recipeMorphWeights[count++] = mappedWeight;
            }
            // Independent eyelids/gaze must not remain underneath a combined curve
            // from the borrowed animation. Explicit user combinations stay intact.
            if (independentClosure||(keys.ContainsKey("E_Close_L")&&morphNames.ContainsKey("E_Close_L"))
                ||(keys.ContainsKey("E_Close_R")&&morphNames.ContainsKey("E_Close_R"))) NeutralMorph(morphNames,keys,"E_Close",ref count);
            else if(keys.ContainsKey("E_Close")) {
                NeutralMorph(morphNames,keys,"E_Close_L",ref count); NeutralMorph(morphNames,keys,"E_Close_R",ref count);
            }
            bool independentGaze=false,combinedGaze=false;
            foreach(string key in keys.Keys) {
                if(!morphNames.ContainsKey(key)||!key.StartsWith("Pupil_",StringComparison.Ordinal)) continue;
                if(key!="Pupil_L"&&key!="Pupil_R"&&
                    (key.EndsWith("_L",StringComparison.Ordinal)||key.EndsWith("_R",StringComparison.Ordinal))) independentGaze=true;
                else if(key!="Pupil_Scale") combinedGaze=true;
            }
            if(independentGaze) {
                foreach(string key in new[] {"Pupil_Up","Pupil_Down","Pupil_L","Pupil_R"}) NeutralMorph(morphNames,keys,key,ref count);
            } else if(combinedGaze) {
                foreach(string key in new[] {"Pupil_Up_L","Pupil_Up_R","Pupil_Down_L","Pupil_Down_R",
                    "Pupil_In_L","Pupil_In_R","Pupil_Out_L","Pupil_Out_R"}) NeutralMorph(morphNames,keys,key,ref count);
            }
            pause=fields[3]=="1";
            return count;
        }

        private static void UpdateBlink(bool pause)
        {
            if (api.WriteDisableBlink == null) return;
            if (CrossFaceActive() || (morphId != 0 && (pause || recipePausesBlink)))
            {
                if (!blinkOwned)
                {
                    savedDisableBlink = api.ReadDisableBlink(player.Self);
                    blinkOwned = true;
                }
                api.WriteDisableBlink(player.Self, true);
            }
            else RestoreBlink();
        }

        private static void RestoreBlink()
        {
            if (!blinkOwned) return;
            blinkOwned = false;
            api.WriteDisableBlink(player.Self, savedDisableBlink);
        }

        private static void WriteMorph(object name, float weight)
        {
            api.SetAnimMorph(player.Animation, name, weight);
            api.SetMeshMorph(player.MeshComponent, name, weight, true);
        }

        private static void MaintainMorph(float delta)
        {
            if (morphId == 0) return;
            float scale = 1f;
            if (morphFade > 0f)
            {
                morphFade -= Math.Max(0f, delta);
                if (morphFade <= 0f)
                {
                    ClearMorph();
                    return;
                }
                scale = morphFade / BlendSeconds;
            }
            for (int i = 0; i < activeMorphCount; ++i)
                WriteMorph(activeMorphNames[i], activeMorphWeights[i] * scale);
        }

        private static void ClearMorph()
        {
            int count = activeMorphCount;
            if (count == 0 && !blinkOwned) return;
            activeMorphCount = morphId = 0;
            manualMorphKeys.Clear();
            morphFade = 0f;
            try
            {
                bool animValid = count > 0 && ValidObject(player.Animation);
                bool meshValid = count > 0 && ValidObject(player.MeshComponent);
                for (int i = 0; i < count; ++i)
                {
                    object name = activeMorphNames[i];
                    try { if (animValid) api.SetAnimMorph(player.Animation, name, 0f); }
                    finally { if (meshValid) api.SetMeshMorph(player.MeshComponent, name, 0f, true); }
                }
            }
            finally
            {
                Array.Clear(activeMorphNames, 0, count);
                Array.Clear(recipeMorphNames, 0, recipeMorphNames.Length);
                RestoreBlink();
            }
        }

        private static LoadRequest CompletedLoad(ref LoadRequest channel)
        {
            LoadRequest request = channel;
            if (request == null) return null;
            if (!request.Ready)
            {
                if (clockMs() - request.Started >= LoadTimeoutMs)
                {
                    CancelLoad(ref channel);
                    lastError = "LOAD_TIMEOUT";
                }
                return null;
            }
            channel = null;
            if (!ReferenceEquals(request.Self, player.Self) || !ReferenceEquals(request.Entity, player.Entity)
                || request.Role != player.Role || !SameObject(request.Animation, player.Animation))
            {
                Trace("LOAD_DISCARDED seq=" + request.Sequence);
                return null;
            }
            if (!ValidObject(request.Asset) ||
                !string.Equals(request.Path, request.CallbackPath, StringComparison.OrdinalIgnoreCase))
            {
                if (ValidObject(request.Asset))
                    Trace("LOAD_CALLBACK_PATH_MISMATCH req=" + request.Path + " cb=" + (request.CallbackPath ?? "null"));
                lastError = !ValidObject(request.Asset) ? "LOAD_FAILED" : "LOAD_CALLBACK_PATH_MISMATCH";
                return null;
            }
            Trace("LOAD_READY seq=" + request.Sequence + " asset=" + request.Path);
            return request;
        }

        private static void UpdateFace()
        {
            LoadRequest request = CompletedLoad(ref pendingFace);
            if (request == null) return;
            if (faceSlotState == FaceSlot.Shared && activeMontage != null)
            {
                lastError = "FACE_SLOT_CONFLICT";
                return;
            }
            object sequence = request.Asset;
            if (!request.IsSequence)
            {
                if (!api.MontageType.IsInstanceOfType(request.Asset) || !SkeletonMatches(request.Asset))
                {
                    lastError = "FACE_SKELETON_MISMATCH";
                    return;
                }
                string notify = FindUnsafeNotify(request.Asset);
                if (notify != null)
                {
                    lastError = "UNSAFE_ANIM_NOTIFY: " + notify;
                    return;
                }
                object tracks = api.SlotTracks(request.Asset);
                object track = tracks != null && api.TrackCount(tracks) == 1 ? api.TrackAt(tracks, 0) : null;
                object segments = track != null && api.SlotName(track) == "SeqFace"
                    ? api.Segments(api.AnimTrack(track)) : null;
                if (segments == null || api.SegmentCount(segments) != 1)
                {
                    lastError = "INVALID_FACE_MONTAGE_SLOT";
                    return;
                }
                sequence = api.AnimReference(api.SegmentAt(segments, 0));
            }
            string error = ValidateSequence(sequence, false);
            if (error != null)
            {
                lastError = error;
                return;
            }
            StopFace();
            faceMontage = api.PlayDynamic(player.Animation, sequence, 9999, 0.35f, 0f, true);
            if (faceMontage == null)
            {
                lastError = "FACE_PLAY_FAILED";
                return;
            }
            faceOwner = player.Animation;
            api.SetNextSection(faceOwner, "Default", "Default", faceMontage);
        }

        private static void StopFace()
        {
            object owner = faceOwner;
            bool wasActive = faceMontage != null;
            faceOwner = faceMontage = null;
            try { CancelLoad(ref pendingFace); }
            finally
            {
                if (wasActive && ValidObject(owner)) api.StopFaceSlot(owner);
            }
        }

        private static bool UsableAssetPath(string path)
        {
            return path != null && path.StartsWith("/Game/", StringComparison.Ordinal)
                && path.Length > "/Game/".Length && path.IndexOf("..", StringComparison.Ordinal) < 0
                && path.IndexOfAny(InvalidPathCharacters) < 0;
        }

        private static readonly char[] InvalidPathCharacters = { '\\', ':', '\r', '\n', '\t' };

        private static void UpdateAction()
        {
            LoadRequest request = CompletedLoad(ref pending);
            if (request != null)
            {
                object sequence = request.IsSequence ? request.Asset : null;
                object montage = request.IsSequence ? null : request.Asset;
                lastError = request.IsSequence ? ValidateSequence(sequence, request.Restricted) : ValidateMontage(montage, out sequence);
                if (lastError == null && StartMontage(montage, sequence, request.Path, pendingMode, 0f, request.Restricted))
                    playSequence = request.Sequence;
            }

            if (activeMontage == null) return;
            if (activeNativeMedia != null)
            {
                float curPos = ValidObject(montageOwner) && ValidObject(activeMontage) ? api.GetPosition(montageOwner, activeMontage) : 0f;
                activeNativeMedia.Tick(curPos, paused);
            }
            if (paused) return;
            if (holdEnd && holdPosition > 0f && api.IsPlaying(montageOwner, activeMontage)
                && api.GetPosition(montageOwner, activeMontage) >= holdTrigger)
            {
                api.SetPosition(montageOwner, activeMontage, holdPosition);
                api.Pause(montageOwner, activeMontage);
                paused = true;
                holdPosition = 0f;
                Trace("ACTION_HELD_END seq=" + playSequence);
                return;
            }
            if (api.IsPlaying(montageOwner, activeMontage)) return;
            bool restricted = restrictedAction;
            object finishedAnim = activeNativeAnim;
            object finishedOwner = montageOwner;
            activeNativeAnim = null;
            DisposeNativeMedia();
            ForgetActiveMontage();
            if (finishedAnim != null && crossIdleApi != null)
                crossIdleApi.StopAnimationEffects(finishedAnim, player.MeshComponent, finishedOwner, null);
            RestoreSkipNotifies();
            if (!loop)
            {
                Trace("ACTION_FINISHED seq=" + playSequence);
                ClearActionSource();
                return;
            }
            // A mesh/AnimBP can retarget while the source asset remains loaded.
            if ((sourceMontage != null && !SkeletonMatches(sourceMontage))
                || (sourceSequence != null && !SkeletonMatches(sourceSequence)))
            {
                ClearActionSource();
                lastError = "SKELETON_MISMATCH";
                return;
            }
            if (!StartMontage(sourceMontage, sourceSequence, activeAsset, activeMode, 0f, restricted)) ClearActionSource();
        }

        private static string ValidateSequence(object sequence, bool restricted)
        {
            if (!api.SimpleSequenceType.IsInstanceOfType(sequence) || !ValidObject(sequence))
                return "UNSAFE_ANIM_REFERENCE";
            if (!SkeletonMatches(sequence)) return "SKELETON_MISMATCH";
            if (api.ForcesFlight(sequence)) return "ROOT_MOTION_FORCE_FLY";
            string unsafeNotify = restricted ? null : FindUnsafeNotify(sequence);
            if (unsafeNotify != null) return "UNSAFE_ANIM_NOTIFY: " + unsafeNotify;
            return null;
        }

        private static string ValidateMontage(object montage, out object replacement)
        {
            replacement = null;
            if (!SkeletonMatches(montage)) return "SKELETON_MISMATCH";
            string unsafeNotify = FindUnsafeNotify(montage);
            if (unsafeNotify != null) return "UNSAFE_ANIM_NOTIFY: " + unsafeNotify;
            object tracks = api.SlotTracks(montage);
            int count = tracks == null ? 0 : api.TrackCount(tracks);
            if (count <= 0) return "EMPTY_MONTAGE";
            bool unsupportedSlot = false;
            object onlySequence = null;
            for (int i = 0; i < count; ++i)
            {
                object track = api.TrackAt(tracks, i);
                string slotName = api.SlotName(track);
                if (slotName == "SeqFace") return "FACE_SLOT_REQUIRES_FACE_COMMAND";
                if (slotName != "DefaultSlot" && slotName != "UpperLayerSlot") unsupportedSlot = true;
                object segments = api.Segments(api.AnimTrack(track));
                int segmentCount = segments == null ? 0 : api.SegmentCount(segments);
                if (segmentCount <= 0) return "EMPTY_MONTAGE";
                for (int j = 0; j < segmentCount; ++j)
                {
                    object sequence = api.AnimReference(api.SegmentAt(segments, j));
                    // Composite sequences can hide additional tracks and notifies.
                    if (!api.SimpleSequenceType.IsInstanceOfType(sequence) || !ValidObject(sequence))
                        return "UNSAFE_ANIM_REFERENCE";
                    if (!SkeletonMatches(sequence) && !IsSharedTransition(sequence, slotName)) return "SKELETON_MISMATCH";
                    if (api.ForcesFlight(sequence)) return "ROOT_MOTION_FORCE_FLY";
                    unsafeNotify = FindUnsafeNotify(sequence);
                    if (unsafeNotify != null) return "UNSAFE_ANIM_NOTIFY: " + unsafeNotify;
                    if (count == 1 && segmentCount == 1) onlySequence = sequence;
                }
            }
            if (!unsupportedSlot) return null;
            if (onlySequence == null) return "UNSUPPORTED_MONTAGE_SLOT";
            if (!SkeletonMatches(onlySequence)) return "SKELETON_MISMATCH";
            replacement = onlySequence;
            return null;
        }

        private static bool IsSharedTransition(object sequence, string slotName)
        {
            return IsSharedTransition(sequence, slotName, player.SkeletonPath);
        }

        private static bool IsSharedTransition(object sequence, string slotName, string skeleton)
        {
            if (slotName != "DefaultSlot" || !ValidSkeleton(api.AssetSkeleton(sequence))) return false;
            // Shipped photo montages reference these body-type transitions from their own DefaultSlot.
            const string roleRoot = "/Game/Aki/Character/Role/";
            if (skeleton == null || !skeleton.StartsWith(roleRoot, StringComparison.OrdinalIgnoreCase)) return false;
            int bodyEnd = skeleton.IndexOf('/', roleRoot.Length);
            if (bodyEnd < 0) return false;
            string bodyFolder = skeleton.Substring(0, bodyEnd);
            string path = api.SequencePathName(sequence);
            return string.Equals(path, bodyFolder + "/BaseAnim/Stand1.Stand1", StringComparison.OrdinalIgnoreCase)
                || string.Equals(path, bodyFolder + "/BaseAnim2/Stand1.Stand1", StringComparison.OrdinalIgnoreCase)
                || string.Equals(path, bodyFolder + "/BaseAnim/Sit_Stand.Sit_Stand", StringComparison.OrdinalIgnoreCase);
        }

        private static string FindUnsafeNotify(object asset, bool allowCameraShake = false)
        {
            object notifies = api.Notifies(asset);
            int count = notifies == null ? 0 : api.NotifyCount(notifies);
            for (int i = 0; i < count; ++i)
            {
                object notify = api.NotifyAt(notifies, i);
                string blocked = BlockedNotify(api.InstantNotify(notify), allowCameraShake)
                    ?? BlockedNotify(api.NotifyState(notify), allowCameraShake);
                if (blocked != null) return blocked;
            }
            return null;
        }

        private static string BlockedNotify(object notify, bool allowCameraShake = false)
        {
            if (notify == null) return null;
            if (!ValidObject(notify)) return "INVALID_NOTIFY";
            string path = api.NativeClassPath(notify);
            if (string.IsNullOrEmpty(path)) return "UNRESOLVED_NOTIFY_CLASS";
            // Studio/Cross proxy meshes always run with KuroSkipAnimNotifies=true, so camera shake cannot fire.
            if (allowCameraShake && path.Equals("/Game/Aki/TypeScript/Game/AnimNotify/TsAnimNotifyCameraShake.TsAnimNotifyCameraShake_C", StringComparison.OrdinalIgnoreCase))
                return null;
            foreach (string forbidden in BlockedNotifyClasses)
                if (path.IndexOf(forbidden, StringComparison.OrdinalIgnoreCase) >= 0) return path;
            return null;
        }

        private static bool SkeletonMatches(object asset)
        {
            if (!ValidObject(asset)) return false;
            object skeleton = api.AssetSkeleton(asset);
            object meshSkeleton = player.Skeleton;
            object animSkeleton = api.CurrentSkeleton(player.Animation);
            return ValidSkeleton(skeleton) && ValidSkeleton(meshSkeleton) && ValidSkeleton(animSkeleton)
                && SameObject(skeleton, meshSkeleton) && SameObject(skeleton, animSkeleton);
        }

        private static bool ValidSkeleton(object instance)
        {
            return api.SkeletonType.IsInstanceOfType(instance) && ValidObject(instance);
        }

        // UE 4.0 NativePtr runs NativePtrAssert even during teardown.
        // IsValid reads the backing field without invoking the throwing getter.
        private static IntPtr ValidPointer(object instance)
        {
            if (instance == null || !api.ValidObject(instance)) return IntPtr.Zero;
            try { return api.NativePointer(instance); }
            catch (Exception error)
            {
                if (error.GetType().FullName != "UnrealEngine.Utils.InvalidUObjectOwnerException") throw;
                return IntPtr.Zero;
            }
        }

        private static bool ValidObject(object instance)
        {
            return ValidPointer(instance) != IntPtr.Zero;
        }

        private static bool SameObject(object first, object second)
        {
            if (first == null || second == null) return ReferenceEquals(first, second);
            IntPtr pointer = ValidPointer(first);
            return pointer != IntPtr.Zero && (ReferenceEquals(first, second) || pointer == ValidPointer(second));
        }

        private static bool StartMontage(object montage, object sequence, string assetPath, int mode, float position, bool restricted)
        {
            object animation = player.Animation;
            bool stoppedPrevious = false;
            if (!restrictedAction && activeNativeAnim != null && crossIdleApi != null)
            {
                object prevAnim = activeNativeAnim;
                object prevOwner = montageOwner;
                object prevMontage = activeMontage;
                activeNativeAnim = null;
                crossIdleApi.StopAnimationEffects(prevAnim, player.MeshComponent, prevOwner, delegate {
                    if (prevMontage != null && ValidObject(prevOwner) && ValidObject(prevMontage))
                    {
                        api.Stop(prevOwner, BlendSeconds, prevMontage);
                        stoppedPrevious = true;
                    }
                });
            }
            if (restrictedAction)
            {
                StopBodyMontage();
                ClearActionSource();
            }
            if (restricted)
            {
                savedSkipNotifies = api.GetSkipNotifies(player.MeshComponent);
                skipNotifyOwner = player.MeshComponent;
                api.SetSkipNotifies(skipNotifyOwner, true);
            }
            object started;
            float length;
            if (sequence != null)
            {
                length = api.SequenceLength(sequence);
                // Ease a natural ending without consuming the motion in short
                // clips. Hold and loop modes keep their authored end behavior.
                float fadeOut = mode == 2 ? 0.05f : BlendSeconds;
                if (mode == 0 && !restricted && length > 0f)
                    fadeOut = Math.Min(0.42f, length * 0.22f);
                started = api.PlayDynamic(animation, sequence, 1, fadeOut, position, false);
                if (length <= 0f && started != null) length = api.SequenceLength(started);
                if (started == null) lastError = "DYNAMIC_MONTAGE_PLAY_RETURNED_NULL path=" + assetPath;
            }
            else
            {
                length = api.PlayDirect(animation, montage, position);
                started = length > 0f ? montage : null;
                if (started == null)
                    lastError = "MONTAGE_PLAY_RETURNED_" + length.ToString("R", CultureInfo.InvariantCulture)
                        + " path=" + assetPath + " asset_len="
                        + api.SequenceLength(montage).ToString("R", CultureInfo.InvariantCulture);
            }
            if (started == null)
            {
                RestoreSkipNotifies();
                return false;
            }

            object previous = activeMontage;
            object previousOwner = montageOwner;
            sourceMontage = montage;
            sourceSequence = sequence;
            activeNativeAnim = sequence ?? montage;
            DisposeNativeMedia();
            if (crossFxApi != null)
                activeNativeMedia = crossFxApi.AcquireNativeMedia(activeNativeAnim, length, player, restricted);
            activeAsset = assetPath;
            activeMontage = started;
            montageOwner = animation;
            restrictedAction = restricted;
            paused = false;
            if (faceSlotState == FaceSlot.Shared && (faceMontage != null || pendingFace != null)) StopFace();
            if (!stoppedPrevious && previous != null && !SameObject(previous, started) && ValidObject(previousOwner)
                && ValidObject(previous))
                api.Stop(previousOwner, BlendSeconds, previous);

            activeMode = mode;
            loop = mode == 1;
            holdEnd = mode == 2;
            ApplyMontageLoop();
            if (libraryNative && crossApi != null)
                crossApi.MontageRate.Invoke(montageOwner, new object[] { activeMontage, libraryRate });
            SetHoldPosition(length);
            Trace("PLAY_STARTED path=" + activeAsset + " len=" + length.ToString("R", CultureInfo.InvariantCulture)
                + (sequence != null ? " kind=SEQ" : ""));
            return true;
        }

        private static void ApplyMontageLoop()
        {
            if (sourceSequence != null)
                api.SetNextSection(montageOwner, "Default", loop ? "Default" : "None", activeMontage);
            else
                api.SetBodyLoop(montageOwner, activeMontage, loop);
        }

        private static void ChangePlayMode(int mode)
        {
            bool resumeHeld = paused && holdEnd && holdPosition == 0f;
            activeMode = mode;
            loop = mode == 1;
            holdEnd = mode == 2;
            ApplyMontageLoop();
            SetHoldPosition(api.SequenceLength(sourceSequence ?? sourceMontage));
            if (resumeHeld)
            {
                api.Resume(montageOwner, activeMontage);
                paused = false;
            }
        }

        private static void SetHoldPosition(float length)
        {
            holdPosition = 0f;
            if (!holdEnd || length <= 0f) return;
            float poseEnd = sourceSequence != null ? length : api.BodyPoseEnd(sourceMontage, length);
            // Finish before the montage's blend-out or an appended Stand1 segment.
            float lead = sourceSequence != null ? 0.055f : 0.27f;
            holdPosition = Math.Max(poseEnd * 0.5f, poseEnd - 0.025f);
            holdTrigger = Math.Max(poseEnd * 0.35f, poseEnd - lead);
        }

        private static void CancelLoad(ref LoadRequest channel)
        {
            LoadRequest request = channel;
            channel = null;
            if (request != null && request.Id != api.InvalidLoadId && !request.Ready)
                api.Cancel(request.Resource, request.Id);
        }

        private static void ForgetActiveMontage()
        {
            activeMontage = null;
            montageOwner = null;
            paused = false;
            holdPosition = 0f;
        }

        private static void ClearActionSource()
        {
            sourceMontage = null;
            sourceSequence = null;
            activeAsset = null;
            lastKnownNativePos = 0f;
        }

        private static void DisposeNativeMedia()
        {
            NativeMediaState media = activeNativeMedia;
            activeNativeMedia = null;
            if (media != null) media.Dispose();
        }

        private static void RestoreSkipNotifies()
        {
            DisposeNativeMedia();
            object mesh = skipNotifyOwner;
            skipNotifyOwner = null;
            restrictedAction = false;
            if (ValidObject(mesh)) api.SetSkipNotifies(mesh, savedSkipNotifies);
        }

        private static void StopBodyMontage()
        {
            object owner = montageOwner;
            object montage = activeMontage;
            object nativeAnim = activeNativeAnim;
            activeNativeAnim = null;
            DisposeNativeMedia();
            ForgetActiveMontage();
            try
            {
                Action stopFn = delegate {
                    if (montage != null && ValidObject(owner) && ValidObject(montage))
                        api.Stop(owner, restrictedAction ? 0f : BlendSeconds, montage);
                };
                if (nativeAnim != null && crossIdleApi != null)
                    crossIdleApi.StopAnimationEffects(nativeAnim, player.MeshComponent, owner, stopFn);
                else
                    stopFn();
            }
            finally { RestoreSkipNotifies(); }
        }

        private static void StopAction()
        {
            StopCross("STOP", true);
            libraryNative = false;
            ClearActionSource();
            try { CancelLoad(ref pending); }
            finally
            {
                try { StopBodyMontage(); }
                finally { StopFace(); }
            }
        }

        private static void InterruptAction(string reason)
        {
            SetCinemaRest(false);
            StopCross(reason, reason != "PLAYER_CHANGED" && reason != "WORLD_EXIT" && reason != "ASSEMBLY_REBIND");
            if (pending == null && activeMontage == null && pendingFace == null && faceMontage == null) return;
            Trace("ACTION_INTERRUPTED seq=" + playSequence + " reason=" + reason +
                (player.Self == null ? "" : " move=" + api.MoveState(player.State) +
                 " position=" + api.PositionState(player.State) + " speed=" + api.Speed(player.Move)));
            StopAction();
        }

        private static void CleanupStep(string name, Action action)
        {
            try { action(); }
            catch (Exception error)
            {
                string failure = Describe(name + "_FAILED", error);
                lastError = lastError == null ? failure : lastError + " | " + failure;
                Trace(failure);
            }
        }

        private static void ReleaseWorldFeatures(string reason,bool keepActors=false)
        {
            CleanupStep("STUDIO_CLEANUP", delegate { CloseStudio(reason,keepActors); });
            CleanupStep("PLAYER_FX_CLEANUP", delegate { StopExprFx(-1,"WuWaLiveExprFx:leave"); });
            CleanupStep("PANEL_LOOK_CLEANUP", delegate { UpdatePanelLook(false); });
            CleanupStep("CURSOR_CLEANUP", ReleaseStandaloneCursor);
            CleanupStep("CINEMA_REST", delegate { SetCinemaRest(false); });
            CleanupStep("CINEMA_CLEANUP", StopCinema);
            CleanupStep("STAGE_OPTICS_CLEANUP", delegate { StopStageOptics(clockMs != null ? clockMs() : 0); });
            CleanupStep("RIG_CLEANUP", ResetPoseStudio);
            CleanupStep("PROBE_CLEANUP", delegate { ResetBoneProbe(reason); });
            CleanupStep("CROSS_CLEANUP", delegate { StopCross(reason, false); });
            CleanupStep("CROSS_PUBLICATION_CLEANUP", delegate { if (crossControl != null) crossControl(7, 0); });
            crossFadeUntil = 0;
            CleanupStep("FACE_MONTAGE_CLEANUP", StopFace);
            CleanupStep("MORPH_CLEANUP", ClearMorph);
            libraryNative = false;
            ClearActionSource();
            CleanupStep("BODY_LOAD_CLEANUP", delegate { CancelLoad(ref pending); });
            CleanupStep("BODY_MONTAGE_CLEANUP", StopBodyMontage);
        }

        private static void LeaveWorld(string reason = "ASSEMBLY_REBIND",bool keepActors=false)
        {
            if(!keepActors&&studioApi!=null)studioApi.ClearRoster();
            try { ReleaseWorldFeatures(reason,keepActors); }
            finally
            {
                inPhotoMode = false;
                photoUiHidden = false;
                photoRecoverUntilMs = 0;
                lastKnownNativePos = photoSavedPosition = 0f;
                photoSavedPaused = false;
                player = new Player();
                morphNames = null;
                faceCapabilities = morphCount = 0;
            }
        }

        private static void ReportWorldExit()
        {
            lastError = null;
            LeaveWorld("WORLD_EXIT");
            stage = "NO_PLAYER";
            Report();
        }

        private static void Recover(string operation, Exception error)
        {
            lastError = Describe(operation, error);
            Trace("RECOVER_STACK " + operation + " " + error.ToString().Replace('\r', ' ').Replace('\n', ' '));
            stage = "ERROR";
            if (api != null) ReleaseWorldFeatures(operation);
            if (reportState != null) CleanupStep("REPORT", Report);
        }

        private const string StandaloneCursorTag = "WuWaLiveStandalone";
        private static PropertyInfo cursorCenterInstanceProp, cursorInputMgrInstanceProp, cursorShowProp;
        private static MethodInfo cursorCenterRegister, cursorCenterUnregister;
        private static MethodInfo cursorInputMgrRefresh, cursorInputMgrSetShow, cursorInputMgrIsShow;
        private static MethodInfo cursorGetController, cursorSetGameAndUi, cursorSetGameOnly;
        private static object cursorForceObj, cursorController;
        private static bool cursorOwned, cursorKuroRegistered, cursorUeForced, cursorSavedShow;
        private static long cursorNextRefreshMs;
        private static string standaloneCursorBindingStatus = "UNBOUND";

        public static string StandaloneCursorBindingStatus() { return standaloneCursorBindingStatus; }

        private static void BindStandaloneCursor(Assembly game, Assembly engine)
        {
            cursorCenterInstanceProp = cursorInputMgrInstanceProp = cursorShowProp = null;
            cursorCenterRegister = cursorCenterUnregister = null;
            cursorInputMgrRefresh = cursorInputMgrSetShow = cursorInputMgrIsShow = null;
            cursorGetController = cursorSetGameAndUi = cursorSetGameOnly = null;
            cursorForceObj = cursorController = null;
            cursorOwned = cursorKuroRegistered = cursorUeForced = cursorSavedShow = false;
            cursorNextRefreshMs = 0;

            bool kuroReady = false;
            bool ueReady = false;
            try
            {
                if (game != null)
                {
                    Type center = game.GetType("CSharpScript.Game.Ui.InputExtraShowCursorCenter", false);
                    Type extraIface = game.GetType("CSharpScript.Game.Ui.IExtraShowCursor", false);
                    Type inputMgr = game.GetType("CSharpScript.Game.Ui.InputManager", false);
                    Type forceType = game.GetType("GameMainViewProxy+ForceShowCursor", false) ??
                        game.GetType("CSharpScript.Game.KuroSimpleCombat.PB.PinballBattleSubController+AlwaysShowCursor", false);
                    if (center != null && extraIface != null && inputMgr != null && forceType != null)
                    {
                        PropertyInfo cInst = center.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static | BindingFlags.FlattenHierarchy);
                        MethodInfo cReg = center.GetMethod("RegisterExtraRefreshData", BindingFlags.Public | BindingFlags.Instance, null, new Type[] { typeof(string), extraIface }, null);
                        MethodInfo cUnreg = center.GetMethod("UnRegisterExtraRefreshData", BindingFlags.Public | BindingFlags.Instance, null, new Type[] { typeof(string) }, null);
                        PropertyInfo mInst = inputMgr.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static | BindingFlags.FlattenHierarchy);
                        MethodInfo mRef = inputMgr.GetMethod("RefreshCursor", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance, null, Type.EmptyTypes, null);
                        MethodInfo mSet = inputMgr.GetMethod("SetShowCursor", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance, null, new Type[] { typeof(bool), typeof(bool) }, null);
                        MethodInfo mIs = inputMgr.GetMethod("IsShowMouseCursor", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance, null, Type.EmptyTypes, null);
                        object force = Activator.CreateInstance(forceType, true);
                        if (cInst != null && cReg != null && cUnreg != null && mInst != null && mRef != null && force != null)
                        {
                            cursorCenterInstanceProp = cInst;
                            cursorCenterRegister = cReg;
                            cursorCenterUnregister = cUnreg;
                            cursorInputMgrInstanceProp = mInst;
                            cursorInputMgrRefresh = mRef;
                            cursorInputMgrSetShow = mSet;
                            cursorInputMgrIsShow = mIs;
                            cursorForceObj = force;
                            kuroReady = true;
                        }
                    }
                }
            }
            catch (Exception error)
            {
                cursorCenterInstanceProp = cursorInputMgrInstanceProp = null;
                cursorCenterRegister = cursorCenterUnregister = null;
                cursorInputMgrRefresh = cursorInputMgrSetShow = cursorInputMgrIsShow = null;
                cursorForceObj = null;
                Trace(Describe("STANDALONE_CURSOR_KURO_BIND_UNAVAILABLE", error));
            }

            try
            {
                if (engine != null)
                {
                    Type gameplay = engine.GetType("UnrealEngine.UGameplayStatics", false);
                    Type pc = engine.GetType("UnrealEngine.APlayerController", false);
                    panelLookMethod = pc == null ? null : pc.GetMethod("SetIgnoreLookInput", new Type[] { typeof(bool) });
                    Type uobject = engine.GetType("UnrealEngine.UObject", false);
                    Type wb = engine.GetType("UnrealEngine.UWidgetBlueprintLibrary", false);
                    if (gameplay != null && uobject != null)
                        cursorGetController = gameplay.GetMethod("GetPlayerController", new Type[] { uobject, typeof(int) });
                    if (pc != null)
                        cursorShowProp = pc.GetProperty("bShowMouseCursor", BindingFlags.Public | BindingFlags.Instance);
                    if (wb != null)
                    {
                        foreach (MethodInfo m in wb.GetMethods(BindingFlags.Public | BindingFlags.Static))
                        {
                            if (m.Name == "SetInputMode_GameAndUI" && m.GetParameters().Length == 4) cursorSetGameAndUi = m;
                            else if (m.Name == "SetInputMode_GameOnly" && m.GetParameters().Length == 1) cursorSetGameOnly = m;
                        }
                    }
                    ueReady = cursorGetController != null && cursorShowProp != null;
                }
            }
            catch (Exception error)
            {
                cursorGetController = cursorSetGameAndUi = cursorSetGameOnly = null;
                cursorShowProp = null;
                Trace(Describe("STANDALONE_CURSOR_UE_BIND_UNAVAILABLE", error));
            }

            standaloneCursorBindingStatus = kuroReady && ueReady ? "PASS (kuro=1, ue=1)" :
                kuroReady ? "PASS (kuro=1, ue=0)" : ueReady ? "PASS (kuro=0, ue=1)" : "UNAVAILABLE";
        }

        private static object panelLookController;
        private static MethodInfo panelLookMethod;
        private static void UpdatePanelLook(bool wanted)
        {
            if (panelLookMethod == null) return;
            object pc = wanted ? ResolveStandalonePlayerController() : null;
            if (SameObject(pc, panelLookController)) return;
            // This is a counter on AController. Release only our own increment.
            if (panelLookController != null)
            {
                if (ValidObject(panelLookController))
                    panelLookMethod.Invoke(panelLookController, new object[] { false });
                panelLookController = null;
                Trace("PANEL_LOOK_RELEASED");
            }
            if (pc != null)
            {
                panelLookMethod.Invoke(pc, new object[] { true });
                panelLookController = pc;
                Trace("PANEL_LOOK_HELD");
            }
        }
        private static object ResolveStandalonePlayerController()
        {
            if (cursorGetController == null || api == null) return null;
            object context = player.Actor != null ? api.NativeActor(player.Actor) : null;
            if (!ValidObject(context)) context = player.World;
            if (!ValidObject(context)) return null;
            object pc = cursorGetController.Invoke(null, new object[] { context, 0 });
            return ValidObject(pc) ? pc : null;
        }

        private static void UpdateStandaloneCursor(bool wanted, bool photoOpen = false)
        {
            bool hasKuro = cursorCenterInstanceProp != null && cursorCenterRegister != null &&
                cursorInputMgrInstanceProp != null && cursorInputMgrRefresh != null && cursorForceObj != null;
            bool hasUe = cursorGetController != null && cursorShowProp != null;
            if (!hasKuro && !hasUe) return;
            if (!wanted)
            {
                if (cursorOwned || cursorKuroRegistered || cursorUeForced) ReleaseStandaloneCursor(photoOpen);
                return;
            }
            // Game Photo Mode already shows the mouse cursor natively; avoid fighting its input mode.
            if (photoOpen) return;

            long now = clockMs != null ? clockMs() : 0;
            bool kuroShowing = false;
            if (hasKuro)
            {
                try
                {
                    object center = cursorCenterInstanceProp.GetValue(null, null);
                    object im = cursorInputMgrInstanceProp.GetValue(null, null);
                    if (center != null && im != null)
                    {
                        if (!cursorKuroRegistered)
                        {
                            cursorCenterRegister.Invoke(center, new object[] { StandaloneCursorTag, cursorForceObj });
                            cursorKuroRegistered = true;
                            cursorOwned = true;
                            cursorInputMgrRefresh.Invoke(im, null);
                            if (cursorInputMgrIsShow != null && !(bool)cursorInputMgrIsShow.Invoke(im, null) && cursorInputMgrSetShow != null)
                                cursorInputMgrSetShow.Invoke(im, new object[] { true, true });
                            cursorNextRefreshMs = now + 250;
                            Trace("STANDALONE_CURSOR_ACQUIRED mode=kuro");
                        }
                        else if (cursorInputMgrIsShow != null && !(bool)cursorInputMgrIsShow.Invoke(im, null) && now >= cursorNextRefreshMs)
                        {
                            cursorInputMgrRefresh.Invoke(im, null);
                            cursorNextRefreshMs = now + 250;
                        }
                        if (cursorInputMgrIsShow != null)
                            kuroShowing = (bool)cursorInputMgrIsShow.Invoke(im, null);
                        else
                            kuroShowing = cursorKuroRegistered;
                    }
                }
                catch (Exception error)
                {
                    if (now >= cursorNextRefreshMs)
                    {
                        cursorNextRefreshMs = now + 1000;
                        Trace(Describe("STANDALONE_CURSOR_KURO_UPDATE_FAILED", error));
                    }
                }
            }

            if (hasUe && !kuroShowing)
            {
                try
                {
                    object pc = ResolveStandalonePlayerController();
                    if (pc == null) return;
                    bool shown = (bool)cursorShowProp.GetValue(pc, null);
                    if (!cursorUeForced || !ReferenceEquals(pc, cursorController))
                    {
                        if (!shown)
                        {
                            cursorController = pc;
                            cursorSavedShow = false;
                            cursorShowProp.SetValue(pc, true, null);
                            if (cursorSetGameAndUi != null)
                                cursorSetGameAndUi.Invoke(null, new object[] { pc, null, false, false });
                            cursorUeForced = true;
                            cursorOwned = true;
                            Trace("STANDALONE_CURSOR_ACQUIRED mode=ue_fallback");
                        }
                    }
                    else if (!shown)
                    {
                        cursorShowProp.SetValue(pc, true, null);
                        if (cursorSetGameAndUi != null)
                            cursorSetGameAndUi.Invoke(null, new object[] { pc, null, false, false });
                    }
                }
                catch (Exception error)
                {
                    if (now >= cursorNextRefreshMs)
                    {
                        cursorNextRefreshMs = now + 1000;
                        Trace(Describe("STANDALONE_CURSOR_UE_UPDATE_FAILED", error));
                    }
                }
            }
        }

        private static void ReleaseStandaloneCursor() { ReleaseStandaloneCursor(false); }

        private static void ReleaseStandaloneCursor(bool preserveNativeCursor)
        {
            if (!cursorOwned && !cursorKuroRegistered && !cursorUeForced) return;
            bool wasKuro = cursorKuroRegistered;
            bool wasUe = cursorUeForced;
            object pc = cursorController;
            bool restore = cursorSavedShow;
            cursorOwned = false;
            cursorKuroRegistered = false;
            cursorUeForced = false;
            cursorController = null;
            cursorSavedShow = false;
            cursorNextRefreshMs = 0;

            bool kuroWantsCursor = false;
            if (wasKuro && cursorCenterInstanceProp != null && cursorCenterUnregister != null)
            {
                try
                {
                    object center = cursorCenterInstanceProp.GetValue(null, null);
                    if (center != null)
                        cursorCenterUnregister.Invoke(center, new object[] { StandaloneCursorTag });
                    object im = cursorInputMgrInstanceProp != null ? cursorInputMgrInstanceProp.GetValue(null, null) : null;
                    if (im != null && cursorInputMgrRefresh != null)
                        cursorInputMgrRefresh.Invoke(im, null);
                    if (im != null && cursorInputMgrIsShow != null)
                        kuroWantsCursor = (bool)cursorInputMgrIsShow.Invoke(im, null);
                    Trace("STANDALONE_CURSOR_RELEASED mode=kuro");
                }
                catch (Exception error)
                {
                    Trace(Describe("STANDALONE_CURSOR_KURO_RELEASE_FAILED", error));
                }
            }

            if (wasUe && !kuroWantsCursor && !preserveNativeCursor && pc != null && cursorShowProp != null)
            {
                try
                {
                    if (!ValidObject(pc)) return;
                    cursorShowProp.SetValue(pc, restore, null);
                    if (!restore && cursorSetGameOnly != null)
                        cursorSetGameOnly.Invoke(null, new object[] { pc });
                    Trace("STANDALONE_CURSOR_RELEASED mode=ue_fallback restored=" + (restore ? "1" : "0"));
                }
                catch (Exception error)
                {
                    Trace(Describe("STANDALONE_CURSOR_UE_RELEASE_FAILED", error));
                }
            }
        }

        private static string Describe(string operation, Exception error)
        {
            return operation + ": " + error.GetBaseException().Message;
        }

        private static bool ReadConfig(out Config config)
        {
            config = new Config();
            Marshal.WriteByte(buffers.Input, 0);
            Marshal.WriteByte(buffers.FaceInput, 0);
            return pollConfig(out config.Enabled, out config.LookAt, out config.LinkIdleCinema,
                out config.CameraValid, out config.IdleCinema, out config.FirstPerson,
                out config.X, out config.Y, out config.Z, out config.CameraPawn, out config.Sequence, out config.Command,
                out config.Loop, buffers.Input, Utf8Buffers.Capacity, out config.FaceSequence,
                buffers.FaceInput, Utf8Buffers.Capacity, out config.AutoClearFace, out config.PauseBlink) > 0;
        }

        private static void Report()
        {
            if (!string.Equals(reportedStage, stage, StringComparison.Ordinal))
            {
                reportedStage = stage;
                Trace("HOST_STAGE " + stage + " role=" + player.Role);
            }
            if (!string.Equals(reportedError, lastError, StringComparison.Ordinal))
            {
                reportedError = lastError;
                if (lastError != null) Trace("HOST_ERROR " + lastError);
            }
            int packedCapabilities = (faceCapabilities & 0xFF)
                | (inPhotoMode ? (1 << 8) : 0)
                | (photoUiHidden ? (1 << 9) : 0);
            reportState(player.Self == null ? 0 : 1, player.Role, player.Skin, player.Model,
                activeMontage != null || (cross != null && cross.Written) ? 1 : 0,
                paused || (cross != null && cross.Paused) ? 1 : 0,
                pending != null || (cross != null && !cross.Written) ? 1 : 0,
                0, 0,
                buffers.Write(1, player.MeshPath), buffers.Write(2, player.SkeletonPath),
                buffers.Write(3, cross != null ? cross.Path : activeAsset ?? (pending == null ? null : pending.Path)),
                buffers.Write(4, stage), buffers.Write(5, lastError), packedCapabilities, morphCount, morphId);
        }

        private static void Trace(string message)
        {
            if (logEvent != null) logEvent(buffers.Write(6, message));
        }

        private struct Config
        {
            internal int Enabled, LookAt, LinkIdleCinema, CameraValid, IdleCinema, FirstPerson, Command, Loop;
            internal long Sequence, FaceSequence;
            internal int AutoClearFace, PauseBlink;
            internal float X, Y, Z;
            internal IntPtr CameraPawn;
        }

        private struct Player
        {
            internal object Self, Actor, Entity, Team, World, Move, State, Mesh, MeshComponent, Skeleton, Animation, PerformModel;
            internal int RuntimeRole, Role, Skin, Model;
            internal string MeshPath, SkeletonPath;
        }

        private struct Coordinates
        {
            internal readonly double X, Y, Z;

            public Coordinates(double x, double y, double z)
            {
                X = x;
                Y = y;
                Z = z;
            }

            internal bool IsFinite
            {
                get
                {
                    return !double.IsNaN(X) && !double.IsInfinity(X) && !double.IsNaN(Y)
                        && !double.IsInfinity(Y) && !double.IsNaN(Z) && !double.IsInfinity(Z);
                }
            }
        }

        private sealed class LoadRequest
        {
            internal readonly object Resource, Self, Entity, Animation;
            internal readonly string Path;
            internal readonly long Sequence, Started;
            internal readonly int Role;
            internal readonly bool IsSequence, Restricted;
            internal int Id;
            internal object Asset;
            internal string CallbackPath;
            private int completion;

            internal LoadRequest(object resource, string path, long sequence, Player current, long started, bool isSequence,
                bool restricted)
            {
                Resource = resource;
                Path = path;
                Sequence = sequence;
                Self = current.Self;
                Entity = current.Entity;
                Animation = current.Animation;
                Role = current.Role;
                Started = started;
                IsSequence = isSequence;
                Restricted = restricted;
                Id = api.InvalidLoadId;
            }

            internal bool Ready { get { return Thread.VolatileRead(ref completion) == 2; } }

            public void Complete<T>(T asset, string path) where T : class
            {
                if (Interlocked.CompareExchange(ref completion, 1, 0) != 0) return;
                Asset = asset;
                CallbackPath = path;
                Thread.VolatileWrite(ref completion, 2);
            }
        }

        private sealed class Utf8Buffers
        {
            internal const int Capacity = 8192;
            private readonly IntPtr address = Marshal.AllocHGlobal(13 * Capacity);
            private readonly byte[] bytes = new byte[Capacity];
            private readonly char[] chars = new char[Capacity];
            private readonly string[] last = new string[10];
            private readonly Encoding utf8Input = new UTF8Encoding(false, true);
            private readonly Encoder encoder = Encoding.UTF8.GetEncoder();

            internal Utf8Buffers()
            {
                for (int i = 0; i < last.Length; ++i) Marshal.WriteByte(address, i * Capacity, 0);
            }

            ~Utf8Buffers() { Marshal.FreeHGlobal(address); }

            internal IntPtr Input { get { return address; } }

            internal IntPtr FaceInput { get { return IntPtr.Add(address, 10 * Capacity); } }
            internal string ReadInput() { return ReadInputAt(Input); }
            internal string ReadFaceInput() { return ReadInputAt(FaceInput); }

            internal IntPtr Duo { get { return IntPtr.Add(address, 11 * Capacity); } }
            internal IntPtr DuoFace { get { return IntPtr.Add(address, 12 * Capacity); } }
            internal string ReadInputAt(IntPtr input)
            {
                int count = 0;
                while (count < Capacity && (bytes[count] = Marshal.ReadByte(input, count)) != 0) ++count;
                if (count == Capacity) return null;
                try { return utf8Input.GetString(bytes, 0, count); }
                catch (DecoderFallbackException) { return null; }
            }

            internal IntPtr Write(int index, string value)
            {
                IntPtr output = IntPtr.Add(address, index * Capacity);
                if (ReferenceEquals(value, last[index])) return output;
                int written = 0;
                if (!string.IsNullOrEmpty(value))
                {
                    int count = Math.Min(value.Length, chars.Length);
                    value.CopyTo(0, chars, 0, count);
                    int consumed;
                    bool complete;
                    encoder.Reset();
                    encoder.Convert(chars, 0, count, bytes, 0, Capacity - 1, true, out consumed, out written, out complete);
                    Marshal.Copy(bytes, 0, output, written);
                }
                Marshal.WriteByte(output, written, 0);
                last[index] = value;
                return output;
            }
        }

        private sealed class GameApi
        {
            private const BindingFlags Declared = BindingFlags.Public | BindingFlags.NonPublic |
                BindingFlags.Instance | BindingFlags.Static | BindingFlags.DeclaredOnly;

            internal readonly Assembly CoreAssembly;
            internal readonly Type AnimationType, MontageType, SkeletonType, SimpleSequenceType, LoadCallback, LoadSequenceCallback;
            internal readonly int Ground, Air, Stand, InvalidLoadId;
            internal readonly MethodInfo CompleteLoad, CompleteSequenceLoad;
            internal readonly Func<object> Team, PerformModel, Plot, SequenceController, World,
                ResourceSystem, Photograph;
            internal readonly Func<object, object> ActorComponent, ActorEntity, CreatureData, MoveComponent, UnifiedState,
                ActorMesh, AnimationMesh, NativeActor, SkeletalMesh, MainAnimation, MeshAnimation,
                ActorForward, PerformComponent, SequenceModel, CurrentEntity,
                AssetSkeleton, MeshSkeleton, CurrentSkeleton, Notifies, SlotTracks, AnimTrack, Segments, AnimReference,
                NotifyState, InstantNotify;
            internal readonly Func<object, bool> Autonomous, EntityValid, MapReady, InPlot, InTemplate, SequencePlaying,
                PerformInPlot, InFight, HasMoveInput, ValidObject, PhotoOpen, IsPlayer,
                PhotoInMission, PhotoInFight, PhotoInTogether, PhotoInEntity,
                PhotoMainIsShow, PhotoMainVisibleMode, PhotoMainInCapture,
                PhotoViewIsShow, PhotoViewVisibleMode;
            internal readonly Action<object> PhotoResetMontage;
            internal readonly Func<object> UiManagerInstance;
            internal readonly Func<object, object, object> UiGetViewByName;
            internal readonly Func<object, object, bool> UiIsViewShow;
            internal readonly object PhotoMainViewName, PhotoViewName, PhotoSaveViewName;
            internal readonly Func<object, float> SequenceLength;
            internal readonly Func<object, int> RoleId, SkinId, ModelId, PositionState, MoveState, NotifyCount, TrackCount, SegmentCount;
            internal readonly Func<object, double> Speed;
            internal readonly Func<object, IntPtr> NativePointer;
            internal readonly Func<object, string> PathName, SkeletonPathName, SequencePathName, SlotName, NativeClassPath;
            internal readonly Func<object, int, object> CameraManager, TrackAt, SegmentAt, NotifyAt;
            internal readonly Func<object, Coordinates> CameraLocation, HeadLocation, ReadVector, MeshLocation;
            internal readonly Action<object, object> Pause, Resume;
            internal readonly Action<object, int> Cancel;
            internal readonly Action<object, float, object> Stop;
            internal readonly Func<object, object, bool> IsPlaying;
            internal readonly Func<object, object, float> GetPosition;
            internal readonly Action<object, object, float> SetPosition;
            internal readonly Action<object, bool> SetSkipNotifies, WriteDisableBlink;
            internal readonly Func<object, bool> GetSkipNotifies, ReadDisableBlink;
            internal readonly string MorphStatus, CinemaCameraStatus, LegacyIkStatus;
            internal readonly Func<object, object> MeshMorphNames;
            internal readonly Func<object, int> MorphNameCount;
            internal readonly Func<object, int, string> MorphNameAt;
            internal readonly Action<object> DisposeMorphNames;
            internal readonly Action<object, object, float> SetAnimMorph;
            internal readonly Action<object, object, float, bool> SetMeshMorph;
            private readonly Action<object, object, object, object> setNextSection;
            private readonly Action<object, float, object> stopSlot;
            private readonly Func<object, object> sections;
            private readonly Func<object, int> sectionCount;
            private readonly Func<object, int, object> sectionAt;
            private readonly Func<object, string> sectionName, nextSectionName;
            private readonly Func<object, float> segmentStart, segmentClipStart, segmentClipEnd, segmentRate;
            private readonly Func<object, int> segmentLoops;
            private readonly Func<object, object> slotGroups, groupSlots;
            private readonly Func<object, int> groupCount, groupSlotCount;
            private readonly Func<object, int, object> groupAt;
            private readonly Func<object, int, string> groupSlotAt;
            private readonly Func<object, string, Delegate, int, string, int> load, loadSequence;
            private readonly ReadKuroRootMotion kuroRootMotion;
            private readonly MethodInfo playDirect, playDynamic;
            private readonly ConstructorInfo slotConstructor;
            private readonly object montageLength;
            private readonly int loadPriority;
            private object defaultSlot, faceSlot, defaultSection, noneSection;

            internal GameApi(Assembly game, Assembly core, Assembly engine)
            {
                if (game == null || core == null || engine == null)
                    throw new ArgumentNullException("assemblies", "Game, Core and Engine assembly objects are required.");
                AnimationType = RequiredType(game, "CharacterAnimationComponent", "Aki.Game.CharacterAnimationComponent",
                    "CSharpScript.Game.NewWorld.Character.Common.Component.CharacterAnimationComponent");
                if (Method(AnimationType, "UpdateHeadRotation", typeof(float)).ReturnType != typeof(void))
                    throw new MissingMethodException(AnimationType.FullName, "void UpdateHeadRotation(float)");
                CoreAssembly = core;
                MontageType = RequiredType(engine, "UnrealEngine.UAnimMontage");
                SkeletonType = RequiredType(engine, "UnrealEngine.USkeleton");
                SimpleSequenceType = RequiredType(engine, "UnrealEngine.UAnimSequence");
                Type meshComponent = RequiredType(engine, "UnrealEngine.USkeletalMeshComponent");
                Type skeletalMesh = RequiredType(engine, "UnrealEngine.USkeletalMesh");
                Type animInstance = RequiredType(engine, "UnrealEngine.UAnimInstance");
                Type uobject = RequiredType(engine, "UnrealEngine.UObject");
                Type nativeObject = RequiredType(engine, "UnrealEngine.UnrealObject", "UnrealEngine.UObject");
                Type teamModel = RequiredType(game, "SceneTeamModel", "Aki.Game.SceneTeamModel");
                Type plotModel = RequiredType(game, "CSharpScript.Game.Module.Plot.PlotModel", "Aki.Game.PlotModel");
                Type sequenceController = RequiredType(game, "CSharpScript.Game.Module.Plot.Sequence.SequenceController",
                    "Aki.Game.SequenceController");
                Type state = RequiredType(game, "CharacterUnifiedStateComponent", "Aki.Game.CharacterUnifiedStateComponent");
                Type resource = RequiredType(core, "ResourceSystem", "Aki.Core.ResourceSystem");

                MemberInfo actor = Member(AnimationType, "ActorComp");
                Type actorType = ValueType(actor);
                ActorComponent = Read<object>(actor);
                MemberInfo actorEntity = Member(actorType, "Entity");
                Type entity = ValueType(actorEntity);
                ActorEntity = Read<object>(actorEntity);
                EntityValid = Read<bool>(Member(entity, "Valid"));
                Autonomous = Read<bool>(Member(actorType, "IsAutonomousProxy"));

                MemberInfo selected = Member(teamModel, "GetCurrentEntity");
                Func<object, object> current = Read<object>(selected);
                Type selectionType = ValueType(selected);
                if (entity.IsAssignableFrom(selectionType))
                {
                    CurrentEntity = current;
                }
                else
                {
                    Func<object, bool> valid = Read<bool>(Member(selectionType, "Valid"));
                    Func<object, object> unwrap = Read<object>(Member(selectionType, "Entity"));
                    CurrentEntity = delegate(object team)
                    {
                        object handle = current(team);
                        return handle != null && valid(handle) ? unwrap(handle) : null;
                    };
                }
                Team = ReadStatic<object>(Member(teamModel, "Instance"));
                Type worldModel = FindType(game, "WorldModel", "Aki.Game.WorldModel");
                if (worldModel != null)
                {
                    World = ReadStatic<object>(Member(worldModel, "Instance"));
                    MapReady = Read<bool>(Member(worldModel, "GetMapDone"));
                }

                MemberInfo creature = Member(actorType, "CreatureData");
                Type creatureType = ValueType(creature);
                CreatureData = Read<object>(creature);
                RoleId = Read<int>(Member(creatureType, "GetRoleId"));
                SkinId = Read<int>(Member(creatureType, "GetSkinId"));
                ModelId = Read<int>(Member(creatureType, "GetModelId"));
                MemberInfo move = Member(AnimationType, "MoveComp");
                MoveComponent = Read<object>(move);
                HasMoveInput = Read<bool>(Member(ValueType(move), "HasMoveInput"));
                Speed = Read<double>(Member(ValueType(move), "Speed"));
                MeshLocation = CoordinateReader(meshComponent, Method(meshComponent, "D_K2_GetComponentLocation"));
                UnifiedState = Call<Func<object, object>>(GenericMethod(entity, "GetComponent", state, Type.EmptyTypes));
                InFight = Read<bool>(Member(state, "IsInFightState"));
                MemberInfo positionState = Member(state, "PositionState");
                MemberInfo moveState = Member(state, "MoveState");
                PositionState = Read<int>(positionState);
                MoveState = Read<int>(moveState);
                Ground = Convert.ToInt32(Enum.Parse(ValueType(positionState), "Ground", false));
                Air = Convert.ToInt32(Enum.Parse(ValueType(positionState), "Air", false));
                Stand = Convert.ToInt32(Enum.Parse(ValueType(moveState), "Stand", false));

                ActorMesh = Read<object>(Member(actorType, "SkeletalMesh"));
                AnimationMesh = Read<object>(Member(AnimationType, "Mesh"));
                MainAnimation = Read<object>(Member(AnimationType, "MainAnimInstance"));
                SkeletalMesh = Read<object>(Member(meshComponent, "SkeletalMesh"));
                MeshAnimation = Read<object>(Member(meshComponent, "GetAnimInstance"));
                PathName = Read<string>(Member(skeletalMesh, "GetPathName"));
                SkeletonPathName = Read<string>(Member(SkeletonType, "GetPathName"));
                NativePointer = Read<IntPtr>(Member(nativeObject, "NativePtr"));
                ValidObject = Read<bool>(Member(nativeObject, "IsValid"));

                Plot = ReadStatic<object>(Member(plotModel, "Instance"));
                InPlot = Read<bool>(Member(plotModel, "IsInPlot"));
                InTemplate = Read<bool>(Member(plotModel, "IsInTemplate"));
                SequenceController = ReadStatic<object>(Member(sequenceController, "Instance"));
                MemberInfo model = Member(sequenceController, "Model");
                SequenceModel = Read<object>(model);
                SequencePlaying = Read<bool>(Member(ValueType(model), "IsPlaying"));
                MemberInfo perform = Member(AnimationType, "PerformComp");
                PerformComponent = Read<object>(perform);
                PerformInPlot = Read<bool>(Member(ValueType(perform), "IsInPlot"));
                // PerformModel identity is still useful for transitions when available.
                Type performModel = FindType(game, "PerformModel", "Aki.Game.PerformModel");
                if (performModel != null)
                {
                    try { PerformModel = ReadStatic<object>(Member(performModel, "Instance")); }
                    catch (Exception error)
                    {
                        if (!IsBindingFailure(error)) throw;
                        Trace(Describe("PERFORM_MODEL_IDENTITY_UNAVAILABLE", error));
                    }
                }
                IsPlayer = Read<bool>(Member(AnimationType, "IsPlayer"));
                Type photo = RequiredType(game, "PhotographController");
                Photograph = ReadStatic<object>(Member(photo, "Instance"));
                PhotoOpen = Read<bool>(Member(photo, "IsOpenPhotograph"));
                PhotoInMission = TryBindPhotoBool(photo, "CheckIfInMission");
                PhotoInFight = TryBindPhotoBool(photo, "CheckIfInFightPhotographCamera");
                PhotoInTogether = TryBindPhotoBool(photo, "CheckIfInTogetherCamera");
                PhotoInEntity = TryBindPhotoBool(photo, "CheckIfInEntityCamera");
                PhotoResetMontage = TryBindPhotoAction(photo, "ResetPhotoMontage");
                try
                {
                    Type uiMgr = FindType(game, "CSharpScript.Game.Ui.UiManager", "UiManager", "Aki.Game.UiManager");
                    Type viewEnum = FindType(game, "CSharpScript.Game.Ui.EUiViewName", "EUiViewName", "Aki.Game.EUiViewName");
                    Type photoMainView = FindType(game, "PhotoMainView", "Aki.Game.PhotoMainView");
                    Type photoView = FindType(game, "PhotographView", "Aki.Game.PhotographView");
                    if (uiMgr != null && viewEnum != null)
                    {
                        MemberInfo umInst = FindMember(uiMgr, "Instance") ?? FindMember(uiMgr, "_instance");
                        if (umInst != null) UiManagerInstance = ReadStatic<object>(umInst);
                        FieldInfo fPm = viewEnum.GetField("PhotoMainView", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static);
                        if (fPm != null) PhotoMainViewName = fPm.GetValue(null);
                        FieldInfo fPv = viewEnum.GetField("PhotographView", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static);
                        if (fPv != null) PhotoViewName = fPv.GetValue(null);
                        FieldInfo fSave = viewEnum.GetField("PhotoSaveView", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static);
                        if (fSave != null) PhotoSaveViewName = fSave.GetValue(null);
                        MethodInfo mGet = uiMgr.GetMethod("GetViewByName", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance, null, new Type[] { viewEnum }, null);
                        if (mGet != null) UiGetViewByName = Call<Func<object, object, object>>(mGet);
                        MethodInfo mShow = uiMgr.GetMethod("IsViewShow", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance, null, new Type[] { viewEnum }, null);
                        if (mShow != null) UiIsViewShow = Call<Func<object, object, bool>>(mShow);
                    }
                    if (photoMainView != null)
                    {
                        MemberInfo mShow = FindMember(photoMainView, "IsShow");
                        if (mShow != null) PhotoMainIsShow = Read<bool>(mShow);
                        MemberInfo mVis = FindMember(photoMainView, "VisibleMode");
                        if (mVis != null) PhotoMainVisibleMode = Read<bool>(mVis);
                        MemberInfo mCap = FindMember(photoMainView, "IsInCaptureMode");
                        if (mCap != null) PhotoMainInCapture = Read<bool>(mCap);
                    }
                    if (photoView != null)
                    {
                        MemberInfo mIsShow = FindMember(photoView, "IsShow");
                        if (mIsShow != null) PhotoViewIsShow = Read<bool>(mIsShow);
                        MemberInfo mVis = FindMember(photoView, "VisibleMode");
                        if (mVis != null) PhotoViewVisibleMode = Read<bool>(mVis);
                    }
                }
                catch { }
                try
                {
                    ReadVector = CoordinateReader(RequiredType(core, "Vector", "Aki.Core.Vector"), null);
                    ActorForward = Read<object>(Member(actorType, "ActorForwardProxy"));
                    LegacyIkStatus = "PASS";
                }
                catch (Exception error)
                {
                    if (!IsBindingFailure(error)) throw;
                    LegacyIkStatus = Describe("IK_DIRECTION_UNAVAILABLE", error);
                }
                NativeActor = Read<object>(Member(actorType, "Actor"));
                try
                {
                    Type camera = RequiredType(engine, "UnrealEngine.APlayerCameraManager");
                    Type gameplay = RequiredType(engine, "UnrealEngine.UGameplayStatics");
                    Type names = RequiredType(game, "CharacterNameDefines");
                    MemberInfo headName = Member(names, "BIP_001_HEAD");
                    HeadLocation = CoordinateReader(meshComponent,
                        Method(meshComponent, "D_GetSocketLocation", ValueType(headName)), Member(names, "Instance"), headName);
                    CameraManager = Call<Func<object, int, object>>(Method(gameplay, "GetPlayerCameraManager", uobject, typeof(int)));
                    CameraLocation = CoordinateReader(camera, Member(camera, "D_GetCameraLocation"));
                    CinemaCameraStatus = "PASS";
                }
                catch (Exception error)
                {
                    if (!IsBindingFailure(error)) throw;
                    CinemaCameraStatus = Describe("CINEMA_CAMERA_BIND_FAILED", error);
                }

                LoadCallback = typeof(Action<,>).MakeGenericType(MontageType, typeof(string));
                CompleteLoad = typeof(LoadRequest).GetMethod("Complete").MakeGenericMethod(MontageType);
                MethodInfo loadMethod = GenericMethod(resource, "LoadAsync", MontageType,
                    new Type[] { typeof(string), LoadCallback, typeof(int), typeof(string) });
                load = Call<Func<object, string, Delegate, int, string, int>>(loadMethod);
                LoadSequenceCallback = typeof(Action<,>).MakeGenericType(SimpleSequenceType, typeof(string));
                CompleteSequenceLoad = typeof(LoadRequest).GetMethod("Complete").MakeGenericMethod(SimpleSequenceType);
                MethodInfo loadSeqMethod = GenericMethod(resource, "LoadAsync", SimpleSequenceType,
                    new Type[] { typeof(string), LoadSequenceCallback, typeof(int), typeof(string) });
                loadSequence = Call<Func<object, string, Delegate, int, string, int>>(loadSeqMethod);
                ParameterInfo priority = loadMethod.GetParameters()[2];
                loadPriority = priority.HasDefaultValue ? (int)priority.DefaultValue : 100;
                InvalidLoadId = (int)resource.GetField("InvalidId", Declared).GetRawConstantValue();
                ResourceSystem = ReadStatic<object>(Member(resource, "Instance"));
                Cancel = Call<Action<object, int>>(Method(resource, "CancelAsyncLoad", typeof(int)));

                MemberInfo groupList = Member(SkeletonType, "SlotGroups");
                slotGroups = Read<object>(groupList);
                Type groupArray = ValueType(groupList);
                groupCount = Read<int>(Member(groupArray, "Count"));
                MethodInfo groupItem = Method(groupArray, "get_Item", typeof(int));
                groupAt = Call<Func<object, int, object>>(groupItem);
                MemberInfo slotNameList = Member(groupItem.ReturnType, "SlotNames");
                groupSlots = Read<object>(slotNameList);
                Type nameArray = ValueType(slotNameList);
                groupSlotCount = Read<int>(Member(nameArray, "Count"));
                groupSlotAt = Call<Func<object, int, string>>(Method(nameArray, "get_Item", typeof(int)));

                AssetSkeleton = Read<object>(Member(MontageType, "Skeleton"));
                MeshSkeleton = Read<object>(Member(skeletalMesh, "Skeleton"));
                CurrentSkeleton = Read<object>(Member(animInstance, "CurrentSkeleton"));
                SequencePathName = Read<string>(Member(SimpleSequenceType, "GetPathName"));
                SequenceLength = Read<float>(Member(MontageType, "SequenceLength"));
                MethodInfo kuroRoot = FindMethod(SimpleSequenceType, "GetKuroRootMotionSettings", typeof(bool).MakeByRefType());
                if (kuroRoot != null) kuroRootMotion = Call<ReadKuroRootMotion>(kuroRoot);
                MemberInfo notifies = Member(MontageType, "Notifies");
                Notifies = Read<object>(notifies);
                NotifyCount = Read<int>(Member(ValueType(notifies), "Count"));
                MethodInfo notifyAt = Method(ValueType(notifies), "get_Item", typeof(int));
                NotifyAt = Call<Func<object, int, object>>(notifyAt);
                NotifyState = Read<object>(Member(notifyAt.ReturnType, "NotifyStateClass"));
                InstantNotify = Read<object>(Member(notifyAt.ReturnType, "Notify"));
                NativeClassPath = ClassPathReader(Method(uobject, "GetClass"));
                MemberInfo tracks = Member(MontageType, "SlotAnimTracks");
                SlotTracks = Read<object>(tracks);
                TrackCount = Read<int>(Member(ValueType(tracks), "Count"));
                MethodInfo trackAt = Method(ValueType(tracks), "get_Item", typeof(int));
                TrackAt = Call<Func<object, int, object>>(trackAt);
                Type track = trackAt.ReturnType;
                MemberInfo slotName = Member(track, "SlotName");
                SlotName = Read<string>(slotName);
                MemberInfo animTrack = Member(track, "AnimTrack");
                AnimTrack = Read<object>(animTrack);
                MemberInfo segments = Member(ValueType(animTrack), "AnimSegments");
                Segments = Read<object>(segments);
                SegmentCount = Read<int>(Member(ValueType(segments), "Count"));
                MethodInfo segmentAt = Method(ValueType(segments), "get_Item", typeof(int));
                SegmentAt = Call<Func<object, int, object>>(segmentAt);
                MemberInfo animReference = Member(segmentAt.ReturnType, "AnimReference");
                AnimReference = Read<object>(animReference);
                segmentStart = Read<float>(Member(segmentAt.ReturnType, "StartPos"));
                segmentClipStart = Read<float>(Member(segmentAt.ReturnType, "AnimStartTime"));
                segmentClipEnd = Read<float>(Member(segmentAt.ReturnType, "AnimEndTime"));
                segmentRate = Read<float>(Member(segmentAt.ReturnType, "AnimPlayRate"));
                segmentLoops = Read<int>(Member(segmentAt.ReturnType, "LoopingCount"));

                MemberInfo compositeSections = Member(MontageType, "CompositeSections");
                sections = Read<object>(compositeSections);
                sectionCount = Read<int>(Member(ValueType(compositeSections), "Count"));
                MethodInfo sectionItem = Method(ValueType(compositeSections), "get_Item", typeof(int));
                sectionAt = Call<Func<object, int, object>>(sectionItem);
                sectionName = Read<string>(Member(sectionItem.ReturnType, "SectionName"));
                nextSectionName = Read<string>(Member(sectionItem.ReturnType, "NextSectionName"));

                Type slotType = ValueType(slotName);
                slotConstructor = slotType.GetConstructor(new Type[] { typeof(string) });
                if (slotConstructor == null && slotType != typeof(string))
                    throw new MissingMethodException(slotType.FullName, ".ctor(string)");
                MethodInfo skipGetter = FindMethod(meshComponent, "GetKuroSkipAnimNotifies");
                MethodInfo skipSetter = FindMethod(meshComponent, "SetKuroSkipAnimNotifies", typeof(bool));
                if (skipGetter != null && skipGetter.ReturnType == typeof(bool) &&
                    skipSetter != null && skipSetter.ReturnType == typeof(void))
                {
                    GetSkipNotifies = Call<Func<object, bool>>(skipGetter);
                    SetSkipNotifies = Call<Action<object, bool>>(skipSetter);
                }
                // Publish Morph only after every required member has bound. Blink is optional.
                try
                {
                    MethodInfo names = Method(skeletalMesh, "K2_GetAllMorphTargetNames");
                    MethodInfo anim = Method(animInstance, "SetMorphTarget", slotType, typeof(float));
                    MethodInfo mesh = Method(meshComponent, "SetMorphTarget", slotType, typeof(float), typeof(bool));
                    if (anim.ReturnType != typeof(void) || mesh.ReturnType != typeof(void))
                        throw new MissingMethodException("MorphTarget return types");
                    var count = Read<int>(Member(names.ReturnType, "Count"));
                    var at = Call<Func<object, int, string>>(Method(names.ReturnType, "get_Item", typeof(int)));
                    var dispose = Call<Action<object>>(Method(names.ReturnType, "Dispose"));
                    var setAnim = Call<Action<object, object, float>>(anim);
                    var setMesh = Call<Action<object, object, float, bool>>(mesh);
                    var enumerate = Call<Func<object, object>>(names);
                    MorphNameCount = count;
                    MorphNameAt = at;
                    DisposeMorphNames = dispose;
                    SetAnimMorph = setAnim;
                    SetMeshMorph = setMesh;
                    MeshMorphNames = enumerate;
                    MorphStatus = "PASS";
                }
                catch (Exception error)
                {
                    if (!IsBindingFailure(error)) throw;
                    MorphStatus = Describe("MORPH_BIND_FAILED", error);
                }
                for (Type scan = AnimationType; scan != null; scan = scan.BaseType)
                {
                    FieldInfo blink = scan.GetField("DisableBlink", Declared);
                    if (blink == null) continue;
                    if (!blink.IsStatic && !blink.IsInitOnly && blink.FieldType == typeof(bool))
                    {
                        ReadDisableBlink = Read<bool>(blink);
                        WriteDisableBlink = BoolWriter(blink);
                    }
                    break;
                }
                if (WriteDisableBlink == null) MorphStatus += " | BLINK_UNAVAILABLE: DisableBlink";
                setNextSection = Call<Action<object, object, object, object>>(
                    Method(animInstance, "Montage_SetNextSection", slotType, slotType, MontageType));
                stopSlot = Call<Action<object, float, object>>(
                    Method(animInstance, "StopSlotAnimation", typeof(float), slotType));
                GetPosition = Call<Func<object, object, float>>(
                    Method(animInstance, "Montage_GetPosition", MontageType));
                SetPosition = Call<Action<object, object, float>>(
                    Method(animInstance, "Montage_SetPosition", MontageType, typeof(float)));
                Type returnType = RequiredType(engine, "UnrealEngine.EMontagePlayReturnType");
                montageLength = Enum.Parse(returnType, "MontageLength", false);
                playDirect = Method(animInstance, "Montage_Play", MontageType, typeof(float),
                    returnType, typeof(float), typeof(bool));
                playDynamic = Method(animInstance, "PlaySlotAnimationAsDynamicMontage", ValueType(animReference),
                    slotType, typeof(float), typeof(float), typeof(float), typeof(int), typeof(float), typeof(float), typeof(bool));
                Stop = Call<Action<object, float, object>>(Method(animInstance, "Montage_Stop", typeof(float), MontageType));
                Pause = Call<Action<object, object>>(Method(animInstance, "Montage_Pause", MontageType));
                Resume = Call<Action<object, object>>(Method(animInstance, "Montage_Resume", MontageType));
                IsPlaying = Call<Func<object, object, bool>>(Method(animInstance, "Montage_IsPlaying", MontageType));
            }

            internal int Load(object resource, string path, Delegate callback)
            {
                return load(resource, path, callback, loadPriority, "WuWaLive");
            }

            internal int LoadSequence(object resource, string path, Delegate callback)
            {
                return loadSequence(resource, path, callback, loadPriority, "WuWaLive");
            }

            internal bool ForcesFlight(object sequence)
            {
                bool forceFly = false;
                if (kuroRootMotion != null) kuroRootMotion(sequence, out forceFly);
                return forceFly;
            }

            internal bool CanValidateRestrictedIdle { get { return SetSkipNotifies != null && kuroRootMotion != null; } }

            private object Name(string value)
            {
                if (value == "Default") return defaultSection ?? (defaultSection = CreateName(value));
                if (value == "None") return noneSection ?? (noneSection = CreateName(value));
                return CreateName(value);
            }

            internal object CreateName(string value)
            {
                return slotConstructor == null ? (object)value : slotConstructor.Invoke(new object[] { value });
            }

            internal float PlayDirect(object animation, object asset, float position)
            {
                return (float)playDirect.Invoke(animation, new object[] { asset, 1f, montageLength, position, false });
            }

            internal object PlayStudioLoop(object animation, object sequence)
            {
                return playDynamic.Invoke(animation, new object[] { sequence, CreateName("KuroSequenceSlot"),
                    .36f, .36f, 1f, 1, -1f, 0f, false });
            }

            internal object PlayDynamic(object animation, object sequence, int loopCount, float blendOut, float start, bool face)
            {
                object slot = face
                    ? faceSlot ?? (faceSlot = CreateName("SeqFace"))
                    : defaultSlot ?? (defaultSlot = CreateName("DefaultSlot"));
                return playDynamic.Invoke(animation, new object[] { sequence, slot,
                    face ? 0.2f : BlendSeconds, blendOut, 1f, loopCount, -1f, start, false });
            }

            internal FaceSlot ReadFaceSlot(object skeleton)
            {
                object groups = slotGroups(skeleton);
                for (int i = 0; groups != null && i < groupCount(groups); ++i)
                {
                    object slots = groupSlots(groupAt(groups, i));
                    bool face = false, body = false;
                    for (int j = 0; slots != null && j < groupSlotCount(slots); ++j)
                    {
                        string slot = groupSlotAt(slots, j);
                        face |= string.Equals(slot, "SeqFace", StringComparison.OrdinalIgnoreCase);
                        body |= string.Equals(slot, "DefaultSlot", StringComparison.OrdinalIgnoreCase)
                             || string.Equals(slot, "UpperLayerSlot", StringComparison.OrdinalIgnoreCase);
                    }
                    if (face) return body ? FaceSlot.Shared : FaceSlot.Separate;
                }
                return FaceSlot.Missing;
            }

            internal void StopFaceSlot(object animation)
            {
                stopSlot(animation, 0.35f, faceSlot);
            }

            internal void SetNextSection(object animation, string from, string to, object montage)
            {
                setNextSection(animation, Name(from), Name(to), montage);
            }

            internal void SetBodyLoop(object animation, object montage, bool enabled)
            {
                object list = sections(montage);
                int count = list == null ? 0 : sectionCount(list);
                string endSection = null;
                for (int i = 0; i < count; ++i)
                {
                    string name = sectionName(sectionAt(list, i));
                    if (string.Equals(name, "End", StringComparison.OrdinalIgnoreCase))
                        endSection = name;
                }
                for (int i = 0; i < count; ++i)
                {
                    object section = sectionAt(list, i);
                    string name = sectionName(section);
                    string next = nextSectionName(section);
                    bool selfLinked = string.Equals(name, next, StringComparison.OrdinalIgnoreCase);
                    if (count == 1 || selfLinked || string.Equals(name, "Loop", StringComparison.OrdinalIgnoreCase))
                        SetNextSection(animation, name, enabled ? name : selfLinked ? (endSection ?? "None") : (next ?? "None"), montage);
                }
            }

            private Func<object,int> frameCount;
            internal float FrameInterval(object asset,float time)
            {
                object sequence=asset;
                float rate=1;
                if(MontageType.IsInstanceOfType(asset)){
                    object tracks=SlotTracks(asset);
                    sequence=null;
                    for(int i=0;sequence==null&&tracks!=null&&i<TrackCount(tracks);++i){
                        object segments=Segments(AnimTrack(TrackAt(tracks,i)));
                        for(int j=0;segments!=null&&j<SegmentCount(segments);++j){
                            object part=SegmentAt(segments,j);
                            rate=Math.Abs(segmentRate(part));
                            float t=(time-segmentStart(part))*rate;
                            if(rate<.001f||t<0||t>=(segmentClipEnd(part)-segmentClipStart(part))*Math.Max(1,segmentLoops(part)))continue;
                            sequence=AnimReference(part);
                            break;
                        }
                    }
                }
                if(SimpleSequenceType.IsInstanceOfType(sequence)){
                    if(frameCount==null)frameCount=Read<int>(Member(SimpleSequenceType,"NumFrames"));
                    int frames=frameCount(sequence);
                    if(frames>1)return SequenceLength(sequence)/((frames-1)*rate);
                }
                return 1f/30;
            }

            internal float BodyPoseEnd(object montage, float duration, string sourceSkeleton = null)
            {
                object tracks = SlotTracks(montage);
                float poseEnd = 0f;
                for (int i = 0; tracks != null && i < TrackCount(tracks); ++i)
                {
                    object track = TrackAt(tracks, i);
                    object segments = Segments(AnimTrack(track));
                    for (int j = 0; segments != null && j < SegmentCount(segments); ++j)
                    {
                        object segment = SegmentAt(segments, j);
                        object sequence = AnimReference(segment);
                        if (IsSharedTransition(sequence, SlotName(track), sourceSkeleton ?? player.SkeletonPath)) continue;
                        float rate = Math.Abs(segmentRate(segment));
                        if (rate < 0.001f) continue;
                        float end = segmentStart(segment) + (segmentClipEnd(segment) - segmentClipStart(segment))
                            * Math.Max(1, segmentLoops(segment)) / rate;
                        poseEnd = Math.Max(end, poseEnd);
                    }
                }
                return poseEnd > 0f ? Math.Min(poseEnd, duration) : duration;
            }

            private static Type FindType(Assembly assembly, params string[] names)
            {
                foreach (string name in names)
                {
                    Type result = assembly.GetType(name, false, false);
                    if (result != null && result.Assembly == assembly) return result;
                }
                return null;
            }

            private static Type RequiredType(Assembly assembly, params string[] names)
            {
                Type result = FindType(assembly, names);
                if (result == null) throw new TypeLoadException(assembly.GetName().Name + " lacks " + names[0]);
                return result;
            }

            private static MemberInfo FindMember(Type type, string name)
            {
                for (Type scan = type; scan != null; scan = scan.BaseType)
                {
                    PropertyInfo property = scan.GetProperty(name, Declared);
                    if (property != null && property.GetGetMethod(true) != null) return property;
                    FieldInfo field = scan.GetField(name, Declared);
                    if (field != null) return field;
                    MethodInfo method = scan.GetMethod(name, Declared | BindingFlags.ExactBinding,
                        null, Type.EmptyTypes, null);
                    if (method != null && !method.IsGenericMethod) return method;
                }
                return null;
            }

            private static MemberInfo Member(Type type, string name)
            {
                MemberInfo found = FindMember(type, name);
                if (found != null) return found;
                throw new MissingMemberException(type.FullName, name);
            }

            private static MethodInfo Method(Type type, string name, params Type[] args)
            {
                MethodInfo method = FindMethod(type, name, args);
                if (method == null) throw new MissingMethodException(type.FullName, name);
                return method;
            }

            private static MethodInfo FindMethod(Type type, string name, params Type[] args)
            {
                for (Type scan = type; scan != null; scan = scan.BaseType)
                {
                    MethodInfo method = scan.GetMethod(name, Declared | BindingFlags.ExactBinding, null, args, null);
                    if (method != null && !method.IsGenericMethod) return method;
                }
                return null;
            }

            private static Func<object, bool> TryBindPhotoBool(Type photo, string name)
            {
                try
                {
                    MethodInfo method = FindMethod(photo, name, Type.EmptyTypes);
                    if (method == null || method.ReturnType != typeof(bool) || method.IsStatic) return null;
                    return Read<bool>(method);
                }
                catch { return null; }
            }

            private static Action<object> TryBindPhotoAction(Type photo, string name)
            {
                try
                {
                    MethodInfo method = FindMethod(photo, name, Type.EmptyTypes);
                    if (method == null || method.ReturnType != typeof(void) || method.IsStatic) return null;
                    return Call<Action<object>>(method);
                }
                catch { return null; }
            }

            private static MethodInfo GenericMethod(Type type, string name, Type argument, Type[] args)
            {
                foreach (MethodInfo definition in type.GetMethods(Declared))
                {
                    if (definition.Name != name || !definition.IsGenericMethodDefinition ||
                        definition.GetGenericArguments().Length != 1) continue;
                    MethodInfo method = definition.MakeGenericMethod(argument);
                    ParameterInfo[] parameters = method.GetParameters();
                    if (parameters.Length != args.Length) continue;
                    int i = 0;
                    while (i < args.Length && args[i] == parameters[i].ParameterType) ++i;
                    if (i == args.Length) return method;
                }
                throw new MissingMethodException(type.FullName, name);
            }

            private static MethodInfo Getter(MemberInfo member)
            {
                PropertyInfo property = member as PropertyInfo;
                return property == null ? (MethodInfo)member : property.GetGetMethod(true);
            }

            private static Type ValueType(MemberInfo member)
            {
                FieldInfo field = member as FieldInfo;
                return field == null ? Getter(member).ReturnType : field.FieldType;
            }

            private static bool IsStatic(MemberInfo member)
            {
                FieldInfo field = member as FieldInfo;
                return field == null ? Getter(member).IsStatic : field.IsStatic;
            }

            private static DynamicMethod NewMethod(string name, Type result, params Type[] arguments)
            {
                return new DynamicMethod("WuWaLive_" + name, result, arguments, typeof(GameApi), true);
            }

            internal static Func<object, T> Read<T>(MemberInfo member)
            {
                if (IsStatic(member)) throw new InvalidOperationException(member.Name + " must be an instance member.");
                DynamicMethod method = NewMethod(member.Name, typeof(T), typeof(object));
                ILGenerator il = method.GetILGenerator();
                LoadArgument(il, 0, typeof(object), member.DeclaringType, true);
                EmitRead(il, member);
                AdaptResult(il, ValueType(member), typeof(T));
                il.Emit(OpCodes.Ret);
                return (Func<object, T>)method.CreateDelegate(typeof(Func<object, T>));
            }

            private static Func<T> ReadStatic<T>(MemberInfo member)
            {
                if (!IsStatic(member)) throw new InvalidOperationException(member.Name + " must be static.");
                DynamicMethod method = NewMethod(member.Name, typeof(T));
                ILGenerator il = method.GetILGenerator();
                EmitRead(il, member);
                AdaptResult(il, ValueType(member), typeof(T));
                il.Emit(OpCodes.Ret);
                return (Func<T>)method.CreateDelegate(typeof(Func<T>));
            }

            private static void EmitRead(ILGenerator il, MemberInfo member)
            {
                FieldInfo field = member as FieldInfo;
                if (field != null) il.Emit(field.IsStatic ? OpCodes.Ldsfld : OpCodes.Ldfld, field);
                else EmitCall(il, Getter(member));
            }

            private static Action<object, bool> BoolWriter(FieldInfo field)
            {
                DynamicMethod writer = NewMethod(field.Name, typeof(void), typeof(object), typeof(bool));
                ILGenerator il = writer.GetILGenerator();
                LoadArgument(il, 0, typeof(object), field.DeclaringType, true);
                il.Emit(OpCodes.Ldarg_1);
                il.Emit(OpCodes.Stfld, field);
                il.Emit(OpCodes.Ret);
                return (Action<object, bool>)writer.CreateDelegate(typeof(Action<object, bool>));
            }

            private static Func<object, string> ClassPathReader(MethodInfo getClass)
            {
                Type classReference = getClass.ReturnType;
                // UClassStackOnlyPtr cannot be boxed or used as a generic delegate result.
                DynamicMethod reader = NewMethod("ClassPath", typeof(string), typeof(object));
                ILGenerator il = reader.GetILGenerator();
                LocalBuilder value = il.DeclareLocal(classReference);
                LoadArgument(il, 0, typeof(object), getClass.DeclaringType, true);
                EmitCall(il, getClass);
                il.Emit(OpCodes.Stloc, value);
                il.Emit(OpCodes.Ldloca, value);
                EmitCall(il, Method(classReference, "GetPathName"));
                il.Emit(OpCodes.Ret);
                return (Func<object, string>)reader.CreateDelegate(typeof(Func<object, string>));
            }

            internal static T Call<T>(MethodInfo target) where T : class
            {
                Type delegateType = typeof(T);
                MethodInfo invoke = delegateType.GetMethod("Invoke");
                ParameterInfo[] incoming = invoke.GetParameters();
                ParameterInfo[] outgoing = target.GetParameters();
                int offset = target.IsStatic ? 0 : 1;
                if (incoming.Length != outgoing.Length + offset)
                    throw new InvalidOperationException("Unexpected arguments for " + target.Name);
                Type[] types = new Type[incoming.Length];
                for (int i = 0; i < types.Length; ++i) types[i] = incoming[i].ParameterType;
                DynamicMethod method = NewMethod(target.Name, invoke.ReturnType, types);
                ILGenerator il = method.GetILGenerator();
                if (offset != 0) LoadArgument(il, 0, types[0], target.DeclaringType, true);
                for (int i = 0; i < outgoing.Length; ++i)
                    LoadArgument(il, i + offset, types[i + offset], outgoing[i].ParameterType, false);
                EmitCall(il, target);
                AdaptResult(il, target.ReturnType, invoke.ReturnType);
                il.Emit(OpCodes.Ret);
                return method.CreateDelegate(delegateType) as T;
            }

            private static void EmitCall(ILGenerator il, MethodInfo target)
            {
                il.Emit(target.IsStatic || target.DeclaringType.IsValueType ? OpCodes.Call : OpCodes.Callvirt, target);
            }

            private static void LoadArgument(ILGenerator il, int index, Type from, Type to, bool receiver)
            {
                il.Emit(OpCodes.Ldarg, (short)index);
                if (from == to || to.IsAssignableFrom(from)) return;
                if (!from.IsAssignableFrom(to))
                    throw new InvalidOperationException("Cannot bind " + from.FullName + " to " + to.FullName);
                il.Emit(to.IsValueType ? (receiver ? OpCodes.Unbox : OpCodes.Unbox_Any) : OpCodes.Castclass, to);
            }

            private static void AdaptResult(ILGenerator il, Type from, Type to)
            {
                if (from == to) return;
                if (to == typeof(double) && from == typeof(float)) il.Emit(OpCodes.Conv_R8);
                else if (to == typeof(int) && from.IsEnum) il.Emit(OpCodes.Conv_I4);
                else if (from.IsValueType && to == typeof(string) && from.Name == "FName")
                {
                    LocalBuilder result = il.DeclareLocal(from);
                    il.Emit(OpCodes.Stloc, result);
                    il.Emit(OpCodes.Ldloca, result);
                    il.Emit(OpCodes.Constrained, from);
                    il.Emit(OpCodes.Callvirt, typeof(object).GetMethod("ToString"));
                }
                else if (from != typeof(void) && to.IsAssignableFrom(from))
                {
                    if (from.IsValueType) il.Emit(OpCodes.Box, from);
                }
                else throw new InvalidOperationException("Cannot bind " + from.FullName + " result to " + to.FullName);
            }

            private static Func<object, Coordinates> CoordinateReader(Type receiver, MemberInfo member,
                MemberInfo argumentOwner = null, MemberInfo argument = null)
            {
                DynamicMethod method = NewMethod("Coordinates", typeof(Coordinates), typeof(object));
                ILGenerator il = method.GetILGenerator();
                Type vector = member == null ? receiver : ValueType(member);
                LocalBuilder value = il.DeclareLocal(vector);
                LoadArgument(il, 0, typeof(object), receiver, member != null);
                if (argument != null)
                {
                    EmitRead(il, argumentOwner);
                    EmitRead(il, argument);
                }
                if (member != null) EmitRead(il, member);
                EmitCoordinates(il, vector, value);
                il.Emit(OpCodes.Ret);
                return (Func<object, Coordinates>)method.CreateDelegate(typeof(Func<object, Coordinates>));
            }

            internal static Func<object, object, Coordinates> SocketReader(MethodInfo socket)
            {
                DynamicMethod method = NewMethod("CinemaSocket", typeof(Coordinates), typeof(object), typeof(object));
                ILGenerator il = method.GetILGenerator();
                LoadArgument(il, 0, typeof(object), socket.DeclaringType, true);
                LoadArgument(il, 1, typeof(object), socket.GetParameters()[0].ParameterType, false);
                EmitRead(il, socket);
                EmitCoordinates(il, socket.ReturnType, il.DeclareLocal(socket.ReturnType));
                il.Emit(OpCodes.Ret);
                return (Func<object, object, Coordinates>)method.CreateDelegate(typeof(Func<object, object, Coordinates>));
            }

            private static void EmitCoordinates(ILGenerator il, Type vector, LocalBuilder value)
            {
                il.Emit(OpCodes.Stloc, value);
                foreach (string axis in new string[] { "X", "Y", "Z" })
                {
                    MemberInfo coordinate = Member(vector, axis);
                    il.Emit(vector.IsValueType ? OpCodes.Ldloca : OpCodes.Ldloc, value);
                    EmitRead(il, coordinate);
                    AdaptResult(il, ValueType(coordinate), typeof(double));
                }
                il.Emit(OpCodes.Newobj, typeof(Coordinates).GetConstructor(new Type[] { typeof(double), typeof(double), typeof(double) }));
            }
        }
    }
}
