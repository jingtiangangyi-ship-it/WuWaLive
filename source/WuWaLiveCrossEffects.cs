using System;
using System.Collections;
using System.Collections.Generic;
using System.Reflection;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        private sealed class CrossIdleBindings
        {
            internal readonly Type Role, Instance, Effect;
            internal readonly PropertyInfo Automatic, Manual, ManualLoop, Countdown, PlayOnEnd;
            internal readonly MethodInfo CurrentMontage, IsPlaying, MontagePath, EndStates, StopEffect;
            internal readonly FieldInfo EffectParams, ParamsHandle;

            internal CrossIdleBindings(Assembly engine, Assembly game)
            {
                Role = BoneType(engine, "UKuroAnimInstanceRole");
                Type montage = BoneType(engine, "UAnimMontage");
                Type instance = Instance = BoneType(engine, "UAnimInstance");
                Type component = BoneType(engine, "USkeletalMeshComponent");
                Type sequence = BoneType(engine, "UAnimSequenceBase");
                Automatic = BoneProperty(Role, "bAllowPerformance", typeof(bool), true);
                Manual = BoneProperty(Role, "bAllowManualPerformance", typeof(bool), true);
                ManualLoop = BoneProperty(Role, "bAllowManualPerformanceLoop", typeof(bool), true);
                Countdown = BoneProperty(Role, "PerformanceCountDown", typeof(float), true);
                CurrentMontage = BoneMethod(instance, "GetCurrentActiveMontage", montage);
                IsPlaying = BoneMethod(instance, "Montage_IsPlaying", typeof(bool), montage);
                MontagePath = BoneMethod(montage, "GetPathName", typeof(string));
                EndStates = BoneType(engine, "UKuroAnimLibrary").GetMethod("EndAnimNotifyStates",
                    BindingFlags.Public | BindingFlags.Static | BindingFlags.ExactBinding, null, new[] { instance }, null);
                if (EndStates == null || EndStates.ReturnType != typeof(void)) throw new MissingMethodException("static UKuroAnimLibrary.EndAnimNotifyStates");
                BoneMethod(instance, "Montage_Stop", typeof(void), typeof(float), montage);
                Effect = game.GetType("AnimNotifyStateEffect", true);
                PlayOnEnd = BoneProperty(Effect, "PlayOnEnd", typeof(bool), true);
                EffectParams = Effect.GetField("ParamsMap", BindingFlags.Instance | BindingFlags.NonPublic);
                StopEffect = Effect.GetMethod("StopEffectInternal", BindingFlags.Instance | BindingFlags.NonPublic |
                    BindingFlags.ExactBinding, null, new[] { component, sequence, typeof(string) }, null);
                if (EffectParams == null || !typeof(IDictionary).IsAssignableFrom(EffectParams.FieldType)
                    || StopEffect == null || StopEffect.ReturnType != typeof(bool))
                    throw new MissingMemberException("AnimNotifyStateEffect per-mesh cleanup contract");
                Type paramsType = game.GetType("AnimNotifyStateEffectParams", false);
                ParamsHandle = paramsType == null ? null : paramsType.GetField("EffectHandle", BindingFlags.Instance | BindingFlags.Public);
                if (api.GetSkipNotifies == null || api.SetSkipNotifies == null)
                    throw new MissingMemberException("Target KuroSkipAnimNotifies snapshot/restore");
            }

            internal CrossIdleState Acquire(Player target)
            {
                object main = api.MainAnimation(target.Self);
                object mesh = api.MeshAnimation(target.MeshComponent);
                if (!Role.IsInstanceOfType(main) && !Role.IsInstanceOfType(mesh)) return null;
                return new CrossIdleState(this, target, main, mesh);
            }

            // 停止原生动作时彻底回收其 AnimNotifyStateEffect 生成的物件与特效（含 Ui_*_Loop / Team_Stand*）
            internal void StopAnimationEffects(object animation, object meshComp, object animOwner, Action stopMontage)
            {
                if (!ValidObject(meshComp))
                {
                    if (stopMontage != null) stopMontage();
                    return;
                }
                var collected = new Dictionary<IntPtr, bool>();
                var effects = new List<KeyValuePair<object, object>>();
                CollectAnimEffects(animation, collected, effects);

                var restoredPlayOnEnd = new List<object>();
                try
                {
                    for (int i = 0; i < effects.Count; ++i)
                    {
                        object notify = effects[i].Key;
                        if (ValidObject(notify) && (bool)PlayOnEnd.GetValue(notify, null))
                        {
                            restoredPlayOnEnd.Add(notify);
                            PlayOnEnd.SetValue(notify, false, null);
                        }
                    }

                    if (stopMontage != null) stopMontage();

                    if (ValidObject(animOwner))
                    {
                        try { EndStates.Invoke(null, new[] { animOwner }); }
                        catch { }
                    }

                    int stopped = 0;
                    object fxSys = null;
                    if (crossFxApi != null)
                    {
                        try { fxSys = crossFxApi.EffectSystemInstance.GetValue(null, null); }
                        catch { }
                    }
                    for (int i = 0; i < effects.Count; ++i)
                    {
                        object notify = effects[i].Key;
                        object anim = effects[i].Value;
                        if (!ValidObject(notify)) continue;
                        var map = (IDictionary)EffectParams.GetValue(notify);
                        if (map == null || !map.Contains(meshComp)) continue;
                        int handle = 0;
                        if (ParamsHandle != null)
                        {
                            try
                            {
                                object entry = map[meshComp];
                                object hv = entry == null ? null : ParamsHandle.GetValue(entry);
                                if (hv is int) handle = (int)hv;
                            }
                            catch { }
                        }
                        try
                        {
                            if ((bool)StopEffect.Invoke(notify, new[] { meshComp, anim, "WuWaLive: stop native action" }))
                                ++stopped;
                        }
                        catch { }
                        if (handle != 0 && fxSys != null && crossFxApi != null)
                        {
                            try { crossFxApi.StopEffectById.Invoke(fxSys, new object[] { handle, "WuWaLive: native destroy", true, true }); }
                            catch { }
                        }
                    }
                    if (stopped > 0) Trace("NATIVE_EFFECTS_STOP count=" + stopped);
                }
                finally
                {
                    for (int i = restoredPlayOnEnd.Count - 1; i >= 0; --i)
                    {
                        if (ValidObject(restoredPlayOnEnd[i]))
                        {
                            try { PlayOnEnd.SetValue(restoredPlayOnEnd[i], true, null); }
                            catch { }
                        }
                    }
                }
            }

            private void CollectAnimEffects(object animation, Dictionary<IntPtr, bool> visited, List<KeyValuePair<object, object>> outList)
            {
                if (!ValidObject(animation)) return;
                IntPtr ptr = api.NativePointer(animation);
                if (visited.ContainsKey(ptr)) return;
                visited.Add(ptr, true);
                object notifies = crossFxApi != null ? crossFxApi.SeqNotifies.GetValue(animation, null) : api.Notifies(animation);
                int count = notifies == null ? 0 : (crossFxApi != null ? (int)crossFxApi.NotifyCount.GetValue(notifies, null) : api.NotifyCount(notifies));
                for (int i = 0; i < count; ++i)
                {
                    object entry = crossFxApi != null ? crossFxApi.NotifyAt.Invoke(notifies, new object[] { i }) : api.NotifyAt(notifies, i);
                    object notify = entry == null ? null : (crossFxApi != null ? crossFxApi.NotifyState.GetValue(entry, null) : api.NotifyState(entry));
                    if (Effect.IsInstanceOfType(notify) && ValidObject(notify))
                        outList.Add(new KeyValuePair<object, object>(notify, animation));
                }
                if (!api.MontageType.IsInstanceOfType(animation)) return;
                object tracks = api.SlotTracks(animation);
                int trackCount = tracks == null ? 0 : api.TrackCount(tracks);
                for (int t = 0; t < trackCount; ++t)
                {
                    object track = api.TrackAt(tracks, t);
                    object data = track == null ? null : api.AnimTrack(track);
                    object segments = data == null ? null : api.Segments(data);
                    int segCount = segments == null ? 0 : api.SegmentCount(segments);
                    for (int s = 0; s < segCount; ++s)
                    {
                        object seg = api.SegmentAt(segments, s);
                        if (seg != null) CollectAnimEffects(api.AnimReference(seg), visited, outList);
                    }
                }
            }
        }

        // Between performances allow the base breathing pose, but do not
        // restart the role's automatic showcase. CrossIdleState owns this
        // property exclusively while a cross-role proxy is present.
        private sealed class CinemaRest
        {
            private object owner;
            private IntPtr pointer;
            private bool original;

            internal void Update(object next,bool editing)
            {
                IntPtr nextPointer = ValidPointer(next);
                if (owner != null && (nextPointer != pointer || !ReferenceEquals(owner, next)))
                {
                    object previous = owner;
                    IntPtr previousPointer = pointer;
                    owner = null;
                    pointer = IntPtr.Zero;
                    if (ValidPointer(previous) == previousPointer && crossIdleApi.Role.IsInstanceOfType(previous))
                        crossIdleApi.Automatic.SetValue(previous, original, null);
                }
                if (nextPointer == IntPtr.Zero) return;
                bool allowed = crossIdleApi.Role.IsInstanceOfType(next) && (bool)crossIdleApi.Automatic.GetValue(next, null);
                if (owner == null)
                {
                    owner = next;
                    pointer = nextPointer;
                    original = allowed;
                }
                if (allowed) crossIdleApi.Automatic.SetValue(next, false, null);
                if(!editing||activeMontage!=null||pending!=null)return;
                object idle=crossIdleApi.CurrentMontage.Invoke(next,null);
                if(!ValidObject(idle)||!(bool)crossIdleApi.IsPlaying.Invoke(next,new[]{idle}))return;
                string path=(string)crossIdleApi.MontagePath.Invoke(idle,null);
                if(!OriginalIdleMontages.Contains(path,player.Role))return;
                crossIdleApi.StopAnimationEffects(idle,player.MeshComponent,next,delegate{ api.Stop(next,.16f,idle); });
                Trace("STUDIO_IDLE_STOP role="+player.Role+" path="+path);
            }
        }

        private static readonly CinemaRest mainRest = new CinemaRest(), meshRest = new CinemaRest();
        private static void SetCinemaRest(bool enabled,bool editing=false)
        {
            if (crossIdleApi == null) return;
            object main = enabled ? api.MainAnimation(player.Self) : null;
            object mesh = enabled ? api.MeshAnimation(player.MeshComponent) : null;
            mainRest.Update(main,editing);
            meshRest.Update(mesh != null && !SameObject(main, mesh) ? mesh : null,editing);
        }

        private sealed class CrossIdleState
        {
            private sealed class Owner
            {
                internal readonly object Instance;
                internal readonly IntPtr Pointer;
                internal readonly bool HasPerformance;
                internal readonly object Automatic, Manual, ManualLoop, Countdown;
                internal bool Started;

                internal Owner(CrossIdleBindings binding, object instance)
                {
                    Instance = instance;
                    Pointer = api.NativePointer(instance);
                    HasPerformance = binding.Role.IsInstanceOfType(instance);
                    if (HasPerformance)
                    {
                        Automatic = binding.Automatic.GetValue(instance, null);
                        Manual = binding.Manual.GetValue(instance, null);
                        ManualLoop = binding.ManualLoop.GetValue(instance, null);
                        Countdown = binding.Countdown.GetValue(instance, null);
                    }
                }
            }

            private sealed class EffectOwner
            {
                internal readonly object Notify, Animation;
                internal EffectOwner(object notify, object animation) { Notify = notify; Animation = animation; }
            }

            private readonly CrossIdleBindings binding;
            private readonly Player target;
            private readonly IntPtr meshPointer;
            private readonly bool savedSkip;
            private readonly List<Owner> owners = new List<Owner>(2);
            private readonly List<EffectOwner> effects = new List<EffectOwner>();
            private readonly Dictionary<IntPtr, bool> collected = new Dictionary<IntPtr, bool>();
            private readonly List<CrossLoad> loads = new List<CrossLoad>(3);
            private readonly object resource;
            private readonly long started;
            private bool ended, skipOwned, restored;
            private int effectsStopped;
            private bool loadFailureReported;
            internal bool CleanupComplete { get { return ended; } }

            internal CrossIdleState(CrossIdleBindings binding, Player target, object main, object mesh)
            {
                this.binding = binding;
                this.target = target;
                meshPointer = api.NativePointer(target.MeshComponent);
                savedSkip = api.GetSkipNotifies(target.MeshComponent);
                started = clockMs();
                AddOwner(main);
                if (!SameObject(main, mesh)) AddOwner(mesh);
                resource = api.ResourceSystem();
                try
                {
                    foreach (string path in OriginalIdleAssets.Paths(target.Role))
                    {
                        var load = new CrossLoad(api.MontageType, path);
                        loads.Add(load);
                        load.Start(crossApi, resource);
                    }
                }
                catch
                {
                    CancelLoads(0);
                    throw;
                }
            }

            private void AddOwner(object instance)
            {
                if (binding.Instance.IsInstanceOfType(instance) && ValidObject(instance)) owners.Add(new Owner(binding, instance));
            }

            private bool SameComponent()
            {
                return ValidObject(target.MeshComponent) && api.NativePointer(target.MeshComponent) == meshPointer;
            }

            private bool OwnsMesh()
            {
                return SameComponent() && SameObject(api.SkeletalMesh(target.MeshComponent), target.Mesh);
            }

            private bool Current(Owner owner)
            {
                return ValidObject(owner.Instance) && api.NativePointer(owner.Instance) == owner.Pointer
                    && (SameObject(api.MainAnimation(target.Self), owner.Instance)
                        || SameObject(api.MeshAnimation(target.MeshComponent), owner.Instance));
            }

            private void Collect(object animation)
            {
                if (!ValidObject(animation)) return;
                IntPtr pointer = api.NativePointer(animation);
                if (collected.ContainsKey(pointer)) return;
                collected.Add(pointer, true);
                object notifies = api.Notifies(animation);
                int count = notifies == null ? 0 : api.NotifyCount(notifies);
                for (int i = 0; i < count; ++i)
                {
                    object entry = api.NotifyAt(notifies, i);
                    object notify = entry == null ? null : api.NotifyState(entry);
                    if (binding.Effect.IsInstanceOfType(notify) && ValidObject(notify))
                        effects.Add(new EffectOwner(notify, animation));
                }
                if (!api.MontageType.IsInstanceOfType(animation)) return;
                object tracks = api.SlotTracks(animation);
                int tracksCount = tracks == null ? 0 : api.TrackCount(tracks);
                for (int t = 0; t < tracksCount; ++t)
                {
                    object track = api.TrackAt(tracks, t);
                    object data = track == null ? null : api.AnimTrack(track);
                    object segments = data == null ? null : api.Segments(data);
                    int segmentsCount = segments == null ? 0 : api.SegmentCount(segments);
                    for (int n = 0; n < segmentsCount; ++n)
                    {
                        object segment = api.SegmentAt(segments, n);
                        if (segment != null) Collect(api.AnimReference(segment));
                    }
                }
            }

            // Notify assets can be shared by multiple meshes. Suppress PlayOnEnd only
            // around this synchronous teardown, and restore each shared value in finally.
            private void WithoutEndEffects(Action action)
            {
                var changed = new List<object>();
                try
                {
                    foreach (EffectOwner effect in effects)
                    {
                        if (ValidObject(effect.Notify) && (bool)binding.PlayOnEnd.GetValue(effect.Notify, null))
                        {
                            changed.Add(effect.Notify);
                            binding.PlayOnEnd.SetValue(effect.Notify, false, null);
                        }
                    }
                    action();
                }
                finally
                {
                    for (int i = changed.Count - 1; i >= 0; --i)
                        if (ValidObject(changed[i])) binding.PlayOnEnd.SetValue(changed[i], true, null);
                }
            }

            private void CleanOwnedEffects()
            {
                int cleaned = 0;
                foreach (EffectOwner effect in effects)
                {
                    if (!ValidObject(effect.Notify)) continue;
                    var map = (IDictionary)binding.EffectParams.GetValue(effect.Notify);
                    if (map != null && map.Contains(target.MeshComponent)
                        && (bool)binding.StopEffect.Invoke(effect.Notify, new[] { target.MeshComponent, effect.Animation,
                            "WuWaLive: original idle replaced by cross animation" })) ++cleaned;
                }
                if (cleaned != 0)
                {
                    effectsStopped += cleaned;
                    Trace("CROSS_TARGET_EFFECTS_STOP role=" + target.Role + " count=" + cleaned + " total=" + effectsStopped);
                }
            }

            internal void Suppress()
            {
                if (restored || !TargetMatches(target) || !OwnsMesh()) return;
                bool ready = true;
                foreach (CrossLoad load in loads)
                {
                    object asset = load.ReadyAsset;
                    if (asset != null) Collect(asset);
                    else if (!load.Failed && clockMs() - started <= LoadTimeoutMs) ready = false;
                    else if (!load.Failed)
                    {
                        load.Cancel(resource);
                        if (!loadFailureReported)
                        {
                            loadFailureReported = true;
                            Trace("CROSS_TARGET_IDLE_ASSET_TIMEOUT role=" + target.Role);
                        }
                    }
                    else if (!loadFailureReported)
                    {
                        loadFailureReported = true;
                        Trace("CROSS_TARGET_IDLE_ASSET_FAILED role=" + target.Role);
                    }
                }
                foreach (Owner owner in owners)
                {
                    if (!Current(owner)) continue;
                    if (owner.HasPerformance)
                    {
                        Disable(owner.Instance, binding.Automatic);
                        Disable(owner.Instance, binding.Manual);
                        Disable(owner.Instance, binding.ManualLoop);
                        if (!owner.Started)
                        {
                            owner.Started = true;
                            binding.Countdown.SetValue(owner.Instance, Math.Max(1f, (float)owner.Countdown), null);
                        }
                    }
                    object montage = binding.CurrentMontage.Invoke(owner.Instance, null);
                    if (ValidObject(montage) && OriginalIdleMontages.Contains((string)binding.MontagePath.Invoke(montage, null), target.Role)
                        && (bool)binding.IsPlaying.Invoke(owner.Instance, new[] { montage }))
                    {
                        Collect(montage);
                        WithoutEndEffects(delegate { api.Stop(owner.Instance, 0f, montage); });
                        Trace("CROSS_TARGET_IDLE_STOP role=" + target.Role);
                    }
                }
                if (!ended && ready)
                {
                    WithoutEndEffects(delegate {
                        foreach (Owner owner in owners)
                            if (Current(owner)) binding.EndStates.Invoke(null, new[] { owner.Instance });
                    });
                    ended = true;
                    api.SetSkipNotifies(target.MeshComponent, true);
                    skipOwned = true;
                    Trace("CROSS_TARGET_NOTIFIES_SUPPRESSED role=" + target.Role + " owners=" + owners.Count
                        + " effect_states=" + effects.Count + " elapsed_ms=" + (clockMs() - started));
                }
                CleanOwnedEffects();
            }

            private static void Disable(object instance, PropertyInfo property)
            {
                if ((bool)property.GetValue(instance, null)) property.SetValue(instance, false, null);
            }

            private void CancelLoads(int index)
            {
                if (index == loads.Count) return;
                try { loads[index].Cancel(resource); }
                finally { CancelLoads(index + 1); }
            }

            private void RestoreOwner(int index)
            {
                if (index == owners.Count) return;
                Owner owner = owners[index];
                try
                {
                    if (!owner.HasPerformance || !ValidObject(owner.Instance) || api.NativePointer(owner.Instance) != owner.Pointer) return;
                    try { binding.Countdown.SetValue(owner.Instance, owner.Countdown, null); }
                    finally
                    {
                        try { binding.ManualLoop.SetValue(owner.Instance, owner.ManualLoop, null); }
                        finally
                        {
                            try { binding.Manual.SetValue(owner.Instance, owner.Manual, null); }
                            finally { binding.Automatic.SetValue(owner.Instance, owner.Automatic, null); }
                        }
                    }
                }
                finally { RestoreOwner(index + 1); }
            }

            internal void Restore()
            {
                if (restored) return;
                restored = true;
                try { CancelLoads(0); }
                finally
                {
                    try
                    {
                        // The notify bit belongs to the component. Release it even if
                        // that same native component has since changed its skin asset.
                        if (skipOwned && SameComponent()) api.SetSkipNotifies(target.MeshComponent, savedSkip);
                    }
                    finally { RestoreOwner(0); }
                }
            }
        }

        private sealed class CrossFxBindings
        {
            internal readonly Type NotifyEffectType, NotifyStateEffectType, HitResultType;
            internal readonly PropertyInfo EffectSystemInstance, CtxSourceObject, CtxCreateFromType;
            internal readonly FieldInfo KesInstance, KesHasInit, SmCtxComp, SmCtxSyncTime, SmCtxSyncScale;
            internal readonly MethodInfo IsHandleFreeze,SetEffectStoppingTime;
            internal readonly object ScenePaused;
            internal readonly MethodInfo SpawnEffect, StopEffectById, IsValidHandle, GetEffectActor, GetSureEffectActor, FreezeHandle, HandleSeekToTime, SetTimeScale;
            internal readonly MethodInfo ExtIsValid, ExtSetActorTransform, ExtAttachToComponent, ExtSetActorRelativeTransform;
            internal readonly MethodInfo DoesSocketExist;
            internal readonly ConstructorInfo SkeletalContextCtor, FNameFromStringCtor;
            internal readonly object SceneEffectType, FightEffectType, CreateFromAns, CreateFromAn, ComponentSpace, WorldSpace, KeepRelativeRule;
            internal object PelvisNameObj, RootNameObj, RHandNameObj, LHandNameObj, HeadNameObj, Spine2NameObj;

            // Optional Root-attached prop live bounds/bone inspection bindings (soft-bound).
            internal readonly Type SkelMeshCompType;
            internal readonly MethodInfo ActorGetRootComp, ActorGetBounds, ActorSetRelTransform;
            internal readonly PropertyInfo AttachChildrenProp, AttachChildrenCount;
            internal readonly MethodInfo AttachChildrenAt, SkelGetNumBones, SkelGetBoneName;
            internal readonly MethodInfo GripClosestPoint;
            internal readonly PropertyInfo GripPoseFrame;

            // Optional non-voice SFX audio bindings (soft-bound; never blocks startup).
            internal readonly Type NotifyAudioType, NotifyStateAudioType;
            internal readonly PropertyInfo AnAudioEvent, AnsAudioEvent, AudioSystemInstance;
            internal readonly MethodInfo AudioPostEvent, AudioExecuteAction, AudioSeek;
            internal readonly ConstructorInfo AudioSeekArgs;
            internal readonly object AudioStopAction, AudioPauseAction, AudioResumeAction;

            // Optional character weapon visibility & hang-socket bindings (soft-bound).
            internal readonly FieldInfo AnimWeaponCompField;
            internal readonly MethodInfo WeaponHideMethod, WeaponHangMethod, WeaponCheckHangMethod, WeaponOutMethod, WeaponInMethod;
            internal readonly object WeaponExtraHigh;
            internal readonly Type NotifyWeaponHideStateType, NotifyWeaponHideInstantType, NotifyShowUiWeaponType, NotifyWeaponHangType, NotifyWeaponHangWithTagType;
            internal readonly PropertyInfo WhsHide, WhsIndex, WhiHide, WhiIndex, SuwIndex, WhangId, WhangSockets, WhangTransforms, WhtId, WhtSockets, WhtTransforms;
            internal readonly Type NotifyAddTagType, BaseTagType;
            internal readonly PropertyInfo NotifyTag, NotifyTagSummoner, WeaponParts;
            internal readonly FieldInfo TagContainerField;
            internal readonly MethodInfo ReadTagId, TagIdByName, UpdateTag, GetWeaponMesh;
            internal readonly MethodInfo ToDoubleTransform;
            internal readonly object AnimTagChannel;
            internal readonly CrossWeaponModels WeaponModels;
            private const string WeaponOutTag = "\u89d2\u8272.BaseRole.\u72b6\u6001\u901a\u7528\u6807\u8bc6.\u6b66\u5668\u5207\u6362\u5230\u624b";

            // Optional GameplayCue notify bindings (soft-bound; drives idle prop/aura/weapon cues).
            internal readonly PropertyInfo AnimEntityProp;
            internal readonly MethodInfo EntityGetCompMethod, GcAddCueMethod, GcRemoveCueByHandleMethod, GcListAt;
            internal readonly Type GameplayCueCompType, NotifyAddGameplayCueType;
            internal readonly PropertyInfo GcListProp, GcListCount;

            internal readonly PropertyInfo SeqNotifies, NotifyCount, NotifyEnabled, NotifyLinkValue, NotifyDuration, NotifyInstant, NotifyState;
            internal readonly MethodInfo NotifyAt;
            internal readonly PropertyInfo SegStartPos, SegAnimStart, SegAnimEnd, SegPlayRate;

            internal readonly PropertyInfo AnRef, AnSocket, AnLoc, AnRot, AnScale, AnAttached, AnLocOnly;
            internal readonly PropertyInfo AnsRef, AnsSocket, AnsLoc, AnsRot, AnsScale, AnsAttached, AnsLocOnly, AnsSyncTime, AnsAlwaysLoop;
            internal readonly MethodInfo SoftToPath;

            internal readonly MethodInfo CompToWorld, GetSocketTransform, SetActorTransform;
            internal readonly ConstructorInfo TransformDoubleCtor, QuatCtor, QuatFromRotCtor, VecDoubleCtor, VecFloatCtor;
            internal readonly FieldInfo TdRot, TdTrans, TdScale;
            internal readonly FieldInfo QuatX, QuatY, QuatZ, QuatW;
            internal readonly FieldInfo VdX, VdY, VdZ;
            internal readonly FieldInfo VfX, VfY, VfZ;

            internal CrossFxBindings(Assembly engine, Assembly core, Assembly game)
            {
                Type effectSystem = game.GetType("CSharpScript.Game.Effect.EffectSystem", true);
                Type effectContext = game.GetType("CSharpScript.Game.Effect.EffectContext", true);
                Type skeletalContext = game.GetType("CSharpScript.Game.Effect.SkeletalMeshEffectContext", true);
                EffectSystemInstance = effectSystem.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static | BindingFlags.FlattenHierarchy);
                if (EffectSystemInstance == null) throw new MissingMemberException(effectSystem.FullName, "Instance");
                KesInstance = effectSystem.GetField("KuroEffectSystemInstance", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance);
                Type kuroEffectSystem = game.GetType("CSharpScript.Game.Effect.KuroEffectSystem", false);
                KesHasInit = kuroEffectSystem == null ? null : kuroEffectSystem.GetField("HasInitialize", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance);

                Type uobject = BoneType(engine, "UObject");
                Type actor = BoneType(engine, "AActor");
                Type sceneComp = BoneType(engine, "USceneComponent");
                Type fname = BoneType(engine, "FName");
                Type transformDouble = BoneType(engine, "FTransformDouble");
                Type transform = BoneType(engine, "FTransform");
                Type math = engine.GetType("UnrealEngine.UKismetMathLibrary", false);
                if (math != null) ToDoubleTransform = math.GetMethod("Conv_TransformToTransformDouble", new[] { transform });
                Type quat = BoneType(engine, "FQuat");
                Type rotator = BoneType(engine, "FRotator");
                Type vecDouble = BoneType(engine, "FVectorDouble");
                Type vecFloat = BoneType(engine, "FVector");
                HitResultType = BoneType(engine, "FHitResult");

                SkeletalContextCtor = skeletalContext.GetConstructor(new[] { typeof(int?), uobject, typeof(bool) });
                if (SkeletalContextCtor == null) throw new MissingMethodException(skeletalContext.FullName, ".ctor(int?, UObject, bool)");
                SmCtxComp = ReqField(skeletalContext, "SkeletalMeshComp");
                SmCtxSyncTime = skeletalContext.GetField("IsSyncEventTimeToEffectTime", BindingFlags.Public | BindingFlags.Instance);
                SmCtxSyncScale = skeletalContext.GetField("IsSyncEffectTimeScale", BindingFlags.Public | BindingFlags.Instance);
                CtxSourceObject = effectContext.GetProperty("SourceObject", BindingFlags.Public | BindingFlags.Instance);
                CtxCreateFromType = effectContext.GetProperty("CreateFromType", BindingFlags.Public | BindingFlags.Instance);
                if (CtxCreateFromType != null && CtxCreateFromType.PropertyType.IsEnum)
                {
                    CreateFromAns = Enum.Parse(CtxCreateFromType.PropertyType, "Ans", false);
                    CreateFromAn = Enum.Parse(CtxCreateFromType.PropertyType, "An", false);
                }

                foreach (MethodInfo m in effectSystem.GetMethods(BindingFlags.Public | BindingFlags.Instance))
                {
                    ParameterInfo[] ps = m.GetParameters();
                    if (m.Name == "SpawnEffect" && ps.Length == 11 && ps[0].ParameterType == uobject
                        && ps[2].ParameterType == typeof(string) && ps[3].ParameterType == typeof(string)
                        && ps[4].ParameterType == effectContext && ps[5].ParameterType.IsEnum
                        && m.ReturnType == typeof(int))
                    {
                        SpawnEffect = m;
                        SceneEffectType = Enum.Parse(ps[5].ParameterType, "Scene", false);
                        FightEffectType = Enum.Parse(ps[5].ParameterType, "Fight", false);
                    }
                    else if (m.Name == "StopEffectById" && ps.Length == 4 && ps[0].ParameterType == typeof(int)
                        && ps[1].ParameterType == typeof(string) && ps[2].ParameterType == typeof(bool)
                        && ps[3].ParameterType == typeof(bool?))
                    {
                        StopEffectById = m;
                    }
                    else if (m.Name == "IsValid" && ps.Length == 1 && ps[0].ParameterType == typeof(int) && m.ReturnType == typeof(bool))
                    {
                        IsValidHandle = m;
                    }
                    else if (m.Name == "GetEffectActor" && ps.Length == 1 && ps[0].ParameterType == typeof(int))
                    {
                        GetEffectActor = m;
                    }
                    else if (m.Name == "GetSureEffectActor" && ps.Length == 1 && ps[0].ParameterType == typeof(int))
                    {
                        GetSureEffectActor = m;
                    }
                    else if(m.Name=="IsHandleFreeze" && ps.Length==1 && ps[0].ParameterType==typeof(int) && m.ReturnType==typeof(bool))
                        IsHandleFreeze=m;
                    else if(m.Name=="SetEffectStoppingTime" && ps.Length==3 && ps[0].ParameterType==typeof(int)
                        && ps[1].ParameterType==typeof(bool) && ps[2].ParameterType.IsEnum && Enum.IsDefined(ps[2].ParameterType,"ScenePaused")){
                        SetEffectStoppingTime=m;
                        ScenePaused=Enum.Parse(ps[2].ParameterType,"ScenePaused");
                    }
                    else if (m.Name == "FreezeHandle" && ps.Length == 3 && ps[0].ParameterType == typeof(int)
                        && ps[1].ParameterType == typeof(bool) && ps[2].ParameterType == typeof(bool))
                    {
                        FreezeHandle = m;
                    }
                    else if (m.Name == "HandleSeekToTime" && ps.Length == 4 && ps[0].ParameterType == typeof(int)
                        && ps[1].ParameterType == typeof(float) && ps[2].ParameterType == typeof(bool)
                        && ps[3].ParameterType == typeof(bool))
                    {
                        HandleSeekToTime = m;
                    }
                    else if (m.Name == "SetTimeScale" && ps.Length == 3 && ps[0].ParameterType == typeof(int)
                        && ps[1].ParameterType == typeof(float) && ps[2].ParameterType == typeof(bool))
                    {
                        SetTimeScale = m;
                    }
                }
                if (SpawnEffect == null || StopEffectById == null || GetSureEffectActor == null)
                    throw new MissingMethodException("CSharpScript.Game.Effect.EffectSystem core methods");

                Type handleExt = game.GetType("CSharpScript.Game.Effect.EffectHandleExtension", false);
                Type attachRule = engine.GetType("UnrealEngine.EAttachmentRule", false);
                if (attachRule != null) KeepRelativeRule = Enum.Parse(attachRule, "KeepRelative", false);
                DoesSocketExist = sceneComp.GetMethod("DoesSocketExist", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy, null, new[] { fname }, null);
                FNameFromStringCtor = fname.GetConstructor(new[] { typeof(string) });
                if (handleExt != null && GetEffectActor != null)
                {
                    Type oneOfType = GetEffectActor.ReturnType;
                    ExtIsValid = handleExt.GetMethod("IsValid", BindingFlags.Public | BindingFlags.Static, null, new[] { oneOfType }, null);
                    ExtSetActorTransform = handleExt.GetMethod("D_K2_SetActorTransform", BindingFlags.Public | BindingFlags.Static, null,
                        new[] { oneOfType, transformDouble.MakeByRefType(), typeof(bool), HitResultType.MakeByRefType(), typeof(bool) }, null);
                    ExtSetActorRelativeTransform = handleExt.GetMethod("D_K2_SetActorRelativeTransform", BindingFlags.Public | BindingFlags.Static, null,
                        new[] { oneOfType, transformDouble.MakeByRefType(), typeof(bool), HitResultType.MakeByRefType(), typeof(bool) }, null);
                    if (attachRule != null)
                    {
                        foreach (MethodInfo m in handleExt.GetMethods(BindingFlags.Public | BindingFlags.Static))
                        {
                            ParameterInfo[] ps = m.GetParameters();
                            if (m.Name == "K2_AttachToComponent" && ps.Length == 7 && ps[0].ParameterType == oneOfType
                                && ps[1].ParameterType == sceneComp && ps[3].ParameterType == attachRule)
                            {
                                ExtAttachToComponent = m;
                                break;
                            }
                        }
                    }
                }

                NotifyEffectType = game.GetType("AnimNotifyEffect", true);
                NotifyStateEffectType = game.GetType("AnimNotifyStateEffect", true);
                AnRef = ReqProp(NotifyEffectType, "EffectDataAssetRef");
                AnSocket = ReqProp(NotifyEffectType, "SocketName");
                AnLoc = ReqProp(NotifyEffectType, "Location");
                AnRot = ReqProp(NotifyEffectType, "Rotation");
                AnScale = ReqProp(NotifyEffectType, "Scale");
                AnAttached = ReqProp(NotifyEffectType, "Attached");
                AnLocOnly = ReqProp(NotifyEffectType, "AttachLocationOnly");

                AnsRef = ReqProp(NotifyStateEffectType, "EffectDataAssetRef");
                AnsSocket = ReqProp(NotifyStateEffectType, "SocketName");
                AnsLoc = ReqProp(NotifyStateEffectType, "Location");
                AnsRot = ReqProp(NotifyStateEffectType, "Rotation");
                AnsScale = ReqProp(NotifyStateEffectType, "Scale");
                AnsAttached = ReqProp(NotifyStateEffectType, "Attached");
                AnsLocOnly = ReqProp(NotifyStateEffectType, "AttachLocationOnly");
                AnsSyncTime = ReqProp(NotifyStateEffectType, "SyncEventTimeToEffectTime");
                AnsAlwaysLoop = ReqProp(NotifyStateEffectType, "AlwaysLoop");

                SoftToPath = AnRef.PropertyType.GetMethod("ToAssetPathName", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy, null, Type.EmptyTypes, null);
                if (SoftToPath == null || SoftToPath.ReturnType != typeof(string))
                    throw new MissingMethodException(AnRef.PropertyType.FullName, "ToAssetPathName");

                Type seqBase = BoneType(engine, "UAnimSequenceBase");
                SeqNotifies = ReqProp(seqBase, "Notifies");
                NotifyCount = ReqProp(SeqNotifies.PropertyType, "Count");
                NotifyAt = SeqNotifies.PropertyType.GetMethod("get_Item", new[] { typeof(int) });
                if (NotifyAt == null) throw new MissingMethodException(SeqNotifies.PropertyType.FullName, "get_Item");
                Type notifyEvent = NotifyAt.ReturnType;
                NotifyEnabled = notifyEvent.GetProperty("bEnabled", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                NotifyLinkValue = ReqProp(notifyEvent, "LinkValue");
                NotifyDuration = ReqProp(notifyEvent, "Duration");
                NotifyInstant = ReqProp(notifyEvent, "Notify");
                NotifyState = ReqProp(notifyEvent, "NotifyStateClass");

                Type segType = engine.GetType("UnrealEngine.FAnimSegment", false);
                if (segType != null)
                {
                    SegStartPos = segType.GetProperty("StartPos", BindingFlags.Public | BindingFlags.Instance);
                    SegAnimStart = segType.GetProperty("AnimStartTime", BindingFlags.Public | BindingFlags.Instance);
                    SegAnimEnd = segType.GetProperty("AnimEndTime", BindingFlags.Public | BindingFlags.Instance);
                    SegPlayRate = segType.GetProperty("AnimPlayRate", BindingFlags.Public | BindingFlags.Instance);
                }

                Type relSpace = BoneType(engine, "ERelativeTransformSpace");
                ComponentSpace = Enum.Parse(relSpace, "RTS_Component", false);
                try { WorldSpace = Enum.Parse(relSpace, "RTS_World", false); } catch { }
                CompToWorld = BoneMethod(sceneComp, "D_K2_GetComponentToWorld", transformDouble);
                GetSocketTransform = BoneMethod(sceneComp, "D_GetSocketTransform", transformDouble, fname, relSpace);
                SetActorTransform = actor.GetMethod("D_K2_SetActorTransform",
                    BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy,
                    null, new[] { transformDouble.MakeByRefType(), typeof(bool), HitResultType.MakeByRefType(), typeof(bool) }, null);
                if (SetActorTransform == null) throw new MissingMethodException(actor.FullName, "D_K2_SetActorTransform");

                TransformDoubleCtor = transformDouble.GetConstructor(new[] { quat.MakeByRefType(), vecDouble.MakeByRefType(), vecFloat.MakeByRefType() });
                QuatCtor = quat.GetConstructor(new[] { typeof(float), typeof(float), typeof(float), typeof(float) });
                QuatFromRotCtor = quat.GetConstructor(new[] { rotator.MakeByRefType() });
                VecDoubleCtor = vecDouble.GetConstructor(new[] { typeof(double), typeof(double), typeof(double) });
                VecFloatCtor = vecFloat.GetConstructor(new[] { typeof(float), typeof(float), typeof(float) });
                Type skeletalComponent = engine.GetType("UnrealEngine.USkeletalMeshComponent", false);
                if (skeletalComponent != null)
                {
                    Type vectorRef = vecFloat.MakeByRefType();
                    GripClosestPoint = skeletalComponent.GetMethod("K2_GetClosestPointOnPhysicsAsset",
                        new[] { vectorRef, vectorRef, vectorRef, fname.MakeByRefType(), typeof(float).MakeByRefType() });
                    if (GripClosestPoint != null && GripClosestPoint.ReturnType != typeof(bool)) GripClosestPoint = null;
                    GripPoseFrame = skeletalComponent.GetProperty("LastPoseTickFrame");
                    if (GripPoseFrame != null && GripPoseFrame.PropertyType != typeof(uint)) GripPoseFrame = null;
                }
                if (TransformDoubleCtor == null || QuatCtor == null || QuatFromRotCtor == null || VecDoubleCtor == null || VecFloatCtor == null)
                    throw new MissingMethodException("FTransformDouble value constructors");

                TdRot = ReqField(transformDouble, "Rotation");
                TdTrans = ReqField(transformDouble, "Translation");
                TdScale = ReqField(transformDouble, "Scale3D");
                QuatX = ReqField(quat, "X"); QuatY = ReqField(quat, "Y"); QuatZ = ReqField(quat, "Z"); QuatW = ReqField(quat, "W");
                VdX = ReqField(vecDouble, "X"); VdY = ReqField(vecDouble, "Y"); VdZ = ReqField(vecDouble, "Z");
                VfX = ReqField(vecFloat, "X"); VfY = ReqField(vecFloat, "Y"); VfZ = ReqField(vecFloat, "Z");

                // Soft-bind non-voice SFX audio system & notifies.
                try
                {
                    NotifyAudioType = game.GetType("TsAnimNotifyAudioEvent", false);
                    NotifyStateAudioType = game.GetType("TsAnimNotifyStateAudioEvent", false);
                    if (NotifyAudioType != null)
                        AnAudioEvent = NotifyAudioType.GetProperty("AudioEvent", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    if (NotifyStateAudioType != null)
                        AnsAudioEvent = NotifyStateAudioType.GetProperty("AudioEvent", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    Assembly coreAsm = core;
                    Type audioSys = coreAsm == null ? null : (coreAsm.GetType("AudioSystem", false) ?? coreAsm.GetType("Aki.Core.AudioSystem", false));
                    Type audioAction = engine.GetType("UnrealEngine.EAudioActionType", false);
                    if (audioSys != null && audioAction != null)
                    {
                        AudioSystemInstance = audioSys.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static | BindingFlags.FlattenHierarchy);
                        foreach (MethodInfo m in audioSys.GetMethods(BindingFlags.Public | BindingFlags.Instance))
                        {
                            ParameterInfo[] ps = m.GetParameters();
                            if (m.Name == "PostEvent" && ps.Length == 3 && ps[0].ParameterType == typeof(string)
                                && ps[1].ParameterType == actor && m.ReturnType == typeof(int))
                                AudioPostEvent = m;
                            else if (m.Name == "ExecuteAction" && ps.Length == 3 && ps[0].ParameterType == typeof(int)
                                && ps[1].ParameterType == audioAction)
                                AudioExecuteAction = m;
                        }
                        Type seekArgs = coreAsm.GetType("SeekOnEventArgs",false);
                        if(seekArgs!=null && seekArgs.IsValueType){
                            AudioSeekArgs=seekArgs.GetConstructor(new[]{actor,typeof(int?),typeof(bool?)});
                            AudioSeek=audioSys.GetMethod("SeekOnEvent",new[]{typeof(string),typeof(int),
                                typeof(Nullable<>).MakeGenericType(seekArgs)});
                        }
                        AudioStopAction = Enum.Parse(audioAction, "Stop", false);
                        AudioPauseAction = Enum.Parse(audioAction, "Pause", false);
                        AudioResumeAction = Enum.Parse(audioAction, "Resume", false);
                    }
                }
                catch { }

                // Soft-bind CharacterWeaponComponent visibility/hang & weapon anim notifies.
                try
                {
                    if (api != null && api.AnimationType != null)
                        AnimWeaponCompField = api.AnimationType.GetField("WeaponComp", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance);
                    Type cwc = game.GetType("CharacterWeaponComponent", false);
                    Type extraVis = game.GetType("EWeaponExtraVisibleType", false);
                    if (cwc != null && extraVis != null)
                    {
                        GetWeaponMesh = cwc.GetMethod("GetWeaponMesh", Type.EmptyTypes);
                        if (GetWeaponMesh != null) WeaponParts = GetWeaponMesh.ReturnType.GetProperty("CharacterWeapons");
                        WeaponExtraHigh = Enum.Parse(extraVis, "HighCustom", false);
                        foreach (MethodInfo m in cwc.GetMethods(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance))
                        {
                            ParameterInfo[] ps = m.GetParameters();
                            if (m.Name == "HideWeapon" && ps.Length == 6 && ps[0].ParameterType == typeof(int)
                                && ps[1].ParameterType == typeof(bool) && ps[4].ParameterType == extraVis)
                                WeaponHideMethod = m;
                            else if (m.Name == "ChangeWeaponHangState" && ps.Length == 5 && ps[0].ParameterType == typeof(int))
                                WeaponHangMethod = m;
                            else if (m.Name == "CheckAndHangWeapons" && ps.Length == 1 && ps[0].ParameterType == typeof(bool))
                                WeaponCheckHangMethod = m;
                            else if (m.Name == "WeaponOut" && ps.Length == 2 && ps[0].ParameterType == typeof(float) && ps[1].ParameterType == typeof(string))
                                WeaponOutMethod = m;
                            else if (m.Name == "WeaponIn" && ps.Length == 3 && ps[0].ParameterType == typeof(bool) && ps[1].ParameterType == typeof(float) && ps[2].ParameterType == typeof(string))
                                WeaponInMethod = m;
                        }
                    }
                    NotifyWeaponHideStateType = game.GetType("TsAnimNotifyStateWeaponHide", false);
                    NotifyWeaponHideInstantType = game.GetType("TsAnimNotifyWeaponHide", false);
                    NotifyShowUiWeaponType = game.GetType("TsAnimNotifyStateShowUiWeapon", false);
                    NotifyWeaponHangType = game.GetType("TsAnimNotifyStateWeaponHang", false);
                    NotifyWeaponHangWithTagType = game.GetType("TsAnimNotifyStateWeaponHangWithTag", false);
                    if (NotifyWeaponHideStateType != null)
                    {
                        WhsHide = NotifyWeaponHideStateType.GetProperty("Hide", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        WhsIndex = NotifyWeaponHideStateType.GetProperty("WeaponIndex", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    }
                    if (NotifyWeaponHideInstantType != null)
                    {
                        WhiHide = NotifyWeaponHideInstantType.GetProperty("Hide", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        WhiIndex = NotifyWeaponHideInstantType.GetProperty("WeaponIndex", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    }
                    if (NotifyShowUiWeaponType != null)
                        SuwIndex = NotifyShowUiWeaponType.GetProperty("WeaponIndex", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    if (NotifyWeaponHangType != null)
                    {
                        WhangId = NotifyWeaponHangType.GetProperty("Id", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        WhangSockets = NotifyWeaponHangType.GetProperty("\u65b0\u7684\u6302\u8f7d\u70b9\u540d", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        WhangTransforms = NotifyWeaponHangType.GetProperty("\u6302\u8f7d\u76f8\u5bf9\u4f4d\u7f6e", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    }
                    if (NotifyWeaponHangWithTagType != null)
                    {
                        WhtId = NotifyWeaponHangWithTagType.GetProperty("Id", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        WhtSockets = NotifyWeaponHangWithTagType.GetProperty("\u65b0\u7684\u6302\u8f7d\u70b9\u540d", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        WhtTransforms = NotifyWeaponHangWithTagType.GetProperty("\u6302\u8f7d\u76f8\u5bf9\u4f4d\u7f6e", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    }
                }
                catch { }

                NotifyAddTagType = game.GetType("TsAnimNotifyStateAddTag", false);
                if (NotifyAddTagType != null)
                {
                    NotifyTag = NotifyAddTagType.GetProperty("Tag");
                    NotifyTagSummoner = NotifyAddTagType.GetProperty("\u7ed9\u53ec\u5524\u8005\u6dfb\u52a0");
                    Type tagExtensions = core.GetType("UnrealEngine.GameplayTagExtensions", false);
                    if (NotifyTag != null && tagExtensions != null)
                        ReadTagId = tagExtensions.GetMethod("TagId", new[] { NotifyTag.PropertyType });
                }
                Type tagUtils = core.GetType("GameplayTagUtils", false);
                if (tagUtils != null) TagIdByName = tagUtils.GetMethod("GetTagIdByName", new[] { typeof(string) });
                BaseTagType = game.GetType("BaseTagComponent", false);
                if (BaseTagType != null) TagContainerField = BaseTagType.GetField("TagContainer");
                Type tagChannel = game.GetType("ETagChannel", false);
                if (TagContainerField != null && tagChannel != null && Enum.IsDefined(tagChannel, "Anim"))
                {
                    AnimTagChannel = Enum.Parse(tagChannel, "Anim");
                    UpdateTag = TagContainerField.FieldType.GetMethod("UpdateExactTag", new[] { tagChannel, typeof(int), typeof(int) });
                }
                if (game.GetType("CSharpScript.Game.Module.RoleUi.RoleConfig", false) != null)
                {
                    try { WeaponModels = new CrossWeaponModels(game); }
                    catch (MissingMemberException error) { Trace(Describe("CROSS_WEAPON_BIND_FAILED", error)); }
                }

                // Soft-bind GameplayCue notify & BaseGameplayCueComponent (prop/blade/aura cues).
                try
                {
                    if (api != null && api.AnimationType != null)
                    {
                        AnimEntityProp = api.AnimationType.GetProperty("Entity", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        if (AnimEntityProp != null)
                            EntityGetCompMethod = AnimEntityProp.PropertyType.GetMethod("GetComponent", BindingFlags.Public | BindingFlags.Instance, null, new[] { typeof(Type) }, null);
                    }
                    GameplayCueCompType = game.GetType("BaseGameplayCueComponent", false);
                    if (GameplayCueCompType != null)
                    {
                        foreach (MethodInfo m in GameplayCueCompType.GetMethods(BindingFlags.Public | BindingFlags.Instance))
                        {
                            ParameterInfo[] ps = m.GetParameters();
                            if (m.Name == "AddCue" && ps.Length == 2 && ps[0].ParameterType == typeof(long) && m.ReturnType == typeof(int))
                                GcAddCueMethod = m;
                            else if (m.Name == "RemoveCueByHandle" && ps.Length == 1 && ps[0].ParameterType == typeof(long))
                                GcRemoveCueByHandleMethod = m;
                        }
                    }
                    NotifyAddGameplayCueType = game.GetType("TsAnimNotifyStateAddGameplayCue", false);
                    if (NotifyAddGameplayCueType != null)
                    {
                        GcListProp = NotifyAddGameplayCueType.GetProperty("Buff\u7279\u6548Id\u5217\u8868", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        if (GcListProp != null)
                        {
                            Type arrType = GcListProp.PropertyType;
                            GcListCount = arrType.GetProperty("Count", BindingFlags.Public | BindingFlags.Instance);
                            GcListAt = arrType.GetMethod("Get", BindingFlags.Public | BindingFlags.Instance, null, new[] { typeof(int) }, null)
                                ?? arrType.GetMethod("get_Item", BindingFlags.Public | BindingFlags.Instance, null, new[] { typeof(int) }, null);
                        }
                    }
                }
                catch { }

                // Soft-bind Root-attached prop inspection (actor bounds & child SkeletalMesh bones).
                try
                {
                    SkelMeshCompType = engine.GetType("UnrealEngine.USkeletalMeshComponent", false) ?? engine.GetType("USkeletalMeshComponent", false);
                    ActorGetRootComp = actor.GetMethod("K2_GetRootComponent", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy, null, Type.EmptyTypes, null);
                    ActorGetBounds = actor.GetMethod("D_GetActorBounds", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy,
                        null, new[] { typeof(bool), vecDouble.MakeByRefType(), vecFloat.MakeByRefType(), typeof(bool) }, null);
                    ActorSetRelTransform = actor.GetMethod("D_K2_SetActorRelativeTransform", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy,
                        null, new[] { transformDouble.MakeByRefType(), typeof(bool), HitResultType.MakeByRefType(), typeof(bool) }, null);
                    AttachChildrenProp = sceneComp.GetProperty("AttachChildren", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                    if (AttachChildrenProp != null)
                    {
                        Type arrType = AttachChildrenProp.PropertyType;
                        AttachChildrenCount = arrType.GetProperty("Count", BindingFlags.Public | BindingFlags.Instance);
                        AttachChildrenAt = arrType.GetMethod("Get", BindingFlags.Public | BindingFlags.Instance, null, new[] { typeof(int) }, null)
                            ?? arrType.GetMethod("get_Item", BindingFlags.Public | BindingFlags.Instance, null, new[] { typeof(int) }, null);
                    }
                    if (SkelMeshCompType != null)
                    {
                        SkelGetNumBones = SkelMeshCompType.GetMethod("GetNumBones", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy, null, Type.EmptyTypes, null);
                        SkelGetBoneName = SkelMeshCompType.GetMethod("GetBoneName", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy, null, new[] { typeof(int) }, null);
                    }
                }
                catch { }
            }

            private static PropertyInfo ReqProp(Type t, string name)
            {
                PropertyInfo p = t.GetProperty(name, BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                if (p == null) throw new MissingMemberException(t.FullName, name);
                return p;
            }

            private static FieldInfo ReqField(Type t, string name)
            {
                FieldInfo f = t.GetField(name, BindingFlags.Public | BindingFlags.Instance);
                if (f == null) throw new MissingFieldException(t.FullName, name);
                return f;
            }

            internal CrossFxState Acquire(CrossPlayback playback, Player target)
            {
                if (playback == null || !ValidObject(playback.Asset) || !ValidObject(playback.Proxy)
                    || !ValidObject(target.MeshComponent)) return null;
                object worldContext = playback.StudioOwner ?? api.NativeActor(target.Actor);
                if (!ValidObject(worldContext)) return null;
                if (FNameFromStringCtor != null)
                {
                    if (PelvisNameObj == null) PelvisNameObj = FNameFromStringCtor.Invoke(new object[] { "Bip001Pelvis" });
                    if (RootNameObj == null) RootNameObj = FNameFromStringCtor.Invoke(new object[] { "Root" });
                    if (RHandNameObj == null) RHandNameObj = FNameFromStringCtor.Invoke(new object[] { "Bip001RHand" });
                    if (LHandNameObj == null) LHandNameObj = FNameFromStringCtor.Invoke(new object[] { "Bip001LHand" });
                    if (HeadNameObj == null) HeadNameObj = FNameFromStringCtor.Invoke(new object[] { "Bip001Head" });
                    if (Spine2NameObj == null) Spine2NameObj = FNameFromStringCtor.Invoke(new object[] { "Bip001Spine2" });
                }
                return new CrossFxState(this, playback, target, worldContext);
            }

            internal NativeMediaState AcquireNativeMedia(object anim, float length, Player target, bool fullNotifies)
            {
                if (!ValidObject(anim) || !ValidObject(target.MeshComponent)) return null;
                object worldContext = api.NativeActor(target.Actor);
                if (!ValidObject(worldContext)) return null;
                if (FNameFromStringCtor != null && RootNameObj == null)
                    RootNameObj = FNameFromStringCtor.Invoke(new object[] { "Root" });
                return new NativeMediaState(this, anim, length > 0.05f ? length : 30f, target, worldContext, fullNotifies);
            }

            internal int GetTagId(string name)
            {
                return TagIdByName == null || string.IsNullOrEmpty(name) ? 0 : (int)TagIdByName.Invoke(null, new object[] { name });
            }

            internal int GetWeaponOutTagId() { return GetTagId(WeaponOutTag); }

            internal static int ArrayCount(object value)
            {
                if (value == null) return 0;
                PropertyInfo count = value.GetType().GetProperty("Count");
                return count == null ? 0 : (int)count.GetValue(value, null);
            }

            internal static object ArrayItem(object array, int index)
            {
                return array.GetType().GetMethod("get_Item", new[] { typeof(int) }).Invoke(array, new object[] { index });
            }

            internal void CollectTag(object notify, float start, float end, List<TagCue> cues)
            {
                if (ReadTagId == null || (NotifyTagSummoner != null && (bool)NotifyTagSummoner.GetValue(notify, null))) return;
                int id = (int)ReadTagId.Invoke(null, new[] { NotifyTag.GetValue(notify, null) });
                if (id != 0) cues.Add(new TagCue { Id = id, StartTime = start, EndTime = end });
            }

            internal object GetAnimationTags(Player target)
            {
                if (UpdateTag == null || AnimEntityProp == null || EntityGetCompMethod == null || target.Animation == null) return null;
                object entity = AnimEntityProp.GetValue(target.Animation, null);
                object component = entity == null ? null : EntityGetCompMethod.Invoke(entity, new object[] { BaseTagType });
                return component == null ? null : TagContainerField.GetValue(component);
            }

            internal void UpdateAnimationTag(object container, int tag, int delta)
            {
                UpdateTag.Invoke(container, new[] { AnimTagChannel, (object)tag, (object)delta });
            }

            internal void DrawWeapon(Player target, WeaponCue c, ref bool weaponDrawn, List<int> shownWeapons)
            {
                if (AnimWeaponCompField == null || target.Animation == null) return;
                object weaponComp = null;
                try { weaponComp = AnimWeaponCompField.GetValue(target.Animation); } catch { return; }
                if (weaponComp == null) return;
                try
                {
                    if (WeaponOutMethod != null)
                    {
                        WeaponOutMethod.Invoke(weaponComp, new object[] { 0.05f, "WuWaLive" });
                        weaponDrawn = true;
                    }
                    if (c.HangSockets != null && c.HangTransforms != null && WeaponHangMethod != null
                        && GetWeaponMesh != null && WeaponParts != null)
                    {
                        int stateId = c.HangId > 0 ? c.HangId : 1;
                        object mesh = GetWeaponMesh.Invoke(weaponComp, null);
                        Array parts = mesh == null ? null : WeaponParts.GetValue(mesh, null) as Array;
                        if (parts != null && ArrayCount(c.HangSockets) == parts.Length && ArrayCount(c.HangTransforms) == parts.Length)
                        {
                            WeaponHangMethod.Invoke(weaponComp, new object[] { stateId, c.HangSockets, c.HangTransforms, 0.05f, "WuWaLive" });
                            weaponDrawn = true;
                        }
                    }
                    if (WeaponHideMethod != null)
                    {
                        WeaponHideMethod.Invoke(weaponComp, new object[] { c.WeaponIndex, false, false, true, WeaponExtraHigh, "WuWaLive" });
                        WeaponHideMethod.Invoke(weaponComp, new object[] { c.WeaponIndex, false, false, false, WeaponExtraHigh, "WuWaLive" });
                        if (!shownWeapons.Contains(c.WeaponIndex)) shownWeapons.Add(c.WeaponIndex);
                    }
                }
                catch { }
            }

            internal void HideSingleWeapon(Player target, int index)
            {
                if (AnimWeaponCompField == null || WeaponHideMethod == null || target.Animation == null) return;
                try
                {
                    object weaponComp = AnimWeaponCompField.GetValue(target.Animation);
                    if (weaponComp == null) return;
                    WeaponHideMethod.Invoke(weaponComp, new object[] { index, true, false, false, WeaponExtraHigh, "WuWaLive" });
                }
                catch { }
            }

            internal void ReleaseWeapons(Player target, ref bool weaponDrawn, List<int> shownWeapons)
            {
                if (shownWeapons.Count == 0 && !weaponDrawn) return;
                object weaponComp = null;
                try { if (AnimWeaponCompField != null && target.Animation != null) weaponComp = AnimWeaponCompField.GetValue(target.Animation); } catch { }
                if (weaponComp != null)
                {
                    if (WeaponHideMethod != null)
                    {
                        for (int i = 0; i < shownWeapons.Count; ++i)
                        {
                            try { WeaponHideMethod.Invoke(weaponComp, new object[] { shownWeapons[i], true, false, false, WeaponExtraHigh, "WuWaLive" }); }
                            catch { }
                        }
                    }
                    if (weaponDrawn)
                    {
                        if (WeaponInMethod != null)
                        {
                            try { WeaponInMethod.Invoke(weaponComp, new object[] { false, 0.05f, "WuWaLive" }); }
                            catch { }
                        }
                        if (WeaponCheckHangMethod != null)
                        {
                            try { WeaponCheckHangMethod.Invoke(weaponComp, new object[] { false }); }
                            catch { }
                        }
                    }
                }
                shownWeapons.Clear();
                weaponDrawn = false;
            }

            internal object GetGameplayCueComp(Player target)
            {
                if (AnimEntityProp == null || EntityGetCompMethod == null || GameplayCueCompType == null || target.Animation == null) return null;
                try
                {
                    object entity = AnimEntityProp.GetValue(target.Animation, null);
                    if (entity == null) return null;
                    return EntityGetCompMethod.Invoke(entity, new object[] { GameplayCueCompType });
                }
                catch { return null; }
            }

            internal void CollectGameplayCueIds(object ans, float start, float end, List<GameplayCueItem> list)
            {
                if (GcListProp == null || GcListCount == null || GcListAt == null) return;
                try
                {
                    object arr = GcListProp.GetValue(ans, null);
                    if (arr == null) return;
                    int n = Math.Min(16, (int)GcListCount.GetValue(arr, null));
                    for (int i = 0; i < n; ++i)
                    {
                        long id = (long)GcListAt.Invoke(arr, new object[] { i });
                        if (id > 0) list.Add(new GameplayCueItem { CueId = id, StartTime = start, EndTime = end });
                    }
                }
                catch { }
            }

            internal void TickGameplayCues(Player target, List<GameplayCueItem> items, List<int> activeHandles, float position, bool frozen)
            {
                if (items.Count == 0 || GcAddCueMethod == null) return;
                object gcComp = GetGameplayCueComp(target);
                if (gcComp == null) return;
                for (int i = 0; i < items.Count; ++i)
                {
                    GameplayCueItem c = items[i];
                    bool inWin = position >= c.StartTime - 0.01f && position <= c.EndTime + 0.02f;
                    if (inWin && c.Handle == 0 && !frozen)
                    {
                        try
                        {
                            c.Handle = (int)GcAddCueMethod.Invoke(gcComp, new object[] { c.CueId, null });
                            if (c.Handle != 0) activeHandles.Add(c.Handle);
                            else c.Handle = -1;
                        }
                        catch { c.Handle = -1; }
                    }
                    else if (!inWin && c.Handle > 0)
                    {
                        if (GcRemoveCueByHandleMethod != null)
                        {
                            try { GcRemoveCueByHandleMethod.Invoke(gcComp, new object[] { (long)c.Handle }); }
                            catch { }
                        }
                        c.Handle = 0;
                    }
                }
            }

            internal void ClearGameplayCues(Player target, List<GameplayCueItem> items, List<int> activeHandles)
            {
                if (activeHandles.Count > 0 && GcRemoveCueByHandleMethod != null)
                {
                    object gcComp = GetGameplayCueComp(target);
                    if (gcComp != null)
                    {
                        for (int i = 0; i < activeHandles.Count; ++i)
                        {
                            if (activeHandles[i] <= 0) continue;
                            try { GcRemoveCueByHandleMethod.Invoke(gcComp, new object[] { (long)activeHandles[i] }); }
                            catch { }
                        }
                    }
                }
                activeHandles.Clear();
                for (int i = 0; i < items.Count; ++i) items[i].Handle = 0;
            }

            internal static void RecordOtherNotify(object obj, List<string> others)
            {
                if (obj == null || others.Count >= 8) return;
                string n = obj.GetType().Name;
                if (string.IsNullOrEmpty(n) || n.IndexOf("Audio", StringComparison.OrdinalIgnoreCase) >= 0) return;
                if (!others.Contains(n)) others.Add(n);
            }

            internal static bool IsNonVoiceSfxEvent(string eventName)
            {
                if (string.IsNullOrEmpty(eventName)) return false;
                string lower = eventName.ToLowerInvariant();
                // Strictly reject character voice lines, dialogue, laughs, sighs and vocalizations.
                string[] voiceTokens = {
                    "_vo_", "vo_", "_vo", "/vo/", "/voice/", "voice", "speech", "dialog", "talk", "vocal",
                    "_cv_", "cv_", "dub_", "_dub", "monologue", "_chat", "chat_", "laugh", "sigh", "_hum", "hum_",
                    "gasp", "breath", "grunt", "shout", "yell", "_cry", "cry_", "yawn",
                    "snore", "cough", "sneeze", "_sing", "sing_", "speak", "play_vo", "story_vo", "plot_vo"
                };
                for (int i = 0; i < voiceTokens.Length; ++i)
                    if (lower.IndexOf(voiceTokens[i], StringComparison.Ordinal) >= 0) return false;
                return true;
            }

            internal string ExtractShortAudioEvent(object softPtr, bool ownStudioIdle=false)
            {
                if (softPtr == null || SoftToPath == null) return null;
                try
                {
                    string raw = (string)SoftToPath.Invoke(softPtr, null);
                    if (string.IsNullOrEmpty(raw)) return null;
                    raw = raw.Trim();
                    bool ownLine=ownStudioIdle && raw.StartsWith("/Game/Aki/WwiseAudio/Events/play_vo_",StringComparison.OrdinalIgnoreCase)
                        && raw.IndexOf("_idle",StringComparison.OrdinalIgnoreCase)>=0;
                    if (!ownLine && !IsNonVoiceSfxEvent(raw)) return null;
                    int dot = raw.LastIndexOf('.');
                    int slash = raw.LastIndexOf('/');
                    int cut = dot > slash ? dot : slash;
                    string name = cut >= 0 && cut + 1 < raw.Length ? raw.Substring(cut + 1) : raw;
                    if (string.IsNullOrEmpty(name)) return null;
                    return name.ToLowerInvariant();
                }
                catch { return null; }
            }
        }

        private sealed class AudioCue
        {
            internal bool IsState;
            internal string EventName;
            internal float StartTime, EndTime;
            internal int Handle;
            internal bool Fired;
        }

        private sealed class TagCue
        {
            internal int Id;
            internal float StartTime, EndTime;
            internal bool Active;

            internal bool Contains(float position) { return position >= StartTime && position < EndTime; }
        }

        private sealed class WeaponCue
        {
            internal float StartTime, EndTime;
            internal int WeaponIndex, HangId;
            internal object HangSockets, HangTransforms;
            internal bool Active, Hide, Instant;
        }

        private sealed class CrossWeaponModels
        {
            private readonly PropertyInfo roleInstance, weaponInstance, weaponConfigInstance, visibilityInstance;
            private readonly PropertyInfo roleModel, initialWeapon, modelMesh, battleSockets, normalSockets;
            private readonly MethodInfo findRole, findEquipped, equippedModels, findInitial, initialModels;
            private readonly MethodInfo findModel, meshPath, weaponScale, findVisibility, baseType, visibleTags, hiddenTags;
            private readonly int alwaysHidden;

            internal CrossWeaponModels(Assembly game)
            {
                Type roles = game.GetType("CSharpScript.Game.Module.RoleUi.RoleConfig");
                Type weapons = RequireType(game, "WeaponModel");
                Type items = RequireType(game, "WeaponConfig");
                Type visibility = RequireType(game, "WeaponComponentConfig");
                roleInstance = Singleton(roles);
                weaponInstance = Singleton(weapons);
                weaponConfigInstance = Singleton(items);
                visibilityInstance = Singleton(visibility);
                findRole = Member(roles, "GetRoleConfig", typeof(int));
                Type role = Nullable.GetUnderlyingType(findRole.ReturnType) ?? findRole.ReturnType;
                roleModel = Property(role, "MeshId");
                initialWeapon = Property(role, "InitWeaponItemId");
                weaponScale = Member(role, "WeaponScale");
                findEquipped = Member(weapons, "GetWeaponInstanceByRoleId", typeof(int));
                equippedModels = Member(findEquipped.ReturnType, "GetModels", typeof(int));
                findInitial = Member(items, "GetWeaponConfigByItemId", typeof(int));
                initialModels = Member(Nullable.GetUnderlyingType(findInitial.ReturnType) ?? findInitial.ReturnType, "GetModelsArray");
                findModel = Member(RequireType(game, "ModelUtil"), "GetModelConfig", typeof(int));
                Type model = findModel.ReturnType;
                modelMesh = Property(model, "\u7f51\u683c\u4f53");
                meshPath = Member(modelMesh.PropertyType, "ToAssetPathName");
                battleSockets = Property(model, "BattleSockets");
                normalSockets = Property(model, "NormalSockets");
                findVisibility = Member(visibility, "GetWeaponVisibleConfigById", typeof(int));
                Type config = Nullable.GetUnderlyingType(findVisibility.ReturnType) ?? findVisibility.ReturnType;
                baseType = Member(config, "BaseType");
                visibleTags = Member(config, "VisibleTags");
                hiddenTags = Member(config, "HiddenTags");
                alwaysHidden = Convert.ToInt32(Enum.Parse(RequireType(game, "EWeaponBaseVisibleType"), "AlwaysHidden"));
            }

            private static Type RequireType(Assembly game, string name)
            {
                Type type = game.GetType(name);
                if (type == null) throw new MissingMemberException(game.GetName().Name, name);
                return type;
            }

            internal static PropertyInfo Singleton(Type type)
            {
                PropertyInfo property = type.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static | BindingFlags.FlattenHierarchy);
                if (property == null) throw new MissingMemberException(type.FullName, "Instance");
                return property;
            }

            internal static PropertyInfo Property(Type type, string name)
            {
                PropertyInfo property = type.GetProperty(name);
                if (property == null) throw new MissingMemberException(type.FullName, name);
                return property;
            }

            private static MethodInfo Member(Type type, string name, params Type[] parameters)
            {
                MethodInfo method = type.GetMethod(name, parameters);
                if (method == null) throw new MissingMethodException(type.FullName, name);
                return method;
            }

            internal void Collect(int roleId, CrossFxState state)
            {
                object role = findRole.Invoke(roleInstance.GetValue(null, null), new object[] { roleId });
                if (role == null) return;
                object character = findModel.Invoke(null, new[] { roleModel.GetValue(role, null) });
                if (character == null) return;
                object equipped = findEquipped.Invoke(weaponInstance.GetValue(null, null), new object[] { roleId });
                int[] models = equipped == null ? null : (int[])equippedModels.Invoke(equipped, new object[] { -1 });
                if (models == null || models.Length == 0)
                {
                    object fallback = findInitial.Invoke(weaponConfigInstance.GetValue(null, null), new[] { initialWeapon.GetValue(role, null) });
                    if (fallback == null) return;
                    models = (int[])initialModels.Invoke(fallback, null);
                }
                object battle = battleSockets.GetValue(character, null);
                object normal = normalSockets.GetValue(character, null);
                int count = Math.Min(models.Length, CrossFxBindings.ArrayCount(battle));
                if (count == 0) return;
                float[] scale = (float[])weaponScale.Invoke(role, null);
                object config = findVisibility.Invoke(visibilityInstance.GetValue(null, null), new object[] { roleId });
                int[] baseValues = config == null ? null : (int[])baseType.Invoke(config, null);
                string[] shows = config == null ? null : (string[])visibleTags.Invoke(config, null);
                string[] hides = config == null ? null : (string[])hiddenTags.Invoke(config, null);
                for (int i = 0; i < count; ++i)
                {
                    object model = findModel.Invoke(null, new object[] { models[i] });
                    if (model == null) continue;
                    object mesh = modelMesh.GetValue(model, null);
                    if (mesh == null) continue;
                    bool hasRule = baseValues != null && i < baseValues.Length;
                    state.AddWeapon(i, (string)meshPath.Invoke(mesh, null), ArrayString(battle, i), ArrayString(normal, i), scale,
                        hasRule && baseValues[i] == alwaysHidden,
                        hasRule && shows != null && i < shows.Length ? shows[i] : null,
                        hasRule && hides != null && i < hides.Length ? hides[i] : null);
                }
            }

            private static string ArrayString(object array, int index)
            {
                if (index >= CrossFxBindings.ArrayCount(array)) return null;
                return (string)CrossFxBindings.ArrayItem(array, index);
            }
        }

        private sealed class GameplayCueItem
        {
            internal long CueId;
            internal float StartTime, EndTime;
            internal int Handle;
        }

        // Each effect owns an independent clock. A late actor or an asynchronous seek
        // can resume it after the animation was already paused.
        private sealed class EffectHold
        {
            private int held;
            private long nextCheck;
            private bool reported;
            internal bool Expired(CrossFxBindings b,object sys,int handle,long now)
            {
                if(handle==0||held!=handle||now<nextCheck||b.IsValidHandle==null)return false;
                if((bool)b.IsValidHandle.Invoke(sys,new object[]{handle}))return false;
                held=0;
                Trace("FX_HOLD_EXPIRED handle="+handle);
                return true;
            }
            internal void Apply(CrossFxBindings b,object sys,int handle,bool freeze,long now,bool sought)
            {
                if(handle==0||b.FreezeHandle==null)return;
                if(!freeze&&held!=handle)return;
                if(freeze&&held==handle&&!sought&&now<nextCheck)return;
                bool check=freeze&&held==handle&&!sought;
                nextCheck=now+200;
                try{
                    if(check&&b.IsHandleFreeze!=null&&(bool)b.IsHandleFreeze.Invoke(sys,new object[]{handle}))return;
                    if(b.SetEffectStoppingTime!=null)b.SetEffectStoppingTime.Invoke(sys,new object[]{handle,freeze,b.ScenePaused});
                    b.FreezeHandle.Invoke(sys,new object[]{handle,freeze,true});
                    held=freeze?handle:0;
                    if(!check)Trace("FX_HOLD handle="+handle+" active="+freeze);
                }catch(TargetInvocationException error){
                    if(!reported)Trace(Describe("FX_HOLD_FAILED",error)+" handle="+handle);
                    reported=true;
                }
            }
        }

        private sealed class NativeFxCue
        {
            internal bool IsState, Attached, AttachLocationOnly, SyncTime, AlwaysLoop;
            internal string Path, SocketNameStr;
            internal object SocketNameObj;
            internal float StartTime, EndTime;
            internal float LocX, LocY, LocZ, Qx, Qy, Qz, Qw, ScX, ScY, ScZ;
            internal int Handle;
            internal readonly EffectHold Hold=new EffectHold();
            internal bool Fired, AttachedDone, SeekDone, SpawnFailed;
        }

        private sealed class NativeMediaState
        {
            private readonly CrossFxBindings b;
            private readonly Player target;
            private readonly object worldContext;
            private readonly object hitResult;
            private readonly float length;
            private readonly bool fullNotifies;
            private readonly List<NativeFxCue> fxCues = new List<NativeFxCue>();
            private readonly List<AudioCue> audioCues = new List<AudioCue>();
            private readonly List<WeaponCue> weaponCues = new List<WeaponCue>();
            private readonly List<TagCue> tagCues = new List<TagCue>();
            private readonly List<GameplayCueItem> gcCues = new List<GameplayCueItem>();
            private readonly List<int> allFxHandles = new List<int>();
            private readonly List<int> audioHandles = new List<int>();
            private readonly List<int> shownWeapons = new List<int>();
            private readonly List<int> activeGcHandles = new List<int>();
            private readonly List<string> otherNotifies = new List<string>();
            private readonly Dictionary<IntPtr, bool> visited = new Dictionary<IntPtr, bool>();
            private float prevPos = -1f;
            private bool lastFrozen, weaponDrawn, disposed;
            private object animationTags;
            private int keepWeaponDrawnTag;

            internal NativeMediaState(CrossFxBindings binding, object anim, float length, Player target, object worldContext, bool fullNotifies)
            {
                this.b = binding;
                this.length = length;
                this.target = target;
                this.worldContext = worldContext;
                this.fullNotifies = fullNotifies;
                this.hitResult = Activator.CreateInstance(binding.HitResultType);
                try
                {
                    Collect(anim, 0f, 0f, length, 1f);
                    if (tagCues.Count > 0 || weaponCues.Count > 0) animationTags = b.GetAnimationTags(target);
                    if (fxCues.Count > 0 || weaponCues.Count > 0 || gcCues.Count > 0)
                    {
                        string extra = otherNotifies.Count > 0 ? (" other=[" + string.Join(",", otherNotifies.ToArray()) + "]") : "";
                        Trace("NATIVE_FX_READY role=" + target.Role + " full=" + fullNotifies
                            + " cues=" + fxCues.Count + " audio=" + audioCues.Count
                            + " wep=" + weaponCues.Count + " gc=" + gcCues.Count + extra);
                    }
                }
                catch (Exception error) { Trace(Describe("NATIVE_FX_COLLECT_FAILED",error)); }
            }

            private NativeFxCue BuildNativeFx(bool isState, string path, float start, float end,
                object socketObj, object locObj, object rotObj, object scaleObj,
                bool attached, bool locOnly, bool syncTime, bool alwaysLoop)
            {
                object quatObj = b.QuatFromRotCtor.Invoke(new[] { rotObj });
                float sx = (float)b.VfX.GetValue(scaleObj);
                float sy = (float)b.VfY.GetValue(scaleObj);
                float sz = (float)b.VfZ.GetValue(scaleObj);
                if (Math.Abs(sx) < 0.0001f && Math.Abs(sy) < 0.0001f && Math.Abs(sz) < 0.0001f) sx = sy = sz = 1f;
                string sockStr = socketObj == null ? "" : socketObj.ToString();
                bool isRoot = string.IsNullOrEmpty(sockStr)
                    || string.Equals(sockStr, "None", StringComparison.OrdinalIgnoreCase)
                    || string.Equals(sockStr, "Root", StringComparison.OrdinalIgnoreCase);
                return new NativeFxCue
                {
                    IsState = isState, Path = path, StartTime = start, EndTime = end,
                    SocketNameObj = isRoot ? b.RootNameObj : socketObj,
                    SocketNameStr = isRoot ? "Root" : sockStr,
                    LocX = (float)b.VfX.GetValue(locObj), LocY = (float)b.VfY.GetValue(locObj), LocZ = (float)b.VfZ.GetValue(locObj),
                    Qx = (float)b.QuatX.GetValue(quatObj), Qy = (float)b.QuatY.GetValue(quatObj),
                    Qz = (float)b.QuatZ.GetValue(quatObj), Qw = (float)b.QuatW.GetValue(quatObj),
                    ScX = sx, ScY = sy, ScZ = sz,
                    Attached = attached, AttachLocationOnly = locOnly, SyncTime = syncTime, AlwaysLoop = alwaysLoop
                };
            }

            private void Collect(object anim, float segStartPos, float segAnimStart, float segAnimEnd, float segRate)
            {
                if (!ValidObject(anim)) return;
                IntPtr ptr = api.NativePointer(anim);
                if (visited.ContainsKey(ptr)) return;
                visited.Add(ptr, true);
                if (segRate <= 0.001f) segRate = 1f;
                object notifies = b.SeqNotifies.GetValue(anim, null);
                int count = notifies == null ? 0 : (int)b.NotifyCount.GetValue(notifies, null);
                for (int i = 0; i < count; ++i)
                {
                    object entry = b.NotifyAt.Invoke(notifies, new object[] { i });
                    if (entry == null) continue;
                    if (b.NotifyEnabled != null && !(bool)b.NotifyEnabled.GetValue(entry, null)) continue;
                    float rawStart = (float)b.NotifyLinkValue.GetValue(entry, null);
                    if (rawStart < segAnimStart - 0.02f || rawStart > segAnimEnd + 0.02f) continue;
                    float mappedStart = Math.Max(0f, segStartPos + (rawStart - segAnimStart) / segRate);
                    float dur = (float)b.NotifyDuration.GetValue(entry, null);
                    float mappedEnd = dur > 0.001f ? Math.Min(length, mappedStart + dur / segRate) : length;
                    if (mappedEnd <= mappedStart + 0.005f) mappedEnd = length;

                    object ans = b.NotifyState.GetValue(entry, null);
                    if (ans != null && ValidObject(ans))
                    {
                        if (fullNotifies && b.NotifyStateEffectType.IsInstanceOfType(ans))
                        {
                            object sp = b.AnsRef.GetValue(ans, null);
                            string path = sp == null ? null : ((string)b.SoftToPath.Invoke(sp, null));
                            if (!string.IsNullOrEmpty(path)) path = path.Trim();
                            if (UsableAssetPath(path))
                                fxCues.Add(BuildNativeFx(true, path, mappedStart, mappedEnd,
                                    b.AnsSocket.GetValue(ans, null), b.AnsLoc.GetValue(ans, null), b.AnsRot.GetValue(ans, null), b.AnsScale.GetValue(ans, null),
                                    (bool)b.AnsAttached.GetValue(ans, null), (bool)b.AnsLocOnly.GetValue(ans, null),
                                    (bool)b.AnsSyncTime.GetValue(ans, null), (bool)b.AnsAlwaysLoop.GetValue(ans, null)));
                            continue;
                        }
                        if (fullNotifies && b.NotifyStateAudioType != null && b.AnsAudioEvent != null && b.NotifyStateAudioType.IsInstanceOfType(ans))
                        {
                            string ev = b.ExtractShortAudioEvent(b.AnsAudioEvent.GetValue(ans, null));
                            if (ev != null) audioCues.Add(new AudioCue { IsState = true, EventName = ev, StartTime = mappedStart, EndTime = mappedEnd });
                            continue;
                        }
                        if (fullNotifies && b.NotifyAddGameplayCueType != null && b.NotifyAddGameplayCueType.IsInstanceOfType(ans))
                        {
                            b.CollectGameplayCueIds(ans, mappedStart, mappedEnd, gcCues);
                            continue;
                        }
                        if (b.NotifyWeaponHideStateType != null && b.WhsHide != null && b.NotifyWeaponHideStateType.IsInstanceOfType(ans))
                        {
                            if (!(bool)b.WhsHide.GetValue(ans, null))
                            {
                                int wIdx = b.WhsIndex != null ? (int)b.WhsIndex.GetValue(ans, null) : -1;
                                weaponCues.Add(new WeaponCue { StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = wIdx });
                            }
                            continue;
                        }
                        if (b.NotifyShowUiWeaponType != null && b.NotifyShowUiWeaponType.IsInstanceOfType(ans))
                        {
                            int wIdx = b.SuwIndex != null ? (int)b.SuwIndex.GetValue(ans, null) : -1;
                            weaponCues.Add(new WeaponCue { StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = wIdx });
                            continue;
                        }
                        if (b.NotifyWeaponHangType != null && b.NotifyWeaponHangType.IsInstanceOfType(ans))
                        {
                            weaponCues.Add(new WeaponCue
                            {
                                StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = -1,
                                HangId = b.WhangId != null ? (int)b.WhangId.GetValue(ans, null) : 1,
                                HangSockets = b.WhangSockets != null ? b.WhangSockets.GetValue(ans, null) : null,
                                HangTransforms = b.WhangTransforms != null ? b.WhangTransforms.GetValue(ans, null) : null
                            });
                            continue;
                        }
                        if (b.NotifyWeaponHangWithTagType != null && b.NotifyWeaponHangWithTagType.IsInstanceOfType(ans))
                        {
                            weaponCues.Add(new WeaponCue
                            {
                                StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = -1,
                                HangId = b.WhtId != null ? (int)b.WhtId.GetValue(ans, null) : 1,
                                HangSockets = b.WhtSockets != null ? b.WhtSockets.GetValue(ans, null) : null,
                                HangTransforms = b.WhtTransforms != null ? b.WhtTransforms.GetValue(ans, null) : null
                            });
                            continue;
                        }
                        if (fullNotifies && b.NotifyAddTagType != null && b.NotifyAddTagType.IsInstanceOfType(ans))
                        {
                            b.CollectTag(ans, mappedStart, mappedEnd, tagCues);
                            continue;
                        }
                        if (fullNotifies) CrossFxBindings.RecordOtherNotify(ans, otherNotifies);
                        continue;
                    }
                    object an = b.NotifyInstant.GetValue(entry, null);
                    if (an != null && ValidObject(an))
                    {
                        if (fullNotifies && b.NotifyEffectType.IsInstanceOfType(an))
                        {
                            object sp = b.AnRef.GetValue(an, null);
                            string path = sp == null ? null : ((string)b.SoftToPath.Invoke(sp, null));
                            if (!string.IsNullOrEmpty(path)) path = path.Trim();
                            if (UsableAssetPath(path))
                                fxCues.Add(BuildNativeFx(false, path, mappedStart, length,
                                    b.AnSocket.GetValue(an, null), b.AnLoc.GetValue(an, null), b.AnRot.GetValue(an, null), b.AnScale.GetValue(an, null),
                                    (bool)b.AnAttached.GetValue(an, null), (bool)b.AnLocOnly.GetValue(an, null), false, false));
                            continue;
                        }
                        if (fullNotifies && b.NotifyAudioType != null && b.AnAudioEvent != null && b.NotifyAudioType.IsInstanceOfType(an))
                        {
                            string ev = b.ExtractShortAudioEvent(b.AnAudioEvent.GetValue(an, null));
                            if (ev != null) audioCues.Add(new AudioCue { IsState = false, EventName = ev, StartTime = mappedStart, EndTime = length });
                            continue;
                        }
                        if (b.NotifyWeaponHideInstantType != null && b.WhiHide != null && b.NotifyWeaponHideInstantType.IsInstanceOfType(an))
                        {
                            if (!(bool)b.WhiHide.GetValue(an, null))
                            {
                                int wIdx = b.WhiIndex != null ? (int)b.WhiIndex.GetValue(an, null) : -1;
                                weaponCues.Add(new WeaponCue { StartTime = mappedStart, EndTime = length, WeaponIndex = wIdx });
                            }
                            continue;
                        }
                        if (fullNotifies) CrossFxBindings.RecordOtherNotify(an, otherNotifies);
                    }
                }
                if (!api.MontageType.IsInstanceOfType(anim)) return;
                object tracks = api.SlotTracks(anim);
                int trackCount = tracks == null ? 0 : api.TrackCount(tracks);
                for (int t = 0; t < trackCount; ++t)
                {
                    object track = api.TrackAt(tracks, t);
                    object data = track == null ? null : api.AnimTrack(track);
                    object segments = data == null ? null : api.Segments(data);
                    int segCount = segments == null ? 0 : api.SegmentCount(segments);
                    for (int s = 0; s < segCount; ++s)
                    {
                        object seg = api.SegmentAt(segments, s);
                        if (seg == null) continue;
                        object child = api.AnimReference(seg);
                        if (!ValidObject(child)) continue;
                        float sPos = b.SegStartPos != null ? (float)b.SegStartPos.GetValue(seg, null) : 0f;
                        float aStart = b.SegAnimStart != null ? (float)b.SegAnimStart.GetValue(seg, null) : 0f;
                        float aEnd = b.SegAnimEnd != null ? (float)b.SegAnimEnd.GetValue(seg, null) : api.SequenceLength(child);
                        float rate = b.SegPlayRate != null ? (float)b.SegPlayRate.GetValue(seg, null) : 1f;
                        if (aEnd <= aStart) aEnd = api.SequenceLength(child);
                        Collect(child, sPos, aStart, aEnd, rate);
                    }
                }
            }

            internal void Tick(float position, bool paused)
            {
                if (disposed || (fxCues.Count == 0 && audioCues.Count == 0 && weaponCues.Count == 0 && tagCues.Count == 0 && gcCues.Count == 0)) return;
                if (!ValidObject(worldContext)) return;
                bool looped = prevPos >= 0f && position + 0.08f < prevPos;
                if (looped)
                {
                    StopAllFx();
                    for (int i = 0; i < fxCues.Count; ++i) { fxCues[i].Fired = false; fxCues[i].AttachedDone = false; fxCues[i].SeekDone = false; fxCues[i].SpawnFailed = false; }
                    StopAllAudio();
                    for (int i = 0; i < audioCues.Count; ++i) { audioCues[i].Handle = 0; audioCues[i].Fired = false; }
                    b.ClearGameplayCues(target, gcCues, activeGcHandles);
                    ClearTags();
                    ReleaseWeapons();
                    for (int i = 0; i < weaponCues.Count; ++i) weaponCues[i].Active = false;
                }
                TickNativeFx(position, paused);
                b.TickGameplayCues(target, gcCues, activeGcHandles, position, paused);
                TickAudio(position, paused);
                TickTags(position);
                TickWeapons(position);
                prevPos = position;
                lastFrozen = paused;
            }

            private void TickNativeFx(float position, bool frozen)
            {
                if (fxCues.Count == 0 || !ValidObject(target.MeshComponent)) return;
                object sys = null;
                try { sys = b.EffectSystemInstance.GetValue(null, null); } catch { return; }
                if (sys == null) return;
                long now=frozen?clockMs():0;
                object targetWorld = null;
                for (int i = 0; i < fxCues.Count; ++i)
                {
                    NativeFxCue c = fxCues[i];
                    if(frozen && c.IsState && c.Hold.Expired(b,sys,c.Handle,now)){
                        allFxHandles.Remove(c.Handle);
                        c.Handle=0;
                    }
                    if (c.IsState)
                    {
                        bool inWin = position >= c.StartTime - 0.01f && position <= c.EndTime + 0.02f;
                        if (inWin && c.Handle == 0 && !c.SpawnFailed)
                        {
                            if (targetWorld == null) targetWorld = b.CompToWorld.Invoke(target.MeshComponent, null);
                            c.Handle = SpawnNativeFx(sys, c, targetWorld);
                            if (c.Handle != 0) { c.AttachedDone = false; c.SeekDone = false; }
                            else c.SpawnFailed = true;
                        }
                        else if (!inWin && c.Handle != 0)
                        {
                            try { b.StopEffectById.Invoke(sys, new object[] { c.Handle, "WuWaLiveNativeFx:end", true, true }); } catch { }
                            c.Handle = 0;
                            c.AttachedDone = false;
                        }
                    }
                    else if (!c.Fired && !c.SpawnFailed && !frozen && position >= c.StartTime
                        && (prevPos < 0f ? (position - c.StartTime <= 0.85f) : (prevPos <= c.StartTime + 0.02f)))
                    {
                        c.Fired = true;
                        if (targetWorld == null) targetWorld = b.CompToWorld.Invoke(target.MeshComponent, null);
                        c.Handle = SpawnNativeFx(sys, c, targetWorld);
                        if (c.Handle != 0) { c.AttachedDone = false; c.SeekDone = false; }
                        else c.SpawnFailed = true;
                    }
                    if (c.Handle != 0)
                    {
                        bool sought=false;
                        if (c.SyncTime && !c.SeekDone && b.HandleSeekToTime != null)
                        {
                            try
                            {
                                object oneOf = b.GetEffectActor != null ? b.GetEffectActor.Invoke(sys, new object[] { c.Handle }) : null;
                                bool ready = (oneOf != null && b.ExtIsValid != null && (bool)b.ExtIsValid.Invoke(null, new[] { oneOf }))
                                    || ValidObject(b.GetSureEffectActor.Invoke(sys, new object[] { c.Handle }));
                                if (ready)
                                {
                                    sought=(bool)b.HandleSeekToTime.Invoke(sys, new object[] { c.Handle, Math.Max(0f, position - c.StartTime), c.AlwaysLoop, true });
                                    c.SeekDone=true;
                                }
                            }
                            catch { }
                        }
                        c.Hold.Apply(b,sys,c.Handle,frozen,now,sought);
                        if (c.Attached && !c.AttachedDone && b.GetEffectActor != null && b.ExtIsValid != null && b.ExtAttachToComponent != null && b.KeepRelativeRule != null)
                        {
                            try
                            {
                                object oneOf = b.GetEffectActor.Invoke(sys, new object[] { c.Handle });
                                if (oneOf != null && (bool)b.ExtIsValid.Invoke(null, new[] { oneOf }))
                                {
                                    b.ExtAttachToComponent.Invoke(null, new object[] { oneOf, target.MeshComponent, c.SocketNameObj, b.KeepRelativeRule, b.KeepRelativeRule, b.KeepRelativeRule, false });
                                    if (b.ExtSetActorRelativeTransform != null)
                                    {
                                        object fq = b.QuatCtor.Invoke(new object[] { c.Qx, c.Qy, c.Qz, c.Qw });
                                        object fv = b.VecDoubleCtor.Invoke(new object[] { (double)c.LocX, (double)c.LocY, (double)c.LocZ });
                                        object fs = b.VecFloatCtor.Invoke(new object[] { c.ScX, c.ScY, c.ScZ });
                                        object relTf = b.TransformDoubleCtor.Invoke(new[] { fq, fv, fs });
                                        b.ExtSetActorRelativeTransform.Invoke(null, new object[] { oneOf, relTf, false, hitResult, true });
                                    }
                                    c.AttachedDone = true;
                                }
                            }
                            catch { }
                        }
                    }
                }
            }

            private int SpawnNativeFx(object sys, NativeFxCue c, object targetWorld)
            {
                try
                {
                    object ctx = b.SkeletalContextCtor.Invoke(new object[] { null, worldContext, false });
                    b.SmCtxComp.SetValue(ctx, target.MeshComponent);
                    if (b.SmCtxSyncTime != null) b.SmCtxSyncTime.SetValue(ctx, c.SyncTime);
                    if (b.SmCtxSyncScale != null) b.SmCtxSyncScale.SetValue(ctx, true);
                    if (b.CtxSourceObject != null) b.CtxSourceObject.SetValue(ctx, worldContext, null);
                    if (b.CtxCreateFromType != null) b.CtxCreateFromType.SetValue(ctx, c.IsState ? b.CreateFromAns : b.CreateFromAn, null);
                    object[] args = { worldContext, targetWorld, c.Path, "[WuWaLiveNativeFx]", ctx, b.FightEffectType, null, null, null, false, false };
                    int handle = (int)b.SpawnEffect.Invoke(sys, args);
                    if (handle == 0) { args[5] = b.SceneEffectType; handle = (int)b.SpawnEffect.Invoke(sys, args); }
                    if (handle != 0) allFxHandles.Add(handle);
                    return handle;
                }
                catch { return 0; }
            }

            private void StopAllFx()
            {
                object sys = null;
                try { sys = b.EffectSystemInstance.GetValue(null, null); } catch { }
                var seen = new Dictionary<int, bool>();
                for (int i = 0; i < fxCues.Count; ++i)
                {
                    int h = fxCues[i].Handle; fxCues[i].Handle = 0;
                    if (h != 0 && sys != null && !seen.ContainsKey(h))
                    {
                        seen[h] = true;
                        try { b.StopEffectById.Invoke(sys, new object[] { h, "WuWaLiveNativeFx:stop", true, true }); } catch { }
                    }
                }
                for (int i = 0; i < allFxHandles.Count; ++i)
                {
                    int h = allFxHandles[i];
                    if (h != 0 && sys != null && !seen.ContainsKey(h))
                    {
                        seen[h] = true;
                        try { b.StopEffectById.Invoke(sys, new object[] { h, "WuWaLiveNativeFx:stop_all", true, true }); } catch { }
                    }
                }
                allFxHandles.Clear();
            }

            private void TickAudio(float position, bool frozen)
            {
                if (audioCues.Count == 0 || b.AudioSystemInstance == null || b.AudioPostEvent == null) return;
                object sys = null;
                try { sys = b.AudioSystemInstance.GetValue(null, null); } catch { return; }
                if (sys == null) return;
                bool freezeChanged = frozen != lastFrozen;
                for (int i = 0; i < audioCues.Count; ++i)
                {
                    AudioCue c = audioCues[i];
                    if (c.IsState)
                    {
                        bool inWin = position >= c.StartTime - 0.01f && position <= c.EndTime + 0.02f;
                        if (inWin && c.Handle == 0 && !frozen)
                        {
                            try
                            {
                                c.Handle = (int)b.AudioPostEvent.Invoke(sys, new object[] { c.EventName, worldContext, null });
                                if (c.Handle != 0) audioHandles.Add(c.Handle);
                            }
                            catch { c.Handle = -1; }
                        }
                        else if (!inWin && c.Handle > 0)
                        {
                            StopAudioHandle(sys, c.Handle);
                            c.Handle = 0;
                        }
                    }
                    else if (!c.Fired && !frozen && position >= c.StartTime
                        && (prevPos < 0f ? (position - c.StartTime <= 0.50f) : (prevPos <= c.StartTime + 0.02f)))
                    {
                        c.Fired = true;
                        try
                        {
                            int h = (int)b.AudioPostEvent.Invoke(sys, new object[] { c.EventName, worldContext, null });
                            if (h != 0) { c.Handle = h; audioHandles.Add(h); }
                        }
                        catch { }
                    }
                    if (freezeChanged && c.Handle > 0 && b.AudioExecuteAction != null)
                    {
                        try { b.AudioExecuteAction.Invoke(sys, new object[] { c.Handle, frozen ? b.AudioPauseAction : b.AudioResumeAction, null }); }
                        catch { }
                    }
                }
            }

            private void TickTags(float position)
            {
                if (animationTags == null) return;
                foreach (TagCue cue in tagCues)
                {
                    bool active = cue.Contains(position);
                    if (cue.Active == active) continue;
                    b.UpdateAnimationTag(animationTags, cue.Id, active ? 1 : -1);
                    cue.Active = active;
                }
            }

            private void ClearTags()
            {
                foreach (TagCue cue in tagCues)
                {
                    if (!cue.Active) continue;
                    b.UpdateAnimationTag(animationTags, cue.Id, -1);
                    cue.Active = false;
                }
            }

            private void ReleaseWeapons()
            {
                if (keepWeaponDrawnTag != 0)
                {
                    b.UpdateAnimationTag(animationTags, keepWeaponDrawnTag, -1);
                    keepWeaponDrawnTag = 0;
                }
                b.ReleaseWeapons(target, ref weaponDrawn, shownWeapons);
            }

            private void TickWeapons(float position)
            {
                if (weaponCues.Count == 0) return;
                for (int i = 0; i < weaponCues.Count; ++i)
                {
                    WeaponCue c = weaponCues[i];
                    bool inWin = position >= c.StartTime - 0.02f && position <= c.EndTime + 0.02f;
                    if (inWin && !c.Active)
                    {
                        c.Active = true;
                        if (animationTags != null && keepWeaponDrawnTag == 0)
                        {
                            int id = b.GetWeaponOutTagId();
                            if (id != 0)
                            {
                                b.UpdateAnimationTag(animationTags, id, 1);
                                keepWeaponDrawnTag = id;
                            }
                        }
                        b.DrawWeapon(target, c, ref weaponDrawn, shownWeapons);
                    }
                    else if (!inWin && c.Active)
                    {
                        c.Active = false;
                        bool anyActive = false, stillSame = false;
                        for (int j = 0; j < weaponCues.Count; ++j)
                        {
                            if (!weaponCues[j].Active) continue;
                            anyActive = true;
                            if (weaponCues[j].WeaponIndex == c.WeaponIndex) stillSame = true;
                        }
                        if (!anyActive) ReleaseWeapons();
                        else if (!stillSame) b.HideSingleWeapon(target, c.WeaponIndex);
                    }
                }
            }

            private void StopAudioHandle(object sys, int handle)
            {
                if (handle <= 0 || sys == null || b.AudioExecuteAction == null) return;
                try { b.AudioExecuteAction.Invoke(sys, new object[] { handle, b.AudioStopAction, null }); }
                catch { }
            }

            private void StopAllAudio()
            {
                if (audioHandles.Count == 0 || b.AudioSystemInstance == null || b.AudioExecuteAction == null) { audioHandles.Clear(); return; }
                object sys = null;
                try { sys = b.AudioSystemInstance.GetValue(null, null); } catch { }
                for (int i = 0; i < audioHandles.Count; ++i) StopAudioHandle(sys, audioHandles[i]);
                audioHandles.Clear();
            }

            internal void Dispose()
            {
                if (disposed) return;
                disposed = true;
                StopAllFx();
                StopAllAudio();
                b.ClearGameplayCues(target, gcCues, activeGcHandles);
                try { ClearTags(); }
                finally { ReleaseWeapons(); }
            }
        }

        private sealed partial class CrossFxState
        {
            private sealed class IndependentPropRule
            {
                internal readonly string EffectPrefix, Socket, Mesh;

                internal IndependentPropRule(string effectPrefix, string socket, string mesh)
                {
                    EffectPrefix = effectPrefix;
                    Socket = socket;
                    Mesh = mesh;
                }

                internal bool Matches(FxCue cue)
                {
                    return cue.IsState && string.Equals(cue.SocketNameStr, Socket, StringComparison.OrdinalIgnoreCase)
                        && cue.Path.StartsWith(EffectPrefix, StringComparison.OrdinalIgnoreCase);
                }
            }

            // These notifies play liquid or spray particles. The rigid mesh is supplied separately
            // by the source role, which the bare cross-animation proxy never instantiates.
            private const string JugMesh = "/Game/Aki/Character/Weapon/Prop/Role/QiuyuanProp/EQiuyuanJiuhuMd10011/Model/EQiuyuanJiuhuMd10011.EQiuyuanJiuhuMd10011";
            private const string SprayMesh = "/Game/Aki/Character/Weapon/Prop/Role/LinNaiProp/ELinnaeaSprayMd10011/Model/ELinnaeaSprayMd10011.ELinnaeaSprayMd10011";
            private const string SprayEffect = "/Game/Aki/Effect/EffectGroup/R2T1LinnaiMd10011/DA_Fx_Group_Linnai_penwu.";
            private static readonly IndependentPropRule[] IndependentProps =
            {
                new IndependentPropRule("/Game/Aki/Effect/EffectGroup/R2T1QiuyuanMd10011/DA_Fx_Group_R1s_Stand1_Action02_Jiushui_", "WeaponProp01", JugMesh),
                new IndependentPropRule(SprayEffect, "WeaponProp01", SprayMesh),
                new IndependentPropRule(SprayEffect, "WeaponProp02", SprayMesh)
            };

            private sealed class MeshProp
            {
                internal int WeaponIndex;
                internal FxCue Placement;
                internal readonly List<FxCue> EffectWindows = new List<FxCue>();
                internal Dictionary<WeaponCue, FxCue> CustomPlacements;
                internal CrossLoad Load;
                internal object Actor, Component, NormalSocket;
                internal int[] Shows, Hides;
                internal bool NormallyHidden, Visible, Failed;
            }

            private sealed class FxCue
            {
                internal bool IsState, Attached, AttachLocationOnly, SyncTime, AlwaysLoop, NativeAttachEligible, IsRootAttached;
                internal bool FixedSet;
                internal string Path, SocketNameStr;
                internal object SocketNameObj;
                internal float StartTime, EndTime;
                internal float LocX, LocY, LocZ, Qx, Qy, Qz, Qw, ScX, ScY, ScZ;
                internal int Handle;
                internal readonly EffectHold Hold=new EffectHold();
                internal bool Fired, PlacedOnce, NativeAttached, SeekDone, SpawnFailed, TransformErrorLogged;
                internal object PropSkelMesh;
                internal List<object> PropBoneNames;
                internal int AdaptProbeTries;
                internal bool AdaptInit, AdaptLogged, WasHandheld;
                internal double SmShiftX, SmShiftY, SmShiftZ;
                internal float SmScale;
                internal PropGrip Grip;
                internal InstrumentHold Instrument;

                internal void ResetAdapt()
                {
                    PropSkelMesh = null;
                    PropBoneNames = null;
                    AdaptProbeTries = 0;
                    AdaptInit = false;
                    AdaptLogged = false;
                    WasHandheld = false;
                    SmShiftX = SmShiftY = SmShiftZ = 0.0;
                    SmScale = 1f;
                    Grip = null;
                    Instrument = null;
                }
            }

            private struct BodyLandmarks
            {
                internal bool Valid;
                internal bool HasR, HasL, HasH, HasS, HasP;
                internal double DRx, DRy, DRz, TRx, TRy, TRz;
                internal double DLx, DLy, DLz, TLx, TLy, TLz;
                internal double DHx, DHy, DHz, THx, THy, THz;
                internal double DSx, DSy, DSz, TSx, TSy, TSz;
                internal double DPx, DPy, DPz, TPx, TPy, TPz;
                internal float HeightRatio, UpperRatio;
            }

            private readonly CrossFxBindings b;
            private readonly CrossPlayback playback;
            private readonly Player target;
            private readonly object worldContext;
            private readonly object hitResult;
            private readonly List<FxCue> cues = new List<FxCue>();
            private readonly List<AudioCue> audioCues = new List<AudioCue>();
            private readonly List<WeaponCue> weaponCues = new List<WeaponCue>();
            private readonly List<TagCue> tagCues = new List<TagCue>();
            private readonly List<MeshProp> meshProps = new List<MeshProp>();
            private readonly List<GameplayCueItem> gcCues = new List<GameplayCueItem>();
            private readonly List<int> allSpawnedHandles = new List<int>();
            private readonly List<int> audioHandles = new List<int>();
            private readonly List<int> activeGcHandles = new List<int>();
            private readonly List<string> otherNotifies = new List<string>();
            private readonly Dictionary<IntPtr, bool> visited = new Dictionary<IntPtr, bool>();
            private float prevPos = -1f;
            private float lastRate = 1f;
            private bool lastFrozen;
            private bool disposed;
            private int weaponOutTag;

            internal bool RequiresOriginalSide {
                get {return cues.Count!=0||meshProps.Count!=0||weaponCues.Count!=0||gcCues.Count!=0||collectFailed;}
            }
            private bool collectFailed;
            private bool OwnStudioIdle {
                get {return playback.StudioOwner!=null && playback.Role==target.Role &&
                    playback.Path.IndexOf("/Stand1_Action",StringComparison.OrdinalIgnoreCase)>=0;}
            }

            internal CrossFxState(CrossFxBindings binding, CrossPlayback playback, Player target, object worldContext)
            {
                this.b = binding;
                this.playback = playback;
                this.target = target;
                this.worldContext = worldContext;
                this.hitResult = Activator.CreateInstance(binding.HitResultType);
                try
                {
                    CollectAnimation(playback.Asset, 0f, 0f, playback.Length, 1f);
                    CollectSeatedGuqin(playback.Path, playback.Length, b.RootNameObj, cues);
                    CollectIndependentProps();
                    if (weaponCues.Count > 0 || tagCues.Count > 0)
                    {
                        weaponOutTag = b.GetWeaponOutTagId();
                        if (b.WeaponModels != null) b.WeaponModels.Collect(playback.Role, this);
                    }
                    if (playback.StudioOwner != null || cues.Count > 0 || audioCues.Count > 0 || weaponCues.Count > 0 || gcCues.Count > 0 || otherNotifies.Count > 0)
                    {
                        string extra = otherNotifies.Count > 0 ? (" other=[" + string.Join(",", otherNotifies.ToArray()) + "]") : "";
                        Trace((playback.StudioOwner == null ? "CROSS_FX_READY" : "STUDIO_FX_READY") + " role=" + playback.Role + " target=" + target.Role
                            + " cues=" + cues.Count + " audio=" + audioCues.Count
                            + " wep=" + weaponCues.Count + " gc=" + gcCues.Count
                            + " tags=" + tagCues.Count + " srcProps=" + meshProps.Count + extra);
                    }
                }
                catch (Exception error)
                {
                    collectFailed=true;
                    Trace(Describe("CROSS_FX_COLLECT_FAILED", error));
                }
            }

            private static void CollectSeatedGuqin(string path, float length, object root, List<FxCue> effects)
            {
                // The catalog loop contains finger waves only. Its sibling Sit_PlayGuqin_seq
                // supplies the three authored Root notifies, including the chair's 0.95 scale.
                if (root == null || !string.Equals(path,
                    "/Game/Aki/Character/NPC/RoleNPC/FemaleXL/Qingxiao/CommonAnim/Sit_PlayGuqin_Loop.Sit_PlayGuqin_Loop",
                    StringComparison.OrdinalIgnoreCase)) return;
                AddGuqinPart(effects, root, length, "Guqin", -5, 34, 76, 1f);
                AddGuqinPart(effects, root, length, "Qintai", 8, 43, 0, 1f);
                AddGuqinPart(effects, root, length, "GuqinYizi", 0, -6, 0, 0.95f);
            }

            private static void AddGuqinPart(List<FxCue> effects, object root, float length, string part,
                float x, float y, float z, float scale)
            {
                string name = "DA_Fx_Group_Npc_Qingxiao_" + part;
                string path = "/Game/Aki/Effect/EffectGroup/Weapon/Npc/" + name + "." + name;
                foreach (var existing in effects)
                    if (string.Equals(existing.Path, path, StringComparison.OrdinalIgnoreCase)) return;
                effects.Add(new FxCue {
                    Path = path, SocketNameObj = root, SocketNameStr = "Root", EndTime = length,
                    IsState = true, Attached = true, NativeAttachEligible = true, IsRootAttached = true,
                    FixedSet = true, AlwaysLoop = true, LocX = x, LocY = y, LocZ = z, Qw = 1f,
                    ScX = scale, ScY = scale, ScZ = scale
                });
            }

            private void CollectAnimation(object anim, float segStartPos, float segAnimStart, float segAnimEnd, float segRate)
            {
                if (!ValidObject(anim)) return;
                IntPtr ptr = api.NativePointer(anim);
                if (visited.ContainsKey(ptr)) return;
                visited.Add(ptr, true);
                if (segRate <= 0.001f) segRate = 1f;

                object notifies = b.SeqNotifies.GetValue(anim, null);
                int count = notifies == null ? 0 : (int)b.NotifyCount.GetValue(notifies, null);
                for (int i = 0; i < count; ++i)
                {
                    object entry = b.NotifyAt.Invoke(notifies, new object[] { i });
                    if (entry == null) continue;
                    if (b.NotifyEnabled != null && !(bool)b.NotifyEnabled.GetValue(entry, null)) continue;

                    float rawStart = (float)b.NotifyLinkValue.GetValue(entry, null);
                    if (rawStart < segAnimStart - 0.02f || rawStart > segAnimEnd + 0.02f) continue;
                    float mappedStart = Math.Max(0f, segStartPos + (rawStart - segAnimStart) / segRate);

                    object ans = b.NotifyState.GetValue(entry, null);
                    if (ans != null && ValidObject(ans))
                    {
                        float dur = (float)b.NotifyDuration.GetValue(entry, null);
                        float mappedEnd = dur > 0.001f ? Math.Min(playback.Length, mappedStart + dur / segRate) : playback.Length;
                        if (mappedEnd <= mappedStart + 0.005f) mappedEnd = playback.Length;
                        if (b.NotifyStateEffectType.IsInstanceOfType(ans))
                        {
                            string path = ExtractPath(b.AnsRef.GetValue(ans, null));
                            if (!UsableAssetPath(path)) continue;
                            cues.Add(BuildCue(true, path, mappedStart, mappedEnd,
                                b.AnsSocket.GetValue(ans, null),
                                b.AnsLoc.GetValue(ans, null), b.AnsRot.GetValue(ans, null), b.AnsScale.GetValue(ans, null),
                                (bool)b.AnsAttached.GetValue(ans, null), (bool)b.AnsLocOnly.GetValue(ans, null),
                                (bool)b.AnsSyncTime.GetValue(ans, null), (bool)b.AnsAlwaysLoop.GetValue(ans, null)));
                            continue;
                        }
                        if (b.NotifyStateAudioType != null && b.AnsAudioEvent != null && b.NotifyStateAudioType.IsInstanceOfType(ans))
                        {
                            string ev = b.ExtractShortAudioEvent(b.AnsAudioEvent.GetValue(ans, null),OwnStudioIdle);
                            if (ev != null) audioCues.Add(new AudioCue { IsState = true, EventName = ev, StartTime = mappedStart, EndTime = mappedEnd });
                            continue;
                        }
                        if (b.NotifyAddGameplayCueType != null && b.NotifyAddGameplayCueType.IsInstanceOfType(ans))
                        {
                            b.CollectGameplayCueIds(ans, mappedStart, mappedEnd, gcCues);
                            continue;
                        }
                        if (b.NotifyWeaponHideStateType != null && b.WhsHide != null && b.NotifyWeaponHideStateType.IsInstanceOfType(ans))
                        {
                            int wIdx = b.WhsIndex != null ? (int)b.WhsIndex.GetValue(ans, null) : -1;
                            weaponCues.Add(new WeaponCue { StartTime = mappedStart, EndTime = mappedEnd,
                                WeaponIndex = wIdx, Hide = (bool)b.WhsHide.GetValue(ans, null) });
                            continue;
                        }
                        if (b.NotifyShowUiWeaponType != null && b.NotifyShowUiWeaponType.IsInstanceOfType(ans))
                        {
                            int wIdx = b.SuwIndex != null ? (int)b.SuwIndex.GetValue(ans, null) : -1;
                            weaponCues.Add(new WeaponCue { StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = wIdx });
                            continue;
                        }
                        if (b.NotifyWeaponHangType != null && b.NotifyWeaponHangType.IsInstanceOfType(ans))
                        {
                            weaponCues.Add(new WeaponCue
                            {
                                StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = -1,
                                HangId = b.WhangId != null ? (int)b.WhangId.GetValue(ans, null) : 1,
                                HangSockets = b.WhangSockets != null ? b.WhangSockets.GetValue(ans, null) : null,
                                HangTransforms = b.WhangTransforms != null ? b.WhangTransforms.GetValue(ans, null) : null
                            });
                            continue;
                        }
                        if (b.NotifyWeaponHangWithTagType != null && b.NotifyWeaponHangWithTagType.IsInstanceOfType(ans))
                        {
                            weaponCues.Add(new WeaponCue
                            {
                                StartTime = mappedStart, EndTime = mappedEnd, WeaponIndex = -1,
                                HangId = b.WhtId != null ? (int)b.WhtId.GetValue(ans, null) : 1,
                                HangSockets = b.WhtSockets != null ? b.WhtSockets.GetValue(ans, null) : null,
                                HangTransforms = b.WhtTransforms != null ? b.WhtTransforms.GetValue(ans, null) : null
                            });
                            continue;
                        }
                        if (b.NotifyAddTagType != null && b.NotifyAddTagType.IsInstanceOfType(ans))
                        {
                            b.CollectTag(ans, mappedStart, mappedEnd, tagCues);
                            continue;
                        }
                        CrossFxBindings.RecordOtherNotify(ans, otherNotifies);
                    }

                    object an = b.NotifyInstant.GetValue(entry, null);
                    if (an != null && ValidObject(an))
                    {
                        if (b.NotifyEffectType.IsInstanceOfType(an))
                        {
                            string path = ExtractPath(b.AnRef.GetValue(an, null));
                            if (!UsableAssetPath(path)) continue;
                            cues.Add(BuildCue(false, path, mappedStart, playback.Length,
                                b.AnSocket.GetValue(an, null),
                                b.AnLoc.GetValue(an, null), b.AnRot.GetValue(an, null), b.AnScale.GetValue(an, null),
                                (bool)b.AnAttached.GetValue(an, null), (bool)b.AnLocOnly.GetValue(an, null),
                                false, false));
                            continue;
                        }
                        if (b.NotifyAudioType != null && b.AnAudioEvent != null && b.NotifyAudioType.IsInstanceOfType(an))
                        {
                            string ev = b.ExtractShortAudioEvent(b.AnAudioEvent.GetValue(an, null),OwnStudioIdle);
                            if (ev != null) audioCues.Add(new AudioCue { IsState = false, EventName = ev, StartTime = mappedStart, EndTime = playback.Length });
                            continue;
                        }
                        if (b.NotifyWeaponHideInstantType != null && b.WhiHide != null && b.NotifyWeaponHideInstantType.IsInstanceOfType(an))
                        {
                            int wIdx = b.WhiIndex != null ? (int)b.WhiIndex.GetValue(an, null) : -1;
                            weaponCues.Add(new WeaponCue { StartTime = mappedStart, EndTime = playback.Length,
                                WeaponIndex = wIdx, Hide = (bool)b.WhiHide.GetValue(an, null), Instant = true });
                            continue;
                        }
                        CrossFxBindings.RecordOtherNotify(an, otherNotifies);
                    }
                }

                if (!api.MontageType.IsInstanceOfType(anim)) return;
                object tracks = api.SlotTracks(anim);
                int trackCount = tracks == null ? 0 : api.TrackCount(tracks);
                for (int t = 0; t < trackCount; ++t)
                {
                    object track = api.TrackAt(tracks, t);
                    object data = track == null ? null : api.AnimTrack(track);
                    object segments = data == null ? null : api.Segments(data);
                    int segCount = segments == null ? 0 : api.SegmentCount(segments);
                    for (int s = 0; s < segCount; ++s)
                    {
                        object seg = api.SegmentAt(segments, s);
                        if (seg == null) continue;
                        object child = api.AnimReference(seg);
                        if (!ValidObject(child)) continue;
                        float sPos = b.SegStartPos != null ? (float)b.SegStartPos.GetValue(seg, null) : 0f;
                        float aStart = b.SegAnimStart != null ? (float)b.SegAnimStart.GetValue(seg, null) : 0f;
                        float aEnd = b.SegAnimEnd != null ? (float)b.SegAnimEnd.GetValue(seg, null) : api.SequenceLength(child);
                        float rate = b.SegPlayRate != null ? (float)b.SegPlayRate.GetValue(seg, null) : 1f;
                        if (aEnd <= aStart) aEnd = api.SequenceLength(child);
                        CollectAnimation(child, sPos, aStart, aEnd, rate);
                    }
                }
            }

            private string ExtractPath(object softPtr)
            {
                if (softPtr == null) return null;
                string raw = (string)b.SoftToPath.Invoke(softPtr, null);
                if (string.IsNullOrEmpty(raw)) return null;
                return raw.Trim();
            }

            private FxCue BuildCue(bool isState, string path, float start, float end,
                object socketObj, object locObj, object rotObj, object scaleObj,
                bool attached, bool locOnly, bool syncTime, bool alwaysLoop)
            {
                object quatObj = b.QuatFromRotCtor.Invoke(new[] { rotObj });
                float sx = (float)b.VfX.GetValue(scaleObj);
                float sy = (float)b.VfY.GetValue(scaleObj);
                float sz = (float)b.VfZ.GetValue(scaleObj);
                if (Math.Abs(sx) < 0.0001f && Math.Abs(sy) < 0.0001f && Math.Abs(sz) < 0.0001f)
                    sx = sy = sz = 1f;
                string sockStr = socketObj == null ? "" : socketObj.ToString();
                bool isRoot = string.IsNullOrEmpty(sockStr)
                    || string.Equals(sockStr, "None", StringComparison.OrdinalIgnoreCase)
                    || string.Equals(sockStr, "Root", StringComparison.OrdinalIgnoreCase);
                bool nativeEligible = attached && (isRoot ||
                    (sockStr.StartsWith("Bip001", StringComparison.OrdinalIgnoreCase) && TargetHasSocket(socketObj)));
                return new FxCue
                {
                    IsState = isState,
                    Path = path,
                    StartTime = start,
                    EndTime = end,
                    SocketNameObj = isRoot ? b.RootNameObj : socketObj,
                    SocketNameStr = isRoot ? "Root" : sockStr,
                    NativeAttachEligible = nativeEligible,
                    IsRootAttached = isRoot,
                    LocX = (float)b.VfX.GetValue(locObj),
                    LocY = (float)b.VfY.GetValue(locObj),
                    LocZ = (float)b.VfZ.GetValue(locObj),
                    Qx = (float)b.QuatX.GetValue(quatObj),
                    Qy = (float)b.QuatY.GetValue(quatObj),
                    Qz = (float)b.QuatZ.GetValue(quatObj),
                    Qw = (float)b.QuatW.GetValue(quatObj),
                    ScX = sx, ScY = sy, ScZ = sz,
                    Attached = attached,
                    AttachLocationOnly = locOnly,
                    SyncTime = syncTime,
                    AlwaysLoop = alwaysLoop
                };
            }

            private bool TargetHasSocket(object socketNameObj)
            {
                if (socketNameObj == null || b.DoesSocketExist == null || !ValidObject(target.MeshComponent)) return false;
                try { return (bool)b.DoesSocketExist.Invoke(target.MeshComponent, new[] { socketNameObj }); }
                catch { return false; }
            }

            internal void SeekStudio(float position)
            {
                // One-shot audio must never fire for every point traversed by the scrubber.
                StopAllCrossAudio();
                foreach (AudioCue sound in audioCues) {
                    sound.Handle = 0;
                    sound.Fired = !sound.IsState && position > sound.StartTime+.05f;
                }
                foreach(FxCue cue in cues){
                    cue.SeekDone=false;
                    if(!cue.IsState)cue.Fired=position>cue.StartTime+.05f;
                }
                prevPos = -1f;
            }

            internal void Tick(float position, float length, bool paused, bool heldEnd, float rate)
            {
                if (disposed || (cues.Count == 0 && audioCues.Count == 0 && meshProps.Count == 0 && gcCues.Count == 0)) return;
                if (!ValidObject(playback.Proxy) || !ValidObject(target.MeshComponent) || !ValidObject(worldContext)) return;

                BeginGripGoals();
                bool looped = prevPos >= 0f && position + 0.08f < prevPos;
                bool frozen = paused || heldEnd;
                bool freezeChanged = frozen != lastFrozen;
                bool rateChanged = Math.Abs(rate - lastRate) > 0.001f;

                if (looped)
                {
                    StopAllCrossAudio();
                    for (int i = 0; i < audioCues.Count; ++i) { audioCues[i].Handle = 0; audioCues[i].Fired = false; }
                    b.ClearGameplayCues(target, gcCues, activeGcHandles);
                }
                b.TickGameplayCues(target, gcCues, activeGcHandles, position, frozen);
                TickCrossAudio(position, frozen, freezeChanged);
                TickMeshProps(position);

                object sys = cues.Count > 0 ? b.EffectSystemInstance.GetValue(null, null) : null;
                if (sys == null) { prevPos = position; lastFrozen = frozen; lastRate = rate; return; }

                if (looped)
                {
                    for (int i = 0; i < cues.Count; ++i)
                    {
                        FxCue c = cues[i];
                        bool keepContinuous = c.IsState && c.AlwaysLoop && c.StartTime <= 0.05f && c.EndTime >= length - 0.05f;
                        if (!keepContinuous && c.Handle != 0)
                        {
                            StopHandle(sys, c.Handle, "WuWaLiveCrossFx:loop");
                            c.Handle = 0;
                            c.ResetAdapt();
                        }
                        else { c.Grip = null; c.Instrument = null; }
                        c.Fired = false;
                        c.PlacedOnce = false;
                        if (!keepContinuous) c.NativeAttached = false;
                        c.SeekDone = false;
                        c.SpawnFailed = false;
                    }
                }

                object targetWorld = b.CompToWorld.Invoke(target.MeshComponent, null);
                double pelOffX = 0, pelOffY = 0;
                ComputePelvisHorizontalDelta(out pelOffX, out pelOffY);
                BodyLandmarks landmarks = default(BodyLandmarks);
                bool landmarksSampled = false;
                long now=frozen?clockMs():0;

                for (int i = 0; i < cues.Count; ++i)
                {
                    FxCue c = cues[i];
                    if(frozen && c.IsState && c.Hold.Expired(b,sys,c.Handle,now)){
                        allSpawnedHandles.Remove(c.Handle);
                        c.Handle=0;
                    }
                    if (c.IsState)
                    {
                        bool inWindow = position >= c.StartTime - 0.01f && position <= c.EndTime + 0.02f;
                        if (inWindow && c.Handle == 0 && !c.SpawnFailed)
                        {
                            object xform = ComputeWorldTransform(c, targetWorld, pelOffX, pelOffY);
                            c.Handle = SpawnHandle(sys, c, xform);
                            if (c.Handle != 0)
                            {
                                c.PlacedOnce = false;
                                c.NativeAttached = false;
                                c.SeekDone = false;
                                c.ResetAdapt();
                                if (Math.Abs(rate - 1f) > 0.001f) TrySetRate(sys, c.Handle, rate);
                            }
                            else c.SpawnFailed = true;
                        }
                        else if (!inWindow && c.Handle != 0 && !heldEnd)
                        {
                            StopHandle(sys, c.Handle, "WuWaLiveCrossFx:end");
                            c.Handle = 0;
                            c.NativeAttached = false;
                            c.ResetAdapt();
                        }
                    }
                    else
                    {
                        if (!c.Fired && !c.SpawnFailed && !frozen && position >= c.StartTime
                            && (prevPos < 0f ? (position - c.StartTime <= 0.85f) : (prevPos <= c.StartTime + 0.02f)))
                        {
                            c.Fired = true;
                            object xform = ComputeWorldTransform(c, targetWorld, pelOffX, pelOffY);
                            c.Handle = SpawnHandle(sys, c, xform);
                            if (c.Handle != 0)
                            {
                                c.PlacedOnce = false;
                                c.NativeAttached = false;
                                c.ResetAdapt();
                                if (Math.Abs(rate - 1f) > 0.001f) TrySetRate(sys, c.Handle, rate);
                            }
                            else c.SpawnFailed = true;
                        }
                    }

                    if (c.Handle != 0)
                    {
                        bool sought=false;
                        if (rateChanged) TrySetRate(sys, c.Handle, rate);
                        if (c.SyncTime && !c.SeekDone && b.HandleSeekToTime != null)
                        {
                            if (IsEffectActorReady(sys, c.Handle))
                            {
                                float localT = Math.Max(0f, position - c.StartTime);
                                try { sought=(bool)b.HandleSeekToTime.Invoke(sys, new object[] { c.Handle, localT, c.AlwaysLoop, true });c.SeekDone=true; }
                                catch(TargetInvocationException error){Trace(Describe("FX_SEEK_FAILED",error));c.SeekDone=true;}
                            }
                        }
                        c.Hold.Apply(b,sys,c.Handle,frozen,now,sought);
                        if (c.NativeAttachEligible)
                        {
                            if (!c.NativeAttached && TryAttachToTarget(sys, c))
                            {
                                c.NativeAttached = true;
                                c.PlacedOnce = true;
                            }
                            if (c.NativeAttached && c.IsRootAttached && !c.FixedSet && !ReferenceEquals(target.MeshComponent,playback.Proxy))
                            {
                                if (!landmarksSampled)
                                {
                                    ReadNeutralGrip();
                                    landmarks = SampleBodyLandmarks();
                                    landmarksSampled = true;
                                }
                                if (landmarks.Valid) UpdateRootAttachedProp(sys, c, ref landmarks, position, frozen);
                            }
                        }
                        else if (c.Attached || !c.PlacedOnce)
                        {
                            object xform = ComputeWorldTransform(c, targetWorld, pelOffX, pelOffY);
                            if (TrySetEffectTransform(sys, c, xform)) c.PlacedOnce = true;
                        }
                    }
                }

                PublishGripGoals();
                prevPos = position;
                lastFrozen = frozen;
                lastRate = rate;
            }

            private void ComputePelvisHorizontalDelta(out double dx, out double dy)
            {
                dx = 0; dy = 0;
                if (b.PelvisNameObj == null || ReferenceEquals(playback.Proxy,target.MeshComponent)) return;
                try
                {
                    float ratio = playback.Ratio;
                    if (!(ratio > 0.2f && ratio < 3f)) ratio = 1f;
                    float posScale = Math.Max(0.55f, Math.Min(1.6f, ratio));
                    object srcPel = b.GetSocketTransform.Invoke(playback.Proxy, new[] { b.PelvisNameObj, b.ComponentSpace });
                    object tgtPel = b.GetSocketTransform.Invoke(target.MeshComponent, new[] { b.PelvisNameObj, b.ComponentSpace });
                    object st = b.TdTrans.GetValue(srcPel);
                    object tt = b.TdTrans.GetValue(tgtPel);
                    dx = (double)b.VdX.GetValue(tt) - (double)b.VdX.GetValue(st) * posScale;
                    dy = (double)b.VdY.GetValue(tt) - (double)b.VdY.GetValue(st) * posScale;
                }
                catch { dx = 0; dy = 0; }
            }

            private bool TryAttachToTarget(object sys, FxCue c)
            {
                if (b.GetEffectActor == null || b.ExtIsValid == null || b.ExtAttachToComponent == null || b.KeepRelativeRule == null)
                    return false;
                try
                {
                    object oneOf = b.GetEffectActor.Invoke(sys, new object[] { c.Handle });
                    if (oneOf == null || !(bool)b.ExtIsValid.Invoke(null, new[] { oneOf })) return false;
                    object[] attArgs = new object[]
                    {
                        oneOf, target.MeshComponent, c.SocketNameObj,
                        b.KeepRelativeRule, b.KeepRelativeRule, b.KeepRelativeRule, false
                    };
                    b.ExtAttachToComponent.Invoke(null, attArgs);
                    if (b.ExtSetActorRelativeTransform != null)
                    {
                        float ratio = playback.Ratio;
                        if (!(ratio > 0.2f && ratio < 3f)) ratio = 1f;
                        float posScale = Math.Max(0.55f, Math.Min(1.6f, ratio));
                        float propScale = Math.Max(0.75f, Math.Min(1.25f, ratio));
                        if (c.FixedSet) posScale = propScale;
                        object fq = b.QuatCtor.Invoke(new object[] { c.Qx, c.Qy, c.Qz, c.Qw });
                        object fv = b.VecDoubleCtor.Invoke(new object[] { c.LocX * posScale, c.LocY * posScale, c.LocZ * posScale });
                        object fs = b.VecFloatCtor.Invoke(new object[] { c.ScX * propScale, c.ScY * propScale, c.ScZ * propScale });
                        object relTf = b.TransformDoubleCtor.Invoke(new[] { fq, fv, fs });
                        b.ExtSetActorRelativeTransform.Invoke(null, new object[] { oneOf, relTf, false, hitResult, true });
                    }
                    return true;
                }
                catch (Exception error)
                {
                    if (!c.TransformErrorLogged)
                    {
                        c.TransformErrorLogged = true;
                        Trace(Describe("CROSS_FX_ATTACH_FAILED", error) + " sock=" + c.SocketNameStr);
                    }
                    return false;
                }
            }

            private bool IsEffectActorReady(object sys, int handle)
            {
                if (b.GetEffectActor != null && b.ExtIsValid != null)
                {
                    try
                    {
                        object oneOf = b.GetEffectActor.Invoke(sys, new object[] { handle });
                        if (oneOf != null && (bool)b.ExtIsValid.Invoke(null, new[] { oneOf })) return true;
                    }
                    catch { }
                }
                try
                {
                    object actorCheck = b.GetSureEffectActor.Invoke(sys, new object[] { handle });
                    return ValidObject(actorCheck);
                }
                catch { return false; }
            }

            private bool TrySetEffectTransform(object sys, FxCue c, object xform)
            {
                if (b.GetEffectActor != null && b.ExtIsValid != null && b.ExtSetActorTransform != null)
                {
                    try
                    {
                        object oneOf = b.GetEffectActor.Invoke(sys, new object[] { c.Handle });
                        if (oneOf != null && (bool)b.ExtIsValid.Invoke(null, new[] { oneOf }))
                        {
                            object[] setArgs = new object[] { oneOf, xform, false, hitResult, true };
                            b.ExtSetActorTransform.Invoke(null, setArgs);
                            return true;
                        }
                    }
                    catch (Exception error)
                    {
                        if (!c.TransformErrorLogged)
                        {
                            c.TransformErrorLogged = true;
                            Trace(Describe("CROSS_FX_XFORM_FAILED", error) + " sock=" + c.SocketNameStr);
                        }
                    }
                }
                try
                {
                    object fxActor = b.GetSureEffectActor.Invoke(sys, new object[] { c.Handle });
                    if (ValidObject(fxActor))
                    {
                        object[] setArgs = new object[] { xform, false, hitResult, true };
                        b.SetActorTransform.Invoke(fxActor, setArgs);
                        return true;
                    }
                }
                catch { }
                return false;
            }

            private int SpawnHandle(object sys, FxCue c, object transform)
            {
                try
                {
                    object ctx = b.SkeletalContextCtor.Invoke(new object[] { null, worldContext, false });
                    b.SmCtxComp.SetValue(ctx, target.MeshComponent);
                    if (b.SmCtxSyncTime != null) b.SmCtxSyncTime.SetValue(ctx, c.SyncTime);
                    if (b.SmCtxSyncScale != null) b.SmCtxSyncScale.SetValue(ctx, true);
                    if (b.CtxSourceObject != null) b.CtxSourceObject.SetValue(ctx, worldContext, null);
                    if (b.CtxCreateFromType != null)
                        b.CtxCreateFromType.SetValue(ctx, c.IsState ? b.CreateFromAns : b.CreateFromAn, null);
                    object[] args = new object[]
                    {
                        worldContext, transform, c.Path, "[WuWaLiveCrossFx]",
                        ctx, b.FightEffectType, null, null, null, false, false
                    };
                    int handle = (int)b.SpawnEffect.Invoke(sys, args);
                    if (handle == 0)
                    {
                        args[5] = b.SceneEffectType;
                        handle = (int)b.SpawnEffect.Invoke(sys, args);
                    }
                    if (handle == 0)
                    {
                        Trace("CROSS_FX_SPAWN_ZERO path=" + c.Path);
                    }
                    else
                    {
                        allSpawnedHandles.Add(handle);
                        Trace("CROSS_FX_SPAWN_OK handle=" + handle + " mode=" + (c.NativeAttachEligible ? "ATTACH" : "SYNC") + " sock=" + c.SocketNameStr + " path=" + c.Path);
                    }
                    return handle;
                }
                catch (Exception error)
                {
                    Trace(Describe("CROSS_FX_SPAWN_FAILED", error) + " path=" + c.Path);
                    return 0;
                }
            }

            private void StopHandle(object sys, int handle, string reason)
            {
                if (handle == 0) return;
                try { b.StopEffectById.Invoke(sys, new object[] { handle, reason, true, true }); }
                catch (Exception error) { Trace(Describe("CROSS_FX_STOP_FAILED", error) + " handle=" + handle); }
            }

            private void TrySetRate(object sys, int handle, float rate)
            {
                if (b.SetTimeScale == null || handle == 0) return;
                try { b.SetTimeScale.Invoke(sys, new object[] { handle, rate, false }); }
                catch { }
            }

            private object ComputeWorldTransform(FxCue c, object targetWorld, double pelOffX, double pelOffY)
            {
                float ratio = playback.Ratio;
                if (!(ratio > 0.2f && ratio < 3f)) ratio = 1f;
                float posScale = Math.Max(0.55f, Math.Min(1.6f, ratio));
                float propScale = Math.Max(0.75f, Math.Min(1.25f, ratio));
                if (c.FixedSet) posScale = propScale;

                // 1. Donor socket in Component Space (includes WeaponProp01..14 & animated bones).
                // For handheld/face props (within 38cm of hand or 24cm of head), re-anchor into the
                // target character's LIVE Bip001RHand/Bip001LHand/Bip001Head frame so props adapt to
                // target arm length, shoulder width & head height instead of drifting across the face.
                double psx = 0, psy = 0, psz = 0;
                float qsx = 0, qsy = 0, qsz = 0, qsw = 1;
                float ssx = 1, ssy = 1, ssz = 1;
                if (!string.IsNullOrEmpty(c.SocketNameStr)
                    && !string.Equals(c.SocketNameStr, "None", StringComparison.OrdinalIgnoreCase)
                    && !string.Equals(c.SocketNameStr, "Root", StringComparison.OrdinalIgnoreCase))
                {
                    object sockTf = b.GetSocketTransform.Invoke(playback.Proxy, new[] { c.SocketNameObj, b.ComponentSpace });
                    object st = b.TdTrans.GetValue(sockTf);
                    object sr = b.TdRot.GetValue(sockTf);
                    object ss = b.TdScale.GetValue(sockTf);
                    double rawX = (double)b.VdX.GetValue(st);
                    double rawY = (double)b.VdY.GetValue(st);
                    double rawZ = (double)b.VdZ.GetValue(st);
                    qsx = (float)b.QuatX.GetValue(sr); qsy = (float)b.QuatY.GetValue(sr);
                    qsz = (float)b.QuatZ.GetValue(sr); qsw = (float)b.QuatW.GetValue(sr);
                    ssx = (float)b.VfX.GetValue(ss); ssy = (float)b.VfY.GetValue(ss); ssz = (float)b.VfZ.GetValue(ss);

                    // The chair's authored socket moves during the sit animation, even when a hand passes the seat.
                    bool chair = c.Path.EndsWith("/R2T1KamolaMd10011/SkeletalMesh/DA_Fx_Group_Mesh_Stand1_A02_1.DA_Fx_Group_Mesh_Stand1_A02_1",
                        StringComparison.OrdinalIgnoreCase);
                    if (chair)
                    {
                        posScale = propScale;
                        psx = rawX * posScale;
                        psy = rawY * posScale;
                        psz = rawZ * posScale;
                    }
                    else if (!TryReanchorHandheldProp(rawX, rawY, rawZ, qsx, qsy, qsz, qsw, propScale,
                        out psx, out psy, out psz, out qsx, out qsy, out qsz, out qsw))
                    {
                        psx = rawX * posScale + pelOffX;
                        psy = rawY * posScale + pelOffY;
                        psz = rawZ * posScale;
                    }
                }

                // 2. Apply notify local offset inside Component Space
                double lx = c.LocX * posScale, ly = c.LocY * posScale, lz = c.LocZ * posScale;
                double pcsx, pcsy, pcsz;
                float qcsx, qcsy, qcsz, qcsw;
                if (c.AttachLocationOnly)
                {
                    pcsx = psx + lx; pcsy = psy + ly; pcsz = psz + lz;
                    qcsx = c.Qx; qcsy = c.Qy; qcsz = c.Qz; qcsw = c.Qw;
                }
                else
                {
                    double rx, ry, rz;
                    RotateVec(qsx, qsy, qsz, qsw, lx * ssx, ly * ssy, lz * ssz, out rx, out ry, out rz);
                    pcsx = psx + rx; pcsy = psy + ry; pcsz = psz + rz;
                    QuatMul(qsx, qsy, qsz, qsw, c.Qx, c.Qy, c.Qz, c.Qw, out qcsx, out qcsy, out qcsz, out qcsw);
                }
                float scsx = ssx * c.ScX * propScale;
                float scsy = ssy * c.ScY * propScale;
                float scsz = ssz * c.ScZ * propScale;

                // 3. Transform Component Space into Target Character World Space
                object wt = b.TdTrans.GetValue(targetWorld);
                object wr = b.TdRot.GetValue(targetWorld);
                object ws = b.TdScale.GetValue(targetWorld);
                double pwx = (double)b.VdX.GetValue(wt), pwy = (double)b.VdY.GetValue(wt), pwz = (double)b.VdZ.GetValue(wt);
                float qwx = (float)b.QuatX.GetValue(wr), qwy = (float)b.QuatY.GetValue(wr), qwz = (float)b.QuatZ.GetValue(wr), qww = (float)b.QuatW.GetValue(wr);
                float swx = (float)b.VfX.GetValue(ws), swy = (float)b.VfY.GetValue(ws), swz = (float)b.VfZ.GetValue(ws);

                double wx, wy, wz;
                RotateVec(qwx, qwy, qwz, qww, pcsx * swx, pcsy * swy, pcsz * swz, out wx, out wy, out wz);
                float qfx, qfy, qfz, qfw;
                QuatMul(qwx, qwy, qwz, qww, qcsx, qcsy, qcsz, qcsw, out qfx, out qfy, out qfz, out qfw);

                object fq = b.QuatCtor.Invoke(new object[] { qfx, qfy, qfz, qfw });
                object fv = b.VecDoubleCtor.Invoke(new object[] { pwx + wx, pwy + wy, pwz + wz });
                object fs = b.VecFloatCtor.Invoke(new object[] { swx * scsx, swy * scsy, swz * scsz });
                return b.TransformDoubleCtor.Invoke(new[] { fq, fv, fs });
            }

            private bool TryReanchorHandheldProp(double rawX, double rawY, double rawZ,
                float qpx, float qpy, float qpz, float qpw, float propScale,
                out double outX, out double outY, out double outZ,
                out float oqx, out float oqy, out float oqz, out float oqw)
            {
                outX = outY = outZ = 0; oqx = qpx; oqy = qpy; oqz = qpz; oqw = qpw;
                object[] anchors = { b.RHandNameObj, b.LHandNameObj, b.HeadNameObj };
                double[] maxDist = { 38.0, 38.0, 24.0 };
                object bestAnchor = null;
                double bestDist = double.MaxValue;
                double dAx = 0, dAy = 0, dAz = 0;
                float dAqx = 0, dAqy = 0, dAqz = 0, dAqw = 1;
                try
                {
                    for (int i = 0; i < anchors.Length; ++i)
                    {
                        if (anchors[i] == null || !TargetHasSocket(anchors[i])) continue;
                        object dTf = b.GetSocketTransform.Invoke(playback.Proxy, new[] { anchors[i], b.ComponentSpace });
                        object dt = b.TdTrans.GetValue(dTf);
                        double ax = (double)b.VdX.GetValue(dt), ay = (double)b.VdY.GetValue(dt), az = (double)b.VdZ.GetValue(dt);
                        double dx = rawX - ax, dy = rawY - ay, dz = rawZ - az;
                        double dist = Math.Sqrt(dx * dx + dy * dy + dz * dz);
                        // Prefer hand anchors over head when a handheld prop (drink/flute) is near both.
                        double score = i == 2 ? dist + 10.0 : dist;
                        if (dist <= maxDist[i] && score < bestDist)
                        {
                            bestDist = score;
                            bestAnchor = anchors[i];
                            dAx = ax; dAy = ay; dAz = az;
                            object dr = b.TdRot.GetValue(dTf);
                            dAqx = (float)b.QuatX.GetValue(dr); dAqy = (float)b.QuatY.GetValue(dr);
                            dAqz = (float)b.QuatZ.GetValue(dr); dAqw = (float)b.QuatW.GetValue(dr);
                        }
                    }
                    if (bestAnchor == null) return false;
                    object tTf = b.GetSocketTransform.Invoke(target.MeshComponent, new[] { bestAnchor, b.ComponentSpace });
                    object tt = b.TdTrans.GetValue(tTf);
                    object tr = b.TdRot.GetValue(tTf);
                    double tAx = (double)b.VdX.GetValue(tt), tAy = (double)b.VdY.GetValue(tt), tAz = (double)b.VdZ.GetValue(tt);
                    float tAqx = (float)b.QuatX.GetValue(tr), tAqy = (float)b.QuatY.GetValue(tr);
                    float tAqz = (float)b.QuatZ.GetValue(tr), tAqw = (float)b.QuatW.GetValue(tr);

                    // Transform donor prop offset into donor anchor local frame (using inverse unit quat).
                    double lx, ly, lz;
                    RotateVec(-dAqx, -dAqy, -dAqz, dAqw, rawX - dAx, rawY - dAy, rawZ - dAz, out lx, out ly, out lz);
                    double rx, ry, rz;
                    RotateVec(tAqx, tAqy, tAqz, tAqw, lx * propScale, ly * propScale, lz * propScale, out rx, out ry, out rz);
                    outX = tAx + rx; outY = tAy + ry; outZ = tAz + rz;

                    float lqx, lqy, lqz, lqw;
                    QuatMul(-dAqx, -dAqy, -dAqz, dAqw, qpx, qpy, qpz, qpw, out lqx, out lqy, out lqz, out lqw);
                    QuatMul(tAqx, tAqy, tAqz, tAqw, lqx, lqy, lqz, lqw, out oqx, out oqy, out oqz, out oqw);
                    return true;
                }
                catch { return false; }
            }

            private bool TryReadCompPos(object comp, object boneName, out double x, out double y, out double z)
            {
                x = y = z = 0.0;
                if (boneName == null) return false;
                try
                {
                    object tf = b.GetSocketTransform.Invoke(comp, new[] { boneName, b.ComponentSpace });
                    object t = b.TdTrans.GetValue(tf);
                    x = (double)b.VdX.GetValue(t);
                    y = (double)b.VdY.GetValue(t);
                    z = (double)b.VdZ.GetValue(t);
                    return !double.IsNaN(x) && !double.IsNaN(y) && !double.IsNaN(z);
                }
                catch { return false; }
            }

            private BodyLandmarks SampleBodyLandmarks()
            {
                BodyLandmarks lm = default(BodyLandmarks);
                float ratio = playback.Ratio;
                if (!(ratio > 0.2f && ratio < 3f)) ratio = 1f;
                lm.HeightRatio = Math.Max(0.70f, Math.Min(1.25f, ratio));
                lm.UpperRatio = lm.HeightRatio;
                lm.HasR = b.RHandNameObj != null && TargetHasSocket(b.RHandNameObj)
                    && TryReadCompPos(playback.Proxy, b.RHandNameObj, out lm.DRx, out lm.DRy, out lm.DRz)
                    && ReadTargetGripWrist(true, out lm.TRx, out lm.TRy, out lm.TRz);
                lm.HasL = b.LHandNameObj != null && TargetHasSocket(b.LHandNameObj)
                    && TryReadCompPos(playback.Proxy, b.LHandNameObj, out lm.DLx, out lm.DLy, out lm.DLz)
                    && ReadTargetGripWrist(false, out lm.TLx, out lm.TLy, out lm.TLz);
                lm.HasH = b.HeadNameObj != null && TargetHasSocket(b.HeadNameObj)
                    && TryReadCompPos(playback.Proxy, b.HeadNameObj, out lm.DHx, out lm.DHy, out lm.DHz)
                    && TryReadCompPos(target.MeshComponent, b.HeadNameObj, out lm.THx, out lm.THy, out lm.THz);
                lm.HasS = b.Spine2NameObj != null && TargetHasSocket(b.Spine2NameObj)
                    && TryReadCompPos(playback.Proxy, b.Spine2NameObj, out lm.DSx, out lm.DSy, out lm.DSz)
                    && TryReadCompPos(target.MeshComponent, b.Spine2NameObj, out lm.TSx, out lm.TSy, out lm.TSz);
                lm.HasP = b.PelvisNameObj != null && TargetHasSocket(b.PelvisNameObj)
                    && TryReadCompPos(playback.Proxy, b.PelvisNameObj, out lm.DPx, out lm.DPy, out lm.DPz)
                    && TryReadCompPos(target.MeshComponent, b.PelvisNameObj, out lm.TPx, out lm.TPy, out lm.TPz);
                if (lm.HasH && lm.HasP)
                {
                    double ddx = lm.DHx - lm.DPx, ddy = lm.DHy - lm.DPy, ddz = lm.DHz - lm.DPz;
                    double tdx = lm.THx - lm.TPx, tdy = lm.THy - lm.TPy, tdz = lm.THz - lm.TPz;
                    double dLen = Math.Sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
                    double tLen = Math.Sqrt(tdx * tdx + tdy * tdy + tdz * tdz);
                    if (dLen > 25.0 && tLen > 25.0)
                        lm.UpperRatio = Math.Max(0.68f, Math.Min(1.28f, (float)(tLen / dLen)));
                }
                lm.Valid = lm.HasR || lm.HasL || lm.HasH;
                return lm;
            }

            private void TryDiscoverPropSkelMesh(object rootComp, FxCue c)
            {
                if (b.SkelMeshCompType == null || b.SkelGetNumBones == null || b.SkelGetBoneName == null) return;
                ++c.AdaptProbeTries;
                object found = FindSkelMeshRecursive(rootComp, 0);
                if (found == null) return;
                try
                {
                    int n = (int)b.SkelGetNumBones.Invoke(found, null);
                    if (n <= 0) return;
                    var bones = new List<object>();
                    int start = n > 1 ? 1 : 0;
                    int limit = Math.Min(n, start + 16);
                    for (int i = start; i < limit; ++i)
                    {
                        object bn = b.SkelGetBoneName.Invoke(found, new object[] { i });
                        if (bn == null) continue;
                        string s = bn.ToString();
                        if (string.IsNullOrEmpty(s) || string.Equals(s, "None", StringComparison.OrdinalIgnoreCase)
                            || (n > 1 && string.Equals(s, "Root", StringComparison.OrdinalIgnoreCase)))
                            continue;
                        bones.Add(bn);
                    }
                    c.PropSkelMesh = found;
                    c.PropBoneNames = bones;
                }
                catch { }
            }

            private object FindSkelMeshRecursive(object comp, int depth)
            {
                if (comp == null || depth > 3 || !ValidObject(comp)) return null;
                if (b.SkelMeshCompType.IsInstanceOfType(comp))
                {
                    try
                    {
                        if ((int)b.SkelGetNumBones.Invoke(comp, null) > 0) return comp;
                    }
                    catch { }
                }
                if (b.AttachChildrenProp == null || b.AttachChildrenCount == null || b.AttachChildrenAt == null) return null;
                try
                {
                    object arr = b.AttachChildrenProp.GetValue(comp, null);
                    if (arr == null) return null;
                    int count = Math.Min(16, (int)b.AttachChildrenCount.GetValue(arr, null));
                    for (int i = 0; i < count; ++i)
                    {
                        object child = b.AttachChildrenAt.Invoke(arr, new object[] { i });
                        object res = FindSkelMeshRecursive(child, depth + 1);
                        if (res != null) return res;
                    }
                }
                catch { }
                return null;
            }

            private void UpdateRootAttachedProp(object sys, FxCue c, ref BodyLandmarks lm, float position, bool frozen)
            {
                if (b.ActorGetRootComp == null || (b.ExtSetActorRelativeTransform == null && b.ActorSetRelTransform == null))
                    return;
                try
                {
                    object fxActor = b.GetSureEffectActor.Invoke(sys, new object[] { c.Handle });
                    if (!ValidObject(fxActor)) return;
                    object fxRoot = b.ActorGetRootComp.Invoke(fxActor, null);
                    if (!ValidObject(fxRoot)) return;
                    object fxWorld = b.CompToWorld.Invoke(fxRoot, null);
                    object ft = b.TdTrans.GetValue(fxWorld);
                    object fr = b.TdRot.GetValue(fxWorld);
                    object fs = b.TdScale.GetValue(fxWorld);
                    double fpx = (double)b.VdX.GetValue(ft), fpy = (double)b.VdY.GetValue(ft), fpz = (double)b.VdZ.GetValue(ft);
                    float fqx = (float)b.QuatX.GetValue(fr), fqy = (float)b.QuatY.GetValue(fr), fqz = (float)b.QuatZ.GetValue(fr), fqw = (float)b.QuatW.GetValue(fr);
                    float fsx = (float)b.VfX.GetValue(fs), fsy = (float)b.VfY.GetValue(fs), fsz = (float)b.VfZ.GetValue(fs);
                    if (Math.Abs(fsx) < 1e-4f || Math.Abs(fsy) < 1e-4f || Math.Abs(fsz) < 1e-4f) return;
                    double minScale = Math.Max(0.1, Math.Min(Math.Abs(fsx), Math.Min(Math.Abs(fsy), Math.Abs(fsz))));

                    if (c.PropSkelMesh == null && c.AdaptProbeTries < 30)
                        TryDiscoverPropSkelMesh(fxRoot, c);
                    bool meshReady = c.PropSkelMesh != null && ValidObject(c.PropSkelMesh);
                    if (meshReady && c.Instrument == null) c.Instrument = BindInstrument(c);
                    var original = new GripPlacement(new GripPoint(c.LocX, c.LocY, c.LocZ),
                        new GripRotation(c.Qx, c.Qy, c.Qz, c.Qw), new GripPoint(c.ScX, c.ScY, c.ScZ));
                    var world = new GripPlacement(new GripPoint(fpx, fpy, fpz), new GripRotation(fqx, fqy, fqz, fqw), new GripPoint(fsx, fsy, fsz));
                    if (meshReady && c.Instrument != null && IsSupportedAssembly(c.Instrument.Kind))
                    {
                        if (c.Grip != null) c.Grip.GoalsForThisPlacement = false;
                        var supported = PlaceSupportedProp(c, original, world, lm, position, frozen);
                        if (ApplyPropPlacement(sys, fxActor, c, supported) && !c.AdaptLogged)
                        {
                            TraceGrip("SUPPORT", c, position, c.Instrument.Kind.ToString());
                            c.AdaptLogged = true;
                        }
                        return;
                    }

                    // 1. Measure Actor Bounds (also detects huge environmental props like bamboo groves).
                    bool hasBounds = false;
                    double bCx = 0, bCy = 0, bCz = 0, bEx = 0, bEy = 0, bEz = 0, bMaxExt = 0;
                    if (b.ActorGetBounds != null)
                    {
                        object[] bArgs = new object[]
                        {
                            false,
                            b.VecDoubleCtor.Invoke(new object[] { 0.0, 0.0, 0.0 }),
                            b.VecFloatCtor.Invoke(new object[] { 0f, 0f, 0f }),
                            true
                        };
                        b.ActorGetBounds.Invoke(fxActor, bArgs);
                        double owx = (double)b.VdX.GetValue(bArgs[1]), owy = (double)b.VdY.GetValue(bArgs[1]), owz = (double)b.VdZ.GetValue(bArgs[1]);
                        double ewx = Math.Abs((float)b.VfX.GetValue(bArgs[2]));
                        double ewy = Math.Abs((float)b.VfY.GetValue(bArgs[2]));
                        double ewz = Math.Abs((float)b.VfZ.GetValue(bArgs[2]));
                        bMaxExt = Math.Max(ewx, Math.Max(ewy, ewz)) / minScale;
                        if (bMaxExt > 0.5)
                        {
                            double rlx, rly, rlz;
                            RotateVec(-fqx, -fqy, -fqz, fqw, owx - fpx, owy - fpy, owz - fpz, out rlx, out rly, out rlz);
                            bCx = rlx / fsx; bCy = rly / fsy; bCz = rlz / fsz;
                            // Rotate half-extents conservatively into fxRoot local space.
                            double r00, r01, r02, r10, r11, r12, r20, r21, r22;
                            QuatToAbsMat(-fqx, -fqy, -fqz, fqw, out r00, out r01, out r02, out r10, out r11, out r12, out r20, out r21, out r22);
                            bEx = (r00 * ewx + r01 * ewy + r02 * ewz) / Math.Abs(fsx);
                            bEy = (r10 * ewx + r11 * ewy + r12 * ewz) / Math.Abs(fsy);
                            bEz = (r20 * ewx + r21 * ewy + r22 * ewz) / Math.Abs(fsz);
                            hasBounds = true;
                        }
                    }

                    // Huge scene props (trees, large ground auras > 2.9m diameter) stay anchored to Root.
                    if (hasBounds && bMaxExt > 145.0)
                    {
                        if (!c.AdaptLogged)
                        {
                            c.AdaptLogged = true;
                            Trace("CROSS_FX_ADAPT sock=Root mode=SCENE_KEEP ext=" + bMaxExt.ToString("F1", System.Globalization.CultureInfo.InvariantCulture) + " path=" + c.Path);
                        }
                        return;
                    }

                    // 2. Discover & sample child SkeletalMeshComponent bones (exact animated prop position).
                    bool gotCenter = false;
                    string srcTag = "BOUNDS";
                    double rawCx = 0, rawCy = 0, rawCz = 0, rawEx = 0, rawEy = 0, rawEz = 0;
                    if (c.PropSkelMesh != null && ValidObject(c.PropSkelMesh) && c.PropBoneNames != null && c.PropBoneNames.Count > 0 && b.WorldSpace != null)
                    {
                        double minX = double.MaxValue, minY = double.MaxValue, minZ = double.MaxValue;
                        double maxX = double.MinValue, maxY = double.MinValue, maxZ = double.MinValue;
                        int validBones = 0;
                        for (int i = 0; i < c.PropBoneNames.Count; ++i)
                        {
                            object btf = b.GetSocketTransform.Invoke(c.PropSkelMesh, new[] { c.PropBoneNames[i], b.WorldSpace });
                            object bt = b.TdTrans.GetValue(btf);
                            double bwx = (double)b.VdX.GetValue(bt), bwy = (double)b.VdY.GetValue(bt), bwz = (double)b.VdZ.GetValue(bt);
                            double rlx, rly, rlz;
                            RotateVec(-fqx, -fqy, -fqz, fqw, bwx - fpx, bwy - fpy, bwz - fpz, out rlx, out rly, out rlz);
                            double lx = rlx / fsx, ly = rly / fsy, lz = rlz / fsz;
                            if (lx * lx + ly * ly + lz * lz < 1.0) continue;
                            if (lx < minX) minX = lx; if (lx > maxX) maxX = lx;
                            if (ly < minY) minY = ly; if (ly > maxY) maxY = ly;
                            if (lz < minZ) minZ = lz; if (lz > maxZ) maxZ = lz;
                            ++validBones;
                        }
                        if (validBones > 0)
                        {
                            rawCx = 0.5 * (minX + maxX);
                            rawCy = 0.5 * (minY + maxY);
                            rawCz = 0.5 * (minZ + maxZ);
                            rawEx = 0.5 * (maxX - minX) + 8.0;
                            rawEy = 0.5 * (maxY - minY) + 8.0;
                            rawEz = 0.5 * (maxZ - minZ) + 8.0;
                            // For single-bone elongated props (flute/staff/sword), include bounded shaft extent.
                            if (hasBounds)
                            {
                                rawEx = Math.Max(rawEx, Math.Min(bEx, 42.0));
                                rawEy = Math.Max(rawEy, Math.Min(bEy, 42.0));
                                rawEz = Math.Max(rawEz, Math.Min(bEz, 85.0));
                            }
                            gotCenter = true;
                            srcTag = "BONES";
                        }
                    }
                    if (!gotCenter && hasBounds)
                    {
                        // Non-skeletal Niagara/Group auras wider than 1.8m are ambient VFX, not handheld props.
                        if (Math.Max(bEx, Math.Max(bEy, bEz)) > 90.0) return;
                        rawCx = bCx; rawCy = bCy; rawCz = bCz;
                        rawEx = bEx; rawEy = bEy; rawEz = bEz;
                        gotCenter = true;
                    }
                    if (!gotCenter) return;
                    // Skip frame-0 uninitialized props resting at the origin before animation ticks.
                    if (Math.Abs(rawCz) < 5.0 && Math.Sqrt(rawCx * rawCx + rawCy * rawCy) < 25.0 && bMaxExt < 35.0)
                        return;

                    // 3. Map raw prop center into Donor Component Space (applying cue local offset/rot/scale).
                    double px, py, pz;
                    RotateVec(c.Qx, c.Qy, c.Qz, c.Qw, rawCx * c.ScX, rawCy * c.ScY, rawCz * c.ScZ, out px, out py, out pz);
                    px += c.LocX; py += c.LocY; pz += c.LocZ;
                    double ex = rawEx * Math.Abs(c.ScX), ey = rawEy * Math.Abs(c.ScY), ez = rawEz * Math.Abs(c.ScZ);

                    // 4. Multi-landmark inverse-distance soft weighting (RHand, LHand, Head, Spine2).
                    double dR = lm.HasR ? DistPointToBox(lm.DRx, lm.DRy, lm.DRz, px, py, pz, ex, ey, ez) : 999.0;
                    double dL = lm.HasL ? DistPointToBox(lm.DLx, lm.DLy, lm.DLz, px, py, pz, ex, ey, ez) : 999.0;
                    double dH = lm.HasH ? DistPointToBox(lm.DHx, lm.DHy, lm.DHz, px, py, pz, ex, ey, ez) : 999.0;
                    double dS = lm.HasS ? DistPointToBox(lm.DSx, lm.DSy, lm.DSz, px, py, pz, ex, ey, ez) : 999.0;

                    double wR = (lm.HasR && dR <= 52.0) ? Math.Exp(-(dR / 26.0) * (dR / 26.0)) : 0.0;
                    double wL = (lm.HasL && dL <= 52.0) ? Math.Exp(-(dL / 26.0) * (dL / 26.0)) : 0.0;
                    double wH = (lm.HasH && dH <= 38.0) ? 0.50 * Math.Exp(-(dH / 20.0) * (dH / 20.0)) : 0.0;
                    double wS = (lm.HasS && dS <= 48.0) ? 0.30 * Math.Exp(-(dS / 26.0) * (dS / 26.0)) : 0.0;

                    // Keep floor-planted furniture (chairs/stools) grounded unless directly held in hands.
                    bool floorFurniture = !c.WasHandheld && (pz - ez < 8.0) && (Math.Min(dR, dL) > 16.0);
                    double wMax = Math.Max(Math.Max(wR, wL), Math.Max(wH, wS));
                    double wSum = wR + wL + wH + wS;
                    double adaptBlend = (floorFurniture || wMax < 0.08 || wSum < 1e-5) ? 0.0 : (wSum / (wSum + 0.08));
                    if (!floorFurniture && (wR > 0.25 || wL > 0.25)) c.WasHandheld = true;

                    // Balanced scale preserves artist-authored prop proportions without over-shrinking handheld items.
                    float bodyScale = 0.5f * lm.HeightRatio + 0.5f * lm.UpperRatio;
                    float scaleBlend = c.WasHandheld ? 1.0f : (float)adaptBlend;
                    float targetScale = lm.HeightRatio * (1.0f - scaleBlend) + bodyScale * scaleBlend;

                    // Pelvis baseline tracks body height & Foot-IK smoothly even after a prop leaves the hand (e.g. thrown paper airplane).
                    double baseX = 0.0, baseY = 0.0, baseZ = 0.0;
                    if (lm.HasP && (c.WasHandheld || adaptBlend > 0.001))
                    {
                        double pBlend = c.WasHandheld ? 1.0 : adaptBlend;
                        baseX = (lm.TPx - lm.DPx * targetScale) * pBlend;
                        baseY = (lm.TPy - lm.DPy * targetScale) * pBlend;
                        baseZ = (lm.TPz - lm.DPz * targetScale) * pBlend;
                    }

                    double targetShiftX = baseX, targetShiftY = baseY, targetShiftZ = baseZ;
                    if (adaptBlend > 0.001)
                    {
                        double invW = 1.0 / wSum;
                        double dAx = (wR * lm.DRx + wL * lm.DLx + wH * lm.DHx + wS * lm.DSx) * invW;
                        double dAy = (wR * lm.DRy + wL * lm.DLy + wH * lm.DHy + wS * lm.DSy) * invW;
                        double dAz = (wR * lm.DRz + wL * lm.DLz + wH * lm.DHz + wS * lm.DSz) * invW;
                        double tAx = (wR * lm.TRx + wL * lm.TLx + wH * lm.THx + wS * lm.TSx) * invW;
                        double tAy = (wR * lm.TRy + wL * lm.TLy + wH * lm.THy + wS * lm.TSy) * invW;
                        double tAz = (wR * lm.TRz + wL * lm.TLz + wH * lm.THz + wS * lm.TSz) * invW;

                        // Pure translation delta clamped relative to pelvis baseline: prevents fade-in teleports and preserves upright prop angle.
                        double fullX = tAx - dAx * targetScale;
                        double fullY = tAy - dAy * targetScale;
                        double fullZ = tAz - dAz * targetScale;
                        double exX = Math.Max(-18.0, Math.Min(18.0, fullX - baseX));
                        double exY = Math.Max(-18.0, Math.Min(18.0, fullY - baseY));
                        double exZ = Math.Max(-18.0, Math.Min(18.0, fullZ - baseZ));
                        targetShiftX = baseX + exX * adaptBlend;
                        targetShiftY = baseY + exY * adaptBlend;
                        targetShiftZ = baseZ + exZ * adaptBlend;
                    }

                    // Responsive smoothing eliminates single-frame bounds jitter while tracking fast swings.
                    if (!c.AdaptInit)
                    {
                        c.AdaptInit = true;
                        c.SmShiftX = targetShiftX; c.SmShiftY = targetShiftY; c.SmShiftZ = targetShiftZ;
                        c.SmScale = targetScale;
                    }
                    else
                    {
                        const double a = 0.45;
                        c.SmShiftX += (targetShiftX - c.SmShiftX) * a;
                        c.SmShiftY += (targetShiftY - c.SmShiftY) * a;
                        c.SmShiftZ += (targetShiftZ - c.SmShiftZ) * a;
                        c.SmScale += (float)((targetScale - c.SmScale) * a);
                    }

                    var placement = new GripPlacement(original.Origin * c.SmScale + new GripPoint(c.SmShiftX, c.SmShiftY, c.SmShiftZ),
                        original.Rotation, original.Scale * c.SmScale);
                    if (c.Grip != null) c.Grip.GoalsForThisPlacement = false;
                    if (meshReady && hasBounds)
                    {
                        if (!UpdateInstrument(c, original, world, position, frozen, ref placement) && c.SyncTime && c.SeekDone)
                            UpdatePropGrip(c, original, world, position, frozen, ref placement);
                    }
                    ApplyPropPlacement(sys, fxActor, c, placement);

                    if (!c.AdaptLogged)
                    {
                        c.AdaptLogged = true;
                        var inv = System.Globalization.CultureInfo.InvariantCulture;
                        Trace("CROSS_FX_ADAPT sock=Root src=" + srcTag
                            + " raw=(" + px.ToString("F1", inv) + "," + py.ToString("F1", inv) + "," + pz.ToString("F1", inv) + ")"
                            + " w=(" + wR.ToString("F2", inv) + "," + wL.ToString("F2", inv) + "," + wH.ToString("F2", inv) + "," + wS.ToString("F2", inv) + ")"
                            + " s=" + c.SmScale.ToString("F3", inv)
                            + " baseZ=" + baseZ.ToString("F1", inv)
                            + " shift=(" + c.SmShiftX.ToString("F1", inv) + "," + c.SmShiftY.ToString("F1", inv) + "," + c.SmShiftZ.ToString("F1", inv) + ")"
                            + " dRz=" + lm.DRz.ToString("F1", inv) + " tRz=" + lm.TRz.ToString("F1", inv)
                            + " dPz=" + lm.DPz.ToString("F1", inv) + " tPz=" + lm.TPz.ToString("F1", inv)
                            + " path=" + c.Path);
                    }
                }
                catch (Exception error)
                {
                    if (c.TransformErrorLogged) return;
                    c.TransformErrorLogged = true;
                    Trace(Describe("CROSS_FX_ADAPT_FAILED", error) + " path=" + c.Path);
                }
            }

            private bool ApplyPropPlacement(object sys, object fxActor, FxCue c, GripPlacement placement)
            {
                object fq = b.QuatCtor.Invoke(new object[] { placement.Rotation.X, placement.Rotation.Y, placement.Rotation.Z, placement.Rotation.W });
                object fv = b.VecDoubleCtor.Invoke(new object[] { placement.Origin.X, placement.Origin.Y, placement.Origin.Z });
                object fsc = b.VecFloatCtor.Invoke(new object[] { (float)placement.Scale.X, (float)placement.Scale.Y, (float)placement.Scale.Z });
                object relTf = b.TransformDoubleCtor.Invoke(new[] { fq, fv, fsc });
                if (!ApplyRootRelativeTransform(sys, fxActor, c.Handle, relTf)) return false;
                if (c.Grip != null && c.Grip.GoalsForThisPlacement) QueueGripGoals(c.Grip);
                return true;
            }

            private bool ApplyRootRelativeTransform(object sys, object fxActor, int handle, object relTf)
            {
                if (b.GetEffectActor != null && b.ExtIsValid != null && b.ExtSetActorRelativeTransform != null)
                {
                    try
                    {
                        object oneOf = b.GetEffectActor.Invoke(sys, new object[] { handle });
                        if (oneOf != null && (bool)b.ExtIsValid.Invoke(null, new[] { oneOf }))
                        {
                            object result = b.ExtSetActorRelativeTransform.Invoke(null, new object[] { oneOf, relTf, false, hitResult, true });
                            if (!(result is bool) || (bool)result) return true;
                        }
                    }
                    catch { }
                }
                if (b.ActorSetRelTransform != null && ValidObject(fxActor))
                {
                    try
                    {
                        object result = b.ActorSetRelTransform.Invoke(fxActor, new object[] { relTf, false, hitResult, true });
                        return !(result is bool) || (bool)result;
                    }
                    catch { }
                }
                return false;
            }

            private static double DistPointToBox(double px, double py, double pz, double cx, double cy, double cz, double ex, double ey, double ez)
            {
                double dx = Math.Max(0.0, Math.Abs(px - cx) - ex);
                double dy = Math.Max(0.0, Math.Abs(py - cy) - ey);
                double dz = Math.Max(0.0, Math.Abs(pz - cz) - ez);
                return Math.Sqrt(dx * dx + dy * dy + dz * dz);
            }

            private static void QuatToAbsMat(float qx, float qy, float qz, float qw,
                out double r00, out double r01, out double r02,
                out double r10, out double r11, out double r12,
                out double r20, out double r21, out double r22)
            {
                double xx = qx * qx, yy = qy * qy, zz = qz * qz;
                double xy = qx * qy, xz = qx * qz, yz = qy * qz;
                double wx = qw * qx, wy = qw * qy, wz = qw * qz;
                r00 = Math.Abs(1.0 - 2.0 * (yy + zz)); r01 = Math.Abs(2.0 * (xy - wz));       r02 = Math.Abs(2.0 * (xz + wy));
                r10 = Math.Abs(2.0 * (xy + wz));       r11 = Math.Abs(1.0 - 2.0 * (xx + zz)); r12 = Math.Abs(2.0 * (yz - wx));
                r20 = Math.Abs(2.0 * (xz - wy));       r21 = Math.Abs(2.0 * (yz + wx));       r22 = Math.Abs(1.0 - 2.0 * (xx + yy));
            }

            private void TickCrossAudio(float position, bool frozen, bool freezeChanged)
            {
                if (audioCues.Count == 0 || b.AudioSystemInstance == null || b.AudioPostEvent == null) return;
                object sys = null;
                try { sys = b.AudioSystemInstance.GetValue(null, null); } catch { return; }
                if (sys == null) return;
                for (int i = 0; i < audioCues.Count; ++i)
                {
                    AudioCue c = audioCues[i];
                    if (c.IsState)
                    {
                        bool inWin = position >= c.StartTime - 0.01f && position <= c.EndTime + 0.02f;
                        if (inWin && c.Handle == 0 && !frozen)
                        {
                            try
                            {
                                c.Handle = (int)b.AudioPostEvent.Invoke(sys, new object[] { c.EventName, worldContext, null });
                                if(c.Handle!=0)audioHandles.Add(c.Handle);
                                if(playback.StudioOwner!=null){
                                    Trace("STUDIO_AUDIO event="+c.EventName+" handle="+c.Handle);
                                    if(c.Handle>0 && position-c.StartTime>.2f && b.AudioSeek!=null && b.AudioSeekArgs!=null){
                                        // Restrict seeking to this actor and playing ID, even when both actors play the same event.
                                        object args=b.AudioSeekArgs.Invoke(new object[]{worldContext,c.Handle,false});
                                        b.AudioSeek.Invoke(sys,new object[]{c.EventName,(int)((position-c.StartTime)*1000f),args});
                                    }
                                }
                            }
                            catch (TargetInvocationException error) {
                                if(c.Handle==0)c.Handle=-1;
                                Trace(Describe("CROSS_AUDIO_FAILED " + c.EventName,error));
                            }
                        }
                        else if (!inWin && c.Handle > 0)
                        {
                            StopCrossAudioHandle(sys, c.Handle);
                            c.Handle = 0;
                        }
                    }
                    else if (!c.Fired && !frozen && position >= c.StartTime
                        && (prevPos < 0f ? (position - c.StartTime <= 0.50f) : (prevPos <= c.StartTime + 0.02f)))
                    {
                        c.Fired = true;
                        try
                        {
                            int h = (int)b.AudioPostEvent.Invoke(sys, new object[] { c.EventName, worldContext, null });
                            if (h != 0) { c.Handle = h; audioHandles.Add(h); }
                        }
                        catch { }
                    }
                    if (freezeChanged && c.Handle > 0 && b.AudioExecuteAction != null)
                    {
                        try { b.AudioExecuteAction.Invoke(sys, new object[] { c.Handle, frozen ? b.AudioPauseAction : b.AudioResumeAction, null }); }
                        catch { }
                    }
                }
            }

            internal void AddWeapon(int index, string path, string battleSocket, string normalSocket, float[] scale,
                bool normallyHidden, string shows, string hides)
            {
                MeshProp prop = LoadMeshProp(index, path, battleSocket, scale);
                if (prop == null) return;
                prop.NormalSocket = MakeSourceSocket(normalSocket);
                prop.NormallyHidden = normallyHidden;
                prop.Shows = ParseVisibilityTags(shows);
                prop.Hides = ParseVisibilityTags(hides);
                foreach (WeaponCue cue in weaponCues)
                {
                    if (cue.HangId <= 1 || b.ToDoubleTransform == null || index >= CrossFxBindings.ArrayCount(cue.HangSockets)
                        || index >= CrossFxBindings.ArrayCount(cue.HangTransforms)) continue;
                    object socket = CrossFxBindings.ArrayItem(cue.HangSockets, index);
                    string name = socket.ToString();
                    if (!(bool)b.DoesSocketExist.Invoke(playback.Proxy, new[] { socket })) continue;
                    object local = b.ToDoubleTransform.Invoke(null, new[] { CrossFxBindings.ArrayItem(cue.HangTransforms, index) });
                    object translate = b.TdTrans.GetValue(local), rotate = b.TdRot.GetValue(local), size = b.TdScale.GetValue(local);
                    if (prop.CustomPlacements == null) prop.CustomPlacements = new Dictionary<WeaponCue, FxCue>();
                    prop.CustomPlacements.Add(cue, new FxCue
                    {
                        SocketNameObj = socket, SocketNameStr = name,
                        LocX = (float)(double)b.VdX.GetValue(translate), LocY = (float)(double)b.VdY.GetValue(translate), LocZ = (float)(double)b.VdZ.GetValue(translate),
                        Qx = (float)b.QuatX.GetValue(rotate), Qy = (float)b.QuatY.GetValue(rotate), Qz = (float)b.QuatZ.GetValue(rotate), Qw = (float)b.QuatW.GetValue(rotate),
                        ScX = (float)b.VfX.GetValue(size), ScY = (float)b.VfY.GetValue(size), ScZ = (float)b.VfZ.GetValue(size)
                    });
                }
            }

            private int[] ParseVisibilityTags(string names)
            {
                if (string.IsNullOrWhiteSpace(names)) return new int[0];
                string[] split = names.Split('|');
                int[] tags = new int[split.Length];
                for (int i = 0; i < tags.Length; ++i) tags[i] = b.GetTagId(split[i].Trim());
                return tags;
            }

            private object MakeSourceSocket(string name)
            {
                if (string.IsNullOrEmpty(name) || b.FNameFromStringCtor == null || b.DoesSocketExist == null) return null;
                object socket = b.FNameFromStringCtor.Invoke(new object[] { name });
                return (bool)b.DoesSocketExist.Invoke(playback.Proxy, new[] { socket }) ? socket : null;
            }

            private MeshProp LoadMeshProp(int index, string path, string socket, float[] scale)
            {
                if (!UsableAssetPath(path)) return null;
                object sourceSocket = MakeSourceSocket(socket);
                if (sourceSocket == null) return null;
                var prop = new MeshProp { WeaponIndex = index, Placement = new FxCue
                {
                    Path = path, SocketNameStr = socket, SocketNameObj = sourceSocket, Qw = 1f,
                    ScX = scale != null && scale.Length == 3 ? scale[0] : 1f,
                    ScY = scale != null && scale.Length == 3 ? scale[1] : 1f,
                    ScZ = scale != null && scale.Length == 3 ? scale[2] : 1f
                }};
                prop.Load = new CrossLoad(crossApi.MeshType, path);
                prop.Load.Start(crossApi, playback.Resource);
                meshProps.Add(prop);
                return prop;
            }

            private void CollectIndependentProps()
            {
                foreach (IndependentPropRule rule in IndependentProps)
                {
                    MeshProp prop = null;
                    foreach (FxCue cue in cues)
                    {
                        if (!rule.Matches(cue)) continue;
                        if (prop == null) prop = LoadMeshProp(-1, rule.Mesh, rule.Socket, null);
                        if (prop == null) break;
                        prop.EffectWindows.Add(cue);
                    }
                }
            }

            private bool HasTag(int tag, float position)
            {
                if (tag == 0) return false;
                foreach (TagCue cue in tagCues)
                    if (cue.Id == tag && cue.Contains(position)) return true;
                return false;
            }

            private bool HasAnyTag(int[] tags, float position)
            {
                foreach (int tag in tags)
                    if (HasTag(tag, position)) return true;
                return false;
            }

            private bool MeshPropVisible(MeshProp prop, float position, out bool drawn, out WeaponCue selected)
            {
                drawn = true;
                selected = null;
                if (prop.WeaponIndex < 0)
                {
                    foreach (FxCue window in prop.EffectWindows)
                        if (position >= window.StartTime && position < window.EndTime) return true;
                    return false;
                }
                foreach (WeaponCue cue in weaponCues)
                {
                    if ((cue.WeaponIndex >= 0 && cue.WeaponIndex != prop.WeaponIndex) || position < cue.StartTime
                        || position >= cue.EndTime && !cue.Instant) continue;
                    if (selected == null || cue.StartTime >= selected.StartTime) selected = cue;
                }
                if (selected != null) return !selected.Hide;
                if (HasAnyTag(prop.Hides, position)) return false;
                drawn = HasTag(weaponOutTag, position);
                return HasAnyTag(prop.Shows, position) || (drawn && !prop.NormallyHidden);
            }

            private void TickMeshProps(float position)
            {
                object targetWorld = null;
                double pelOffX = 0, pelOffY = 0;
                foreach (MeshProp prop in meshProps)
                {
                    if (prop.Failed) continue;
                    try
                    {
                        bool drawn;
                        WeaponCue selected;
                        if (!MeshPropVisible(prop, position, out drawn, out selected))
                        {
                            if (prop.Visible) crossApi.SetPropHidden(prop.Actor, true);
                            prop.Visible = false;
                            continue;
                        }
                        if (prop.Actor == null)
                        {
                            if (prop.Load.Failed) throw new InvalidOperationException("Mesh asset failed to load");
                            object mesh = prop.Load.ReadyAsset;
                            if (!ValidObject(mesh)) continue;
                            prop.Actor = crossApi.SpawnOwner(worldContext);
                            if (!ValidObject(prop.Actor)) throw new InvalidOperationException("Mesh actor failed to spawn");
                            prop.Component = crossApi.ConfigureVisibleProp(prop.Actor, mesh);
                            if (!ValidObject(prop.Component)) throw new InvalidOperationException("Mesh actor failed to register");
                            Trace("CROSS_PROP_READY role=" + playback.Role + " part=" + prop.WeaponIndex
                                + " socket=" + prop.Placement.SocketNameStr + " mesh=" + prop.Placement.Path);
                        }
                        if (targetWorld == null)
                        {
                            targetWorld = b.CompToWorld.Invoke(target.MeshComponent, null);
                            ComputePelvisHorizontalDelta(out pelOffX, out pelOffY);
                        }
                        FxCue placement = prop.Placement;
                        FxCue custom;
                        if (selected != null && prop.CustomPlacements != null && prop.CustomPlacements.TryGetValue(selected, out custom))
                            placement = custom;
                        object battleSocket = placement.SocketNameObj;
                        if (!drawn && prop.NormalSocket != null) placement.SocketNameObj = prop.NormalSocket;
                        object transform;
                        try { transform = ComputeWorldTransform(placement, targetWorld, pelOffX, pelOffY); }
                        finally { placement.SocketNameObj = battleSocket; }
                        b.SetActorTransform.Invoke(prop.Actor, new[] { transform, (object)false, hitResult, (object)true });
                        if (!prop.Visible) crossApi.SetPropHidden(prop.Actor, false);
                        prop.Visible = true;
                    }
                    catch (Exception error)
                    {
                        prop.Failed = true;
                        Trace(Describe("CROSS_PROP_FAILED " + prop.Placement.Path, error));
                        DestroyMeshProp(prop);
                    }
                }
            }

            private void DestroyMeshProp(MeshProp prop)
            {
                try { prop.Load.Cancel(playback.Resource); }
                catch (TargetInvocationException error) { Trace(Describe("CROSS_PROP_CANCEL_FAILED", error)); }
                try { crossApi.DestroyOwner(prop.Actor, prop.Component); }
                catch (TargetInvocationException error) { Trace(Describe("CROSS_PROP_DESTROY_FAILED", error)); }
                prop.Actor = prop.Component = null;
                prop.Visible = false;
            }

            private void StopCrossAudioHandle(object sys, int handle)
            {
                if (handle <= 0 || sys == null || b.AudioExecuteAction == null) return;
                try { b.AudioExecuteAction.Invoke(sys, new object[] { handle, b.AudioStopAction, null }); }
                catch { }
            }

            private void StopAllCrossAudio()
            {
                if (audioHandles.Count == 0 || b.AudioSystemInstance == null || b.AudioExecuteAction == null) { audioHandles.Clear(); return; }
                object sys = null;
                try { sys = b.AudioSystemInstance.GetValue(null, null); } catch { }
                for (int i = 0; i < audioHandles.Count; ++i) StopCrossAudioHandle(sys, audioHandles[i]);
                audioHandles.Clear();
            }

            private static void QuatMul(float ax, float ay, float az, float aw, float bx, float by, float bz, float bw,
                out float rx, out float ry, out float rz, out float rw)
            {
                rx = aw * bx + ax * bw + ay * bz - az * by;
                ry = aw * by - ax * bz + ay * bw + az * bx;
                rz = aw * bz + ax * by - ay * bx + az * bw;
                rw = aw * bw - ax * bx - ay * by - az * bz;
                float len = (float)Math.Sqrt(rx * rx + ry * ry + rz * rz + rw * rw);
                if (len > 1e-6f) { float inv = 1f / len; rx *= inv; ry *= inv; rz *= inv; rw *= inv; }
                else { rx = ry = rz = 0f; rw = 1f; }
            }

            private static void RotateVec(float qx, float qy, float qz, float qw, double vx, double vy, double vz,
                out double rx, out double ry, out double rz)
            {
                double tx = 2.0 * (qy * vz - qz * vy);
                double ty = 2.0 * (qz * vx - qx * vz);
                double tz = 2.0 * (qx * vy - qy * vx);
                rx = vx + qw * tx + (qy * tz - qz * ty);
                ry = vy + qw * ty + (qz * tx - qx * tz);
                rz = vz + qw * tz + (qx * ty - qy * tx);
            }

            internal void Dispose()
            {
                if (disposed) return;
                disposed = true;
                BeginGripGoals();
                PublishGripGoals();
                StopAllCrossAudio();
                b.ClearGameplayCues(target, gcCues, activeGcHandles);
                foreach (MeshProp prop in meshProps) DestroyMeshProp(prop);
                object sys = null;
                try { sys = b.EffectSystemInstance.GetValue(null, null); }
                catch { }
                int stopped = 0;
                var stoppedSet = new Dictionary<int, bool>();
                for (int i = 0; i < cues.Count; ++i)
                {
                    int handle = cues[i].Handle;
                    cues[i].Handle = 0;
                    if (handle != 0 && sys != null && !stoppedSet.ContainsKey(handle))
                    {
                        stoppedSet[handle] = true;
                        StopHandle(sys, handle, "WuWaLiveCrossFx:dispose");
                        ++stopped;
                    }
                }
                for (int i = 0; i < allSpawnedHandles.Count; ++i)
                {
                    int handle = allSpawnedHandles[i];
                    if (handle != 0 && sys != null && !stoppedSet.ContainsKey(handle))
                    {
                        stoppedSet[handle] = true;
                        StopHandle(sys, handle, "WuWaLiveCrossFx:dispose_all");
                        ++stopped;
                    }
                }
                allSpawnedHandles.Clear();
                if (stopped > 0) Trace("CROSS_FX_STOPPED count=" + stopped);
            }
        }

        private sealed class ExprFxEntry
        {
            internal int Handle;
            internal string Path;
            internal object MeshComp;
            internal bool Attached;
            internal int AttachAttempts;
        }

        private static readonly Dictionary<int, ExprFxEntry> exprFxSlots = new Dictionary<int, ExprFxEntry>();

        private static void StopExprFx(int slot, string reason)
        {
            ExprFxEntry entry;
            if (!exprFxSlots.TryGetValue(slot, out entry)) return;
            exprFxSlots.Remove(slot);
            if (entry == null || entry.Handle == 0 || crossFxApi == null) return;
            try
            {
                object sys = crossFxApi.EffectSystemInstance.GetValue(null, null);
                if (sys != null)
                {
                    crossFxApi.StopEffectById.Invoke(sys, new object[] { entry.Handle, reason, true, true });
                    Trace("EXPR_FX_STOP slot=" + slot + " handle=" + entry.Handle + " reason=" + reason);
                }
            }
            catch (Exception error)
            {
                Trace(Describe("EXPR_FX_STOP_FAILED", error) + " slot=" + slot + " handle=" + entry.Handle);
            }
        }

        private static void HandleExprFx(string command)
        {
            try
            {
            if (string.IsNullOrEmpty(command) || !command.StartsWith("FX|", StringComparison.Ordinal)) return;
            string[] parts = command.Split('|');
            if (parts.Length < 3) return;
            int slot;
            if (!int.TryParse(parts[1], System.Globalization.NumberStyles.Integer, System.Globalization.CultureInfo.InvariantCulture, out slot)) return;
            if (slot < -1 || slot >= MaxStudios - FirstActor) return;
            string target = parts[2].Trim();
            Trace("EXPR_FX_CLICK slot=" + slot + " target=" + target);
            if (target == "STOP")
            {
                StopExprFx(slot, "WuWaLiveExprFx:stop");
                return;
            }
            if (!target.StartsWith("/Game/Aki/Effect/", StringComparison.Ordinal))
            {
                Trace("EXPR_FX_REJECTED slot=" + slot + " path=" + target);
                return;
            }
            CrossFxBindings b = crossFxApi;
            if (b == null || b.SpawnEffect == null || b.SkeletalContextCtor == null || b.CompToWorld == null)
            {
                Trace("EXPR_FX_UNAVAILABLE slot=" + slot);
                return;
            }
            object meshComp = null;
            object worldContext = null;
            if (slot == -1)
            {
                meshComp = player.MeshComponent;
                worldContext = ValidObject(player.Actor) ? api.NativeActor(player.Actor) : null;
            }
            else
            {
                StudioActor actor = studios[FirstActor + slot];
                if (actor != null)
                {
                    Player p = actor.TargetPresentation;
                    meshComp = p.MeshComponent;
                    worldContext = actor.Owner;
                }
            }
            if (!ValidObject(meshComp) || !ValidObject(worldContext))
            {
                Trace("EXPR_FX_NO_TARGET slot=" + slot + " path=" + target);
                return;
            }
            StopExprFx(slot, "WuWaLiveExprFx:replace");
            try
            {
                object sys = b.EffectSystemInstance.GetValue(null, null);
                if (sys == null) { Trace("EXPR_FX_NO_SYS slot=" + slot); return; }
                object transform = b.CompToWorld.Invoke(meshComp, null);
                object ctx = b.SkeletalContextCtor.Invoke(new object[] { null, worldContext, false });
                b.SmCtxComp.SetValue(ctx, meshComp);
                if (b.SmCtxSyncTime != null) b.SmCtxSyncTime.SetValue(ctx, false);
                if (b.SmCtxSyncScale != null) b.SmCtxSyncScale.SetValue(ctx, true);
                if (b.CtxSourceObject != null) b.CtxSourceObject.SetValue(ctx, worldContext, null);
                if (b.CtxCreateFromType != null && b.CreateFromAn != null)
                    b.CtxCreateFromType.SetValue(ctx, b.CreateFromAn, null);
                object[] args = new object[]
                {
                    worldContext, transform, target, "[WuWaLiveExprFx]",
                    ctx, b.FightEffectType, null, null, null, false, false
                };
                int handle = (int)b.SpawnEffect.Invoke(sys, args);
                if (handle == 0)
                {
                    args[5] = b.SceneEffectType;
                    handle = (int)b.SpawnEffect.Invoke(sys, args);
                }
                if (handle == 0)
                {
                    Trace("EXPR_FX_ZERO slot=" + slot + " path=" + target);
                    return;
                }
                exprFxSlots[slot] = new ExprFxEntry { Handle = handle, Path = target, MeshComp = meshComp };
                Trace("EXPR_FX_SPAWN_OK slot=" + slot + " handle=" + handle + " path=" + target);
            }
            catch (Exception error)
            {
                Trace(Describe("EXPR_FX_FAILED", error) + " slot=" + slot + " path=" + target);
            }
            }
            catch (Exception outer)
            {
                Trace("EXPR_FX_OUTER " + outer.ToString().Replace('\r', ' ').Replace('\n', ' '));
            }
        }

        private static void TickExprFx()
        {
            if (exprFxSlots.Count == 0) return;
            CrossFxBindings b = crossFxApi;
            if (b == null || b.GetEffectActor == null || b.ExtIsValid == null
                || b.ExtAttachToComponent == null || b.KeepRelativeRule == null) return;
            object sys = null;
            try { sys = b.EffectSystemInstance.GetValue(null, null); } catch { return; }
            if (sys == null) return;
            if (b.HeadNameObj == null && b.FNameFromStringCtor != null)
                b.HeadNameObj = b.FNameFromStringCtor.Invoke(new object[] { "Bip001Head" });
            if (b.HeadNameObj == null) return;
            List<int> drop = null;
            foreach (var kv in exprFxSlots)
            {
                ExprFxEntry entry = kv.Value;
                if (entry == null || entry.Handle == 0 || !ValidObject(entry.MeshComp))
                {
                    if (drop == null) drop = new List<int>();
                    drop.Add(kv.Key);
                    continue;
                }
                if (entry.Attached) continue;
                if (entry.AttachAttempts >= 60)
                {
                    if (drop == null) drop = new List<int>();
                    drop.Add(kv.Key);
                    Trace("EXPR_FX_ATTACH_TIMEOUT slot=" + kv.Key + " handle=" + entry.Handle);
                    continue;
                }
                entry.AttachAttempts++;
                try
                {
                    object oneOf = b.GetEffectActor.Invoke(sys, new object[] { entry.Handle });
                    if (oneOf != null && (bool)b.ExtIsValid.Invoke(null, new[] { oneOf }))
                    {
                        object attached = b.ExtAttachToComponent.Invoke(null, new object[] {
                            oneOf, entry.MeshComp, b.HeadNameObj,
                            b.KeepRelativeRule, b.KeepRelativeRule, b.KeepRelativeRule, false
                        });
                        if (attached is bool && !(bool)attached) continue;
                        if (b.ExtSetActorRelativeTransform != null && b.QuatCtor != null
                            && b.VecDoubleCtor != null && b.VecFloatCtor != null
                            && b.TransformDoubleCtor != null && b.HitResultType != null)
                        {
                            object fq = b.QuatCtor.Invoke(new object[] { 0f, 0f, 0f, 1f });
                            object fv = b.VecDoubleCtor.Invoke(new object[] { 0.0, 0.0, 0.0 });
                            object fs = b.VecFloatCtor.Invoke(new object[] { 1f, 1f, 1f });
                            object relTf = b.TransformDoubleCtor.Invoke(new[] { fq, fv, fs });
                            object hitResult = Activator.CreateInstance(b.HitResultType);
                            b.ExtSetActorRelativeTransform.Invoke(null, new object[] { oneOf, relTf, false, hitResult, true });
                        }
                        entry.Attached = true;
                        Trace("EXPR_FX_ATTACH_OK slot=" + kv.Key + " handle=" + entry.Handle + " sock=Bip001Head");
                    }
                }
                catch (Exception error)
                {
                    entry.AttachAttempts = 60;
                    Trace(Describe("EXPR_FX_ATTACH_FAILED", error) + " slot=" + kv.Key + " handle=" + entry.Handle);
                }
            }
            if (drop != null)
                for (int i = 0; i < drop.Count; ++i)
                    StopExprFx(drop[i], "WuWaLiveExprFx:target_lost");
        }
    }
}
