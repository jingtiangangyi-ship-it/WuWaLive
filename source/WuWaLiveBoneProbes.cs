using System;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate long PollBoneProbeFn(out int mode, out int unloading);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void ReportBoneProbeFn(long sequence, int bindings, int meshValid, int active, IntPtr status, IntPtr detail);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void ReportNativeTargetFn(IntPtr mesh, IntPtr asset, int spine, int arm, int thigh);

        private static readonly object boneProbeLock = new object();
        private static PollBoneProbeFn pollBoneProbe;
        private static ReportBoneProbeFn reportBoneProbe;
        private static ReportNativeTargetFn reportNativeTarget;
        private static BoneNames boneNames;
        private static IkBindings ikProbe;
        private static string nativeBindingError, ikBindingError;
        private static long boneProbeSequence, reportedProbeSequence;
        private static bool boneProbePlayerReady, boneProbeDirty = true, lastProbeMeshValid;
        private static int boneProbeThread;
        private static IkSession boneProbe;
        private static string boneProbeStatus = "OFF", boneProbeDetail;
        private static IntPtr nativeMesh, nativeAsset;

        public static void InitializeBoneProbes(IntPtr poll, IntPtr report, IntPtr target)
        {
            lock (boneProbeLock)
            {
                pollBoneProbe = (PollBoneProbeFn)Marshal.GetDelegateForFunctionPointer(poll, typeof(PollBoneProbeFn));
                reportBoneProbe = (ReportBoneProbeFn)Marshal.GetDelegateForFunctionPointer(report, typeof(ReportBoneProbeFn));
                reportNativeTarget = (ReportNativeTargetFn)Marshal.GetDelegateForFunctionPointer(target, typeof(ReportNativeTargetFn));
                boneProbeSequence = 0;
                boneProbeDirty = true;
            }
        }

        // Native callers use this entry only on the player update thread.
        public static void ShutdownBoneProbes()
        {
            lock (boneProbeLock)
            {
                if (pollBoneProbe == null) return;
                ClearNativeTarget();
                int mode, unloading;
                boneProbeSequence = pollBoneProbe(out mode, out unloading);
                boneProbePlayerReady = false;
                bool restored = StopBoneProbe("UNLOAD");
                PublishBoneProbe(false);
                if (restored)
                {
                    pollBoneProbe = null;
                    reportBoneProbe = null;
                    reportNativeTarget = null;
                }
            }
        }

        public static string BoneProbeBindingStatus()
        {
            return boneNames != null && ikProbe != null ? "PASS NATIVE/IK" :
                (nativeBindingError ?? "") + (ikBindingError ?? "");
        }

        private static void BindBoneProbes(Assembly engine)
        {
            boneNames = null;
            ikProbe = null;
            nativeBindingError = ikBindingError = null;
            try { boneNames = new BoneNames(engine); }
            catch (Exception error) { nativeBindingError = Describe("BONE_INDEX_UNAVAILABLE", error); }
            if (boneNames != null)
            {
                if (api.LegacyIkStatus != "PASS") ikBindingError = api.LegacyIkStatus;
                else
                {
                    try { ikProbe = new IkBindings(engine, boneNames); }
                    catch (Exception error) { ikBindingError = Describe("IK_UNAVAILABLE", error); }
                }
            }
            SetBoneProbeStatus(ikProbe == null ? "IK_UNAVAILABLE" : "OFF", ikBindingError ?? nativeBindingError);
            boneProbeDirty = true;
        }

        private static void SyncNativeTarget()
        {
            if (reportNativeTarget == null) return;
            IntPtr mesh = api.NativePointer(player.MeshComponent), asset = api.NativePointer(player.Mesh);
            if (mesh == nativeMesh && asset == nativeAsset) return;
            int spine = -1, arm = -1, thigh = -1;
            if (boneNames != null)
            {
                try
                {
                    spine = boneNames.Index(player.MeshComponent, "Bip001Spine2");
                    arm = boneNames.Index(player.MeshComponent, "Bip001RUpperArm");
                    thigh = boneNames.Index(player.MeshComponent, "Bip001RThigh");
                }
                catch (Exception error) { Trace(Describe("[NativeBone] INDEX_FAILED", error)); }
            }
            nativeMesh = mesh;
            nativeAsset = asset;
            reportNativeTarget(mesh, asset, spine, arm, thigh);
        }

        private static void ClearNativeTarget()
        {
            if (nativeMesh == IntPtr.Zero && nativeAsset == IntPtr.Zero) return;
            nativeMesh = nativeAsset = IntPtr.Zero;
            if (reportNativeTarget != null) reportNativeTarget(IntPtr.Zero, IntPtr.Zero, -1, -1, -1);
        }

        private static void TickBoneProbe(object self)
        {
            if (pollBoneProbe == null) return;
            bool current = self != null && ReferenceEquals(self, player.Self);
            int thread = Thread.CurrentThread.ManagedThreadId;
            if (!current && (boneProbe == null || thread != boneProbeThread)) return;
            lock (boneProbeLock)
            {
                if (pollBoneProbe == null) return;
                try
                {
                    int mode, unloading;
                    long sequence = pollBoneProbe(out mode, out unloading);
                    if (unloading != 0)
                    {
                        ShutdownBoneProbes();
                        return;
                    }
                    if (!current)
                    {
                        if (mode == 0 && sequence != boneProbeSequence)
                        {
                            boneProbeSequence = sequence;
                            if (!StopBoneProbe("STOP")) boneProbeSequence = sequence - 1;
                            PublishBoneProbe(boneProbePlayerReady);
                        }
                        return;
                    }

                    boneProbeThread = thread;
                    if (boneProbePlayerReady) SyncNativeTarget();
                    if (boneProbe != null && !boneProbe.Matches(player))
                    {
                        if (StopBoneProbe("IDENTITY_CHANGED")) boneProbeSequence = sequence;
                        PublishBoneProbe(boneProbePlayerReady);
                        return;
                    }
                    if (sequence != boneProbeSequence)
                    {
                        if (!StopBoneProbe("SWITCH_OR_STOP"))
                        {
                            PublishBoneProbe(boneProbePlayerReady);
                            return;
                        }
                        boneProbeSequence = sequence;
                        if (boneProbePlayerReady && mode >= 1 && mode <= 3 && ikProbe != null)
                        {
                            boneProbe = new IkSession(player, mode);
                            boneProbe.Start();
                            SetBoneProbeStatus("ACTIVE", null);
                        }
                    }
                    if (boneProbe != null) boneProbe.Tick();
                    PublishBoneProbe(boneProbePlayerReady);
                }
                catch (Exception error)
                {
                    string detail = Describe("IK", error);
                    Trace("[BoneProbe] " + detail);
                    StopBoneProbe("ERROR");
                    SetBoneProbeStatus(boneProbe == null ? "IK_ERROR" : "RESTORE_FAILED", detail);
                    PublishBoneProbe(boneProbePlayerReady);
                }
            }
        }

        private static bool StopBoneProbe(string reason)
        {
            if (boneProbe == null) return true;
            try
            {
                bool restored = boneProbe.Restore();
                boneProbe = null;
                SetBoneProbeStatus(restored ? "RESTORED" : "OWNER_GONE", reason);
                Trace("[BoneProbe] " + boneProbeStatus + " " + reason);
                return true;
            }
            catch (Exception error)
            {
                string detail = Describe(reason, error);
                if (boneProbeStatus != "RESTORE_FAILED" || boneProbeDetail != detail)
                    Trace("[BoneProbe] RESTORE_FAILED " + detail);
                SetBoneProbeStatus("RESTORE_FAILED", detail);
                return false;
            }
        }

        private static void ResetBoneProbe(string reason)
        {
            if (pollBoneProbe == null) return;
            lock (boneProbeLock)
            {
                if (pollBoneProbe == null) return;
                boneProbePlayerReady = false;
                ClearNativeTarget();
                int mode, unloading;
                long sequence = pollBoneProbe(out mode, out unloading);
                boneProbeSequence = StopBoneProbe(reason) ? sequence : sequence - 1;
                PublishBoneProbe(false);
            }
        }

        private static void SetBoneProbePlayerReady(bool ready)
        {
            if (!ready && boneProbePlayerReady) ResetBoneProbe("MODULE_UNAVAILABLE");
            boneProbePlayerReady = ready;
        }

        private static void SetBoneProbeStatus(string value, string detail)
        {
            if (boneProbeStatus == value && boneProbeDetail == detail) return;
            boneProbeStatus = value;
            boneProbeDetail = detail;
            boneProbeDirty = true;
        }

        private static void PublishBoneProbe(bool meshValid)
        {
            if (reportBoneProbe == null || (!boneProbeDirty && meshValid == lastProbeMeshValid
                && boneProbeSequence == reportedProbeSequence)) return;
            boneProbeDirty = false;
            lastProbeMeshValid = meshValid;
            reportedProbeSequence = boneProbeSequence;
            reportBoneProbe(boneProbeSequence, ikProbe == null ? 0 : 1, meshValid ? 1 : 0,
                boneProbe == null ? 0 : boneProbe.Mode, buffers.Write(7, boneProbeStatus), buffers.Write(8, boneProbeDetail));
        }

        private sealed class IkSession
        {
            internal readonly int Mode;
            private readonly Player owner;
            private readonly IntPtr mesh, component, anim, meshAnim;
            private readonly IkBindings ik = ikProbe;
            private object animation, logic, scratch;
            private IntPtr logicPointer;
            private PropertyInfo hand;
            private object savedLocation, savedRotation, lastRotation, liftLocation, liftRotation;
            private float savedAlpha;
            private bool written;

            internal IkSession(Player current, int mode)
            {
                owner = current;
                Mode = mode;
                mesh = api.NativePointer(owner.Mesh);
                component = api.NativePointer(owner.MeshComponent);
                anim = api.NativePointer(owner.Animation);
                object meshAnimation = api.MeshAnimation(owner.MeshComponent);
                meshAnim = meshAnimation == null ? IntPtr.Zero : api.NativePointer(meshAnimation);
            }

            private static bool SameHandle(object value, IntPtr pointer)
            {
                return pointer != IntPtr.Zero && ValidObject(value) && api.NativePointer(value) == pointer;
            }

            internal bool Matches(Player current)
            {
                return ReferenceEquals(current.Self, owner.Self) && ReferenceEquals(current.Entity, owner.Entity)
                    && current.Role == owner.Role && current.Skin == owner.Skin && current.Model == owner.Model
                    && SameHandle(current.MeshComponent, component) && SameHandle(current.Animation, anim)
                    && SameHandle(api.SkeletalMesh(current.MeshComponent), mesh)
                    && (meshAnim == IntPtr.Zero || SameHandle(api.MeshAnimation(current.MeshComponent), meshAnim));
            }

            internal void Start()
            {
                if (!Matches(player)) throw new InvalidOperationException("PLAYER_IDENTITY");
                animation = owner.Animation;
                if (!ik.Logic.DeclaringType.IsInstanceOfType(animation)) animation = api.MeshAnimation(owner.MeshComponent);
                if (!ik.Logic.DeclaringType.IsInstanceOfType(animation))
                    throw new InvalidOperationException("IK_ANIM_UNAVAILABLE");
                logic = ik.Logic.GetValue(animation, null);
                if (!ValidObject(logic)) throw new InvalidOperationException("LOGIC_PARAMS_UNAVAILABLE");
                logicPointer = api.NativePointer(logic);
                bool right = Mode == 2 || (Mode == 3 &&
                    (float)ik.Alpha.GetValue(ik.Right.GetValue(logic, null), null) >
                    (float)ik.Alpha.GetValue(ik.Left.GetValue(logic, null), null));
                hand = right ? ik.Right : ik.Left;
                object target = hand.GetValue(logic, null);
                savedLocation = ik.Location.GetValue(target, null);
                savedRotation = ik.Rotation.GetValue(target, null);
                savedAlpha = (float)ik.Alpha.GetValue(target, null);
                if (Mode != 3) ik.CalibrateLift(owner, right, out liftLocation, out liftRotation);
                scratch = ik.Target.New();
            }

            internal void Tick()
            {
                if (!SameHandle(ik.Logic.GetValue(animation, null), logicPointer))
                    throw new InvalidOperationException("LOGIC_PARAMS_CHANGED");
                if (Mode != 3)
                {
                    Write(liftLocation, liftRotation, 1f);
                    return;
                }
                object target = hand.GetValue(logic, null);
                object rotation = ik.Rotation.GetValue(target, null);
                if (lastRotation == null || !ik.Quat.Read(rotation).Equivalent(ik.Quat.Read(lastRotation)))
                    savedRotation = rotation;
                savedLocation = ik.Location.GetValue(target, null);
                savedAlpha = (float)ik.Alpha.GetValue(target, null);
                lastRotation = ik.Quat.Box(ik.Quat.Read(savedRotation).Multiply(Rotation.WristTurn).Unit());
                Write(savedLocation, lastRotation, savedAlpha);
            }

            private void Write(object location, object rotation, float alpha)
            {
                ik.Location.SetValue(scratch, location, null);
                ik.Rotation.SetValue(scratch, rotation, null);
                ik.Alpha.SetValue(scratch, alpha, null);
                written = true;
                hand.SetValue(logic, scratch, null);
            }

            internal bool Restore()
            {
                bool restored = true;
                if (written)
                {
                    restored = SameHandle(logic, logicPointer);
                    if (restored)
                    {
                        if (Mode != 3) Write(savedLocation, savedRotation, savedAlpha);
                        else
                        {
                            object current = hand.GetValue(logic, null);
                            if (ik.Quat.Read(ik.Rotation.GetValue(current, null)).Equivalent(ik.Quat.Read(lastRotation)))
                                Write(ik.Location.GetValue(current, null), savedRotation, (float)ik.Alpha.GetValue(current, null));
                        }
                    }
                    written = false;
                }
                if (scratch != null)
                {
                    ik.Target.Dispose.Invoke(scratch, null);
                    scratch = null;
                }
                return restored;
            }
        }

        private struct Rotation
        {
            internal readonly double X, Y, Z, W;
            internal static readonly Rotation WristTurn = new Rotation(Math.Sin(Math.PI / 9), 0, 0, Math.Cos(Math.PI / 9));

            internal Rotation(double x, double y, double z, double w) { X = x; Y = y; Z = z; W = w; }

            internal Rotation Unit()
            {
                double norm = Math.Sqrt(X * X + Y * Y + Z * Z + W * W);
                if (!(norm > 0) || double.IsInfinity(norm)) throw new InvalidOperationException("INVALID_QUATERNION");
                return new Rotation(X / norm, Y / norm, Z / norm, W / norm);
            }

            internal Rotation InverseUnit() { Rotation q = Unit(); return new Rotation(-q.X, -q.Y, -q.Z, q.W); }

            internal Rotation Multiply(Rotation q)
            {
                return new Rotation(W * q.X + X * q.W + Y * q.Z - Z * q.Y, W * q.Y - X * q.Z + Y * q.W + Z * q.X,
                    W * q.Z + X * q.Y - Y * q.X + Z * q.W, W * q.W - X * q.X - Y * q.Y - Z * q.Z);
            }

            internal Coordinates Rotate(Coordinates value)
            {
                Rotation q = Multiply(new Rotation(value.X, value.Y, value.Z, 0)).Multiply(InverseUnit());
                return new Coordinates(q.X, q.Y, q.Z);
            }

            internal bool Equivalent(Rotation other)
            {
                Rotation a = Unit(), b = other.Unit();
                return Math.Abs(a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W) > 0.9999999;
            }
        }

        private static Coordinates Add(Coordinates a, Coordinates b) { return new Coordinates(a.X + b.X, a.Y + b.Y, a.Z + b.Z); }
        private static Coordinates Subtract(Coordinates a, Coordinates b) { return Add(a, Scale(b, -1)); }
        private static Coordinates Scale(Coordinates a, double scale) { return new Coordinates(a.X * scale, a.Y * scale, a.Z * scale); }
        private static double Dot(Coordinates a, Coordinates b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
        private static Coordinates Cross(Coordinates a, Coordinates b)
        {
            return new Coordinates(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X);
        }

        private static Coordinates BoneUnit(Coordinates value)
        {
            double norm = Math.Sqrt(Dot(value, value));
            if (!(norm > 0.01) || double.IsInfinity(norm)) throw new InvalidOperationException("IK_AXES_UNAVAILABLE");
            return Scale(value, 1 / norm);
        }

        private static Type BoneType(Assembly engine, string name) { return engine.GetType("UnrealEngine." + name, true); }

        private const BindingFlags ProbeMembers = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;

        private static FieldInfo BoneField(Type owner, string name, Type value)
        {
            FieldInfo member = owner.GetField(name, ProbeMembers);
            if (member == null || member.FieldType != value) throw new MissingFieldException(owner.FullName, name);
            return member;
        }

        private static PropertyInfo BoneProperty(Type owner, string name, Type value, bool write)
        {
            PropertyInfo member = owner.GetProperty(name, ProbeMembers | BindingFlags.ExactBinding, null, value, Type.EmptyTypes, null);
            if (member == null || !member.CanRead || (write && !member.CanWrite))
                throw new MissingMemberException(owner.FullName, name);
            return member;
        }

        private static MethodInfo BoneMethod(Type owner, string name, Type result, params Type[] args)
        {
            MethodInfo member = owner.GetMethod(name, ProbeMembers | BindingFlags.ExactBinding, null, args, null);
            if (member == null || member.ReturnType != result) throw new MissingMethodException(owner.FullName, name);
            return member;
        }

        private sealed class ProbeConstructor
        {
            private readonly ConstructorInfo method;
            internal readonly MethodInfo Dispose;
            internal ProbeConstructor(Type type, bool disposable, params Type[] args)
            {
                method = type.GetConstructor(args);
                if (method == null) throw new MissingMethodException(type.FullName, ".ctor");
                if (disposable) Dispose = BoneMethod(type, "Dispose", typeof(void));
            }
            internal object New(params object[] args) { return method.Invoke(args); }
        }

        private sealed class QuatBindings
        {
            private readonly FieldInfo x, y, z, w;
            private readonly ProbeConstructor ctor;
            internal QuatBindings(Type type)
            {
                x = BoneField(type, "X", typeof(float));
                y = BoneField(type, "Y", typeof(float));
                z = BoneField(type, "Z", typeof(float));
                w = BoneField(type, "W", typeof(float));
                ctor = new ProbeConstructor(type, false, typeof(float), typeof(float), typeof(float), typeof(float));
            }
            internal Rotation Read(object value)
            {
                return new Rotation((float)x.GetValue(value), (float)y.GetValue(value), (float)z.GetValue(value), (float)w.GetValue(value));
            }
            internal object Box(Rotation q) { return ctor.New((float)q.X, (float)q.Y, (float)q.Z, (float)q.W); }
        }

        private sealed class BoneNames
        {
            private readonly ProbeConstructor name;
            private readonly MethodInfo index;
            internal readonly Type MeshType;
            internal BoneNames(Assembly engine)
            {
                Type nameType = BoneType(engine, "FName");
                MeshType = BoneType(engine, "USkeletalMeshComponent");
                name = new ProbeConstructor(nameType, false, typeof(string));
                index = BoneMethod(MeshType, "GetBoneIndex", typeof(int), nameType);
            }
            internal int Index(object mesh, string bone) { return (int)index.Invoke(mesh, new[] { name.New(bone) }); }
        }

        private sealed class IkBindings
        {
            internal readonly PropertyInfo Logic, Left, Right, Location, Rotation, Alpha;
            internal readonly ProbeConstructor Target;
            internal readonly QuatBindings Quat;
            private readonly ProbeConstructor vectorCtor;
            private readonly MethodInfo boneTransform, componentToWorld;
            private readonly FieldInfo translation, rotation, scale, x, y, z;
            private readonly BoneNames bones;

            internal IkBindings(Assembly engine, BoneNames names)
            {
                bones = names;
                Type logic = BoneType(engine, "UAbpLogicParams"), target = BoneType(engine, "FIKTarget");
                Type vector = BoneType(engine, "FVector"), quat = BoneType(engine, "FQuat"), transform = BoneType(engine, "FTransform");
                Logic = BoneProperty(BoneType(engine, "UKuroAnimInstanceChar"), "LogicParams", logic, false);
                Left = BoneProperty(logic, "LeftHandIKTargetCS", target, true);
                Right = BoneProperty(logic, "RightHandIKTargetCS", target, true);
                Location = BoneProperty(target, "Location", vector, true);
                Rotation = BoneProperty(target, "Rotation", quat, true);
                Alpha = BoneProperty(target, "Alpha", typeof(float), true);
                Target = new ProbeConstructor(target, true);
                vectorCtor = new ProbeConstructor(vector, false, typeof(float), typeof(float), typeof(float));
                Quat = new QuatBindings(quat);
                boneTransform = BoneMethod(bones.MeshType, "GetBoneTransform", transform, typeof(int));
                componentToWorld = BoneMethod(bones.MeshType, "K2_GetComponentToWorld", transform);
                translation = BoneField(transform, "Translation", vector);
                rotation = BoneField(transform, "Rotation", quat);
                scale = BoneField(transform, "Scale3D", vector);
                x = BoneField(vector, "X", typeof(float));
                y = BoneField(vector, "Y", typeof(float));
                z = BoneField(vector, "Z", typeof(float));
            }

            private Coordinates Vector(object value) { return new Coordinates((float)x.GetValue(value), (float)y.GetValue(value), (float)z.GetValue(value)); }
            private object Transform(object mesh, int index) { return boneTransform.Invoke(mesh, new object[] { index }); }

            private object Transform(object mesh, string name)
            {
                int index = bones.Index(mesh, name);
                if (index < 0) throw new InvalidOperationException("BONE_UNAVAILABLE: " + name);
                return Transform(mesh, index);
            }

            internal void CalibrateLift(Player player, bool right, out object location, out object handRotation)
            {
                object mesh = player.MeshComponent;
                object leftHand = Transform(mesh, "Bip001LHand"), rightHand = Transform(mesh, "Bip001RHand");
                Coordinates left = Vector(translation.GetValue(leftHand)), rightSide = Vector(translation.GetValue(rightHand));
                Coordinates pelvis = Vector(translation.GetValue(Transform(mesh, "Bip001Pelvis")));
                Coordinates head = Vector(translation.GetValue(Transform(mesh, "Bip001Head")));
                Coordinates up = BoneUnit(Subtract(head, pelvis));
                int leftArm = bones.Index(mesh, "Bip001LUpperArm"), rightArm = bones.Index(mesh, "Bip001RUpperArm");
                Coordinates lateral = leftArm >= 0 && rightArm >= 0 ?
                    Subtract(Vector(translation.GetValue(Transform(mesh, rightArm))), Vector(translation.GetValue(Transform(mesh, leftArm)))) :
                    Subtract(rightSide, left);
                lateral = BoneUnit(Subtract(lateral, Scale(up, Dot(lateral, up))));
                Coordinates forward = BoneUnit(Cross(lateral, up));
                Coordinates actorForward = BoneUnit(api.ReadVector(api.ActorForward(player.Actor)));
                if (Dot(forward, actorForward) < 0) forward = Scale(forward, -1);

                object component = componentToWorld.Invoke(mesh, null);
                Rotation worldToComponent = Quat.Read(rotation.GetValue(component)).InverseUnit();
                Coordinates size = Vector(scale.GetValue(component));
                if (!size.IsFinite || Math.Abs(size.X) < 0.0001 || Math.Abs(size.Y) < 0.0001 || Math.Abs(size.Z) < 0.0001)
                    throw new InvalidOperationException("IK_COMPONENT_SCALE");
                Coordinates offset = Add(Add(Scale(forward, 28), Scale(lateral, right ? 10 : -10)), Scale(up, 38));
                Coordinates world = Add(right ? rightSide : left, offset);
                Coordinates point = worldToComponent.Rotate(Subtract(world, Vector(translation.GetValue(component))));
                if (!point.IsFinite) throw new InvalidOperationException("IK_TARGET_UNAVAILABLE");
                location = vectorCtor.New((float)(point.X / size.X), (float)(point.Y / size.Y), (float)(point.Z / size.Z));
                handRotation = Quat.Box(worldToComponent.Multiply(
                    Quat.Read(rotation.GetValue(right ? rightHand : leftHand))).Unit());
            }
        }
    }
}
