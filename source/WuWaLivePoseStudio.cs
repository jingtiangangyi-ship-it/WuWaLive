using System;
using System.Reflection;
using System.Runtime.InteropServices;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void PoseRigFn(IntPtr mesh, IntPtr asset, int count, int pelvisParent, IntPtr indices, IntPtr freezeMask);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate long PoseTickFn(int safe, float rightX, float rightY, float rightZ);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void PoseCameraFn(long ticket, float x, float y, float z, float pitch, float yaw, float roll, float fov);

        private static readonly string[] PoseBoneNames = {
            "Bip001Pelvis", "Bip001Spine", "Bip001Spine1", "Bip001Spine2", "Bip001Neck", "Bip001Head",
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
        private static PoseRigFn poseRig;
        private static PoseTickFn poseTick;
        private static PoseCameraFn poseCamera;
        private static PoseBindings poseBindings;
        private static string poseBindingStatus;
        private static bool poseMeshRead;

        public static void InitializePoseStudio(IntPtr rig, IntPtr tick, IntPtr camera)
        {
            poseRig = (PoseRigFn)Marshal.GetDelegateForFunctionPointer(rig, typeof(PoseRigFn));
            poseTick = (PoseTickFn)Marshal.GetDelegateForFunctionPointer(tick, typeof(PoseTickFn));
            poseCamera = (PoseCameraFn)Marshal.GetDelegateForFunctionPointer(camera, typeof(PoseCameraFn));
            poseMeshRead = false;
        }

        public static string PoseStudioBindingStatus() { return poseBindingStatus; }

        private static void BindPoseStudio(Assembly engine)
        {
            poseBindings = null;
            try { poseBindings = new PoseBindings(engine); poseBindingStatus = "PASS POSE/RIG/CAMERA"; }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                poseBindingStatus = Describe("POSE_BINDINGS_UNAVAILABLE", error);
            }
        }

        private static void ResetPoseStudio()
        {
            if (!poseMeshRead) return;
            poseMeshRead = false;
            poseRig(IntPtr.Zero, IntPtr.Zero, 0, -1, IntPtr.Zero, IntPtr.Zero);
        }

        private static void PublishPoseRig()
        {
            poseMeshRead = true;
            object component = player.MeshComponent;
            int count = (int)poseBindings.Count.Invoke(component, null);
            if (count <= 0 || count > 4096) return;
            int[] indices = new int[PoseBoneNames.Length];
            for (int i = 0; i < indices.Length; ++i) indices[i] = -1;
            int[] mask = new int[128];
            int pelvisParent = -1;
            string parentName = null;
            string[] names = new string[count];
            for (int i = 0; i < count; ++i)
            {
                object name = poseBindings.Name.Invoke(component, new object[] { i });
                string text = name.ToString();
                names[i] = text;
                if (text == null || (text != "Root" && !text.StartsWith("Bip001", StringComparison.Ordinal))) continue;
                mask[i / 32] |= 1 << (i % 32);
                int slot = Array.IndexOf(PoseBoneNames, text);
                if (slot >= 0) indices[slot] = i;
                if (slot == 0) parentName = poseBindings.Parent.Invoke(component, new[] { name }).ToString();
            }
            if (parentName != null) pelvisParent = Array.IndexOf(names, parentName);
            if (indices[0] < 0 || indices[5] < 0) return;
            GCHandle iPin = GCHandle.Alloc(indices, GCHandleType.Pinned);
            try
            {
                GCHandle mPin = GCHandle.Alloc(mask, GCHandleType.Pinned);
                try
                {
                    poseRig(api.NativePointer(component), api.NativePointer(player.Mesh), count, pelvisParent,
                        iPin.AddrOfPinnedObject(), mPin.AddrOfPinnedObject());
                }
                finally { mPin.Free(); }
            }
            finally { iPin.Free(); }
        }

        private static bool UpdatePoseStudio(bool enabled, string blocked, bool bodyCommand)
        {
            if (poseTick == null || poseBindings == null) return false;
            if (!enabled) { ResetPoseStudio(); return false; }
            if (!poseMeshRead)
            {
                try { PublishPoseRig(); }
                catch (TargetInvocationException error) { Trace(Describe("POSE_RIG_UNAVAILABLE", error)); }
            }
            if (blocked != null || bodyCommand)
            {
                poseTick(0, 0, 0, 0);
                    return false;
            }
            // Rig publication is retained for existing cross-character animation.
            // Custom bone-pose sessions are disabled in this release.
            return false;
        }

        private static void PublishPoseCamera(long ticket)
        {
            try
            {
                object actor = api.NativeActor(player.Actor);
                object manager = ValidObject(actor) ? api.CameraManager(actor, 0) : null;
                if (!ValidObject(manager)) { poseCamera(ticket, 0, 0, 0, 0, 0, 0, 0); return; }
                object location = poseBindings.Location.Invoke(manager, null), rotation = poseBindings.Rotation.Invoke(manager, null);
                poseCamera(ticket, (float)poseBindings.X.GetValue(location), (float)poseBindings.Y.GetValue(location),
                    (float)poseBindings.Z.GetValue(location), (float)poseBindings.Pitch.GetValue(rotation),
                    (float)poseBindings.Yaw.GetValue(rotation), (float)poseBindings.Roll.GetValue(rotation),
                    (float)poseBindings.Fov.Invoke(manager, null));
            }
            catch (TargetInvocationException) { poseCamera(ticket, 0, 0, 0, 0, 0, 0, 0); }
        }

        private sealed class PoseBindings
        {
            internal readonly MethodInfo Count, Name, Parent, Location, Rotation, Fov;
            internal readonly FieldInfo X, Y, Z, Pitch, Yaw, Roll;

            internal PoseBindings(Assembly engine)
            {
                Type mesh = BoneType(engine, "USkeletalMeshComponent"), name = BoneType(engine, "FName");
                Type camera = BoneType(engine, "APlayerCameraManager");
                Type vector = BoneType(engine, "FVector"), rotator = BoneType(engine, "FRotator");
                Count = BoneMethod(mesh, "GetNumBones", typeof(int));
                Name = BoneMethod(mesh, "GetBoneName", name, typeof(int));
                Parent = BoneMethod(mesh, "GetParentBone", name, name);
                Location = BoneMethod(camera, "GetCameraLocation", vector);
                Rotation = BoneMethod(camera, "GetCameraRotation", rotator);
                Fov = BoneMethod(camera, "GetFOVAngle", typeof(float));
                X = BoneField(vector, "X", typeof(float));
                Y = BoneField(vector, "Y", typeof(float));
                Z = BoneField(vector, "Z", typeof(float));
                Pitch = BoneField(rotator, "Pitch", typeof(float));
                Yaw = BoneField(rotator, "Yaw", typeof(float));
                Roll = BoneField(rotator, "Roll", typeof(float));
            }
        }
    }
}
