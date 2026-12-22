using System;
using System.Collections.Generic;
using System.Globalization;
using System.Reflection;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        private static CrossPhysicsBindings crossPhysicsApi;
        private static string crossPhysicsStatus = "UNBOUND";

        public static string CrossPhysicsBindingStatus() { return crossPhysicsStatus; }

        private static void BindCrossPhysics(Assembly game, Assembly engine)
        {
            crossPhysicsApi = null;
            try
            {
                crossPhysicsApi = new CrossPhysicsBindings(game, engine);
                crossPhysicsStatus = "PASS";
            }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                crossPhysicsStatus = Describe("CROSS_PHYSICS_BIND_FAILED", error);
            }
        }

        private sealed class CrossPhysicsBindings
        {
            internal readonly Type ActorType;
            internal readonly PropertyInfo ActorEnabled, ActorSkipFrame, ClothDisabled, KuroCloth, ClothWeight;
            internal readonly PropertyInfo ExtraFreeze, ExtraLock;
            internal readonly MethodInfo PostInstance, PostDisabled, SetPostDisabled, Suspended, Resume, Suspend, Curve;
            internal readonly ConstructorInfo Name;

            internal CrossPhysicsBindings(Assembly game, Assembly engine)
            {
                ActorType = game.GetType("TsBaseCharacter", true);
                Type mesh = BoneType(engine, "USkeletalMeshComponent");
                Type instance = BoneType(engine, "UAnimInstance");
                Type kuro = BoneType(engine, "UKuroAnimInstance");
                Type name = BoneType(engine, "FName");
                ActorEnabled = BoneProperty(ActorType, "PhysicsClothSimulateEnable", typeof(bool), true);
                ActorSkipFrame = BoneProperty(ActorType, "PhysicsClothSimulateDisableOneFrame", typeof(bool), true);
                ClothDisabled = BoneProperty(mesh, "bDisableClothSimulation", typeof(bool), true);
                KuroCloth = BoneProperty(mesh, "bEnableKuroClothSimulation", typeof(bool), false);
                ClothWeight = BoneProperty(mesh, "ClothBlendWeight", typeof(float), true);
                ExtraFreeze = BoneProperty(kuro, "bExtraFollowFreeze", typeof(bool), true);
                ExtraLock = BoneProperty(kuro, "bExtraFollowLockWorldTransform", typeof(bool), true);
                PostInstance = BoneMethod(mesh, "GetPostProcessInstance", instance);
                PostDisabled = BoneMethod(mesh, "GetDisablePostProcessBlueprint", typeof(bool));
                SetPostDisabled = BoneMethod(mesh, "SetDisablePostProcessBlueprint", typeof(void), typeof(bool));
                Suspended = BoneMethod(mesh, "IsClothingSimulationSuspended", typeof(bool));
                Resume = BoneMethod(mesh, "ResumeClothingSimulation", typeof(void));
                Suspend = BoneMethod(mesh, "SuspendClothingSimulation", typeof(void));
                Curve = BoneMethod(instance, "GetCurveValue", typeof(float), name);
                Name = name.GetConstructor(new[] { typeof(string) });
                if (Name == null) throw new MissingMethodException(name.FullName, ".ctor(string)");
            }
        }

        private sealed class CrossPhysicsState
        {
            private readonly CrossPhysicsBindings binding;
            private readonly Player target;
            private readonly object mesh, actor;
            private readonly IntPtr meshPointer, actorPointer;
            private readonly object[] curves;
            private readonly List<PhysicsBool> booleans = new List<PhysicsBool>();
            private bool active, postOwned, postWasDisabled, kuroOwned, wasSuspended;
            private float oldWeight;
            private long activatedAt, nextLog;
            private int logs;

            private sealed class PhysicsBool
            {
                internal object Owner;
                internal IntPtr Pointer;
                internal PropertyInfo Property;
                internal bool Original, Desired;
            }

            internal CrossPhysicsState(CrossPhysicsBindings binding, Player target)
            {
                this.binding = binding;
                this.target = target;
                mesh = target.MeshComponent;
                actor = api.NativeActor(target.Actor);
                meshPointer = api.NativePointer(mesh);
                actorPointer = ValidObject(actor) ? api.NativePointer(actor) : IntPtr.Zero;
                // FName construction invokes the real engine. BindCrossPhysics only verifies
                // signatures and must also work in the offline reflection environment.
                curves = new[] { binding.Name.Invoke(new object[] { "Kawaii_alpha_chazhi" }),
                    binding.Name.Invoke(new object[] { "Kawaii_alpha_jianxin" }) };
                Log("BEFORE_IDLE_END", 0);
            }

            private void Own(object owner, PropertyInfo property, bool desired)
            {
                if (!property.DeclaringType.IsInstanceOfType(owner) || !ValidObject(owner)) return;
                var change = new PhysicsBool {
                    Owner = owner, Pointer = api.NativePointer(owner), Property = property,
                    Original = (bool)property.GetValue(owner, null), Desired = desired
                };
                booleans.Add(change);
                if (change.Original != desired) property.SetValue(owner, desired, null);
            }

            internal void Maintain(bool idleEnded, long generation)
            {
                if (!TargetMatches(target) || api.NativePointer(mesh) != meshPointer) return;
                if (!active)
                {
                    if (!idleEnded || generation == 0) return;
                    // Notify end callbacks first restore the game's own state. Our restoration
                    // baseline is taken afterwards, not from a half-finished original performance.
                    Log("AFTER_IDLE_END", generation);
                    active = true;
                    activatedAt = clockMs();
                    object post = binding.PostInstance.Invoke(mesh, null);
                    if (ValidObject(post))
                    {
                        postWasDisabled = (bool)binding.PostDisabled.Invoke(mesh, null);
                        postOwned = true;
                        if (postWasDisabled)
                        {
                            binding.SetPostDisabled.Invoke(mesh, new object[] { false });
                        }
                        if (binding.ActorType.IsInstanceOfType(actor) && api.NativePointer(actor) == actorPointer)
                        {
                            Own(actor, binding.ActorEnabled, true);
                            Own(actor, binding.ActorSkipFrame, false);
                        }
                    }
                    // Only resume a solver already configured/enabled on this target. Kawaii
                    // post-process simulation and Kuro cloth are independent systems.
                    if ((bool)binding.KuroCloth.GetValue(mesh, null))
                    {
                        kuroOwned = true;
                        Own(mesh, binding.ClothDisabled, false);
                        oldWeight = (float)binding.ClothWeight.GetValue(mesh, null);
                        if (oldWeight != 1f)
                        {
                            binding.ClothWeight.SetValue(mesh, 1f, null);
                        }
                        if ((bool)binding.Suspended.Invoke(mesh, null))
                        {
                            wasSuspended = true;
                            binding.Resume.Invoke(mesh, null);
                        }
                    }
                    Own(target.Animation, binding.ExtraFreeze, false);
                    Own(target.Animation, binding.ExtraLock, false);
                    object other = api.MeshAnimation(mesh);
                    if (!SameObject(other, target.Animation))
                    {
                        Own(other, binding.ExtraFreeze, false);
                        Own(other, binding.ExtraLock, false);
                    }
                    crossApi.RegisterPhysicsProbes(mesh, generation);
                    Log("ACTIVE", generation);
                    nextLog = activatedAt + 500;
                }
                foreach (var change in booleans)
                    if (ValidObject(change.Owner) && api.NativePointer(change.Owner) == change.Pointer
                        && (bool)change.Property.GetValue(change.Owner, null) != change.Desired)
                        change.Property.SetValue(change.Owner, change.Desired, null);
                if (postOwned && (bool)binding.PostDisabled.Invoke(mesh, null))
                    binding.SetPostDisabled.Invoke(mesh, new object[] { false });
                if (kuroOwned && (bool)binding.KuroCloth.GetValue(mesh, null))
                {
                    if ((float)binding.ClothWeight.GetValue(mesh, null) != 1f)
                        binding.ClothWeight.SetValue(mesh, 1f, null);
                    if ((bool)binding.Suspended.Invoke(mesh, null)) binding.Resume.Invoke(mesh, null);
                }
                if (logs < 4 && clockMs() >= nextLog)
                {
                    ++logs;
                    Log("SAMPLE", generation);
                    nextLog = activatedAt + (logs == 1 ? 2000 : logs == 2 ? 5000 : 10000);
                }
            }

            private void Log(string stage, long generation)
            {
                object post = binding.PostInstance.Invoke(mesh, null);
                string actorState = binding.ActorType.IsInstanceOfType(actor) && ValidObject(actor)
                    ? " actor_enabled=" + binding.ActorEnabled.GetValue(actor, null)
                        + " actor_skip=" + binding.ActorSkipFrame.GetValue(actor, null) : " actor_cloth=UNAVAILABLE";
                string curveState = ValidObject(post)
                    ? " post_class=" + api.NativeClassPath(post)
                        + " curve_chazhi=" + Convert.ToSingle(binding.Curve.Invoke(post, new[] { curves[0] })).ToString("F3", CultureInfo.InvariantCulture)
                        + " curve_jianxin=" + Convert.ToSingle(binding.Curve.Invoke(post, new[] { curves[1] })).ToString("F3", CultureInfo.InvariantCulture)
                    : " post=UNAVAILABLE";
                Trace("CROSS_PHYSICS stage=" + stage + " role=" + target.Role
                    + " post_disabled=" + binding.PostDisabled.Invoke(mesh, null)
                    + " kuro_enabled=" + binding.KuroCloth.GetValue(mesh, null)
                    + " cloth_disabled=" + binding.ClothDisabled.GetValue(mesh, null)
                    + " suspended=" + binding.Suspended.Invoke(mesh, null)
                    + " cloth_weight=" + Convert.ToSingle(binding.ClothWeight.GetValue(mesh, null)).ToString("F3", CultureInfo.InvariantCulture)
                    + actorState + curveState
                    + " probe_samples=" + crossControl(15, generation)
                    + " probe_valid_bones=" + crossControl(18, generation)
                    + " aux_local_delta_mdeg=" + crossControl(16, generation)
                    + " aux_peak_bone=" + crossControl(17, generation)
                    + " soft_writes=" + crossControl(26, generation)
                    + " soft_steps=" + crossControl(27, generation)
                    + " soft_frames=" + crossControl(28, generation)
                    + " contacts=" + crossControl(23, generation)
                    + " residual_contacts=" + crossControl(33, generation)
                    + " fallbacks=" + crossControl(24, generation)
                    + " resets=" + crossControl(25, generation)
                    + " reset_dt=" + crossControl(29, generation)
                    + " reset_move=" + crossControl(30, generation)
                    + " reset_rot=" + crossControl(31, generation)
                    + " reset_epoch=" + crossControl(32, generation)
                    + " dt_ms=" + (cross == null ? "-" : cross.SoftDeltaMs.ToString("F3", CultureInfo.InvariantCulture)));
            }

            internal void Restore()
            {
                if (!active) return;
                // A role switch may retire the target while its objects are still alive.
                // Restore those original objects, never the newly selected character.
                try
                {
                    RestoreBooleans(booleans.Count - 1);
                }
                finally
                {
                    if (ValidObject(mesh) && api.NativePointer(mesh) == meshPointer)
                    {
                        try
                        {
                            if (kuroOwned)
                            {
                                try { binding.ClothWeight.SetValue(mesh, oldWeight, null); }
                                finally
                                {
                                    if (wasSuspended) binding.Suspend.Invoke(mesh, null);
                                    else if ((bool)binding.Suspended.Invoke(mesh, null)) binding.Resume.Invoke(mesh, null);
                                }
                            }
                        }
                        finally
                        {
                            if (postOwned) binding.SetPostDisabled.Invoke(mesh, new object[] { postWasDisabled });
                        }
                    }
                    active = false;
                }
            }

            private void RestoreBooleans(int index)
            {
                if (index < 0) return;
                var change = booleans[index];
                try
                {
                    if (ValidObject(change.Owner) && api.NativePointer(change.Owner) == change.Pointer)
                        change.Property.SetValue(change.Owner, change.Original, null);
                }
                finally { RestoreBooleans(index - 1); }
            }
        }
    }
}
