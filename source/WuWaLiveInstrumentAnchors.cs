using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        private sealed partial class CrossFxState
        {
            private enum InstrumentKind { Other, Violin, Microphone, Flute, MicStand, Strings, HeadContact, Ground }

            private sealed class InstrumentHold
            {
                internal InstrumentKind Kind;
                internal GripBox Instrument, Bow, LowerStand, UpperStand, MicHead;
                internal int Hand = -1;
                internal int LoggedMode;
                internal bool Placed;
                internal bool HasMouthAnchors;
                internal GripPoint SourceLip, TargetLip;
                internal float LastPosition = -1f;
                internal GripPlacement Placement;
            }

            private struct InstrumentHand
            {
                internal GripPoint Source, Target;
                internal GripRotation Turn;
                internal double Distance;
            }

            private static readonly Lazy<Dictionary<string, GripPoint>> MouthAnchors =
                new Lazy<Dictionary<string, GripPoint>>(ReadMouthAnchors);

            private static Dictionary<string, GripPoint> ReadMouthAnchors()
            {
                var result = new Dictionary<string, GripPoint>(StringComparer.OrdinalIgnoreCase);
                var inv = CultureInfo.InvariantCulture;
                using (var reader = new StreamReader(typeof(LiveHost).Assembly.GetManifestResourceStream("WuWaLive.MouthAnchors")))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                    {
                        var cols = line.Split('\t');
                        result.Add(cols[0], new GripPoint(double.Parse(cols[1], inv), double.Parse(cols[2], inv), double.Parse(cols[3], inv)));
                    }
                }
                return result;
            }

            private static InstrumentKind ClassifyInstrument(string path)
            {
                if (string.IsNullOrEmpty(path)) return InstrumentKind.Other;
                switch (path.Substring(path.LastIndexOf('.') + 1).ToLowerInvariant())
                {
                    case "efuluoluoviolinmd10011": return InstrumentKind.Violin;
                    case "eaimisihuatongmd10011": return InstrumentKind.Microphone;
                    case "eqiuyuanxiaomd10011": return InstrumentKind.Flute;
                    case "exiakongmaikefengmd10011": return InstrumentKind.MicStand;
                    case "eqingxiaoqinmd10011":
                    case "exiakongqinmd10011": return InstrumentKind.Strings;
                    case "ebulantewangyuanjingmd10011":
                    case "eyouhufangdajingmd10011":
                    case "eluoselacameramd10011":
                    case "elingyanglionheadmd10011":
                    case "ebulantemianjuheimd10011":
                    case "ebulingyanjingmd10011":
                    case "eqiuyuandoulimd10011": return InstrumentKind.HeadContact;
                    case "ekamolayizimd10011":
                    case "ezannizhedieyimd10011":
                    case "eliliyunduoyimd10011":
                    case "emonefunnelseatmd10011":
                    case "elupawutaimd10011":
                    case "elinnaeaobstaclemd10011":
                    case "emotorcyclemd10011":
                    case "eluokekexiangzimd10011": return InstrumentKind.Ground;
                    default: return InstrumentKind.Other;
                }
            }

            private InstrumentHold BindInstrument(FxCue cue)
            {
                var state = new InstrumentHold();
                object asset = api.SkeletalMesh(cue.PropSkelMesh);
                if (!ValidObject(asset)) return null;
                string path = api.PathName(asset);
                state.Kind = ClassifyInstrument(path);
                if (state.Kind == InstrumentKind.Other || state.Kind == InstrumentKind.Ground) return state;
                string instrumentBone = state.Kind == InstrumentKind.Violin ? "Bone_Prop001_R" : "Bone_Prop001";
                foreach (GripBox box in BindGripBoxes(cue.PropSkelMesh))
                {
                    string name = box.Bone.ToString();
                    if (state.Kind == InstrumentKind.MicStand)
                    {
                        if (name == "Bone_Prop006_M") state.Instrument = box;
                        if (name == "Bone_Prop005_M") state.MicHead = box;
                        if (name == "Bone_Prop007_M") state.LowerStand = box;
                        if (name == "Bone_Prop050_M") state.UpperStand = box;
                    }
                    else if (state.Kind == InstrumentKind.HeadContact)
                    {
                        // Measure the telescope at the narrow eyepiece, never at the extended barrel.
                        if (!path.EndsWith(".EBulanteWangyuanjingMd10011", StringComparison.OrdinalIgnoreCase) ||
                            name == "Bone_Prop002") state.Instrument = box;
                    }
                    else if (state.Kind == InstrumentKind.Strings ||
                        name == instrumentBone) state.Instrument = box;
                    if (state.Kind == InstrumentKind.Violin && name == "Bone_Prop005_R") state.Bow = box;
                }
                if (state.Kind != InstrumentKind.Strings && state.Kind != InstrumentKind.HeadContact)
                    state.HasMouthAnchors = TryBindMouthAnchors(out state.SourceLip, out state.TargetLip);
                return state;
            }

            private bool TryBindMouthAnchors(out GripPoint sourceLip, out GripPoint targetLip)
            {
                sourceLip = targetLip = default(GripPoint);
                string sourcePath = ValidObject(playback.SourceMesh) ? api.PathName(playback.SourceMesh) : null;
                return b.HeadNameObj != null && !string.IsNullOrEmpty(sourcePath) && !string.IsNullOrEmpty(target.MeshPath) &&
                    MouthAnchors.Value.TryGetValue(sourcePath, out sourceLip) &&
                    MouthAnchors.Value.TryGetValue(target.MeshPath, out targetLip) && TargetHasSocket(b.HeadNameObj);
            }

            private static GripPlacement PlaceAtInstrumentAnchor(GripPlacement original, GripPlacement fit,
                GripPoint sourcePoint, GripPoint targetPoint, GripRotation turn)
            {
                GripPoint local = original.Unapply(sourcePoint);
                var rotation = turn.Multiply(original.Rotation);
                return new GripPlacement(targetPoint - rotation.Rotate(local.Scale(fit.Scale)), rotation, fit.Scale);
            }

            private static GripRotation LimitInstrumentTurn(GripRotation turn, double limitDegrees)
            {
                double angle = 2.0 * Math.Acos(Math.Min(1.0, Math.Abs(turn.W)));
                double limit = limitDegrees * Math.PI / 180.0;
                if (angle <= limit) return turn;
                var identity = new GripPlacement(default(GripPoint), new GripRotation(0, 0, 0, 1), new GripPoint(1, 1, 1));
                return BlendGrip(identity, new GripPlacement(default(GripPoint), turn, identity.Scale), (float)(limit / angle)).Rotation;
            }

            private static GripPoint ClosestInstrumentPart(GripBox part, GripPoint sample, InstrumentKind kind, bool hand)
            {
                // The violin's narrow positive-X end is its neck, and the mic's negative-X end is its handle.
                // The bow shares the mesh but must never participate in selecting the violin's main hand.
                GripPoint p = part.World.Unapply(sample);
                if (hand && kind == InstrumentKind.Violin) p = new GripPoint(Math.Max(-6.0, p.X), p.Y, p.Z);
                if (hand && kind == InstrumentKind.Microphone) p = new GripPoint(Math.Min(2.0, p.X), p.Y, p.Z);
                GripPoint center = part.Center, extent = part.Extent;
                p -= center;
                GripPoint clamped = new GripPoint(GripClamp(p.X, extent.X), GripClamp(p.Y, extent.Y), GripClamp(p.Z, extent.Z)) + center;
                return part.World.Apply(clamped);
            }

            private bool ReadInstrumentHand(int hand, GripBox part, InstrumentKind kind,
                GripPlacement original, GripPlacement world, GripPlacement sourceRoot, GripPlacement targetRoot, out InstrumentHand result)
            {
                result = default(InstrumentHand);
                object bone = hand == 0 ? b.LHandNameObj : b.RHandNameObj;
                if (bone == null || !TargetHasSocket(bone) ||
                    !(bool)b.DoesSocketExist.Invoke(playback.Proxy, new[] { bone })) return false;
                var source = ReadGripBone(playback.Proxy, bone, b.ComponentSpace);
                var targetHand = ReadGripBone(target.MeshComponent, bone, b.ComponentSpace);
                result.Source = sourceRoot.Unapply(source.Origin);
                result.Target = targetRoot.Unapply(gripNeutralDigits != 0 ? NeutralGripPoint(10 + hand) : targetHand.Origin);
                var sourceRotation = sourceRoot.Rotation.Inverse().Multiply(source.Rotation);
                var targetRotation = targetRoot.Rotation.Inverse().Multiply(targetHand.Rotation);
                result.Turn = LimitInstrumentTurn(targetRotation.Multiply(sourceRotation.Inverse()), 32.0);
                var probe = world.Apply(original.Unapply(result.Source));
                var contact = ClosestInstrumentPart(part, probe, kind, true);
                result.Distance = (original.Apply(world.Unapply(contact)) - result.Source).Length;
                return result.Distance <= 23.0;
            }

            private static float InstrumentFaceWeight(InstrumentKind kind, double distance)
            {
                double contact = kind == InstrumentKind.Microphone ? 13.0 : kind == InstrumentKind.Violin ? 8.0 : 10.0;
                double release = kind == InstrumentKind.Microphone ? 22.0 : kind == InstrumentKind.Violin ? 15.0 : 19.0;
                float t = (float)Math.Max(0.0, Math.Min(1.0, (release - distance) / (release - contact)));
                return t * t * (3f - 2f * t);
            }

            private bool InstrumentFaceFit(InstrumentHold instrument, GripPlacement original, GripPlacement fit, GripPlacement world,
                GripPlacement sourceRoot, GripPlacement targetRoot, out GripPlacement faceFit, out float weight)
            {
                faceFit = fit;
                weight = 0f;
                if (!instrument.HasMouthAnchors || b.HeadNameObj == null || !TargetHasSocket(b.HeadNameObj)) return false;
                GripPoint srcLip = instrument.SourceLip, dstLip = instrument.TargetLip;
                bool violin = instrument.Kind == InstrumentKind.Violin;
                if (violin)
                {
                    // Head-local X points upward. The violin body rests below the lips.
                    var belowLips = new GripPoint(-2.5, 0.6, 0);
                    srcLip += belowLips;
                    dstLip += belowLips;
                }
                var sourceHead = ReadGripBone(playback.Proxy, b.HeadNameObj, b.ComponentSpace);
                var targetHead = ReadGripBone(target.MeshComponent, b.HeadNameObj, b.ComponentSpace);
                GripPoint donorPoint = sourceRoot.Unapply(sourceHead.Apply(srcLip));
                GripPoint actorPoint = targetRoot.Unapply(targetHead.Apply(dstLip));
                var donorProbe = world.Apply(original.Unapply(donorPoint));
                GripBox part = instrument.Instrument;
                double distance;
                if (violin)
                {
                    var chinRest = ClosestInstrumentPart(part, donorProbe, instrument.Kind, false);
                    distance = (donorPoint - original.Apply(world.Unapply(chinRest))).Length;
                }
                else
                {
                    var axis = new GripPoint(part.Extent.X, 0, 0);
                    var mouthEnd = original.Apply(world.Unapply(part.World.Apply(part.Center + axis)));
                    distance = (donorPoint - mouthEnd).Length;
                    if (instrument.Kind == InstrumentKind.Flute)
                    {
                        var oppositeEnd = original.Apply(world.Unapply(part.World.Apply(part.Center - axis)));
                        distance = Math.Min(distance, (donorPoint - oppositeEnd).Length);
                    }
                }
                weight = InstrumentFaceWeight(instrument.Kind, distance);
                if (!(weight > 0f)) return false;
                var from = sourceRoot.Rotation.Inverse().Multiply(sourceHead.Rotation);
                var to = targetRoot.Rotation.Inverse().Multiply(targetHead.Rotation);
                var turn = LimitInstrumentTurn(to.Multiply(from.Inverse()), 40.0);
                faceFit = PlaceAtInstrumentAnchor(original, fit, donorPoint, actorPoint, turn);
                return true;
            }

            private static bool IsSupportedAssembly(InstrumentKind kind)
            {
                return kind == InstrumentKind.Ground || kind == InstrumentKind.MicStand ||
                    kind == InstrumentKind.Strings || kind == InstrumentKind.HeadContact;
            }

            private static GripPlacement ScaleFromRoot(GripPlacement original, double ratio)
            {
                return new GripPlacement(original.Origin * ratio, original.Rotation, original.Scale * ratio);
            }

            // The bottom of the pole is a pivot. Match the donor lip vector from that pivot, preserving
            // the animated separation between the singer and the microphone, including during a lean.
            private static GripPlacement FitStandingMic(GripPlacement original, GripPlacement baseline,
                GripPoint foot, GripPoint sourceLip, GripPoint targetLip)
            {
                var pivot = baseline.Apply(original.Unapply(foot));
                var from = baseline.Apply(original.Unapply(sourceLip)) - pivot;
                var to = targetLip - pivot;
                GripRotation turn;
                if (from.Length < 45.0 || !GripRotation.Align(from, to, out turn)) return baseline;
                double lengthScale = Math.Max(0.88, Math.Min(1.12, to.Length / from.Length));
                var scaled = new GripPlacement(baseline.Origin, baseline.Rotation, baseline.Scale * lengthScale);
                return PlaceAtInstrumentAnchor(original, scaled, foot, pivot, LimitInstrumentTurn(turn, 12.0));
            }

            private static GripPoint LowerPoleEnd(GripBox pole, GripPlacement original, GripPlacement world)
            {
                var axis = new GripPoint(pole.Extent.X, 0, 0);
                var a = original.Apply(world.Unapply(pole.World.Apply(pole.Center - axis)));
                var b = original.Apply(world.Unapply(pole.World.Apply(pole.Center + axis)));
                return a.Z < b.Z ? a : b;
            }

            private static double DistanceToPart(GripBox part, GripPlacement original, GripPlacement world, GripPoint probe)
            {
                var nearest = ClosestInstrumentPart(part, world.Apply(original.Unapply(probe)), InstrumentKind.Other, false);
                return (original.Apply(world.Unapply(nearest)) - probe).Length;
            }

            private GripPlacement PlaceMicStand(InstrumentHold state, GripPlacement original, GripPlacement world,
                GripPlacement baseline, GripPlacement sourceRoot, GripPlacement targetRoot)
            {
                if (!state.HasMouthAnchors || state.LowerStand == null || state.UpperStand == null) return baseline;
                var src = sourceRoot.Unapply(ReadGripBone(playback.Proxy, b.HeadNameObj, b.ComponentSpace).Apply(state.SourceLip));
                var dst = targetRoot.Unapply(ReadGripBone(target.MeshComponent, b.HeadNameObj, b.ComponentSpace).Apply(state.TargetLip));
                double gap = DistanceToPart(state.Instrument, original, world, src);
                if (state.MicHead != null) gap = Math.Min(gap, DistanceToPart(state.MicHead, original, world, src));
                float weight = InstrumentFaceWeight(InstrumentKind.Microphone, gap);
                if (!(weight > 0f)) return baseline;
                var foot = LowerPoleEnd(state.LowerStand, original, world);
                var upper = LowerPoleEnd(state.UpperStand, original, world);
                if (upper.Z < foot.Z) foot = upper;
                var planted = FitStandingMic(original, baseline, foot, src, dst);
                // The pole can also be raised in the original animation. Do not force it onto the floor.
                var lifted = PlaceAtInstrumentAnchor(original, baseline, src, dst, new GripRotation(0, 0, 0, 1));
                float lift = (float)Math.Max(0.0, Math.Min(1.0, (foot.Z - 10.0) / 20.0));
                return BlendGrip(baseline, BlendGrip(planted, lifted, lift), weight);
            }

            private static GripPlacement PlaceStrings(GripPlacement original, GripPlacement baseline, BodyLandmarks lm,
                GripPlacement sourceRoot, GripPlacement targetRoot, InstrumentHand left, InstrumentHand right)
            {
                if (!lm.HasP || !lm.HasS) return baseline;
                var donor = sourceRoot.Unapply(new GripPoint(lm.DSx, lm.DSy, lm.DSz) * 0.5 +
                    new GripPoint(lm.DPx, lm.DPy, lm.DPz) * 0.5);
                var actor = targetRoot.Unapply(new GripPoint(lm.TSx, lm.TSy, lm.TSz) * 0.5 +
                    new GripPoint(lm.TPx, lm.TPy, lm.TPz) * 0.5);
                var shift = actor - baseline.Apply(original.Unapply(donor));
                // Hand motion across the strings must not turn the whole soundboard.
                double leftWeight = Math.Max(0.0, Math.Min(1.0, (20.0 - left.Distance) / 10.0));
                double rightWeight = Math.Max(0.0, Math.Min(1.0, (20.0 - right.Distance) / 10.0));
                var fromLeft = left.Target - baseline.Apply(original.Unapply(left.Source));
                var fromRight = right.Target - baseline.Apply(original.Unapply(right.Source));
                shift = (shift * 2.0 + fromLeft * leftWeight + fromRight * rightWeight) * (1.0 / (2.0 + leftWeight + rightWeight));
                return new GripPlacement(baseline.Origin + shift, baseline.Rotation, baseline.Scale);
            }

            private static InstrumentHand SupportHand(bool left, BodyLandmarks lm, GripBox part,
                GripPlacement original, GripPlacement world, GripPlacement sourceRoot, GripPlacement targetRoot)
            {
                var hand = new InstrumentHand { Distance = double.PositiveInfinity };
                if (!(left ? lm.HasL : lm.HasR)) return hand;
                hand.Source = sourceRoot.Unapply(left ? new GripPoint(lm.DLx, lm.DLy, lm.DLz) : new GripPoint(lm.DRx, lm.DRy, lm.DRz));
                hand.Target = targetRoot.Unapply(left ? new GripPoint(lm.TLx, lm.TLy, lm.TLz) : new GripPoint(lm.TRx, lm.TRy, lm.TRz));
                hand.Distance = DistanceToPart(part, original, world, hand.Source);
                return hand;
            }

            private GripPlacement PlaceSupportedProp(FxCue cue, GripPlacement original, GripPlacement world,
                BodyLandmarks lm, float position, bool frozen)
            {
                InstrumentHold state = cue.Instrument;
                var baseline = ScaleFromRoot(original, lm.HeightRatio);
                if (state.Kind == InstrumentKind.Ground || state.Instrument == null || (cue.SyncTime && !cue.SeekDone))
                    return baseline;
                if (frozen)
                {
                    if (cue.Grip != null) cue.Grip.GoalsForThisPlacement = cue.Grip.GoalCount != 0;
                    return state.Placed ? state.Placement : baseline;
                }
                var sourceRoot = ReadGripBone(playback.Proxy, cue.SocketNameObj, b.ComponentSpace);
                var targetRoot = ReadGripBone(target.MeshComponent, cue.SocketNameObj, b.ComponentSpace);
                var part = state.Instrument;
                part.World = ReadGripBoneWorld(cue.PropSkelMesh, part.Bone);
                var left = SupportHand(true, lm, part, original, world, sourceRoot, targetRoot);
                var right = SupportHand(false, lm, part, original, world, sourceRoot, targetRoot);
                var desired = baseline;
                if (state.Kind == InstrumentKind.HeadContact)
                {
                    double lw = InstrumentFaceWeight(InstrumentKind.HeadContact, left.Distance);
                    double rw = InstrumentFaceWeight(InstrumentKind.HeadContact, right.Distance);
                    var carry = (left.Target - baseline.Apply(original.Unapply(left.Source))) * lw +
                        (right.Target - baseline.Apply(original.Unapply(right.Source))) * rw;
                    desired = new GripPlacement(baseline.Origin + carry * (1.0 / Math.Max(1.0, lw + rw)),
                        baseline.Rotation, baseline.Scale);
                }
                if (state.Kind == InstrumentKind.HeadContact && lm.HasH)
                {
                    var src = ReadGripBone(playback.Proxy, b.HeadNameObj, b.ComponentSpace);
                    var dst = ReadGripBone(target.MeshComponent, b.HeadNameObj, b.ComponentSpace);
                    var donor = sourceRoot.Unapply(src.Origin);
                    double gap = DistanceToPart(part, original, world, donor);
                    var from = sourceRoot.Rotation.Inverse().Multiply(src.Rotation);
                    var to = targetRoot.Rotation.Inverse().Multiply(dst.Rotation);
                    var atHead = PlaceAtInstrumentAnchor(original, baseline, donor, targetRoot.Unapply(dst.Origin),
                        LimitInstrumentTurn(to.Multiply(from.Inverse()), 25.0));
                    desired = BlendGrip(desired, atHead, InstrumentFaceWeight(state.Kind, gap));
                }
                if (state.Kind == InstrumentKind.MicStand)
                {
                    if (state.LowerStand != null) state.LowerStand.World = ReadGripBoneWorld(cue.PropSkelMesh, state.LowerStand.Bone);
                    if (state.UpperStand != null) state.UpperStand.World = ReadGripBoneWorld(cue.PropSkelMesh, state.UpperStand.Bone);
                    if (state.MicHead != null) state.MicHead.World = ReadGripBoneWorld(cue.PropSkelMesh, state.MicHead.Bone);
                    desired = PlaceMicStand(state, original, world, baseline, sourceRoot, targetRoot);
                }
                if (state.Kind == InstrumentKind.Strings)
                    desired = PlaceStrings(original, baseline, lm, sourceRoot, targetRoot, left, right);
                if (state.Kind == InstrumentKind.MicStand && state.LowerStand != null && state.UpperStand != null)
                {
                    if (lm.HasL)
                        left.Distance = Math.Min(left.Distance, PoleDistance(state, original, world, left.Source));
                    if (lm.HasR)
                        right.Distance = Math.Min(right.Distance, PoleDistance(state, original, world, right.Source));
                }
                if (!desired.Origin.Finite || (desired.Origin - baseline.Origin).Length > 55.0) return baseline;
                float step = state.LastPosition < 0f ? 0.017f : Math.Min(0.05f, Math.Max(0f, position - state.LastPosition));
                state.LastPosition = position;
                state.Placement = state.Placed ? BlendGrip(state.Placement, desired, Math.Min(1f, step / 0.085f)) : desired;
                state.Placed = true;
                if (gripNeutralDigits != 0 && propGripPublish != null)
                {
                    if (cue.Grip == null) cue.Grip = new PropGrip();
                    var grip = cue.Grip;
                    grip.GoalHands = grip.GoalCount = 0;
                    AddInstrumentWrist(grip, 0, left, original, state.Placement, targetRoot, true);
                    AddInstrumentWrist(grip, 1, right, original, state.Placement, targetRoot, true);
                    grip.Strength = Math.Min(1f, grip.Strength + step / 0.12f);
                    grip.GoalsForThisPlacement = grip.GoalCount != 0;
                }
                return state.Placement;
            }

            private static double PoleDistance(InstrumentHold state, GripPlacement original, GripPlacement world, GripPoint point)
            {
                return Math.Min(DistanceToPart(state.LowerStand, original, world, point),
                    DistanceToPart(state.UpperStand, original, world, point));
            }

            private bool UpdateInstrument(FxCue cue, GripPlacement original, GripPlacement world, float position,
                bool frozen, ref GripPlacement fit)
            {
                InstrumentHold state = cue.Instrument;
                if (state == null || state.Kind == InstrumentKind.Other || state.Instrument == null) return false;
                if (cue.SyncTime && !cue.SeekDone) return true;
                if (frozen)
                {
                    if (state.Placed) fit = state.Placement;
                    if (cue.Grip != null) cue.Grip.GoalsForThisPlacement = cue.Grip.GoalCount != 0;
                    return true;
                }
                var part = state.Instrument;
                part.World = ReadGripBoneWorld(cue.PropSkelMesh, part.Bone);
                var sourceRoot = ReadGripBone(playback.Proxy, cue.SocketNameObj, b.ComponentSpace);
                var targetRoot = ReadGripBone(target.MeshComponent, cue.SocketNameObj, b.ComponentSpace);
                ReadNeutralGrip();
                InstrumentHand left, right;
                bool leftNear = ReadInstrumentHand(0, part, state.Kind, original, world, sourceRoot, targetRoot, out left);
                bool rightNear = ReadInstrumentHand(1, part, state.Kind, original, world, sourceRoot, targetRoot, out right);
                if (state.Kind == InstrumentKind.Violin && leftNear) rightNear = false;
                int hand = leftNear ? 0 : rightNear ? 1 : -1;
                if (leftNear && rightNear)
                    hand = state.Hand >= 0 && Math.Abs(left.Distance - right.Distance) < 6.0 ? state.Hand :
                        left.Distance < right.Distance ? 0 : 1;
                var desired = fit;
                if (hand >= 0)
                {
                    var primary = hand == 0 ? left : right;
                    desired = PlaceAtInstrumentAnchor(original, fit, primary.Source, primary.Target, primary.Turn);
                    state.Hand = hand;
                }
                GripPlacement face;
                float facial;
                if (InstrumentFaceFit(state, original, fit, world, sourceRoot, targetRoot, out face, out facial))
                    desired = BlendGrip(desired, face, facial);
                if (!desired.Origin.Finite || (desired.Origin - fit.Origin).Length > 65.0) return true;
                float step = state.LastPosition < 0f ? 0.017f : Math.Min(0.05f, Math.Max(0f, position - state.LastPosition));
                state.LastPosition = position;
                fit = state.Placement = BlendGrip(state.Placed ? state.Placement : fit, desired, Math.Min(1f, step / 0.075f));
                state.Placed = true;
                int mode = facial > 0.6f ? 2 : hand >= 0 ? 1 : 0;
                if (mode != 0 && mode != state.LoggedMode)
                    TraceGrip("INSTRUMENT", cue, position, state.Kind.ToString() + (mode == 2 ? ",face" : ",hand"));
                state.LoggedMode = mode;

                if (gripNeutralDigits != 0 && propGripPublish != null)
                {
                    if (cue.Grip == null) cue.Grip = new PropGrip();
                    var grip = cue.Grip;
                    grip.GoalHands = grip.GoalCount = 0;
                    if (state.Kind == InstrumentKind.Violin && state.Bow != null)
                    {
                        state.Bow.World = ReadGripBoneWorld(cue.PropSkelMesh, state.Bow.Bone);
                        rightNear = ReadInstrumentHand(1, state.Bow, InstrumentKind.Other, original, world, sourceRoot, targetRoot, out right);
                    }
                    if (leftNear) AddInstrumentWrist(grip, 0, left, original, fit, targetRoot);
                    if (rightNear) AddInstrumentWrist(grip, 1, right, original, fit, targetRoot);
                    grip.Strength = Math.Min(1f, grip.Strength + step / 0.12f);
                    grip.GoalsForThisPlacement = grip.GoalCount != 0;
                }
                return true;
            }

            private static void AddInstrumentWrist(PropGrip grip, int hand, InstrumentHand observed,
                GripPlacement original, GripPlacement fit, GripPlacement targetRoot, bool fadeContact = false)
            {
                var goal = fit.Apply(original.Unapply(observed.Source));
                double shift = (goal - observed.Target).Length;
                if (shift > 11.5) return;
                float weight = fadeContact ? (float)Math.Min(1.0, Math.Min((16.0 - observed.Distance) / 6.0, (11.5 - shift) / 3.5)) : 1f;
                if (weight <= 0.001f) return;
                grip.Goals[grip.GoalCount++] = new GripGoal(hand, -1, targetRoot.Apply(goal)) { Weight = weight };
                grip.GoalHands |= 1 << hand;
            }
        }
    }
}
