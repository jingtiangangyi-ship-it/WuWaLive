using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int PropGripPublishFn(long generation, uint frame, IntPtr goals, int count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int PropGripReadFn(long generation, ref uint frame, IntPtr points);
        private static PropGripPublishFn propGripPublish;
        private static PropGripReadFn propGripRead;

        public static void InitializePropGrip(IntPtr publish, IntPtr read)
        {
            propGripPublish = (PropGripPublishFn)Marshal.GetDelegateForFunctionPointer(publish, typeof(PropGripPublishFn));
            propGripRead = (PropGripReadFn)Marshal.GetDelegateForFunctionPointer(read, typeof(PropGripReadFn));
        }

        private sealed partial class CrossFxState
        {
            [StructLayout(LayoutKind.Sequential)]
            private struct GripGoal
            {
                internal int Hand, Digit;
                internal float X, Y, Z, Weight;
                internal GripGoal(int hand, int digit, GripPoint point)
                {
                    Hand = hand; Digit = digit;
                    X = (float)point.X; Y = (float)point.Y; Z = (float)point.Z; Weight = 1f;
                }
            }

            private readonly GripGoal[] gripGoals = new GripGoal[6];
            private int gripGoalCount, gripHands, gripAppliedBefore;
            private bool gripGoalsPublished;
            private readonly float[] gripNeutral = new float[12 * 3];
            private uint gripNeutralFrame;
            private int gripNeutralDigits;
            private bool gripNeutralRead;

            private void BeginGripGoals()
            {
                gripGoalCount = gripHands = 0;
                gripNeutralRead = false;
                gripNeutralDigits = 0;
            }

            private void ReadNeutralGrip()
            {
                if (gripNeutralRead || propGripRead == null || playback.SourceFrame == 0) return;
                gripNeutralRead = true;
                uint frame = 0;
                GCHandle pinned = GCHandle.Alloc(gripNeutral, GCHandleType.Pinned);
                try
                {
                    int digits = propGripRead(playback.GripTicket, ref frame, pinned.AddrOfPinnedObject());
                    if (!NearGripFrame(playback.SourceFrame, frame)) return;
                    gripNeutralFrame = frame;
                    gripNeutralDigits = digits;
                }
                finally { pinned.Free(); }
            }

            private GripPoint NeutralGripPoint(int index)
            {
                return new GripPoint(gripNeutral[3 * index], gripNeutral[3 * index + 1], gripNeutral[3 * index + 2]);
            }

            private bool ReadTargetGripWrist(bool right, out double x, out double y, out double z)
            {
                if (gripNeutralDigits == 0)
                    return TryReadCompPos(target.MeshComponent, right ? b.RHandNameObj : b.LHandNameObj, out x, out y, out z);
                GripPoint wrist = NeutralGripPoint(right ? 11 : 10);
                x = wrist.X; y = wrist.Y; z = wrist.Z;
                return wrist.Finite;
            }

            private void QueueGripGoals(PropGrip grip)
            {
                if (grip.Strength <= 0.001f || (gripHands & grip.GoalHands) != 0 || gripGoalCount + grip.GoalCount > gripGoals.Length) return;
                for (int i = 0; i < grip.GoalCount; ++i)
                {
                    var goal = grip.Goals[i];
                    goal.Weight *= grip.Strength;
                    gripGoals[gripGoalCount + i] = goal;
                }
                gripGoalCount += grip.GoalCount;
                gripHands |= grip.GoalHands;
            }

            private void PublishGripGoals()
            {
                if (propGripPublish == null || playback.SourceFrame == 0 || (!gripGoalsPublished && gripGoalCount == 0)) return;
                int accepted;
                if (gripGoalCount == 0)
                    accepted = propGripPublish(playback.GripTicket, playback.SourceFrame, IntPtr.Zero, 0);
                else
                {
                    GCHandle pinned = GCHandle.Alloc(gripGoals, GCHandleType.Pinned);
                    try { accepted = propGripPublish(playback.GripTicket, playback.SourceFrame, pinned.AddrOfPinnedObject(), gripGoalCount); }
                    finally { pinned.Free(); }
                }
                if (accepted != 0) gripGoalsPublished = gripGoalCount != 0;
                int applied = (playback.StudioOwner == null ? crossControl : guestControl)(20, playback.Generation);
                if (applied > 0 && gripAppliedBefore == 0)
                    Trace("CROSS_PROP_GRIP_IK_APPLIED gen=" + playback.Generation + " solved_goals=" + applied);
                gripAppliedBefore = applied;
            }

            private struct GripPoint
            {
                internal readonly double X, Y, Z;
                internal GripPoint(double x, double y, double z) { X = x; Y = y; Z = z; }
                internal double Length { get { return Math.Sqrt(Dot(this, this)); } }
                internal bool Finite { get { return !double.IsNaN(Length) && !double.IsInfinity(Length); } }
                public static GripPoint operator +(GripPoint a, GripPoint b) { return new GripPoint(a.X + b.X, a.Y + b.Y, a.Z + b.Z); }
                public static GripPoint operator -(GripPoint a, GripPoint b) { return new GripPoint(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }
                public static GripPoint operator *(GripPoint p, double s) { return new GripPoint(p.X * s, p.Y * s, p.Z * s); }
                internal GripPoint Scale(GripPoint s) { return new GripPoint(X * s.X, Y * s.Y, Z * s.Z); }
                internal GripPoint Unscale(GripPoint s) { return new GripPoint(X / s.X, Y / s.Y, Z / s.Z); }
                internal GripPoint Unit() { return this * (1.0 / Length); }
                internal static double Dot(GripPoint a, GripPoint b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
                internal static GripPoint Cross(GripPoint a, GripPoint b)
                {
                    return new GripPoint(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X);
                }
            }

            private struct GripRotation
            {
                internal readonly float X, Y, Z, W;
                internal GripRotation(float x, float y, float z, float w) { X = x; Y = y; Z = z; W = w; }
                internal GripRotation Inverse() { return new GripRotation(-X, -Y, -Z, W); }
                internal GripPoint Rotate(GripPoint p)
                {
                    double x, y, z;
                    RotateVec(X, Y, Z, W, p.X, p.Y, p.Z, out x, out y, out z);
                    return new GripPoint(x, y, z);
                }
                internal GripRotation Multiply(GripRotation b)
                {
                    float x, y, z, w;
                    QuatMul(X, Y, Z, W, b.X, b.Y, b.Z, b.W, out x, out y, out z, out w);
                    return new GripRotation(x, y, z, w);
                }
                internal static bool Align(GripPoint a, GripPoint b, out GripRotation rotation)
                {
                    rotation = new GripRotation(0f, 0f, 0f, 1f);
                    double lengthA = a.Length, lengthB = b.Length;
                    if (lengthA < 0.25 || lengthB < 0.25) return false;
                    double n = lengthA * lengthB;
                    double dot = GripPoint.Dot(a, b) / n;
                    // A 180 degree ambiguity usually means the wrong contact pair.
                    if (dot < -0.5) return false;
                    GripPoint axis = GripPoint.Cross(a, b) * (1.0 / n);
                    double norm = Math.Sqrt(GripPoint.Dot(axis, axis) + (1.0 + dot) * (1.0 + dot));
                    rotation = new GripRotation((float)(axis.X / norm), (float)(axis.Y / norm),
                        (float)(axis.Z / norm), (float)((1.0 + dot) / norm));
                    return true;
                }
            }

            private struct GripPlacement
            {
                internal readonly GripPoint Origin, Scale;
                internal readonly GripRotation Rotation;
                internal GripPlacement(GripPoint origin, GripRotation rotation, GripPoint scale)
                { Origin = origin; Rotation = rotation; Scale = scale; }
                internal GripPoint Apply(GripPoint local) { return Origin + Rotation.Rotate(local.Scale(Scale)); }
                internal GripPoint Unapply(GripPoint parent) { return Rotation.Inverse().Rotate(parent - Origin).Unscale(Scale); }
            }

            private static GripPlacement BlendGrip(GripPlacement a, GripPlacement b, float t)
            {
                var p = a.Rotation;
                var q = b.Rotation;
                float sign = p.X*q.X+p.Y*q.Y+p.Z*q.Z+p.W*q.W < 0f ? -1f : 1f;
                float x = p.X*(1f-t)+q.X*t*sign, y = p.Y*(1f-t)+q.Y*t*sign;
                float z = p.Z*(1f-t)+q.Z*t*sign, w = p.W*(1f-t)+q.W*t*sign;
                float inverseLength = 1f/(float)Math.Sqrt(x*x+y*y+z*z+w*w);
                return new GripPlacement(a.Origin+(b.Origin-a.Origin)*t,
                    new GripRotation(x*inverseLength,y*inverseLength,z*inverseLength,w*inverseLength),
                    a.Scale+(b.Scale-a.Scale)*t);
            }

            private struct GripContact
            {
                internal GripPoint PropPoint, Normal, TargetPad;
                internal object Surface;
                internal GripPoint SurfacePoint;
                internal double Gap;
            }

            private struct GripPair
            {
                internal GripContact Thumb, Finger;
                internal int Digit;
                internal double Score { get { return Thumb.Gap + Finger.Gap; } }
            }

            private sealed class GripTrack
            {
                internal GripPair Pair;
                private int frames;
                internal int PreferredDigit { get { return frames > 0 ? Pair.Digit : 0; } }

                internal bool Observe(bool found, GripPair candidate)
                {
                    if (!found) { frames = 0; return false; }
                    // Candidate must stay on the same patch, not merely pass near a finger.
                    bool samePatch = frames > 0 && candidate.Digit == Pair.Digit &&
                        SameGripPatch(candidate.Thumb, Pair.Thumb) && SameGripPatch(candidate.Finger, Pair.Finger);
                    frames = samePatch ? Math.Min(frames + 1, 3) : 1;
                    Pair = candidate;
                    return frames >= 3;
                }

                private static bool SameGripPatch(GripContact current, GripContact previous)
                {
                    return Equals(current.Surface, previous.Surface) &&
                        (current.SurfacePoint - previous.SurfacePoint).Length <= 1.5;
                }
            }

            private sealed class GripMode
            {
                private int candidate;
                private float since;
                internal int Active { get; private set; }

                internal int Observe(int observed, float position)
                {
                    if (candidate != observed) { candidate = observed; since = position; }
                    if (candidate != Active && position - since >= (Active == 0 ? 0.065f : 0.14f))
                        Active = candidate;
                    return Active;
                }
            }

            private sealed class PropGrip
            {
                internal readonly GripTrack Left = new GripTrack(), Right = new GripTrack();
                internal uint Frame;
                internal readonly GripMode Mode = new GripMode();
                internal float LastOutput = -1f, LastFit = -1f, Strength;
                internal bool Held, HasPlacement, UsedBoth;
                internal GripPlacement Placement;
                internal GripBox[] Boxes;
                internal readonly GripGoal[] Goals = new GripGoal[6];
                internal int GoalCount, GoalHands;
                internal bool PrimaryRight;
                internal bool GoalsForThisPlacement;
                internal bool ResumeBaseline;
                internal bool HasMouthAnchors, MouthContactLogged;
                internal GripPoint SourceLip, TargetLip, MouthShift;
                internal float MouthContactSince = -1f;
            }

            private sealed class GripBox
            {
                internal object Bone;
                internal GripPoint Center, Extent;
                internal GripPlacement World;
            }

            private static readonly Lazy<Dictionary<string, List<string[]>>> GripProfiles =
                new Lazy<Dictionary<string, List<string[]>>>(ReadGripProfiles);

            private static Dictionary<string, List<string[]>> ReadGripProfiles()
            {
                var profiles = new Dictionary<string, List<string[]>>(StringComparer.OrdinalIgnoreCase);
                using (var reader = new StreamReader(typeof(LiveHost).Assembly.GetManifestResourceStream("WuWaLive.PropContactProfiles")))
                {
                    string row;
                    while ((row = reader.ReadLine()) != null)
                    {
                        string[] cols = row.Split('\t');
                        List<string[]> boxes;
                        if (!profiles.TryGetValue(cols[0], out boxes))
                            profiles.Add(cols[0], boxes = new List<string[]>());
                        boxes.Add(cols);
                    }
                }
                return profiles;
            }

            private GripBox[] BindGripBoxes(object component)
            {
                object mesh = api.SkeletalMesh(component);
                if (!ValidObject(mesh)) return new GripBox[0];
                string path = api.PathName(mesh);
                List<string[]> rows;
                if (string.IsNullOrEmpty(path) || !GripProfiles.Value.TryGetValue(path, out rows)) return new GripBox[0];
                var boxes = new List<GripBox>(rows.Count);
                var inv = CultureInfo.InvariantCulture;
                foreach (string[] row in rows)
                {
                    object bone = b.FNameFromStringCtor.Invoke(new object[] { row[1] });
                    if (!(bool)b.DoesSocketExist.Invoke(component, new[] { bone })) continue;
                    boxes.Add(new GripBox
                    {
                        Bone = bone,
                        Center = new GripPoint(double.Parse(row[2], inv), double.Parse(row[3], inv), double.Parse(row[4], inv)),
                        Extent = new GripPoint(Math.Max(0.07, double.Parse(row[5], inv)),
                            Math.Max(0.07, double.Parse(row[6], inv)), Math.Max(0.07, double.Parse(row[7], inv)))
                    });
                }
                return boxes.ToArray();
            }

            private void ReadGripBoxes(object component, GripBox[] boxes)
            {
                foreach (GripBox box in boxes)
                    box.World = ReadGripBoneWorld(component, box.Bone);
            }

            private GripPlacement ReadGripBoneWorld(object component, object bone)
            {
                return ReadGripBone(component, bone, b.WorldSpace);
            }

            private GripPlacement ReadGripBone(object component, object bone, object space)
            {
                object transform = b.GetSocketTransform.Invoke(component, new[] { bone, space });
                object t = b.TdTrans.GetValue(transform), r = b.TdRot.GetValue(transform), s = b.TdScale.GetValue(transform);
                return new GripPlacement(new GripPoint((double)b.VdX.GetValue(t), (double)b.VdY.GetValue(t), (double)b.VdZ.GetValue(t)),
                    new GripRotation((float)b.QuatX.GetValue(r), (float)b.QuatY.GetValue(r), (float)b.QuatZ.GetValue(r), (float)b.QuatW.GetValue(r)),
                    ReadGripVector(s));
            }

            private static double GripClamp(double value, double extent) { return Math.Max(-extent, Math.Min(extent, value)); }

            private static void ClosestGripBox(GripPoint p, GripPoint extent, out GripPoint surface, out GripPoint normal)
            {
                surface = new GripPoint(GripClamp(p.X, extent.X), GripClamp(p.Y, extent.Y), GripClamp(p.Z, extent.Z));
                var outside = p - surface;
                if (outside.Length > 0.0001) { normal = outside.Unit(); return; }
                double x = extent.X - Math.Abs(p.X), y = extent.Y - Math.Abs(p.Y), z = extent.Z - Math.Abs(p.Z);
                if (x <= y && x <= z) normal = new GripPoint(p.X < 0 ? -1 : 1, 0, 0);
                else if (y <= z) normal = new GripPoint(0, p.Y < 0 ? -1 : 1, 0);
                else normal = new GripPoint(0, 0, p.Z < 0 ? -1 : 1);
                surface = p + normal * Math.Min(x, Math.Min(y, z));
            }

            private static bool ClosestGripProfile(GripBox[] boxes, GripPoint probe, out GripPoint surface, out GripPoint normal,
                out GripBox closest)
            {
                surface = normal = default(GripPoint);
                closest = null;
                double best = double.PositiveInfinity;
                foreach (GripBox box in boxes)
                {
                    GripPoint local = box.World.Unapply(probe) - box.Center;
                    if (!local.Finite) continue;
                    GripPoint face, localNormal;
                    ClosestGripBox(local, box.Extent, out face, out localNormal);
                    GripPoint candidate = box.World.Apply(face + box.Center);
                    double distance = (candidate - probe).Length;
                    if (!(distance < best)) continue;
                    best = distance;
                    surface = candidate;
                    normal = box.World.Rotation.Rotate(localNormal.Unscale(box.World.Scale)).Unit();
                    closest = box;
                }
                return closest != null;
            }

            private sealed class GripFinger
            {
                internal object SourceLast, SourcePrevious;
            }

            private GripFinger[] gripFingers;
            private object gripNoBone;

            private void BindGripFingers()
            {
                gripFingers = new GripFinger[10];
                gripNoBone = b.FNameFromStringCtor.Invoke(new object[] { "None" });
                for (int i = 0; i < gripFingers.Length; ++i)
                {
                    int digit = i % 5;
                    string prefix = "Bip001" + (i < 5 ? "R" : "L") + "Finger" + digit;
                    object middle = b.FNameFromStringCtor.Invoke(new object[] { prefix + "1" });
                    object distal = b.FNameFromStringCtor.Invoke(new object[] { prefix + "2" });
                    if (!(bool)b.DoesSocketExist.Invoke(playback.Proxy, new[] { middle }) ||
                        !(bool)b.DoesSocketExist.Invoke(playback.Proxy, new[] { distal })) continue;
                    object extra = digit == 0 ? null : b.FNameFromStringCtor.Invoke(new object[] { prefix + "3" });
                    bool sourceExtra = extra != null && (bool)b.DoesSocketExist.Invoke(playback.Proxy, new[] { extra });
                    gripFingers[i] = new GripFinger
                    {
                        SourceLast = sourceExtra ? extra : distal, SourcePrevious = sourceExtra ? distal : middle
                    };
                }
            }

            private bool ReadGripPad(object mesh, object last, object previous, out GripPoint result)
            {
                result = default(GripPoint);
                double x, y, z, px, py, pz;
                if (!TryReadCompPos(mesh, last, out x, out y, out z) ||
                    !TryReadCompPos(mesh, previous, out px, out py, out pz)) return false;
                var end = new GripPoint(x, y, z);
                var segment = end - new GripPoint(px, py, pz);
                // Finger bones mark joints. Extrapolate into the distal phalanx along its own axis.
                object transform = b.GetSocketTransform.Invoke(mesh, new[] { last, b.ComponentSpace });
                object rotation = b.TdRot.GetValue(transform);
                var q = new GripRotation((float)b.QuatX.GetValue(rotation), (float)b.QuatY.GetValue(rotation),
                    (float)b.QuatZ.GetValue(rotation), (float)b.QuatW.GetValue(rotation));
                if (segment.Length < 0.25 || segment.Length > 6.0) return false;
                // Use the evaluated distal bone's longitudinal axis nearest the incoming segment.
                var ax = q.Rotate(new GripPoint(1, 0, 0));
                var ay = q.Rotate(new GripPoint(0, 1, 0));
                var az = q.Rotate(new GripPoint(0, 0, 1));
                var direction = Math.Abs(GripPoint.Dot(ax, segment)) >= Math.Abs(GripPoint.Dot(ay, segment)) ? ax : ay;
                if (Math.Abs(GripPoint.Dot(az, segment)) > Math.Abs(GripPoint.Dot(direction, segment))) direction = az;
                result = end + direction * (GripPoint.Dot(direction, segment) < 0 ? -0.55 * segment.Length : 0.55 * segment.Length);
                return result.Finite;
            }

            private object GripVector(GripPoint p) { return b.VecFloatCtor.Invoke(new object[] { (float)p.X, (float)p.Y, (float)p.Z }); }
            private GripPoint ReadGripVector(object value)
            {
                return new GripPoint((float)b.VfX.GetValue(value), (float)b.VfY.GetValue(value), (float)b.VfZ.GetValue(value));
            }

            private bool ReadGripContact(FxCue cue, int digit, GripPlacement original, GripPlacement world,
                GripPlacement sourceRoot, GripPlacement targetRoot, out GripContact contact)
            {
                contact = default(GripContact);
                GripFinger finger = gripFingers[digit];
                GripPoint sourcePad;
                if ((gripNeutralDigits & (1 << digit)) == 0 || finger == null ||
                    !ReadGripPad(playback.Proxy, finger.SourceLast, finger.SourcePrevious, out sourcePad)) return false;
                GripPoint probe = world.Apply(original.Unapply(sourceRoot.Unapply(sourcePad)));
                // Query the existing prop physics asset without moving it or changing collision settings.
                GripPoint surface, normal;
                GripPlacement surfaceFrame;
                object surfaceIdentity;
                if (cue.Grip.Boxes.Length > 0)
                {
                    GripBox box;
                    if (!ClosestGripProfile(cue.Grip.Boxes, probe, out surface, out normal, out box)) return false;
                    surfaceFrame = box.World;
                    surfaceIdentity = box;
                }
                else
                {
                    if (b.GripClosestPoint == null) return false;
                    object[] args = { GripVector(probe), GripVector(default(GripPoint)), GripVector(default(GripPoint)), gripNoBone, 0f };
                    if (!(bool)b.GripClosestPoint.Invoke(cue.PropSkelMesh, args)) return false;
                    surface = ReadGripVector(args[1]);
                    normal = ReadGripVector(args[2]);
                    bool hasBone = args[3] != null && (bool)b.DoesSocketExist.Invoke(cue.PropSkelMesh, new[] { args[3] });
                    surfaceFrame = hasBone ? ReadGripBoneWorld(cue.PropSkelMesh, args[3]) : world;
                    surfaceIdentity = hasBone ? args[3].ToString() : null;
                }
                double gap = (world.Unapply(surface) - world.Unapply(probe)).Length;
                if (!(gap <= 1.75) || !normal.Finite || normal.Length < 0.5) return false;
                contact = new GripContact
                {
                    PropPoint = world.Unapply(surface), Normal = world.Rotation.Inverse().Rotate(normal),
                    Surface = surfaceIdentity, SurfacePoint = surfaceFrame.Unapply(surface),
                    TargetPad = targetRoot.Unapply(NeutralGripPoint(digit)), Gap = gap
                };
                return contact.PropPoint.Finite && contact.SurfacePoint.Finite;
            }

            private bool FindGripPair(FxCue cue, int hand, int preferred, GripPlacement original, GripPlacement world,
                GripPlacement sourceRoot, GripPlacement targetRoot, out GripPair pair)
            {
                pair = default(GripPair);
                GripContact thumb;
                if (!ReadGripContact(cue, hand * 5, original, world, sourceRoot, targetRoot, out thumb)) return false;
                bool found = false;
                for (int digit = 1; digit < 5; ++digit)
                {
                    GripContact finger;
                    if (!ReadGripContact(cue, hand * 5 + digit, original, world, sourceRoot, targetRoot, out finger)) continue;
                    if (GripPoint.Dot(thumb.Normal, finger.Normal) > -0.25 ||
                        (thumb.PropPoint - finger.PropPoint).Length < 0.25) continue;
                    var candidate = new GripPair { Thumb = thumb, Finger = finger, Digit = digit };
                    if (digit == preferred) { pair = candidate; return true; }
                    if (!found || candidate.Score < pair.Score) { pair = candidate; found = true; }
                }
                return found;
            }

            private static bool SolveGripPlacement(GripPlacement baseline, GripPoint fromA, GripPoint fromB,
                GripPoint toA, GripPoint toB, double maxResidual, out GripPlacement result)
            {
                result = baseline;
                GripPoint a = baseline.Apply(fromA), b = baseline.Apply(fromB);
                GripRotation delta;
                if (!GripRotation.Align(b - a, toB - toA, out delta)) return false;
                var rotation = delta.Multiply(baseline.Rotation);
                var destination = (toA + toB) * 0.5;
                if ((destination - (a + b) * 0.5).Length > 20.0) return false;
                var origin = destination - rotation.Rotate(((fromA + fromB) * 0.5).Scale(baseline.Scale));
                if (!origin.Finite) return false;
                var fitted = new GripPlacement(origin, rotation, baseline.Scale);
                if ((fitted.Apply(fromA) - toA).Length > maxResidual || (fitted.Apply(fromB) - toB).Length > maxResidual) return false;
                result = fitted;
                return true;
            }

            private static bool NearGripFrame(uint a, uint b)
            {
                return a != 0 && b != 0 && (unchecked(a - b) <= 1 || unchecked(b - a) <= 1);
            }

            private static GripPoint GripFingerGoal(GripPlacement prop, GripContact contact)
            {
                // The estimated fingertip should stay on its own side of the contact surface.
                return prop.Apply(contact.PropPoint) + prop.Rotation.Rotate(contact.Normal).Unit() * 0.16;
            }

            private static double GripPadError(GripPlacement pose, GripPair hand)
            {
                return Math.Max((pose.Apply(hand.Thumb.PropPoint) - hand.Thumb.TargetPad).Length,
                    (pose.Apply(hand.Finger.PropPoint) - hand.Finger.TargetPad).Length);
            }

            private static bool FitBothGripHands(GripPlacement primaryFit, GripPair primary, GripPair support,
                out GripPlacement shared)
            {
                shared = primaryFit;
                GripPoint fromA = (primary.Thumb.PropPoint + primary.Finger.PropPoint) * 0.5;
                GripPoint fromB = (support.Thumb.PropPoint + support.Finger.PropPoint) * 0.5;
                if ((primaryFit.Apply(fromA) - primaryFit.Apply(fromB)).Length < 8.0) return false;
                GripPoint toA = (primary.Thumb.TargetPad + primary.Finger.TargetPad) * 0.5;
                GripPoint toB = (support.Thumb.TargetPad + support.Finger.TargetPad) * 0.5;
                GripPlacement candidate;
                if (!SolveGripPlacement(primaryFit, fromA, fromB, toA, toB, 4.0, out candidate)) return false;
                var turn = candidate.Rotation.Multiply(primaryFit.Rotation.Inverse());
                double oldError = GripPadError(primaryFit, support);
                double supportError = GripPadError(candidate, support);
                if (Math.Abs(turn.W) < 0.985f || GripPadError(candidate, primary) > 3.0 || supportError > 4.0 ||
                    oldError - supportError < 0.75) return false;
                shared = candidate;
                return true;
            }

            private static bool TryMouthSurface(GripBox[] boxes, GripPlacement original, GripPlacement world,
                GripPoint lip, GripPoint forward, GripPair hand, out double gap)
            {
                gap = 3.6;
                bool found = false;
                GripPoint probe = world.Apply(original.Unapply(lip));
                GripPoint held = original.Apply((hand.Thumb.PropPoint + hand.Finger.PropPoint) * 0.5);
                if ((lip - held).Length > 25.0 + gap) return false;
                foreach (GripBox box in boxes)
                {
                    if (box.Extent.Length > 22.0) continue;
                    GripPoint local = box.World.Unapply(probe) - box.Center;
                    GripPoint surface, normal;
                    ClosestGripBox(local, box.Extent, out surface, out normal);
                    GripPoint propPoint = world.Unapply(box.World.Apply(box.Center + surface));
                    GripPoint offset = original.Apply(propPoint) - lip;
                    double distance = offset.Length;
                    if (!(distance < gap) || GripPoint.Dot(offset, forward) < -1.25 ||
                        (original.Apply(propPoint) - held).Length > 25.0) continue;
                    gap = distance;
                    found = true;
                }
                return found;
            }

            private GripPoint FitGripToMouth(PropGrip grip, GripPair hand, GripPlacement original, GripPlacement world,
                GripPlacement sourceRoot, GripPlacement targetRoot, GripPlacement fit, float position, float step)
            {
                if (!grip.HasMouthAnchors || grip.Boxes.Length == 0) return default(GripPoint);
                var sourceHead = ReadGripBone(playback.Proxy, b.HeadNameObj, b.ComponentSpace);
                GripPoint lip = sourceRoot.Unapply(sourceHead.Apply(grip.SourceLip));
                GripPoint forward = sourceRoot.Rotation.Inverse().Rotate(sourceHead.Rotation.Rotate(new GripPoint(0, -1, 0)));
                double gap;
                GripPoint wanted = default(GripPoint);
                if (position - grip.LastFit > 0.10f) grip.MouthContactSince = -1f;
                if (TryMouthSurface(grip.Boxes, original, world, lip, forward, hand, out gap))
                {
                    if (grip.MouthContactSince < 0f) grip.MouthContactSince = position;
                    if (position - grip.MouthContactSince >= 0.065f)
                    {
                        var targetHead = ReadGripBone(target.MeshComponent, b.HeadNameObj, b.ComponentSpace);
                        GripPoint destination = targetRoot.Unapply(targetHead.Apply(grip.TargetLip));
                        // Transfer the original lip-to-prop offset, including clearance authored into the animation.
                        GripPoint delta = destination - fit.Apply(original.Unapply(lip));
                        double length = delta.Length;
                        if (length <= 11.0) wanted = delta * (Math.Min(1.0, 5.5 / Math.Max(0.01, length)) *
                            Math.Min(1.0, (3.6 - gap) / 1.6));
                    }
                }
                else grip.MouthContactSince = -1f;
                grip.MouthShift += (wanted - grip.MouthShift) * Math.Min(1f, step / 0.10f);
                return grip.MouthShift;
            }

            private void AddGripWrist(PropGrip grip, int hand, GripPlacement targetRoot, GripPoint shift)
            {
                grip.Goals[grip.GoalCount++] = new GripGoal(hand, -1,
                    NeutralGripPoint(10 + hand) + targetRoot.Rotation.Rotate(shift.Scale(targetRoot.Scale)));
            }

            private bool PlanGrip(PropGrip grip, GripPlacement baseline, GripPlacement original, GripPlacement world,
                GripPlacement sourceRoot, GripPlacement targetRoot, float position,
                bool rightHeld, GripPair right, bool leftHeld, GripPair left, float step, out GripPlacement result)
            {
                bool useRight = rightHeld && (!leftHeld || (grip.HasPlacement ? grip.PrimaryRight : right.Score <= left.Score));
                int primaryHand = useRight ? 1 : 0;
                GripPair primary = useRight ? right : left;
                bool both = rightHeld && leftHeld;
                if (!SolveGripPlacement(baseline, primary.Thumb.PropPoint, primary.Finger.PropPoint,
                    primary.Thumb.TargetPad, primary.Finger.TargetPad, 2.75, out result)) return false;
                GripPair support = useRight ? left : right;
                GripPlacement shared;
                if (both && FitBothGripHands(result, primary, support, out shared)) result = shared;
                GripPoint mouthShift = FitGripToMouth(grip, primary, original, world, sourceRoot, targetRoot, result, position, step);
                result = new GripPlacement(result.Origin + mouthShift, result.Rotation, result.Scale);
                result = BlendGrip(grip.HasPlacement ? grip.Placement : baseline, result, Math.Min(1f, step / 0.075f));
                grip.GoalCount = grip.GoalHands = 0;
                if (both)
                {
                    int supportHand = useRight ? 0 : 1;
                    GripPoint thumbGoal = GripFingerGoal(result, support.Thumb);
                    GripPoint fingerGoal = GripFingerGoal(result, support.Finger);
                    GripPoint wristShift = ((thumbGoal - support.Thumb.TargetPad) + (fingerGoal - support.Finger.TargetPad)) * 0.5;
                    if (wristShift.Length <= 11.5 &&
                        (thumbGoal - support.Thumb.TargetPad - wristShift).Length <= 3.2 &&
                        (fingerGoal - support.Finger.TargetPad - wristShift).Length <= 3.2)
                    {
                        AddGripWrist(grip, supportHand, targetRoot, wristShift);
                        grip.Goals[grip.GoalCount++] = new GripGoal(supportHand, 0, targetRoot.Apply(thumbGoal));
                        grip.Goals[grip.GoalCount++] = new GripGoal(supportHand, support.Digit, targetRoot.Apply(fingerGoal));
                        grip.GoalHands |= 1 << supportHand;
                    }
                }
                GripPoint primaryThumb = GripFingerGoal(result, primary.Thumb), primaryFinger = GripFingerGoal(result, primary.Finger);
                if (mouthShift.Length > 0.25)
                {
                    GripPoint handShift = ((primaryThumb - primary.Thumb.TargetPad) + (primaryFinger - primary.Finger.TargetPad)) * 0.5;
                    if (handShift.Length <= 11.5) AddGripWrist(grip, primaryHand, targetRoot, handShift);
                }
                grip.Goals[grip.GoalCount++] = new GripGoal(primaryHand, 0, targetRoot.Apply(primaryThumb));
                grip.Goals[grip.GoalCount++] = new GripGoal(primaryHand, primary.Digit, targetRoot.Apply(primaryFinger));
                grip.GoalHands |= 1 << primaryHand;
                grip.PrimaryRight = useRight;
                return true;
            }

            private void UpdatePropGrip(FxCue cue, GripPlacement original, GripPlacement world,
                float position, bool frozen, ref GripPlacement baseline)
            {
                if (propGripPublish == null || propGripRead == null ||
                    b.GripPoseFrame == null || b.DoesSocketExist == null || b.WorldSpace == null ||
                    b.FNameFromStringCtor == null) return;
                if (cue.Grip == null) cue.Grip = new PropGrip();
                PropGrip grip = cue.Grip;
                grip.GoalsForThisPlacement = false;
                if (frozen)
                {
                    if (grip.HasPlacement) baseline = grip.Placement;
                    grip.GoalsForThisPlacement = grip.Held;
                    return;
                }
                if (grip.LastOutput >= 0 && position + 0.08f < grip.LastOutput)
                    cue.Grip = grip = new PropGrip();
                float step = grip.LastOutput < 0 ? 0.016f : Math.Min(0.05f, Math.Max(0f, position - grip.LastOutput));
                grip.LastOutput = position;
                ReadNeutralGrip();
                uint frame = (uint)b.GripPoseFrame.GetValue(playback.Proxy, null);
                uint propFrame = (uint)b.GripPoseFrame.GetValue(cue.PropSkelMesh, null);
                if (frame == grip.Frame || !NearGripFrame(frame, propFrame) || gripNeutralDigits == 0 ||
                    !NearGripFrame(frame, gripNeutralFrame))
                {
                    OutputGrip(grip, position, step, ref baseline);
                    return;
                }
                grip.Frame = frame;
                if (gripFingers == null) BindGripFingers();
                if (grip.Boxes == null)
                {
                    grip.Boxes = BindGripBoxes(cue.PropSkelMesh);
                    grip.HasMouthAnchors = grip.Boxes.Length != 0 && TryBindMouthAnchors(out grip.SourceLip, out grip.TargetLip);
                }
                ReadGripBoxes(cue.PropSkelMesh, grip.Boxes);
                var sourceRoot = ReadGripBone(playback.Proxy, cue.SocketNameObj, b.ComponentSpace);
                var targetRoot = ReadGripBone(target.MeshComponent, cue.SocketNameObj, b.ComponentSpace);
                GripPair right, left;
                bool rightHeld = grip.Right.Observe(FindGripPair(cue, 0, grip.Right.PreferredDigit, original, world, sourceRoot, targetRoot, out right), right);
                bool leftHeld = grip.Left.Observe(FindGripPair(cue, 1, grip.Left.PreferredDigit, original, world, sourceRoot, targetRoot, out left), left);
                int observed = (rightHeld ? 1 : 0) | (leftHeld ? 2 : 0);
                int mode = grip.Mode.Observe(observed, position);
                GripPlacement fitting;
                bool both = mode == 3;
                if (mode != 0 && (observed & mode) == mode &&
                    PlanGrip(grip, baseline, original, world, sourceRoot, targetRoot, position,
                        (mode & 1) != 0, right, (mode & 2) != 0, left, Math.Max(step, 0.008f), out fitting))
                {
                    if (!grip.Held || grip.UsedBoth != both)
                        TraceGrip("LOCK", cue, position, (both ? "both" : mode == 1 ? "right" : "left") +
                            (grip.Boxes.Length > 0 ? ",profile" : ",physics-asset"));
                    bool atMouth = grip.MouthShift.Length > 0.5;
                    if (atMouth && !grip.MouthContactLogged) TraceGrip("MOUTH", cue, position, "authored-contact");
                    grip.MouthContactLogged = atMouth;
                    grip.Held = grip.HasPlacement = true;
                    grip.LastFit = position;
                    grip.ResumeBaseline = false;
                    grip.UsedBoth = both;
                    grip.Placement = fitting;
                }
                else if (grip.Held && (mode == 0 || ((observed & mode) == mode && position - grip.LastFit >= 0.22f)))
                {
                    grip.Held = false;
                    grip.MouthContactSince = -1f;
                    grip.MouthShift = default(GripPoint);
                    grip.MouthContactLogged = false;
                    grip.ResumeBaseline = mode != 0;
                    TraceGrip(grip.ResumeBaseline ? "FALLBACK" : "RELEASE", cue, position,
                        grip.ResumeBaseline ? "incompatible-points" : "contact-ended");
                }
                OutputGrip(grip, position, step, ref baseline);
            }

            private static void OutputGrip(PropGrip grip, float position, float step, ref GripPlacement baseline)
            {
                bool follow = grip.Held && position - grip.LastFit <= 0.155f;
                grip.Strength = follow ? Math.Min(1f, grip.Strength + step / 0.10f) :
                    Math.Max(0f, grip.Strength - step / 0.13f);
                grip.GoalsForThisPlacement = grip.Strength > 0.001f;
                if (!grip.HasPlacement) return;
                // Genuine release keeps the launch transform. A rejected fit returns smoothly to the normal path.
                if (grip.ResumeBaseline)
                {
                    grip.Placement = BlendGrip(grip.Placement, baseline, Math.Min(1f, step / 0.09f));
                    if (position - grip.LastFit >= 0.55f) { grip.HasPlacement = false; return; }
                }
                baseline = grip.Placement;
            }

            private static void TraceGrip(string state, FxCue cue, float position, string detail)
            {
                Trace("CROSS_PROP_GRIP_" + state + " t=" + position.ToString("F3", CultureInfo.InvariantCulture) +
                    " detail=" + detail + " path=" + cue.Path);
            }
        }
    }
}
