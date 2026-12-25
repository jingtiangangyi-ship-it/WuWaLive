using System;
using System.Reflection;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        private static StudioBindings studioApi;
        private static string studioStatus = "UNBOUND";
        public static string StudioBindingStatus() { return studioStatus; }
        private const int FirstActor = 3;
        private const int MaxStudios = FirstActor + 6;
        private static readonly StudioActor[] studios = new StudioActor[MaxStudios];
        private static readonly bool[] waitingStage = new bool[MaxStudios];
        private static readonly int[] studioRevisions = new int[MaxStudios];
        private static readonly int[] studioSessions = new int[MaxStudios];
        private static readonly string[] studioReasons = new string[] { "", "", "", "", "", "", "", "", "" };
        private static readonly Layout[] layouts = new Layout[MaxStudios];
        private static readonly StudioPairController pairController = new StudioPairController();
        private static long studioUpdate;
        private static bool firstGuestLost;

        private static bool HasActiveStudio()
        {
            for (int i = 0; i < MaxStudios; ++i)
                if (studios[i] != null) return true;
            return false;
        }

        private static void MaintainStudioEyes()
        {
            pairController.Eyes();
        }

        private static CrossTargetEvalState StudioPairEvaluation(object target)
        {
            return pairController.Evaluation(target);
        }

        private static Assembly previewEngine;
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int PreviewReceive(IntPtr context,IntPtr bytes,int count);

        // Called only by the already attached worker. The array stays alive until
        // the native consumer has finished with this one mounted file.
        public static int ReadPreviewFile(IntPtr path,IntPtr receiver,IntPtr context)
        {
            Assembly engine=previewEngine;
            if(engine==null)return 10;
            Type array=engine.GetType("UnrealEngine.TArray`1",true).MakeGenericType(typeof(byte));
            var library=engine.GetType("UnrealEngine.UKuroStaticLibrary",true);
            var load=library.GetMethod("LoadFileToArray",new Type[]{typeof(string),array.MakeByRefType()});
            if(load==null || load.ReturnType!=typeof(bool))return 11;
            Type script=engine.GetType("UnrealEngine.FScriptArray",true);
            int offset=Marshal.OffsetOf(script,"Data").ToInt32();
            var receive=(PreviewReceive)Marshal.GetDelegateForFunctionPointer(receiver,typeof(PreviewReceive));
            using(IDisposable buffer=(IDisposable)Activator.CreateInstance(array)){
                object[] args=new object[]{"../../../"+Marshal.PtrToStringAnsi(path),buffer};
                if(!(bool)load.Invoke(null,args))return 12;
                int count=(int)array.GetProperty("Count").GetValue(buffer,null);
                IntPtr native=(IntPtr)array.GetProperty("NativePtr").GetValue(buffer,null);
                if(count<=0||native==IntPtr.Zero)return 13;
                return receive(context,Marshal.ReadIntPtr(native,offset),count);
            }
        }

        private static void BindStudio(Assembly game, Assembly core, Assembly engine)
        {
            previewEngine = engine;
            studioApi = null;
            if (crossApi == null || crossPhysicsApi == null)
            {
                studioStatus = "STUDIO_REQUIRES_MESH_AND_PHYSICS";
                return;
            }
            try
            {
                studioApi = new StudioBindings(game, core, engine);
                studioStatus = "PASS";
            }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                studioStatus = Describe("STUDIO_BIND_FAILED", error);
            }
        }

        private static void CloseSlot(int slot, string reason)
        {
            if (slot < 0 || slot >= MaxStudios) return;
            if (slot >= FirstActor) StopExprFx(slot - FirstActor, "WuWaLiveExprFx:close_slot");
            studioReasons[slot] = reason;
            if (slot == 0) {
                primaryFreeze = null;
                firstGuestLost = reason != "SWITCH";
            }
            pairController.OnSlotClosed(slot);
            StudioActor current = studios[slot];
            studios[slot] = null;
            if (current == null) return;
            current.Dispose();
            Trace("STUDIO_EXIT slot=" + slot + " " + reason);
        }

        private static void CloseStudio(string reason,bool keepActors=false,bool keepWaiting=false)
        {
            firstGuestLost = false;
            primaryFreeze = null;
            pairController.StopPair();
            pairController.ClearMirrors();
            bool any = false;
            for (int i = (keepActors?FirstActor:MaxStudios) - 1; i >= 0; --i)
            {
                if (i >= FirstActor) StopExprFx(i - FirstActor, "WuWaLiveExprFx:close_studio");
                studioReasons[i] = reason;
                if(!keepWaiting)waitingStage[i] = false;
                StudioActor current = studios[i];
                studios[i] = null;
                if (current != null)
                {
                    any = true;
                    current.Dispose();
                }
            }
            if (any) Trace("STUDIO_EXIT " + reason);
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int StudioPoll(int revision,int session,int state,float time,float duration,
            float guest,float length,IntPtr settings,IntPtr expression,IntPtr reason);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int StudioSlotPoll(int slot,int revision,int session,int state,float time,float duration,
            float guest,float length,IntPtr settings,IntPtr expression,IntPtr reason);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void StudioLivePose(int slot,int session,int placement,float side,float forward,float height,float yaw,int valid);
        [StructLayout(LayoutKind.Sequential)]
        private struct HandWorld
        {
            internal double X,Y,Z;
            internal float Qx,Qy,Qz,Qw,Sx,Sy,Sz;
        }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int HandFrame(ref HandWorld playerWorld,ref HandWorld guestWorld,float time,float release,int session,int kind,IntPtr donor);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int MirrorBeginFn(int slot, IntPtr target, IntPtr targetAsset, int targetCount,
            IntPtr targetIndex, IntPtr targetParent, IntPtr targetPose, IntPtr targetTips, int targetUpperNeck);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void EnsembleWorldFn(int castIndex, ref HandWorld world);
        private static HandFrame handFrame;
        private static EnsembleWorldFn ensembleWorld;
        private static StudioPoll studioPoll;
        private static StudioSlotPoll studioSlotPoll;
        private static StudioLivePose studioLivePose;
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int StageGuide(int origin,int state,float x,float y,float aheadX,float aheadY);
        private static StageGuide stageGuide;
        public static void InitializeStageGuide(IntPtr callback)
        {
            stageGuide=callback==IntPtr.Zero?null:(StageGuide)Marshal.GetDelegateForFunctionPointer(callback,typeof(StageGuide));
        }
        private static MirrorBeginFn mirrorBegin;
        private static CrossBeginFn guestBegin,pairBegin;
        private static CrossControlFn guestControl;
        private static CrossSampleFn guestSample;
        private static int primarySeek,primaryTransport;
        public static void InitializeStudio(IntPtr poll,IntPtr begin,IntPtr sample,IntPtr control,IntPtr pair,IntPtr hands)
        {
            handFrame=(HandFrame)Marshal.GetDelegateForFunctionPointer(hands,typeof(HandFrame));
            studioPoll=(StudioPoll)Marshal.GetDelegateForFunctionPointer(poll,typeof(StudioPoll));
            pairBegin=(CrossBeginFn)Marshal.GetDelegateForFunctionPointer(pair,typeof(CrossBeginFn));
            guestBegin=(CrossBeginFn)Marshal.GetDelegateForFunctionPointer(begin,typeof(CrossBeginFn));
            guestSample=(CrossSampleFn)Marshal.GetDelegateForFunctionPointer(sample,typeof(CrossSampleFn));
            guestControl=(CrossControlFn)Marshal.GetDelegateForFunctionPointer(control,typeof(CrossControlFn));
        }

        public static void InitializeStudioSquad(IntPtr slotPoll)
        {
            studioSlotPoll = slotPoll == IntPtr.Zero ? null :
                (StudioSlotPoll)Marshal.GetDelegateForFunctionPointer(slotPoll, typeof(StudioSlotPoll));
        }

        public static void InitializeStudioLivePose(IntPtr publish)
        {
            studioLivePose = publish == IntPtr.Zero ? null :
                (StudioLivePose)Marshal.GetDelegateForFunctionPointer(publish,typeof(StudioLivePose));
        }

        public static void InitializeStudioMirror(IntPtr bindMirror)
        {
            mirrorBegin = bindMirror == IntPtr.Zero ? null :
                (MirrorBeginFn)Marshal.GetDelegateForFunctionPointer(bindMirror,typeof(MirrorBeginFn));
        }

        public static void InitializeStudioEnsemble(IntPtr castWorld)
        {
            ensembleWorld = castWorld == IntPtr.Zero ? null :
                (EnsembleWorldFn)Marshal.GetDelegateForFunctionPointer(castWorld,typeof(EnsembleWorldFn));
        }

        private sealed class Layout
        {
            internal readonly string Mesh,Graph,Motion,Face,Primary,Loop,Idle;
            internal readonly int Id,Session,Seek,MainSeek,Step,MainStep,Origin;
            internal readonly float Side,Forward,Height,Yaw,Rate,Time,MainTime;
            internal readonly bool Snap,Paused,MainPaused,Mirror,Automatic,BoneEdit;
            internal readonly int Kind,PairA,PairB;
            internal readonly int[] EnsembleSlots;
            internal readonly float PairDistance,PairYaw;
            // Indexed by the session-only interaction IDs in WuWaLiveInteraction.hpp.
            private static readonly string[] actionNames={"HAND","HUG","CARRY","PIGGYBACK","BACK_HUG","HEAD_PAT","HIGH_FIVE","PARTNER_LIFT","DANCE_DIP","SHAKE","TALK","DUET"};
            internal static readonly float[] reachEnds={1.36f,1.6f,1.52f,1.36f,1.06f,1.04f,.86f,1.25f,1.18f,.70f,.81f,.25f};
            internal static readonly float[] holdStarts={1.93f,3.2f,3.5f,3.45f,2.52f,2.10f,1.21f,2.96f,2.83f,1.06f,1.48f,.5f};
            private static readonly float[] releaseEnds={1.33f,2.05f,3.25f,3.2f,1.96f,1.92f,.9f,2.96f,2.8f,1.08f,1.20f,0f};
            // A solo uses the lead slot twice on the existing wire. Acquire only one evaluation.
            internal bool SoloDance {get{return Kind==11 && PairA>=FirstActor && PairA==PairB && EnsembleSlots==null;}}
            internal int CastCount {get{return EnsembleSlots!=null?EnsembleSlots.Length:Hand==0?0:SoloDance?1:2;}}
            internal int CastSlot(int index){return EnsembleSlots!=null?(index>=0&&index<EnsembleSlots.Length?EnsembleSlots[index]:-99):(index==0?PairA:index==1?PairB:-99);}
            internal bool CastContains(int slot){
                if(Hand==0)return false;
                if(EnsembleSlots!=null){
                    for(int k=0;k<EnsembleSlots.Length;++k)if(EnsembleSlots[k]==slot)return true;
                    return false;
                }
                return PairA==slot||PairB==slot;
            }
            internal string ActionName {get{return SoloDance?"SOLO_MMD":EnsembleSlots!=null?"ENSEMBLE_MMD":actionNames[Kind];}}
            internal float ReleaseEnd {get{return releaseEnds[Kind];}}
            internal string Phase(float time,float release)
            {
                if(release>=0)return "_RELEASE";
                return time<reachEnds[Kind]?"_REACH":time<holdStarts[Kind]?"_MEET":"_HOLD";
            }
            internal readonly float Delay,InteractionRate=1;
            internal readonly int Cue,Transport,Hand,Placement,FaceEffects,TrailLength=100;
            internal readonly bool TrailMotion;
            internal readonly int TongueReach,TongueCurl,TongueSide,TongueArch,TongueRoll;
            private static float Number(string s){return float.Parse(s,CultureInfo.InvariantCulture);}
            internal Layout(string wire,string face)
            {
                var a=wire.Split('\n');
                if(a[0]=="Actor"){
                    Origin=int.Parse(a[1]); Session=int.Parse(a[2]);
                    if(Session==0)return;
                    Id=int.Parse(a[3]);Mesh=a[4];Graph=a[5];Motion=a[6];Idle=a[7];
                    Side=Number(a[8]);Forward=Number(a[9]);Height=Number(a[10]);Yaw=Number(a[11]);
                    Placement=int.Parse(a[12]);Snap=false;Automatic=true;Rate=Number(a[17]);Face=face??"";
                    Paused=a[13]=="1";Seek=int.Parse(a[14]);Time=Number(a[15]);Step=int.Parse(a[16]);
                    FaceEffects=a.Length>19?int.Parse(a[19]):0;
                    if(a.Length>21){TrailLength=int.Parse(a[20]);TrailMotion=a[21]=="1";}
                    if(a.Length>23){TongueReach=int.Parse(a[22]);TongueCurl=int.Parse(a[23]);}
                    if(a.Length>26){TongueSide=int.Parse(a[24]);TongueArch=int.Parse(a[25]);TongueRoll=int.Parse(a[26]);}
                    if(a.Length>=32){
                        Hand=int.Parse(a[27]);Kind=int.Parse(a[28]);
                        PairA=int.Parse(a[29]);PairB=int.Parse(a[30]);InteractionRate=Number(a[31]);
                        if(Kind==11&&a.Length>32&&!string.IsNullOrEmpty(a[32])){
                            var parts=a[32].Split(',');
                            if(parts.Length>=2&&parts.Length<=6){
                                var slots=new int[parts.Length];
                                bool ok=true;
                                for(int k=0;k<parts.Length;++k){
                                    int v;
                                    if(!int.TryParse(parts[k],out v)||v<FirstActor||v>=MaxStudios){ok=false;break;}
                                    slots[k]=v;
                                }
                                if(ok)EnsembleSlots=slots;
                            }
                        }
                    }
                    BoneEdit=a[18]=="2"||(Paused&&a[18]=="1");
                    return;
                }
                Session=int.Parse(a[0]); Id=int.Parse(a[1]);Mesh=a[2];Graph=a[3];Motion=a[4];
                Side=Number(a[5]);Forward=Number(a[6]);Height=Number(a[7]);Yaw=Number(a[8]);Snap=a[9]=="1";
                Rate=Number(a[10]);Paused=a[11]=="1";Seek=int.Parse(a[12]);Time=Number(a[13]);
                MainSeek=int.Parse(a[14]);MainTime=Number(a[15]);MainPaused=a[16]=="1";
                Primary=a[17];Loop=a[18];Idle=a[19];Step=int.Parse(a[20]);MainStep=int.Parse(a[21]);Face=face;
                Mirror=a[23]=="1";Delay=Number(a[24]);Cue=int.Parse(a[25]);Transport=int.Parse(a[26]);Hand=int.Parse(a[27]);Placement=int.Parse(a[28]);Kind=int.Parse(a[29]);Automatic=a[30]=="1";
                PairA=a.Length>32?int.Parse(a[31]):-1;
                PairB=a.Length>32?int.Parse(a[32]):0;
                PairDistance=a.Length>34?Number(a[33]):0;
                PairYaw=a.Length>34?Number(a[34]):0;
            }
        }

        private static float BoundTime(float t,float duration){return Math.Max(0,Math.Min(t,duration-.001f));}
        private static void PrimaryTimeline(out float position,out float duration)
        {
            position=-1;duration=0;
            Layout master=layouts[0];
            bool anyActor=false;
            for(int i=0;i<FirstActor;++i)if(studios[i]!=null){anyActor=true;break;}
            if(master==null||!anyActor)return;
            bool proxy=cross!=null;
            if(proxy && (cross.Generation==0||!ValidObject(cross.Proxy)))return;
            if(!proxy && (pending!=null||!ValidObject(activeMontage)||!ValidObject(montageOwner)))return;
            duration=proxy?cross.Length:api.SequenceLength(sourceSequence??sourceMontage);
            if(!(duration>0))return;
            position=(proxy?crossApi.GetPosition(cross.Proxy):api.GetPosition(montageOwner,activeMontage))%duration;
            if(primaryTransport!=master.Transport){
                primaryTransport=master.Transport;
                if(proxy)PauseCross(cross,master.MainPaused);
                else if(paused!=master.MainPaused){
                    if(paused)api.Resume(montageOwner,activeMontage);else api.Pause(montageOwner,activeMontage);
                    paused=master.MainPaused;
                }
            }
            if(primarySeek==master.MainSeek)return;
            if(master.Cue!=0){
                if(studios[0]!=null&&!studios[0].Ready)return;
                for(int i=0;i<MaxStudios;++i)
                    if(layouts[i]!=null&&layouts[i].Mirror&&studios[i]!=null&&!studios[i].Ready)return;
            }
            string path=proxy?cross.Path:activeAsset;
            if(master.Primary.Length!=0&&path!=master.Primary&&path!=master.Loop)return;
            primarySeek=master.MainSeek;
            float requested=master.MainTime;
            if(master.MainStep!=0)requested+=master.MainStep*api.FrameInterval(proxy?cross.Asset:sourceSequence??sourceMontage,requested);
            position=BoundTime(requested,duration);
            if(proxy){
                if(cross.Paused)PauseCross(cross,false);
                crossApi.Seek(cross.Proxy,position);
                primaryFreeze=master.MainPaused?cross:null;
                if(primaryFreeze!=null)crossApi.Rate(cross.Proxy,0);
            }else{
                api.SetPosition(montageOwner,activeMontage,position);
                if(paused!=master.MainPaused){
                    if(paused)api.Resume(montageOwner,activeMontage);else api.Pause(montageOwner,activeMontage);
                    paused=master.MainPaused;
                }
            }
        }
        private static CrossPlayback primaryFreeze;
        private static bool castActive;
        private static void UpdateStudio(long now,bool crossEffects,string blocked,bool walking,bool interruptHand)
        {
            if(studioPoll==null && studioSlotPoll==null)return;
            try {
                ++studioUpdate;
                if(studioApi!=null)studioApi.RefreshRoster(now);
                float position,duration;
                if(blocked==null&&!walking)PrimaryTimeline(out position,out duration);
                else {position=-1;duration=0;}
                if(blocked==null){
                    for(int i=0;i<FirstActor;++i)
                        if(studios[i]!=null)studios[i].OnPlayerMotion(walking);
                    if(!castActive)pairController.OnPlayerMotion(layouts[0],walking,interruptHand);
                }
                if(blocked==null&&studioApi!=null&&stageGuide!=null)studioApi.PublishGuide(now);
                int slotCount = studioSlotPoll != null ? MaxStudios : 1;
                bool transient=studioApi!=null && (blocked=="FIRST_PERSON" || blocked=="CINEMA" || blocked=="POSE" ||
                    blocked=="POSITION_STATE" || blocked=="MOVE_STATE" || blocked=="MOVE_SPEED" || blocked=="MOVE_INPUT");
                if(studioLivePose!=null && studioApi!=null && blocked==null){
                    for(int i=0;i<FirstActor;++i)
                        if(studios[i]!=null)studios[i].PublishLivePose();
                }
                for(int slot=0;slot<slotCount;++slot){
                    StudioActor actor = studios[slot];
                    int state = actor==null ? (waitingStage[slot]?0:-1) : (actor.Ready?1:0) | (walking?2:0) | (actor.Away?4:0);
                    // Keep the shared timeline alive for surviving guests, independently of pair status text.
                    if(slot==0 && firstGuestLost)state=8 | (walking?2:0);
                    float posArg = slot==0 ? position : -1f;
                    float durArg = slot==0 ? duration : 0f;
                    int rev = studioSlotPoll != null
                        ? studioSlotPoll(slot,studioRevisions[slot],studioSessions[slot],state,posArg,durArg,
                            actor==null?-1:actor.Position,actor==null?0:actor.Length,buffers.Duo,buffers.DuoFace,
                            buffers.Write(9,studioReasons[slot]))
                        : studioPoll(studioRevisions[0],studioSessions[0],state,posArg,durArg,
                            actor==null?-1:actor.Position,actor==null?0:actor.Length,buffers.Duo,buffers.DuoFace,
                            buffers.Write(9,studioReasons[0]));
                    bool resume=waitingStage[slot] && blocked==null && studioApi!=null;
                    if(rev!=studioRevisions[slot] || resume){
                        Layout next=rev==studioRevisions[slot]?layouts[slot]:new Layout(buffers.ReadInputAt(buffers.Duo),buffers.ReadInputAt(buffers.DuoFace));
                        studioRevisions[slot]=rev;
                        if(resume || next.Session!=studioSessions[slot]||
                            (slot>=FirstActor&&studios[slot]!=null&&studios[slot].NativeGraph!=(next.Graph=="@Studio37"))){
                            CloseSlot(slot,"SWITCH");
                            studioSessions[slot]=next.Session;
                            waitingStage[slot]=slot>=FirstActor && next.Session!=0 && transient;
                            if(slot>=FirstActor && next.Session!=0)
                                Trace("STAGE_REQUEST slot="+slot+" role="+next.Id+" status="+(blocked??(studioApi==null?studioStatus:"READY")));
                            if(slot==0)primarySeek=primaryTransport=0;
                            if(studioSessions[slot]!=0&&blocked==null&&studioApi!=null){
                                studioReasons[slot]="";
                                if(next.Origin!=0)studioApi.CaptureOrigin(next.Origin);
                                studios[slot]=new StudioActor(slot,next);
                                studios[slot].Load(now);
                            }
                        }
                        if(slot>=FirstActor&&next.Hand==0&&layouts[slot]!=null&&layouts[slot].Hand!=0)
                            studioReasons[slot]="";
                        if(slot==0 && next.Hand!=0 && (layouts[0]==null||layouts[0].Hand==0))studioReasons[0]="";
                        layouts[slot]=next;
                        if(studios[slot]!=null)studios[slot].CurrentLayout=next;
                        if(slot==0 && blocked==null && !walking && (next.Cue!=0||next.Transport!=primaryTransport))
                            PrimaryTimeline(out position,out duration);
                    }
                }
                bool anySession=false;
                for(int i=0;i<slotCount;++i)if(studioSessions[i]!=0){anySession=true;break;}
                if(!anySession){
                    if(castActive){pairController.StopPair();castActive=false;}
                    return;
                }
                if(blocked!=null||studioApi==null){CloseStudio(blocked??studioStatus,false,transient);return;}
                for(int i=0;i<slotCount;++i){
                    if(studios[i]!=null)studios[i].Tick(now,crossEffects);
                }
                Layout cast=null;
                for(int i=FirstActor;i<MaxStudios;++i){
                    Layout candidate=layouts[i];
                    if(candidate==null||candidate.Hand==0||candidate.PairA!=i)continue;
                    int other=candidate.PairB;
                    bool ok=other>=FirstActor&&other<MaxStudios&&(other!=i||candidate.SoloDance)&&studios[i]!=null&&studios[other]!=null;
                    if(ok&&candidate.EnsembleSlots!=null){
                        for(int k=0;k<candidate.EnsembleSlots.Length;++k){
                            int s=candidate.EnsembleSlots[k];
                            if(s<FirstActor||s>=MaxStudios||studios[s]==null){ok=false;break;}
                        }
                    }
                    if(ok)cast=candidate;
                    break;
                }
                if(cast==null&&castActive){
                    pairController.StopPair();
                    studioReasons[0]="";
                }
                castActive=cast!=null;
                pairController.UpdateRigBindings(FirstActor,MaxStudios,cast);
                if(cast!=null){
                    pairController.Tick(now,cast);
                    studioReasons[cast.PairA]=studioReasons[0];
                    return;
                }
                Layout master=layouts[0];
                if(master!=null && master.Session!=0){
                    bool playerInPair = master.PairA==-1 || master.PairB==-1;
                    bool suspendInteraction = playerInPair && (walking||interruptHand);
                    if(!suspendInteraction)pairController.Tick(now,master);
                }
            }catch(Exception error){
                if(studioApi!=null)studioApi.ClearRoster();
                Trace(Describe("STUDIO_FAILED",error));
                CloseStudio("FAILED "+error.Message);
            }
        }

        // Optional studio-only material tracks. The actor owns each returned handle.
        private sealed class FaceMaterialApi
        {
            internal readonly Type Data;
            internal readonly MethodInfo Loader, Controller, Ready, Add, Remove;

            internal FaceMaterialApi(Assembly engine,Type resources)
            {
                Type ctrl=BoneType(engine,"UKuroMaterialControllerComponent");
                Data=BoneType(engine,"UKuroMaterialControllerDataAsset");
                Loader=CrossBindings.LoadMethod(resources,Data);
                Controller=ctrl.GetMethod("AddOrGetMaterialControllerComponentFromActor",new[]{BoneType(engine,"AActor")});
                Ready=ctrl.GetMethod("CheckInit",Type.EmptyTypes);
                Add=ctrl.GetMethod("AddEffect",new[]{Data,typeof(bool),typeof(bool),BoneType(engine,"USkeletalMeshComponent"),typeof(bool),typeof(int)});
                Remove=ctrl.GetMethod("RemoveEffect",new[]{typeof(int),typeof(int)});
                if(Controller==null||!Controller.IsStatic||Controller.ReturnType!=ctrl||Ready==null||Ready.ReturnType!=typeof(bool)||
                   Add==null||Add.ReturnType!=typeof(int)||Remove==null||Remove.ReturnType!=typeof(void))
                    throw new MissingMethodException("Studio material effects");
            }
        }

        private sealed class FaceMaterial
        {
            private CrossLoad request;
            private int handle=-1;
            private long since;
            private object controller;
            private bool failed;

            internal void Clear(object resource)
            {
                try {
                    if(handle>=0&&ValidObject(controller))
                        studioApi.Materials.Remove.Invoke(controller,new object[]{handle,-1});
                } catch(TargetInvocationException error) {
                    Trace(Describe("FACE_FX_REMOVE_FAILED",error));
                } finally {
                    handle=-1;controller=null;failed=false;
                    var pending=request;request=null;
                    if(pending!=null)pending.Cancel(resource);
                }
            }

            internal void Tick(long now,object owner,object mesh,object resource,string path)
            {
                if(failed||handle>=0)return;
                var binding=studioApi.Materials;
                if(binding==null){failed=true;Trace("FACE_FX_UNAVAILABLE");return;}
                try {
                    if(request==null){
                        since=now;
                        request=new CrossLoad(binding.Data,path);
                        request.Start(crossApi,resource,binding.Loader);
                    }
                    if(request.Failed||now-since>LoadTimeoutMs){
                        Clear(resource);failed=true;Trace("FACE_FX_LOAD_FAILED "+path);return;
                    }
                    var data=request.ReadyAsset;
                    if(data==null)return;
                    controller=binding.Controller.Invoke(null,new[]{owner});
                    if(!ValidObject(controller)||!(bool)binding.Ready.Invoke(controller,null)||!ValidObject(data)){
                        failed=true;Trace("FACE_FX_NOT_READY "+path);return;
                    }
                    handle=(int)binding.Add.Invoke(controller,new object[]{data,true,false,mesh,false,-1});
                    failed=handle<0;
                    Trace("FACE_FX handle="+handle+" "+path);
                } catch(TargetInvocationException error) {
                    failed=true;Trace(Describe("FACE_FX_FAILED",error));
                }
            }
        }

        private sealed class TearApi
        {
            internal readonly MethodInfo Exists,Attach,Move,Scale;
            internal readonly ConstructorInfo Vector,Rotator;
            internal readonly object Relative;
            internal readonly ConstructorInfo HeadName;
            internal TearApi(Assembly engine)
            {
                var scene=BoneType(engine,"USceneComponent");
                var name=BoneType(engine,"FName");
                var vec=BoneType(engine,"FVector");
                var rot=BoneType(engine,"FRotator");
                var rule=BoneType(engine,"EAttachmentRule");
                var hit=BoneType(engine,"FHitResult");
                var xyz=new[]{typeof(float),typeof(float),typeof(float)};
                Vector=vec.GetConstructor(xyz);
                Rotator=rot.GetConstructor(xyz);
                HeadName=name.GetConstructor(new[]{typeof(string)});
                Relative=Enum.Parse(rule,"KeepRelative");
                Exists=scene.GetMethod("DoesSocketExist",new[]{name});
                Attach=scene.GetMethod("K2_AttachToComponent",new[]{scene,name,rule,rule,rule,typeof(bool),typeof(bool)});
                Move=scene.GetMethod("K2_SetRelativeLocationAndRotation",new[]{vec,rot,typeof(bool),hit.MakeByRefType(),typeof(bool)});
                Scale=scene.GetMethod("SetRelativeScale3D",new[]{vec});
                if(HeadName==null||Vector==null||Rotator==null||Exists==null||Exists.ReturnType!=typeof(bool)||
                   Attach==null||Attach.ReturnType!=typeof(bool)||Move==null||Scale==null)
                    throw new MissingMethodException("Tear attachment");
            }
        }

        private sealed class TearPair
        {
            private CrossLoad request;
            private readonly object[] props=new object[2],parts=new object[2];
            private CrossLoad clip;
            private int appliedLength;
            internal readonly bool Dynamic;
            private readonly float[] descent;
            private readonly int[] lastStep={-1,-1};
            private object dropRotation;
            internal TearPair(bool dynamicTrail,float[] path){Dynamic=dynamicTrail;descent=path;}
            private void Roll(long now,TearApi binding,int percent)
            {
                for(int eye=0;eye<2;++eye){
                    long phase=(now-since+eye*1950)%2400;
                    int step=phase<450?0:phase>=1850?33:(int)(Math.Min(1,(phase-450)/1200.0)*32*percent*.01+.5);
                    if(lastStep[eye]==step)continue;
                    if(step==33)crossApi.SetPropHidden(props[eye],true);
                    else{
                        int k=(eye*33+step)*3;
                        var pos=binding.Vector.Invoke(new object[]{descent[k],descent[k+1],descent[k+2]});
                        binding.Move.Invoke(parts[eye],new object[]{pos,dropRotation,false,null,true});
                        if(lastStep[eye]==33)crossApi.SetPropHidden(props[eye],false);
                    }
                    lastStep[eye]=step;
                }
            }
            private void ScaleTrail(TearApi binding,float[] fit,int percent)
            {
                for(int eye=0;eye<2;++eye){
                    var size=binding.Vector.Invoke(new object[]{.86f,.86f,fit[eye*6+5]*(percent*.01f)});
                    binding.Scale.Invoke(parts[eye],new[]{size});
                }
                appliedLength=percent;
            }
            private long since;
            private bool failed;
            private object head;
            internal void Clear(object resource)
            {
                try {
                    try { if(clip!=null)clip.Cancel(resource); }
                    finally { if(request!=null)request.Cancel(resource); }
                }
                finally {
                    request=null;clip=null;
                    try { if(props[0]!=null)crossApi.DestroyOwner(props[0],null); }
                    finally {
                        if(props[1]!=null)crossApi.DestroyOwner(props[1],null);
                        props[0]=props[1]=null;
                    }
                }
            }
            internal void Tick(long now,object owner,object component,object resource,float[] anchors,bool trail,int length)
            {
                if(failed)return;
                var apiTear=studioApi.Tears;
                if(apiTear==null||anchors==null){failed=true;Trace("TEAR_NO_RIG");return;}
                try {
                    if(props[1]!=null){
                        if(descent!=null)Roll(now,apiTear,length);
                        if(trail&&length!=appliedLength)ScaleTrail(apiTear,anchors,length);
                        return;
                    }
                    if(request==null){
                        head=apiTear.HeadName.Invoke(new object[]{"Bip001Head"});
                        if(!(bool)apiTear.Exists.Invoke(component,new[]{head})){
                            failed=true;Trace("TEAR_NO_HEAD");return;
                        }
                        string path=trail?"/Game/Aki/Sequence/Seq_Prop/Seq_LeihenMd10011/Model/Seq_LeihenMd10011.Seq_LeihenMd10011":
                            "/Game/Aki/Character/Weapon/Prop/ComonProp/P1Yl01/Model/P1Yl01_01.P1Yl01_01";
                        since=now;
                        request=new CrossLoad(crossApi.MeshType,path);
                        request.Start(crossApi,resource);
                        if(Dynamic){
                            clip=new CrossLoad(api.SimpleSequenceType,"/Game/Aki/Sequence/LevelA_Seq/Main/02_2/M0262/Anim/M0262_Cam024_Seq_LeihenMd10011.M0262_Cam024_Seq_LeihenMd10011");
                            clip.Start(crossApi,resource);
                        }
                    }
                    if(clip!=null&&clip.ReadyAsset==null){
                        if(!clip.Failed&&now-since<LoadTimeoutMs/2)return;
                        clip.Cancel(resource);clip=null;
                        Trace("TEAR_ANIM_UNAVAILABLE");
                    }
                    if(request.Failed||now-since>LoadTimeoutMs){
                        failed=true;Trace("TEAR_ASSET_FAILED");return;
                    }
                    object mesh=request.ReadyAsset;
                    if(mesh==null)return;
                    if(!ValidObject(mesh)){failed=true;Trace("TEAR_ASSET_INVALID");return;}
                    for(int eye=0;eye<2;++eye){
                        int i=eye*6;
                        object prop=props[eye]=crossApi.SpawnOwner(owner);
                        if(!ValidObject(prop)){failed=true;Trace("TEAR_SPAWN_FAILED");return;}
                        object part=parts[eye]=crossApi.ConfigureVisibleProp(prop,mesh);
                        object rule=apiTear.Relative;
                        if(!ValidObject(part)||!(bool)apiTear.Attach.Invoke(part,new object[]{component,head,rule,rule,rule,false,true})){
                            failed=true;Trace("TEAR_ATTACH_FAILED");return;
                        }
                        object pos=apiTear.Vector.Invoke(new object[]{anchors[i+2],-anchors[i+(trail?3:1)],anchors[i]});
                        object rot=apiTear.Rotator.Invoke(trail?new object[]{-90f,anchors[i+4],0f}:new object[]{90f,0f,-90f});
                        apiTear.Move.Invoke(part,new object[]{pos,rot,false,null,true});
                        if(!trail){
                            dropRotation=rot;
                            var size=descent==null?new object[]{1.06f,.79f,.62f}:new object[]{.56f,.55f,.72f};
                            apiTear.Scale.Invoke(part,new[]{apiTear.Vector.Invoke(size)});
                        }
                        if(clip!=null&&ValidObject(clip.ReadyAsset)){
                            crossApi.PlayTear(part,clip.ReadyAsset);
                        }
                    }
                    if(trail)ScaleTrail(apiTear,anchors,length);
                    if(clip!=null)Trace("TEAR_ANIM_PLAY");
                    foreach(var prop in props)crossApi.SetPropHidden(prop,false);
                    if(descent!=null){since=now;Roll(now,apiTear,length);}
                    Trace(descent!=null?"TEAR_CHIN_READY":trail?"TEAR_TRAIL_READY":"TEAR_BEADS_READY");
                } catch(TargetInvocationException error) {
                    failed=true;Trace(Describe("TEAR_FAILED",error));
                } finally { if(failed)Clear(resource); }
            }
        }

        // 33 skin surface samples per eye, from lower eyelid to just above the chin.
        private static float[] DropPath(string path)
        {
            switch(path.Substring(path.LastIndexOf('.')+1)){
                case "R2T1AnnaMd10011":return new float[]{1.4739f,-6.1787f,3.0048f,1.3050f,-6.1919f,3.0023f,1.1361f,-6.1949f,2.9949f,0.9671f,-6.2078f,2.9824f,0.7982f,-6.2275f,2.9649f,0.6293f,-6.2219f,2.9425f,0.4603f,-6.2334f,2.9150f,0.2914f,-6.2360f,2.8826f,0.1225f,-6.2320f,2.8452f,-0.0465f,-6.2213f,2.8028f,-0.2154f,-6.2174f,2.7554f,-0.3843f,-6.1875f,2.7030f,-0.5533f,-6.1825f,2.6457f,-0.7222f,-6.0920f,2.5833f,-0.8911f,-6.0544f,2.5160f,-1.0601f,-5.9869f,2.4436f,-1.2290f,-5.9493f,2.3663f,-1.3980f,-5.9308f,2.2840f,-1.5669f,-5.9076f,2.1967f,-1.7358f,-5.9026f,2.1044f,-1.9048f,-5.8185f,2.0071f,-2.0737f,-5.7594f,1.9049f,-2.2426f,-5.8232f,1.7976f,-2.4116f,-5.7679f,1.6854f,-2.5805f,-5.7173f,1.5681f,-2.7494f,-5.7993f,1.4459f,-2.9184f,-5.6846f,1.3187f,-3.0873f,-5.6439f,1.1865f,-3.2562f,-5.7601f,1.0493f,-3.4252f,-5.8755f,0.9072f,-3.5941f,-5.7966f,0.7600f,-3.7630f,-5.8557f,0.6079f,-3.9320f,-5.7189f,0.4507f,1.4739f,-6.1787f,-3.0048f,1.3050f,-6.1919f,-3.0023f,1.1361f,-6.1949f,-2.9948f,0.9671f,-6.2078f,-2.9823f,0.7982f,-6.2275f,-2.9649f,0.6293f,-6.2219f,-2.9424f,0.4603f,-6.2335f,-2.9150f,0.2914f,-6.2360f,-2.8826f,0.1225f,-6.2320f,-2.8452f,-0.0465f,-6.2213f,-2.8028f,-0.2154f,-6.2174f,-2.7554f,-0.3843f,-6.1875f,-2.7030f,-0.5533f,-6.1825f,-2.6456f,-0.7222f,-6.0920f,-2.5833f,-0.8911f,-6.0544f,-2.5159f,-1.0601f,-5.9869f,-2.4436f,-1.2290f,-5.9493f,-2.3663f,-1.3980f,-5.9308f,-2.2840f,-1.5669f,-5.9076f,-2.1967f,-1.7358f,-5.9026f,-2.1044f,-1.9048f,-5.8185f,-2.0071f,-2.0737f,-5.7594f,-1.9048f,-2.2426f,-5.8232f,-1.7976f,-2.4116f,-5.7679f,-1.6854f,-2.5805f,-5.7173f,-1.5681f,-2.7494f,-5.7993f,-1.4459f,-2.9184f,-5.6846f,-1.3187f,-3.0873f,-5.6439f,-1.1865f,-3.2562f,-5.7601f,-1.0493f,-3.4252f,-5.8755f,-0.9072f,-3.5941f,-5.7966f,-0.7600f,-3.7630f,-5.8557f,-0.6079f,-3.9320f,-5.7189f,-0.4507f};
                case "R2T1LuxierMd10011":return new float[]{3.0282f,-5.7880f,3.2114f,2.8776f,-5.8328f,3.2088f,2.7269f,-5.8452f,3.2008f,2.5762f,-5.8737f,3.1875f,2.4256f,-5.8811f,3.1688f,2.2749f,-5.9409f,3.1448f,2.1243f,-5.9508f,3.1155f,1.9736f,-5.9265f,3.0808f,1.8229f,-5.9380f,3.0408f,1.6723f,-5.9328f,2.9955f,1.5216f,-5.9055f,2.9449f,1.3710f,-5.8947f,2.8889f,1.2203f,-5.8896f,2.8276f,1.0696f,-5.8577f,2.7609f,0.9190f,-5.8580f,2.6890f,0.7683f,-5.8128f,2.6117f,0.6177f,-5.7991f,2.5290f,0.4670f,-5.7318f,2.4410f,0.3163f,-5.7177f,2.3477f,0.1657f,-5.6687f,2.2491f,0.0150f,-5.6330f,2.1451f,-0.1356f,-5.5281f,2.0358f,-0.2863f,-5.4799f,1.9212f,-0.4369f,-5.4658f,1.8013f,-0.5876f,-5.4597f,1.6760f,-0.7383f,-5.4251f,1.5454f,-0.8889f,-5.3523f,1.4094f,-1.0396f,-5.2411f,1.2681f,-1.1902f,-5.1915f,1.1215f,-1.3409f,-5.1976f,0.9695f,-1.4916f,-5.0756f,0.8123f,-1.6422f,-5.2168f,0.6497f,-1.7929f,-5.1972f,0.4817f,3.0282f,-5.7890f,-3.1792f,2.8776f,-5.8348f,-3.1766f,2.7269f,-5.8494f,-3.1686f,2.5762f,-5.8796f,-3.1554f,2.4256f,-5.8864f,-3.1370f,2.2749f,-5.9425f,-3.1132f,2.1243f,-5.9522f,-3.0842f,1.9736f,-5.9495f,-3.0499f,1.8229f,-5.9398f,-3.0103f,1.6723f,-5.9352f,-2.9654f,1.5216f,-5.9078f,-2.9153f,1.3710f,-5.8967f,-2.8599f,1.2203f,-5.8904f,-2.7992f,1.0696f,-5.8606f,-2.7332f,0.9190f,-5.8596f,-2.6620f,0.7683f,-5.8480f,-2.5854f,0.6177f,-5.7995f,-2.5036f,0.4670f,-5.7322f,-2.4165f,0.3163f,-5.6778f,-2.3242f,0.1657f,-5.6836f,-2.2265f,0.0150f,-5.6009f,-2.1236f,-0.1356f,-5.5804f,-2.0154f,-0.2863f,-5.4827f,-1.9019f,-0.4369f,-5.4675f,-1.7832f,-0.5876f,-5.4615f,-1.6591f,-0.7383f,-5.4261f,-1.5298f,-0.8889f,-5.3535f,-1.3952f,-1.0396f,-5.3394f,-1.2554f,-1.1902f,-5.1958f,-1.1102f,-1.3409f,-5.1991f,-0.9598f,-1.4916f,-5.0758f,-0.8041f,-1.6422f,-5.2201f,-0.6431f,-1.7929f,-5.1967f,-0.4769f};
                case "R2T1AimoxishiMd10011":return new float[]{3.4511f,-5.8040f,2.9831f,3.2860f,-5.9117f,2.9806f,3.1210f,-6.0173f,2.9732f,2.9559f,-6.1082f,2.9608f,2.7909f,-6.1239f,2.9435f,2.6258f,-6.2127f,2.9212f,2.4608f,-6.2237f,2.8940f,2.2957f,-6.2584f,2.8618f,2.1307f,-6.3093f,2.8246f,1.9656f,-6.3121f,2.7825f,1.8005f,-6.3231f,2.7355f,1.6355f,-6.3641f,2.6835f,1.4704f,-6.3435f,2.6265f,1.3054f,-6.3486f,2.5646f,1.1403f,-6.3429f,2.4978f,0.9753f,-6.3399f,2.4260f,0.8102f,-6.3261f,2.3492f,0.6452f,-6.3233f,2.2675f,0.4801f,-6.3171f,2.1808f,0.3150f,-6.3168f,2.0892f,0.1500f,-6.2997f,1.9926f,-0.0151f,-6.3295f,1.8911f,-0.1801f,-6.2949f,1.7846f,-0.3452f,-6.2499f,1.6732f,-0.5102f,-6.2663f,1.5568f,-0.6753f,-6.3171f,1.4355f,-0.8403f,-6.2654f,1.3092f,-1.0054f,-6.2916f,1.1780f,-1.1705f,-6.3536f,1.0418f,-1.3355f,-6.2693f,0.9006f,-1.5006f,-6.3421f,0.7545f,-1.6656f,-6.2811f,0.6035f,-1.8307f,-6.1721f,0.4475f,3.4512f,-5.9046f,-2.9823f,3.2861f,-5.9993f,-2.9798f,3.1211f,-6.0936f,-2.9724f,2.9560f,-6.1082f,-2.9600f,2.7909f,-6.1240f,-2.9427f,2.6259f,-6.2128f,-2.9204f,2.4608f,-6.2238f,-2.8932f,2.2958f,-6.2586f,-2.8610f,2.1307f,-6.3094f,-2.8239f,1.9657f,-6.3123f,-2.7818f,1.8006f,-6.3233f,-2.7348f,1.6355f,-6.3642f,-2.6828f,1.4705f,-6.3437f,-2.6258f,1.3054f,-6.3487f,-2.5640f,1.1404f,-6.3431f,-2.4971f,0.9753f,-6.3400f,-2.4253f,0.8102f,-6.3262f,-2.3486f,0.6452f,-6.3234f,-2.2669f,0.4801f,-6.3171f,-2.1802f,0.3151f,-6.3169f,-2.0886f,0.1500f,-6.2998f,-1.9921f,-0.0150f,-6.3295f,-1.8906f,-0.1801f,-6.2950f,-1.7842f,-0.3452f,-6.2500f,-1.6728f,-0.5102f,-6.2664f,-1.5564f,-0.6753f,-6.3172f,-1.4351f,-0.8403f,-6.2654f,-1.3088f,-1.0054f,-6.2916f,-1.1776f,-1.1704f,-6.3537f,-1.0415f,-1.3355f,-6.2693f,-0.9004f,-1.5006f,-6.3422f,-0.7543f,-1.6656f,-6.2811f,-0.6033f,-1.8307f,-6.1721f,-0.4473f};
                case "R2T1SanhuaMd10011":return new float[]{4.285f,-5.185f,3.466f,4.099f,-5.323f,3.463f,3.912f,-5.419f,3.454f,3.726f,-5.513f,3.438f,3.540f,-5.585f,3.415f,3.354f,-5.653f,3.387f,3.168f,-5.708f,3.352f,2.982f,-5.766f,3.310f,2.796f,-5.815f,3.263f,2.610f,-5.860f,3.209f,2.424f,-5.907f,3.148f,2.238f,-5.942f,3.081f,2.052f,-5.970f,3.008f,1.866f,-6.001f,2.929f,1.679f,-6.028f,2.843f,1.493f,-6.058f,2.750f,1.307f,-6.082f,2.652f,1.121f,-6.102f,2.547f,0.935f,-6.116f,2.435f,0.749f,-6.134f,2.318f,0.563f,-6.144f,2.194f,0.377f,-6.161f,2.063f,0.191f,-6.177f,1.926f,0.005f,-6.186f,1.783f,-0.181f,-6.211f,1.633f,-0.367f,-6.245f,1.478f,-0.554f,-6.272f,1.315f,-0.740f,-6.321f,1.147f,-0.926f,-6.383f,0.972f,-1.112f,-6.441f,0.790f,-1.298f,-6.505f,0.603f,-1.484f,-6.572f,0.408f,-1.670f,-6.550f,0.208f,4.285f,-5.185f,-3.466f,4.099f,-5.323f,-3.463f,3.912f,-5.419f,-3.454f,3.726f,-5.513f,-3.438f,3.540f,-5.585f,-3.415f,3.354f,-5.653f,-3.387f,3.168f,-5.708f,-3.352f,2.982f,-5.766f,-3.310f,2.796f,-5.815f,-3.263f,2.610f,-5.860f,-3.209f,2.424f,-5.907f,-3.148f,2.238f,-5.942f,-3.081f,2.052f,-5.970f,-3.008f,1.866f,-6.001f,-2.929f,1.679f,-6.028f,-2.843f,1.493f,-6.058f,-2.750f,1.307f,-6.082f,-2.652f,1.121f,-6.102f,-2.547f,0.935f,-6.116f,-2.435f,0.749f,-6.134f,-2.318f,0.563f,-6.144f,-2.194f,0.377f,-6.161f,-2.063f,0.191f,-6.177f,-1.926f,0.005f,-6.186f,-1.783f,-0.181f,-6.211f,-1.633f,-0.367f,-6.245f,-1.478f,-0.554f,-6.272f,-1.315f,-0.740f,-6.321f,-1.147f,-0.926f,-6.383f,-0.972f,-1.112f,-6.440f,-0.790f,-1.298f,-6.505f,-0.603f,-1.484f,-6.572f,-0.408f,-1.670f,-6.550f,-0.208f};
                case "R2T1SanhuaMd20011":return new float[]{4.285f,-5.185f,3.466f,4.099f,-5.323f,3.463f,3.912f,-5.419f,3.454f,3.726f,-5.513f,3.438f,3.540f,-5.585f,3.415f,3.354f,-5.653f,3.387f,3.168f,-5.708f,3.352f,2.982f,-5.766f,3.310f,2.796f,-5.815f,3.263f,2.610f,-5.860f,3.209f,2.424f,-5.907f,3.148f,2.238f,-5.942f,3.081f,2.052f,-5.970f,3.008f,1.866f,-6.001f,2.929f,1.679f,-6.028f,2.843f,1.493f,-6.058f,2.750f,1.307f,-6.082f,2.652f,1.121f,-6.102f,2.547f,0.935f,-6.116f,2.435f,0.749f,-6.134f,2.318f,0.563f,-6.144f,2.194f,0.377f,-6.161f,2.063f,0.191f,-6.177f,1.926f,0.005f,-6.186f,1.783f,-0.181f,-6.211f,1.633f,-0.367f,-6.245f,1.478f,-0.554f,-6.272f,1.315f,-0.740f,-6.321f,1.147f,-0.926f,-6.383f,0.972f,-1.112f,-6.441f,0.790f,-1.298f,-6.505f,0.603f,-1.484f,-6.572f,0.408f,-1.670f,-6.550f,0.208f,4.285f,-5.185f,-3.466f,4.099f,-5.323f,-3.463f,3.912f,-5.419f,-3.454f,3.726f,-5.513f,-3.438f,3.540f,-5.585f,-3.415f,3.354f,-5.653f,-3.387f,3.168f,-5.708f,-3.352f,2.982f,-5.766f,-3.310f,2.796f,-5.815f,-3.263f,2.610f,-5.860f,-3.209f,2.424f,-5.907f,-3.148f,2.238f,-5.942f,-3.081f,2.052f,-5.970f,-3.008f,1.866f,-6.001f,-2.929f,1.679f,-6.028f,-2.843f,1.493f,-6.058f,-2.750f,1.307f,-6.082f,-2.652f,1.121f,-6.102f,-2.547f,0.935f,-6.116f,-2.435f,0.749f,-6.134f,-2.318f,0.563f,-6.144f,-2.194f,0.377f,-6.161f,-2.063f,0.191f,-6.177f,-1.926f,0.005f,-6.186f,-1.783f,-0.181f,-6.211f,-1.633f,-0.367f,-6.245f,-1.478f,-0.554f,-6.272f,-1.315f,-0.740f,-6.321f,-1.147f,-0.926f,-6.383f,-0.972f,-1.112f,-6.440f,-0.790f,-1.298f,-6.505f,-0.603f,-1.484f,-6.572f,-0.408f,-1.670f,-6.550f,-0.208f};
                case "R2T1BaiLianMd10011":return new float[]{2.417f,-5.053f,3.924f,2.228f,-5.133f,3.920f,2.039f,-5.207f,3.909f,1.850f,-5.273f,3.891f,1.660f,-5.327f,3.866f,1.471f,-5.356f,3.834f,1.282f,-5.387f,3.794f,1.093f,-5.394f,3.747f,0.903f,-5.415f,3.693f,0.714f,-5.431f,3.632f,0.525f,-5.433f,3.563f,0.336f,-5.438f,3.488f,0.147f,-5.437f,3.405f,-0.043f,-5.432f,3.315f,-0.232f,-5.416f,3.218f,-0.421f,-5.396f,3.113f,-0.610f,-5.383f,3.002f,-0.800f,-5.356f,2.883f,-0.989f,-5.331f,2.757f,-1.178f,-5.300f,2.623f,-1.367f,-5.270f,2.483f,-1.557f,-5.259f,2.335f,-1.746f,-5.252f,2.180f,-1.935f,-5.256f,2.018f,-2.124f,-5.276f,1.849f,-2.313f,-5.302f,1.672f,-2.503f,-5.338f,1.489f,-2.692f,-5.379f,1.298f,-2.881f,-5.426f,1.100f,-3.070f,-5.460f,0.895f,-3.260f,-5.497f,0.682f,-3.449f,-5.547f,0.462f,-3.638f,-5.577f,0.235f,2.417f,-5.053f,-3.923f,2.228f,-5.133f,-3.920f,2.039f,-5.207f,-3.909f,1.850f,-5.274f,-3.891f,1.660f,-5.327f,-3.866f,1.471f,-5.364f,-3.833f,1.282f,-5.387f,-3.793f,1.093f,-5.394f,-3.747f,0.903f,-5.415f,-3.693f,0.714f,-5.431f,-3.631f,0.525f,-5.433f,-3.563f,0.336f,-5.438f,-3.487f,0.147f,-5.437f,-3.405f,-0.043f,-5.431f,-3.315f,-0.232f,-5.416f,-3.217f,-0.421f,-5.396f,-3.113f,-0.610f,-5.383f,-3.001f,-0.800f,-5.356f,-2.882f,-0.989f,-5.331f,-2.756f,-1.178f,-5.299f,-2.623f,-1.367f,-5.270f,-2.483f,-1.557f,-5.259f,-2.335f,-1.746f,-5.252f,-2.180f,-1.935f,-5.256f,-2.018f,-2.124f,-5.276f,-1.849f,-2.313f,-5.302f,-1.672f,-2.503f,-5.337f,-1.489f,-2.692f,-5.379f,-1.298f,-2.881f,-5.426f,-1.100f,-3.070f,-5.460f,-0.894f,-3.260f,-5.496f,-0.682f,-3.449f,-5.547f,-0.462f,-3.638f,-5.577f,-0.235f};
                case "R2T1LingyangMd10011":return new float[]{2.843f,-6.942f,3.589f,2.666f,-7.066f,3.586f,2.489f,-7.153f,3.576f,2.311f,-7.235f,3.559f,2.134f,-7.303f,3.536f,1.956f,-7.363f,3.507f,1.779f,-7.408f,3.470f,1.601f,-7.453f,3.427f,1.424f,-7.487f,3.378f,1.247f,-7.512f,3.322f,1.069f,-7.527f,3.259f,0.892f,-7.536f,3.190f,0.714f,-7.543f,3.115f,0.537f,-7.540f,3.032f,0.359f,-7.529f,2.943f,0.182f,-7.504f,2.848f,0.004f,-7.466f,2.746f,-0.173f,-7.427f,2.637f,-0.350f,-7.346f,2.521f,-0.528f,-7.290f,2.400f,-0.705f,-7.255f,2.271f,-0.883f,-7.225f,2.136f,-1.060f,-7.202f,1.994f,-1.238f,-7.181f,1.846f,-1.415f,-7.145f,1.691f,-1.592f,-7.109f,1.530f,-1.770f,-7.091f,1.362f,-1.947f,-7.067f,1.187f,-2.125f,-7.070f,1.006f,-2.302f,-7.092f,0.818f,-2.480f,-7.146f,0.624f,-2.657f,-7.198f,0.423f,-2.835f,-7.140f,0.215f,2.811f,-6.965f,-3.589f,2.635f,-7.085f,-3.585f,2.459f,-7.164f,-3.576f,2.282f,-7.246f,-3.559f,2.106f,-7.311f,-3.536f,1.929f,-7.370f,-3.506f,1.753f,-7.413f,-3.470f,1.576f,-7.458f,-3.427f,1.400f,-7.489f,-3.378f,1.224f,-7.513f,-3.322f,1.047f,-7.525f,-3.259f,0.871f,-7.536f,-3.190f,0.694f,-7.540f,-3.114f,0.518f,-7.538f,-3.032f,0.341f,-7.523f,-2.943f,0.165f,-7.498f,-2.848f,-0.012f,-7.459f,-2.745f,-0.188f,-7.418f,-2.637f,-0.364f,-7.337f,-2.521f,-0.541f,-7.285f,-2.400f,-0.717f,-7.251f,-2.271f,-0.894f,-7.222f,-2.136f,-1.070f,-7.199f,-1.994f,-1.247f,-7.178f,-1.846f,-1.423f,-7.141f,-1.691f,-1.599f,-7.106f,-1.530f,-1.776f,-7.088f,-1.362f,-1.952f,-7.065f,-1.187f,-2.129f,-7.069f,-1.006f,-2.305f,-7.091f,-0.818f,-2.482f,-7.145f,-0.624f,-2.658f,-7.198f,-0.423f,-2.835f,-7.140f,-0.215f};
                case "R2T1ZhezhiMd10011":return new float[]{3.015f,-5.712f,3.843f,2.853f,-5.825f,3.839f,2.690f,-5.916f,3.829f,2.527f,-6.007f,3.811f,2.365f,-6.074f,3.786f,2.202f,-6.132f,3.755f,2.039f,-6.181f,3.716f,1.877f,-6.228f,3.670f,1.714f,-6.263f,3.617f,1.551f,-6.297f,3.557f,1.388f,-6.320f,3.490f,1.226f,-6.341f,3.416f,1.063f,-6.357f,3.335f,0.900f,-6.386f,3.247f,0.738f,-6.405f,3.151f,0.575f,-6.417f,3.049f,0.412f,-6.428f,2.940f,0.249f,-6.434f,2.823f,0.087f,-6.448f,2.700f,-0.076f,-6.459f,2.569f,-0.239f,-6.474f,2.432f,-0.401f,-6.491f,2.287f,-0.564f,-6.522f,2.135f,-0.727f,-6.548f,1.977f,-0.889f,-6.568f,1.811f,-1.052f,-6.606f,1.638f,-1.215f,-6.645f,1.458f,-1.378f,-6.694f,1.271f,-1.540f,-6.765f,1.077f,-1.703f,-6.847f,0.876f,-1.866f,-6.922f,0.668f,-2.028f,-6.991f,0.453f,-2.191f,-7.018f,0.231f,3.015f,-5.716f,-3.830f,2.852f,-5.831f,-3.826f,2.690f,-5.923f,-3.816f,2.527f,-6.014f,-3.798f,2.364f,-6.081f,-3.773f,2.201f,-6.138f,-3.742f,2.039f,-6.187f,-3.703f,1.876f,-6.234f,-3.657f,1.713f,-6.269f,-3.605f,1.551f,-6.303f,-3.545f,1.388f,-6.325f,-3.478f,1.225f,-6.346f,-3.404f,1.063f,-6.362f,-3.323f,0.900f,-6.391f,-3.235f,0.737f,-6.410f,-3.141f,0.575f,-6.421f,-3.039f,0.412f,-6.432f,-2.930f,0.249f,-6.439f,-2.814f,0.087f,-6.453f,-2.691f,-0.076f,-6.463f,-2.561f,-0.239f,-6.478f,-2.423f,-0.402f,-6.495f,-2.279f,-0.564f,-6.527f,-2.128f,-0.727f,-6.552f,-1.970f,-0.890f,-6.571f,-1.805f,-1.052f,-6.609f,-1.632f,-1.215f,-6.648f,-1.453f,-1.378f,-6.696f,-1.267f,-1.540f,-6.767f,-1.073f,-1.703f,-6.849f,-0.873f,-1.866f,-6.923f,-0.666f,-2.028f,-6.992f,-0.451f,-2.191f,-7.019f,-0.230f};
                case "R2T1YouHuMd10011":return new float[]{2.658f,-5.796f,4.126f,2.507f,-5.871f,4.123f,2.356f,-5.936f,4.111f,2.205f,-5.978f,4.092f,2.054f,-6.008f,4.066f,1.903f,-6.031f,4.032f,1.752f,-6.057f,3.990f,1.601f,-6.071f,3.941f,1.450f,-6.087f,3.884f,1.298f,-6.093f,3.820f,1.147f,-6.095f,3.748f,0.996f,-6.095f,3.668f,0.845f,-6.098f,3.581f,0.694f,-6.097f,3.486f,0.543f,-6.099f,3.384f,0.392f,-6.094f,3.274f,0.241f,-6.092f,3.157f,0.090f,-6.077f,3.032f,-0.061f,-6.066f,2.899f,-0.212f,-6.046f,2.759f,-0.363f,-6.031f,2.611f,-0.514f,-6.009f,2.456f,-0.665f,-5.996f,2.293f,-0.816f,-5.975f,2.123f,-0.967f,-5.963f,1.945f,-1.119f,-5.958f,1.759f,-1.270f,-5.956f,1.566f,-1.421f,-5.959f,1.365f,-1.572f,-5.967f,1.157f,-1.723f,-5.990f,0.941f,-1.874f,-6.024f,0.717f,-2.025f,-6.055f,0.486f,-2.176f,-6.079f,0.248f,2.653f,-5.791f,-4.152f,2.502f,-5.865f,-4.149f,2.351f,-5.930f,-4.137f,2.200f,-5.968f,-4.118f,2.050f,-5.997f,-4.091f,1.899f,-6.020f,-4.057f,1.748f,-6.046f,-4.015f,1.597f,-6.060f,-3.966f,1.446f,-6.076f,-3.908f,1.295f,-6.082f,-3.844f,1.144f,-6.084f,-3.771f,0.993f,-6.084f,-3.691f,0.842f,-6.088f,-3.604f,0.691f,-6.086f,-3.508f,0.540f,-6.088f,-3.405f,0.389f,-6.084f,-3.295f,0.239f,-6.082f,-3.177f,0.088f,-6.068f,-3.051f,-0.063f,-6.057f,-2.917f,-0.214f,-6.038f,-2.776f,-0.365f,-6.023f,-2.628f,-0.516f,-6.001f,-2.471f,-0.667f,-5.988f,-2.307f,-0.818f,-5.969f,-2.136f,-0.969f,-5.956f,-1.957f,-1.120f,-5.952f,-1.770f,-1.271f,-5.951f,-1.576f,-1.421f,-5.954f,-1.374f,-1.572f,-5.962f,-1.164f,-1.723f,-5.987f,-0.947f,-1.874f,-6.020f,-0.722f,-2.025f,-6.053f,-0.489f,-2.176f,-6.078f,-0.249f};
                case "R2T1KamolaMd10011":return new float[]{3.432f,-5.062f,3.744f,3.279f,-5.122f,3.741f,3.125f,-5.179f,3.731f,2.972f,-5.230f,3.713f,2.818f,-5.275f,3.689f,2.665f,-5.318f,3.658f,2.511f,-5.360f,3.621f,2.358f,-5.386f,3.576f,2.204f,-5.415f,3.524f,2.051f,-5.436f,3.466f,1.897f,-5.459f,3.401f,1.744f,-5.471f,3.328f,1.591f,-5.481f,3.249f,1.437f,-5.483f,3.164f,1.284f,-5.486f,3.071f,1.130f,-5.484f,2.971f,0.977f,-5.481f,2.864f,0.823f,-5.471f,2.751f,0.670f,-5.459f,2.631f,0.516f,-5.444f,2.504f,0.363f,-5.434f,2.370f,0.209f,-5.423f,2.229f,0.056f,-5.418f,2.081f,-0.098f,-5.423f,1.926f,-0.251f,-5.435f,1.765f,-0.405f,-5.440f,1.596f,-0.558f,-5.454f,1.421f,-0.712f,-5.473f,1.239f,-0.865f,-5.490f,1.050f,-1.019f,-5.515f,0.854f,-1.172f,-5.549f,0.651f,-1.326f,-5.574f,0.441f,-1.479f,-5.583f,0.225f,3.432f,-5.062f,-3.744f,3.279f,-5.122f,-3.741f,3.125f,-5.179f,-3.730f,2.972f,-5.231f,-3.713f,2.818f,-5.275f,-3.689f,2.665f,-5.318f,-3.658f,2.511f,-5.361f,-3.620f,2.358f,-5.387f,-3.576f,2.204f,-5.416f,-3.524f,2.051f,-5.436f,-3.466f,1.897f,-5.459f,-3.400f,1.744f,-5.472f,-3.328f,1.591f,-5.481f,-3.249f,1.437f,-5.483f,-3.163f,1.284f,-5.486f,-3.070f,1.130f,-5.483f,-2.971f,0.977f,-5.481f,-2.864f,0.823f,-5.471f,-2.751f,0.670f,-5.459f,-2.630f,0.516f,-5.444f,-2.503f,0.363f,-5.434f,-2.369f,0.209f,-5.423f,-2.228f,0.056f,-5.418f,-2.081f,-0.098f,-5.423f,-1.926f,-0.251f,-5.435f,-1.764f,-0.405f,-5.440f,-1.596f,-0.558f,-5.454f,-1.421f,-0.712f,-5.473f,-1.239f,-0.865f,-5.489f,-1.050f,-1.019f,-5.515f,-0.854f,-1.172f,-5.549f,-0.651f,-1.326f,-5.574f,-0.441f,-1.479f,-5.583f,-0.225f};
                case "R2T1KamolaMd20011":return new float[]{3.432f,-5.062f,3.744f,3.279f,-5.122f,3.741f,3.125f,-5.179f,3.731f,2.972f,-5.230f,3.713f,2.818f,-5.275f,3.689f,2.665f,-5.318f,3.658f,2.511f,-5.360f,3.621f,2.358f,-5.386f,3.576f,2.204f,-5.415f,3.524f,2.051f,-5.436f,3.466f,1.898f,-5.459f,3.401f,1.744f,-5.471f,3.329f,1.591f,-5.481f,3.249f,1.437f,-5.483f,3.164f,1.284f,-5.486f,3.071f,1.130f,-5.484f,2.971f,0.977f,-5.481f,2.864f,0.823f,-5.471f,2.751f,0.670f,-5.459f,2.631f,0.516f,-5.444f,2.504f,0.363f,-5.434f,2.370f,0.209f,-5.423f,2.229f,0.056f,-5.418f,2.081f,-0.098f,-5.423f,1.926f,-0.251f,-5.435f,1.765f,-0.405f,-5.440f,1.596f,-0.558f,-5.454f,1.421f,-0.712f,-5.473f,1.239f,-0.865f,-5.490f,1.050f,-1.018f,-5.515f,0.854f,-1.172f,-5.549f,0.651f,-1.325f,-5.574f,0.441f,-1.479f,-5.583f,0.225f,3.432f,-5.062f,-3.744f,3.279f,-5.122f,-3.741f,3.125f,-5.179f,-3.730f,2.972f,-5.231f,-3.713f,2.818f,-5.275f,-3.689f,2.665f,-5.318f,-3.658f,2.511f,-5.360f,-3.620f,2.358f,-5.387f,-3.576f,2.204f,-5.416f,-3.524f,2.051f,-5.436f,-3.466f,1.898f,-5.459f,-3.400f,1.744f,-5.472f,-3.328f,1.591f,-5.481f,-3.249f,1.437f,-5.483f,-3.163f,1.284f,-5.486f,-3.070f,1.130f,-5.483f,-2.971f,0.977f,-5.481f,-2.864f,0.823f,-5.471f,-2.751f,0.670f,-5.459f,-2.630f,0.516f,-5.444f,-2.503f,0.363f,-5.434f,-2.369f,0.209f,-5.423f,-2.228f,0.056f,-5.418f,-2.081f,-0.098f,-5.423f,-1.926f,-0.251f,-5.435f,-1.764f,-0.405f,-5.440f,-1.596f,-0.558f,-5.454f,-1.421f,-0.712f,-5.473f,-1.239f,-0.865f,-5.489f,-1.050f,-1.018f,-5.515f,-0.854f,-1.172f,-5.549f,-0.651f,-1.325f,-5.574f,-0.441f,-1.479f,-5.583f,-0.225f};
                case "R2T1TaidaonvMd10011":return new float[]{2.150f,-5.640f,3.845f,1.964f,-5.677f,3.841f,1.777f,-5.769f,3.831f,1.590f,-5.760f,3.813f,1.403f,-5.788f,3.788f,1.216f,-5.809f,3.757f,1.030f,-5.828f,3.718f,0.843f,-5.837f,3.672f,0.656f,-5.849f,3.619f,0.469f,-5.853f,3.559f,0.283f,-5.856f,3.492f,0.096f,-5.855f,3.418f,-0.091f,-5.856f,3.337f,-0.278f,-5.857f,3.248f,-0.464f,-5.841f,3.153f,-0.651f,-5.827f,3.051f,-0.838f,-5.801f,2.941f,-1.025f,-5.773f,2.825f,-1.212f,-5.739f,2.701f,-1.398f,-5.702f,2.571f,-1.585f,-5.660f,2.433f,-1.772f,-5.625f,2.288f,-1.959f,-5.590f,2.137f,-2.145f,-5.580f,1.978f,-2.332f,-5.568f,1.812f,-2.519f,-5.569f,1.639f,-2.706f,-5.580f,1.459f,-2.893f,-5.596f,1.272f,-3.079f,-5.616f,1.078f,-3.266f,-5.643f,0.877f,-3.453f,-5.682f,0.668f,-3.640f,-5.700f,0.453f,-3.826f,-5.653f,0.231f,2.180f,-5.633f,-3.845f,1.992f,-5.672f,-3.841f,1.805f,-5.711f,-3.831f,1.617f,-5.757f,-3.813f,1.429f,-5.786f,-3.788f,1.242f,-5.809f,-3.757f,1.054f,-5.830f,-3.718f,0.866f,-5.839f,-3.672f,0.679f,-5.851f,-3.619f,0.491f,-5.857f,-3.559f,0.303f,-5.861f,-3.492f,0.115f,-5.861f,-3.418f,-0.072f,-5.861f,-3.337f,-0.260f,-5.864f,-3.248f,-0.448f,-5.848f,-3.153f,-0.635f,-5.835f,-3.051f,-0.823f,-5.808f,-2.941f,-1.011f,-5.781f,-2.825f,-1.199f,-5.746f,-2.701f,-1.386f,-5.707f,-2.571f,-1.574f,-5.665f,-2.433f,-1.762f,-5.630f,-2.288f,-1.949f,-5.595f,-2.137f,-2.137f,-5.583f,-1.978f,-2.325f,-5.571f,-1.812f,-2.512f,-5.571f,-1.639f,-2.700f,-5.581f,-1.459f,-2.888f,-5.598f,-1.272f,-3.076f,-5.618f,-1.078f,-3.263f,-5.645f,-0.877f,-3.451f,-5.683f,-0.668f,-3.639f,-5.701f,-0.453f,-3.826f,-5.653f,-0.231f};
                case "R2T1TaidaonvMd20011":return new float[]{2.150f,-5.640f,3.845f,1.964f,-5.677f,3.841f,1.777f,-5.769f,3.831f,1.590f,-5.760f,3.813f,1.403f,-5.788f,3.788f,1.216f,-5.809f,3.757f,1.030f,-5.828f,3.718f,0.843f,-5.837f,3.672f,0.656f,-5.849f,3.619f,0.469f,-5.853f,3.559f,0.283f,-5.856f,3.492f,0.096f,-5.855f,3.418f,-0.091f,-5.856f,3.337f,-0.278f,-5.857f,3.248f,-0.465f,-5.841f,3.153f,-0.651f,-5.827f,3.051f,-0.838f,-5.801f,2.941f,-1.025f,-5.773f,2.825f,-1.212f,-5.739f,2.701f,-1.398f,-5.702f,2.571f,-1.585f,-5.660f,2.433f,-1.772f,-5.625f,2.288f,-1.959f,-5.590f,2.137f,-2.145f,-5.580f,1.978f,-2.332f,-5.568f,1.812f,-2.519f,-5.569f,1.639f,-2.706f,-5.580f,1.459f,-2.893f,-5.596f,1.272f,-3.079f,-5.616f,1.078f,-3.266f,-5.643f,0.877f,-3.453f,-5.682f,0.668f,-3.640f,-5.700f,0.453f,-3.826f,-5.653f,0.231f,2.180f,-5.633f,-3.845f,1.993f,-5.672f,-3.841f,1.805f,-5.711f,-3.831f,1.617f,-5.757f,-3.813f,1.429f,-5.786f,-3.788f,1.242f,-5.809f,-3.757f,1.054f,-5.830f,-3.718f,0.866f,-5.839f,-3.672f,0.679f,-5.851f,-3.619f,0.491f,-5.857f,-3.559f,0.303f,-5.861f,-3.492f,0.115f,-5.861f,-3.418f,-0.072f,-5.861f,-3.337f,-0.260f,-5.864f,-3.248f,-0.448f,-5.848f,-3.153f,-0.635f,-5.835f,-3.051f,-0.823f,-5.808f,-2.941f,-1.011f,-5.781f,-2.825f,-1.199f,-5.746f,-2.701f,-1.386f,-5.707f,-2.571f,-1.574f,-5.665f,-2.433f,-1.762f,-5.630f,-2.288f,-1.949f,-5.595f,-2.137f,-2.137f,-5.583f,-1.978f,-2.325f,-5.571f,-1.812f,-2.512f,-5.571f,-1.639f,-2.700f,-5.581f,-1.459f,-2.888f,-5.598f,-1.272f,-3.076f,-5.618f,-1.078f,-3.263f,-5.645f,-0.877f,-3.451f,-5.683f,-0.668f,-3.639f,-5.701f,-0.453f,-3.826f,-5.653f,-0.231f};
                case "R2T1LuoselaMd10011":return new float[]{2.046f,-5.844f,4.107f,1.859f,-5.865f,4.103f,1.672f,-5.902f,4.092f,1.485f,-5.928f,4.073f,1.298f,-5.943f,4.047f,1.111f,-5.959f,4.013f,0.924f,-5.974f,3.971f,0.737f,-5.993f,3.922f,0.550f,-6.017f,3.866f,0.363f,-6.026f,3.802f,0.176f,-6.040f,3.730f,-0.011f,-6.044f,3.651f,-0.198f,-6.040f,3.564f,-0.385f,-6.037f,3.470f,-0.572f,-6.024f,3.368f,-0.760f,-6.000f,3.259f,-0.947f,-5.981f,3.142f,-1.134f,-5.946f,3.017f,-1.321f,-5.916f,2.886f,-1.508f,-5.897f,2.746f,-1.695f,-5.873f,2.599f,-1.882f,-5.860f,2.444f,-2.069f,-5.854f,2.282f,-2.256f,-5.853f,2.113f,-2.443f,-5.855f,1.935f,-2.630f,-5.856f,1.751f,-2.817f,-5.863f,1.558f,-3.004f,-5.874f,1.359f,-3.191f,-5.900f,1.151f,-3.378f,-5.929f,0.936f,-3.565f,-5.966f,0.714f,-3.752f,-5.995f,0.484f,-3.940f,-5.986f,0.246f,2.046f,-5.844f,-4.107f,1.859f,-5.865f,-4.104f,1.672f,-5.902f,-4.092f,1.485f,-5.928f,-4.073f,1.298f,-5.943f,-4.047f,1.111f,-5.959f,-4.013f,0.924f,-5.975f,-3.972f,0.737f,-5.993f,-3.923f,0.550f,-6.017f,-3.866f,0.363f,-6.026f,-3.802f,0.176f,-6.040f,-3.730f,-0.011f,-6.044f,-3.651f,-0.198f,-6.040f,-3.564f,-0.385f,-6.037f,-3.470f,-0.572f,-6.024f,-3.368f,-0.760f,-6.000f,-3.259f,-0.947f,-5.981f,-3.142f,-1.134f,-5.946f,-3.018f,-1.321f,-5.916f,-2.886f,-1.508f,-5.897f,-2.746f,-1.695f,-5.873f,-2.599f,-1.882f,-5.860f,-2.445f,-2.069f,-5.854f,-2.282f,-2.256f,-5.853f,-2.113f,-2.443f,-5.855f,-1.936f,-2.630f,-5.856f,-1.751f,-2.817f,-5.863f,-1.559f,-3.004f,-5.874f,-1.359f,-3.191f,-5.900f,-1.151f,-3.378f,-5.929f,-0.936f,-3.565f,-5.966f,-0.714f,-3.752f,-5.995f,-0.484f,-3.940f,-5.986f,-0.246f};
                case "R2T1SuisuiMd10011":return new float[]{3.907f,-5.555f,4.191f,3.731f,-5.620f,4.187f,3.555f,-5.682f,4.175f,3.378f,-5.744f,4.156f,3.202f,-5.808f,4.129f,3.026f,-5.872f,4.094f,2.850f,-5.934f,4.052f,2.674f,-5.996f,4.002f,2.498f,-6.051f,3.944f,2.322f,-6.110f,3.879f,2.146f,-6.158f,3.806f,1.969f,-6.204f,3.725f,1.793f,-6.254f,3.637f,1.617f,-6.287f,3.540f,1.441f,-6.326f,3.437f,1.265f,-6.356f,3.325f,1.089f,-6.383f,3.206f,0.913f,-6.388f,3.079f,0.737f,-6.402f,2.944f,0.560f,-6.419f,2.802f,0.384f,-6.439f,2.652f,0.208f,-6.460f,2.494f,0.032f,-6.494f,2.329f,-0.144f,-6.533f,2.156f,-0.320f,-6.583f,1.975f,-0.496f,-6.635f,1.786f,-0.673f,-6.705f,1.590f,-0.849f,-6.776f,1.386f,-1.025f,-6.832f,1.175f,-1.201f,-6.886f,0.955f,-1.377f,-6.959f,0.728f,-1.553f,-7.033f,0.494f,-1.729f,-7.019f,0.251f,3.907f,-5.555f,-4.190f,3.731f,-5.620f,-4.187f,3.555f,-5.682f,-4.175f,3.379f,-5.744f,-4.156f,3.202f,-5.808f,-4.129f,3.026f,-5.872f,-4.094f,2.850f,-5.934f,-4.052f,2.674f,-5.996f,-4.002f,2.498f,-6.051f,-3.944f,2.322f,-6.110f,-3.879f,2.146f,-6.158f,-3.806f,1.969f,-6.204f,-3.725f,1.793f,-6.254f,-3.636f,1.617f,-6.287f,-3.540f,1.441f,-6.326f,-3.436f,1.265f,-6.356f,-3.325f,1.089f,-6.383f,-3.206f,0.913f,-6.388f,-3.079f,0.737f,-6.402f,-2.944f,0.560f,-6.419f,-2.802f,0.384f,-6.439f,-2.652f,0.208f,-6.460f,-2.494f,0.032f,-6.494f,-2.329f,-0.144f,-6.533f,-2.156f,-0.320f,-6.583f,-1.975f,-0.496f,-6.635f,-1.786f,-0.673f,-6.705f,-1.590f,-0.849f,-6.776f,-1.386f,-1.025f,-6.832f,-1.175f,-1.201f,-6.886f,-0.955f,-1.377f,-6.959f,-0.728f,-1.553f,-7.033f,-0.494f,-1.729f,-7.019f,-0.251f};
                case "R2T1MaxiaofangMd10011":return new float[]{3.729f,-5.987f,3.396f,3.546f,-6.129f,3.392f,3.363f,-6.244f,3.383f,3.180f,-6.338f,3.368f,2.998f,-6.393f,3.346f,2.815f,-6.443f,3.318f,2.632f,-6.481f,3.283f,2.449f,-6.512f,3.243f,2.266f,-6.530f,3.196f,2.084f,-6.548f,3.143f,1.901f,-6.558f,3.084f,1.718f,-6.570f,3.018f,1.535f,-6.571f,2.947f,1.353f,-6.576f,2.869f,1.170f,-6.566f,2.785f,0.987f,-6.553f,2.694f,0.804f,-6.534f,2.598f,0.621f,-6.504f,2.495f,0.439f,-6.489f,2.386f,0.256f,-6.483f,2.270f,0.073f,-6.488f,2.149f,-0.110f,-6.495f,2.021f,-0.293f,-6.506f,1.887f,-0.475f,-6.518f,1.747f,-0.658f,-6.534f,1.600f,-0.841f,-6.552f,1.447f,-1.024f,-6.576f,1.288f,-1.207f,-6.603f,1.123f,-1.389f,-6.626f,0.952f,-1.572f,-6.653f,0.774f,-1.755f,-6.684f,0.590f,-1.938f,-6.708f,0.400f,-2.120f,-6.674f,0.204f,3.729f,-5.987f,-3.396f,3.546f,-6.129f,-3.392f,3.363f,-6.244f,-3.383f,3.180f,-6.338f,-3.368f,2.998f,-6.393f,-3.346f,2.815f,-6.443f,-3.318f,2.632f,-6.481f,-3.283f,2.449f,-6.512f,-3.243f,2.266f,-6.530f,-3.196f,2.084f,-6.548f,-3.143f,1.901f,-6.558f,-3.084f,1.718f,-6.570f,-3.018f,1.535f,-6.571f,-2.947f,1.353f,-6.576f,-2.869f,1.170f,-6.566f,-2.785f,0.987f,-6.553f,-2.694f,0.804f,-6.534f,-2.598f,0.621f,-6.504f,-2.495f,0.439f,-6.489f,-2.386f,0.256f,-6.483f,-2.270f,0.073f,-6.488f,-2.149f,-0.110f,-6.495f,-2.021f,-0.293f,-6.506f,-1.887f,-0.475f,-6.518f,-1.747f,-0.658f,-6.534f,-1.600f,-0.841f,-6.552f,-1.447f,-1.024f,-6.576f,-1.288f,-1.207f,-6.603f,-1.123f,-1.389f,-6.626f,-0.952f,-1.572f,-6.653f,-0.774f,-1.755f,-6.684f,-0.590f,-1.938f,-6.708f,-0.400f,-2.120f,-6.674f,-0.204f};
                case "R2T1AnkeMd10011":return new float[]{3.088f,-6.082f,3.129f,2.935f,-6.270f,3.126f,2.782f,-6.366f,3.118f,2.629f,-6.448f,3.103f,2.475f,-6.508f,3.083f,2.322f,-6.556f,3.057f,2.169f,-6.586f,3.026f,2.015f,-6.604f,2.988f,1.862f,-6.613f,2.945f,1.709f,-6.615f,2.896f,1.556f,-6.615f,2.842f,1.402f,-6.606f,2.782f,1.249f,-6.593f,2.716f,1.096f,-6.577f,2.644f,0.942f,-6.561f,2.566f,0.789f,-6.537f,2.483f,0.636f,-6.514f,2.394f,0.483f,-6.486f,2.299f,0.329f,-6.452f,2.198f,0.176f,-6.413f,2.092f,0.023f,-6.374f,1.980f,-0.130f,-6.343f,1.862f,-0.284f,-6.317f,1.739f,-0.437f,-6.298f,1.610f,-0.590f,-6.288f,1.475f,-0.744f,-6.285f,1.334f,-0.897f,-6.282f,1.187f,-1.050f,-6.283f,1.035f,-1.203f,-6.304f,0.877f,-1.357f,-6.331f,0.713f,-1.510f,-6.359f,0.544f,-1.663f,-6.354f,0.369f,-1.817f,-6.320f,0.188f,3.088f,-6.082f,-3.129f,2.935f,-6.270f,-3.126f,2.782f,-6.366f,-3.118f,2.629f,-6.448f,-3.103f,2.475f,-6.508f,-3.083f,2.322f,-6.556f,-3.057f,2.169f,-6.586f,-3.026f,2.015f,-6.604f,-2.988f,1.862f,-6.613f,-2.945f,1.709f,-6.615f,-2.897f,1.556f,-6.615f,-2.842f,1.402f,-6.606f,-2.782f,1.249f,-6.593f,-2.716f,1.096f,-6.577f,-2.644f,0.942f,-6.561f,-2.566f,0.789f,-6.537f,-2.483f,0.636f,-6.514f,-2.394f,0.483f,-6.486f,-2.299f,0.329f,-6.452f,-2.199f,0.176f,-6.413f,-2.092f,0.023f,-6.374f,-1.980f,-0.130f,-6.343f,-1.862f,-0.284f,-6.317f,-1.739f,-0.437f,-6.298f,-1.610f,-0.590f,-6.288f,-1.475f,-0.744f,-6.285f,-1.334f,-0.897f,-6.282f,-1.187f,-1.050f,-6.283f,-1.035f,-1.203f,-6.304f,-0.877f,-1.357f,-6.331f,-0.713f,-1.510f,-6.359f,-0.544f,-1.663f,-6.354f,-0.369f,-1.817f,-6.320f,-0.188f};
                case "R2T1BaerMd10011":return new float[]{3.390f,-6.349f,4.022f,3.136f,-6.433f,4.019f,2.883f,-6.490f,4.007f,2.630f,-6.515f,3.989f,2.376f,-6.537f,3.963f,2.123f,-6.538f,3.930f,1.870f,-6.538f,3.889f,1.616f,-6.538f,3.841f,1.363f,-6.514f,3.786f,1.110f,-6.490f,3.723f,0.857f,-6.472f,3.653f,0.603f,-6.452f,3.575f,0.350f,-6.431f,3.491f,0.097f,-6.414f,3.398f,-0.157f,-6.397f,3.299f,-0.410f,-6.380f,3.191f,-0.663f,-6.370f,3.077f,-0.917f,-6.366f,2.955f,-1.170f,-6.354f,2.826f,-1.423f,-6.372f,2.689f,-1.677f,-6.364f,2.545f,-1.930f,-6.415f,2.394f,-2.183f,-6.458f,2.235f,-2.437f,-6.518f,2.069f,-2.690f,-6.585f,1.895f,-2.943f,-6.681f,1.715f,-3.197f,-6.780f,1.526f,-3.450f,-6.896f,1.331f,-3.703f,-7.038f,1.127f,-3.957f,-7.153f,0.917f,-4.210f,-7.200f,0.699f,-4.463f,-7.156f,0.474f,-4.717f,-6.956f,0.241f,3.390f,-6.349f,-4.022f,3.136f,-6.433f,-4.019f,2.883f,-6.490f,-4.007f,2.630f,-6.515f,-3.989f,2.376f,-6.537f,-3.963f,2.123f,-6.538f,-3.930f,1.870f,-6.538f,-3.889f,1.616f,-6.538f,-3.841f,1.363f,-6.514f,-3.786f,1.110f,-6.490f,-3.723f,0.856f,-6.472f,-3.653f,0.603f,-6.452f,-3.575f,0.350f,-6.431f,-3.491f,0.097f,-6.414f,-3.398f,-0.157f,-6.397f,-3.299f,-0.410f,-6.380f,-3.191f,-0.663f,-6.370f,-3.077f,-0.917f,-6.366f,-2.955f,-1.170f,-6.353f,-2.826f,-1.423f,-6.372f,-2.689f,-1.677f,-6.364f,-2.545f,-1.930f,-6.415f,-2.394f,-2.183f,-6.458f,-2.235f,-2.437f,-6.518f,-2.069f,-2.690f,-6.585f,-1.895f,-2.943f,-6.681f,-1.715f,-3.197f,-6.780f,-1.526f,-3.450f,-6.896f,-1.331f,-3.703f,-7.038f,-1.127f,-3.957f,-7.153f,-0.917f,-4.210f,-7.200f,-0.699f,-4.463f,-7.156f,-0.474f,-4.717f,-6.956f,-0.241f};
                case "R2T1ChangLiMd10011":return new float[]{2.157f,-5.425f,3.899f,1.969f,-5.511f,3.895f,1.781f,-5.566f,3.885f,1.593f,-5.603f,3.867f,1.405f,-5.634f,3.842f,1.217f,-5.660f,3.810f,1.029f,-5.678f,3.770f,0.841f,-5.700f,3.724f,0.653f,-5.699f,3.670f,0.465f,-5.702f,3.609f,0.277f,-5.702f,3.541f,0.089f,-5.689f,3.466f,-0.099f,-5.679f,3.384f,-0.287f,-5.663f,3.294f,-0.475f,-5.644f,3.198f,-0.663f,-5.614f,3.094f,-0.851f,-5.574f,2.983f,-1.039f,-5.537f,2.865f,-1.227f,-5.502f,2.739f,-1.415f,-5.481f,2.607f,-1.603f,-5.463f,2.467f,-1.791f,-5.455f,2.321f,-1.979f,-5.459f,2.167f,-2.167f,-5.468f,2.006f,-2.355f,-5.485f,1.837f,-2.543f,-5.507f,1.662f,-2.731f,-5.535f,1.480f,-2.919f,-5.559f,1.290f,-3.107f,-5.581f,1.093f,-3.295f,-5.628f,0.889f,-3.483f,-5.669f,0.678f,-3.671f,-5.713f,0.459f,-3.859f,-5.717f,0.234f,2.157f,-5.425f,-3.898f,1.969f,-5.511f,-3.895f,1.781f,-5.566f,-3.884f,1.593f,-5.603f,-3.866f,1.405f,-5.634f,-3.841f,1.217f,-5.661f,-3.809f,1.029f,-5.678f,-3.770f,0.841f,-5.700f,-3.723f,0.653f,-5.699f,-3.669f,0.465f,-5.702f,-3.609f,0.277f,-5.702f,-3.541f,0.089f,-5.689f,-3.465f,-0.099f,-5.679f,-3.383f,-0.287f,-5.663f,-3.294f,-0.475f,-5.644f,-3.197f,-0.663f,-5.614f,-3.093f,-0.851f,-5.574f,-2.982f,-1.039f,-5.537f,-2.864f,-1.227f,-5.502f,-2.739f,-1.415f,-5.481f,-2.607f,-1.603f,-5.463f,-2.467f,-1.791f,-5.455f,-2.320f,-1.979f,-5.459f,-2.166f,-2.167f,-5.468f,-2.005f,-2.355f,-5.485f,-1.837f,-2.543f,-5.507f,-1.662f,-2.731f,-5.535f,-1.479f,-2.919f,-5.559f,-1.290f,-3.107f,-5.581f,-1.093f,-3.295f,-5.628f,-0.889f,-3.483f,-5.669f,-0.678f,-3.671f,-5.713f,-0.459f,-3.859f,-5.716f,-0.234f};
                case "R2T1ChangLiMd20011":return new float[]{2.157f,-5.425f,3.899f,1.969f,-5.511f,3.895f,1.781f,-5.566f,3.885f,1.593f,-5.603f,3.867f,1.405f,-5.634f,3.842f,1.217f,-5.661f,3.809f,1.029f,-5.678f,3.770f,0.841f,-5.700f,3.724f,0.653f,-5.699f,3.670f,0.465f,-5.702f,3.609f,0.277f,-5.702f,3.541f,0.089f,-5.689f,3.466f,-0.099f,-5.679f,3.384f,-0.287f,-5.663f,3.294f,-0.475f,-5.644f,3.197f,-0.663f,-5.614f,3.094f,-0.851f,-5.574f,2.983f,-1.039f,-5.537f,2.865f,-1.227f,-5.502f,2.739f,-1.415f,-5.481f,2.607f,-1.603f,-5.463f,2.467f,-1.791f,-5.455f,2.321f,-1.979f,-5.459f,2.167f,-2.167f,-5.468f,2.006f,-2.355f,-5.485f,1.837f,-2.543f,-5.507f,1.662f,-2.731f,-5.535f,1.479f,-2.919f,-5.559f,1.290f,-3.107f,-5.581f,1.093f,-3.295f,-5.628f,0.889f,-3.483f,-5.669f,0.678f,-3.671f,-5.713f,0.459f,-3.859f,-5.717f,0.234f,2.157f,-5.425f,-3.898f,1.969f,-5.511f,-3.895f,1.781f,-5.566f,-3.884f,1.593f,-5.603f,-3.866f,1.405f,-5.635f,-3.841f,1.217f,-5.661f,-3.809f,1.029f,-5.678f,-3.770f,0.841f,-5.700f,-3.723f,0.653f,-5.699f,-3.669f,0.465f,-5.702f,-3.609f,0.277f,-5.702f,-3.541f,0.089f,-5.689f,-3.465f,-0.099f,-5.679f,-3.383f,-0.287f,-5.663f,-3.294f,-0.475f,-5.645f,-3.197f,-0.663f,-5.614f,-3.093f,-0.851f,-5.574f,-2.982f,-1.039f,-5.537f,-2.864f,-1.227f,-5.503f,-2.739f,-1.415f,-5.481f,-2.607f,-1.603f,-5.463f,-2.467f,-1.791f,-5.455f,-2.320f,-1.979f,-5.459f,-2.166f,-2.167f,-5.468f,-2.005f,-2.355f,-5.485f,-1.837f,-2.543f,-5.508f,-1.662f,-2.731f,-5.535f,-1.479f,-2.919f,-5.559f,-1.290f,-3.107f,-5.581f,-1.093f,-3.295f,-5.628f,-0.889f,-3.483f,-5.669f,-0.678f,-3.671f,-5.713f,-0.459f,-3.859f,-5.717f,-0.234f};
                case "R2T1BulanteMd10011":return new float[]{1.726f,-6.514f,4.057f,1.502f,-6.545f,4.053f,1.278f,-6.598f,4.042f,1.054f,-6.678f,4.023f,0.830f,-6.731f,3.997f,0.606f,-6.774f,3.963f,0.382f,-6.806f,3.922f,0.158f,-6.816f,3.874f,-0.067f,-6.834f,3.818f,-0.291f,-6.845f,3.755f,-0.515f,-6.835f,3.684f,-0.739f,-6.834f,3.606f,-0.963f,-6.828f,3.520f,-1.187f,-6.814f,3.427f,-1.411f,-6.811f,3.327f,-1.635f,-6.795f,3.219f,-1.859f,-6.781f,3.103f,-2.083f,-6.767f,2.980f,-2.307f,-6.757f,2.850f,-2.531f,-6.760f,2.712f,-2.755f,-6.778f,2.567f,-2.979f,-6.799f,2.414f,-3.203f,-6.820f,2.254f,-3.428f,-6.852f,2.087f,-3.652f,-6.888f,1.912f,-3.876f,-6.934f,1.729f,-4.100f,-6.986f,1.539f,-4.324f,-7.056f,1.342f,-4.548f,-7.133f,1.137f,-4.772f,-7.219f,0.925f,-4.996f,-7.307f,0.705f,-5.220f,-7.362f,0.478f,-5.444f,-7.261f,0.243f,1.726f,-6.514f,-4.056f,1.502f,-6.545f,-4.053f,1.278f,-6.598f,-4.041f,1.054f,-6.678f,-4.023f,0.830f,-6.731f,-3.997f,0.606f,-6.774f,-3.963f,0.382f,-6.806f,-3.922f,0.158f,-6.816f,-3.874f,-0.067f,-6.834f,-3.818f,-0.291f,-6.845f,-3.755f,-0.515f,-6.835f,-3.684f,-0.739f,-6.834f,-3.606f,-0.963f,-6.828f,-3.520f,-1.187f,-6.814f,-3.427f,-1.411f,-6.811f,-3.327f,-1.635f,-6.795f,-3.219f,-1.859f,-6.781f,-3.103f,-2.083f,-6.767f,-2.980f,-2.307f,-6.757f,-2.850f,-2.531f,-6.760f,-2.712f,-2.755f,-6.778f,-2.567f,-2.979f,-6.799f,-2.414f,-3.203f,-6.820f,-2.254f,-3.428f,-6.852f,-2.087f,-3.652f,-6.888f,-1.912f,-3.876f,-6.934f,-1.729f,-4.100f,-6.986f,-1.539f,-4.324f,-7.056f,-1.342f,-4.548f,-7.133f,-1.137f,-4.772f,-7.218f,-0.925f,-4.996f,-7.307f,-0.705f,-5.220f,-7.361f,-0.478f,-5.444f,-7.261f,-0.243f};
                case "R2T1LupaMd10011":return new float[]{3.136f,-6.420f,4.067f,2.955f,-6.540f,4.064f,2.775f,-6.634f,4.053f,2.594f,-6.718f,4.034f,2.414f,-6.784f,4.008f,2.233f,-6.844f,3.974f,2.052f,-6.899f,3.933f,1.872f,-6.953f,3.884f,1.691f,-6.995f,3.828f,1.510f,-7.044f,3.765f,1.330f,-7.083f,3.694f,1.149f,-7.127f,3.616f,0.969f,-7.165f,3.530f,0.788f,-7.199f,3.436f,0.607f,-7.228f,3.336f,0.427f,-7.253f,3.227f,0.246f,-7.276f,3.112f,0.066f,-7.290f,2.988f,-0.115f,-7.304f,2.858f,-0.296f,-7.316f,2.720f,-0.476f,-7.327f,2.574f,-0.657f,-7.340f,2.421f,-0.837f,-7.356f,2.260f,-1.018f,-7.370f,2.092f,-1.199f,-7.389f,1.917f,-1.379f,-7.414f,1.734f,-1.560f,-7.443f,1.543f,-1.740f,-7.471f,1.346f,-1.921f,-7.511f,1.140f,-2.102f,-7.555f,0.927f,-2.282f,-7.567f,0.707f,-2.463f,-7.573f,0.479f,-2.643f,-7.536f,0.244f,3.136f,-6.420f,-4.067f,2.955f,-6.540f,-4.064f,2.775f,-6.634f,-4.052f,2.594f,-6.718f,-4.034f,2.414f,-6.784f,-4.008f,2.233f,-6.844f,-3.974f,2.052f,-6.899f,-3.933f,1.872f,-6.953f,-3.884f,1.691f,-6.995f,-3.828f,1.510f,-7.044f,-3.765f,1.330f,-7.083f,-3.694f,1.149f,-7.127f,-3.616f,0.969f,-7.165f,-3.530f,0.788f,-7.199f,-3.436f,0.607f,-7.228f,-3.336f,0.427f,-7.253f,-3.227f,0.246f,-7.276f,-3.112f,0.066f,-7.290f,-2.988f,-0.115f,-7.304f,-2.858f,-0.296f,-7.316f,-2.720f,-0.476f,-7.327f,-2.574f,-0.657f,-7.340f,-2.421f,-0.837f,-7.356f,-2.260f,-1.018f,-7.370f,-2.092f,-1.199f,-7.389f,-1.917f,-1.379f,-7.414f,-1.734f,-1.560f,-7.443f,-1.543f,-1.740f,-7.471f,-1.346f,-1.921f,-7.511f,-1.140f,-2.102f,-7.555f,-0.927f,-2.282f,-7.567f,-0.707f,-2.463f,-7.573f,-0.479f,-2.643f,-7.536f,-0.244f};
                case "R2T1CalbrenaMd10011":return new float[]{1.940f,-5.423f,3.854f,1.751f,-5.496f,3.851f,1.562f,-5.552f,3.840f,1.373f,-5.598f,3.823f,1.184f,-5.632f,3.798f,0.995f,-5.659f,3.766f,0.806f,-5.679f,3.727f,0.617f,-5.694f,3.681f,0.427f,-5.698f,3.628f,0.238f,-5.708f,3.568f,0.049f,-5.713f,3.501f,-0.140f,-5.714f,3.426f,-0.329f,-5.707f,3.345f,-0.518f,-5.701f,3.256f,-0.707f,-5.691f,3.161f,-0.896f,-5.685f,3.058f,-1.086f,-5.679f,2.949f,-1.275f,-5.671f,2.832f,-1.464f,-5.652f,2.708f,-1.653f,-5.633f,2.577f,-1.842f,-5.608f,2.439f,-2.031f,-5.585f,2.294f,-2.220f,-5.570f,2.142f,-2.409f,-5.560f,1.983f,-2.599f,-5.564f,1.816f,-2.788f,-5.567f,1.643f,-2.977f,-5.585f,1.463f,-3.166f,-5.629f,1.275f,-3.355f,-5.682f,1.080f,-3.544f,-5.745f,0.879f,-3.733f,-5.812f,0.670f,-3.922f,-5.865f,0.454f,-4.112f,-5.828f,0.231f,1.940f,-5.423f,-3.854f,1.751f,-5.496f,-3.851f,1.562f,-5.552f,-3.840f,1.373f,-5.598f,-3.823f,1.184f,-5.632f,-3.798f,0.995f,-5.659f,-3.766f,0.806f,-5.679f,-3.727f,0.617f,-5.694f,-3.681f,0.427f,-5.698f,-3.628f,0.238f,-5.708f,-3.568f,0.049f,-5.713f,-3.501f,-0.140f,-5.714f,-3.426f,-0.329f,-5.707f,-3.345f,-0.518f,-5.701f,-3.256f,-0.707f,-5.691f,-3.161f,-0.896f,-5.685f,-3.058f,-1.086f,-5.679f,-2.949f,-1.275f,-5.671f,-2.832f,-1.464f,-5.652f,-2.708f,-1.653f,-5.633f,-2.577f,-1.842f,-5.608f,-2.439f,-2.031f,-5.585f,-2.294f,-2.220f,-5.570f,-2.142f,-2.409f,-5.560f,-1.983f,-2.599f,-5.564f,-1.816f,-2.788f,-5.567f,-1.643f,-2.977f,-5.585f,-1.463f,-3.166f,-5.629f,-1.275f,-3.355f,-5.682f,-1.080f,-3.544f,-5.745f,-0.879f,-3.733f,-5.812f,-0.670f,-3.922f,-5.865f,-0.454f,-4.112f,-5.828f,-0.231f};
                case "R2T1MoneMd10011":return new float[]{3.851f,-5.846f,3.148f,3.682f,-5.929f,3.145f,3.514f,-5.995f,3.136f,3.346f,-6.048f,3.122f,3.178f,-6.087f,3.102f,3.009f,-6.122f,3.076f,2.841f,-6.149f,3.044f,2.673f,-6.171f,3.006f,2.505f,-6.187f,2.963f,2.337f,-6.199f,2.914f,2.168f,-6.201f,2.859f,2.000f,-6.194f,2.798f,1.832f,-6.182f,2.732f,1.664f,-6.171f,2.659f,1.495f,-6.145f,2.581f,1.327f,-6.113f,2.498f,1.159f,-6.075f,2.408f,0.991f,-6.035f,2.313f,0.823f,-5.998f,2.212f,0.654f,-5.955f,2.105f,0.486f,-5.911f,1.992f,0.318f,-5.881f,1.873f,0.150f,-5.855f,1.749f,-0.019f,-5.838f,1.619f,-0.187f,-5.827f,1.483f,-0.355f,-5.811f,1.342f,-0.523f,-5.798f,1.194f,-0.691f,-5.811f,1.041f,-0.860f,-5.836f,0.882f,-1.028f,-5.873f,0.718f,-1.196f,-5.888f,0.547f,-1.364f,-5.892f,0.371f,-1.533f,-5.854f,0.189f,3.851f,-5.846f,-3.148f,3.682f,-5.929f,-3.145f,3.514f,-5.995f,-3.136f,3.346f,-6.048f,-3.122f,3.178f,-6.087f,-3.102f,3.009f,-6.122f,-3.076f,2.841f,-6.149f,-3.044f,2.673f,-6.171f,-3.006f,2.505f,-6.187f,-2.963f,2.337f,-6.199f,-2.914f,2.168f,-6.201f,-2.859f,2.000f,-6.194f,-2.798f,1.832f,-6.182f,-2.732f,1.664f,-6.171f,-2.659f,1.495f,-6.145f,-2.581f,1.327f,-6.113f,-2.498f,1.159f,-6.075f,-2.408f,0.991f,-6.035f,-2.313f,0.823f,-5.998f,-2.212f,0.654f,-5.955f,-2.105f,0.486f,-5.911f,-1.992f,0.318f,-5.881f,-1.873f,0.150f,-5.855f,-1.749f,-0.019f,-5.838f,-1.619f,-0.187f,-5.827f,-1.483f,-0.355f,-5.811f,-1.342f,-0.523f,-5.798f,-1.194f,-0.691f,-5.811f,-1.041f,-0.860f,-5.836f,-0.882f,-1.028f,-5.873f,-0.718f,-1.196f,-5.888f,-0.547f,-1.364f,-5.892f,-0.371f,-1.533f,-5.854f,-0.189f};
                case "R2T1MoneMd20011":return new float[]{3.851f,-5.846f,3.148f,3.682f,-5.929f,3.145f,3.514f,-5.995f,3.136f,3.346f,-6.048f,3.122f,3.178f,-6.087f,3.102f,3.009f,-6.122f,3.076f,2.841f,-6.149f,3.044f,2.673f,-6.171f,3.006f,2.505f,-6.187f,2.963f,2.337f,-6.199f,2.914f,2.168f,-6.201f,2.859f,2.000f,-6.194f,2.798f,1.832f,-6.182f,2.732f,1.664f,-6.171f,2.659f,1.495f,-6.145f,2.581f,1.327f,-6.113f,2.498f,1.159f,-6.075f,2.408f,0.991f,-6.035f,2.313f,0.823f,-5.998f,2.212f,0.654f,-5.955f,2.105f,0.486f,-5.911f,1.992f,0.318f,-5.881f,1.873f,0.150f,-5.855f,1.749f,-0.019f,-5.838f,1.619f,-0.187f,-5.827f,1.483f,-0.355f,-5.811f,1.342f,-0.523f,-5.798f,1.194f,-0.691f,-5.811f,1.041f,-0.860f,-5.836f,0.882f,-1.028f,-5.873f,0.718f,-1.196f,-5.888f,0.547f,-1.364f,-5.892f,0.371f,-1.533f,-5.854f,0.189f,3.851f,-5.846f,-3.148f,3.682f,-5.929f,-3.145f,3.514f,-5.995f,-3.136f,3.346f,-6.048f,-3.122f,3.178f,-6.087f,-3.102f,3.009f,-6.122f,-3.076f,2.841f,-6.149f,-3.044f,2.673f,-6.171f,-3.006f,2.505f,-6.187f,-2.963f,2.337f,-6.199f,-2.914f,2.168f,-6.201f,-2.859f,2.000f,-6.194f,-2.798f,1.832f,-6.182f,-2.732f,1.664f,-6.171f,-2.659f,1.495f,-6.145f,-2.581f,1.327f,-6.113f,-2.498f,1.159f,-6.075f,-2.408f,0.991f,-6.035f,-2.313f,0.823f,-5.998f,-2.212f,0.654f,-5.955f,-2.105f,0.486f,-5.911f,-1.992f,0.318f,-5.881f,-1.873f,0.150f,-5.855f,-1.749f,-0.019f,-5.838f,-1.619f,-0.187f,-5.827f,-1.483f,-0.355f,-5.811f,-1.342f,-0.523f,-5.798f,-1.194f,-0.691f,-5.811f,-1.041f,-0.860f,-5.836f,-0.882f,-1.028f,-5.873f,-0.718f,-1.196f,-5.888f,-0.547f,-1.364f,-5.892f,-0.371f,-1.533f,-5.854f,-0.189f};
                case "R2T1AimisiMd10011":return new float[]{3.969f,-6.392f,3.517f,3.793f,-6.496f,3.514f,3.617f,-6.595f,3.504f,3.441f,-6.675f,3.488f,3.265f,-6.743f,3.465f,3.089f,-6.792f,3.436f,2.913f,-6.833f,3.401f,2.736f,-6.875f,3.359f,2.560f,-6.909f,3.310f,2.384f,-6.927f,3.256f,2.208f,-6.950f,3.194f,2.032f,-6.971f,3.126f,1.856f,-6.974f,3.052f,1.680f,-6.977f,2.971f,1.504f,-6.982f,2.884f,1.327f,-6.986f,2.791f,1.151f,-6.984f,2.691f,0.975f,-6.994f,2.584f,0.799f,-6.999f,2.471f,0.623f,-7.000f,2.352f,0.447f,-7.007f,2.226f,0.271f,-7.014f,2.093f,0.095f,-7.029f,1.954f,-0.081f,-7.049f,1.809f,-0.258f,-7.072f,1.657f,-0.434f,-7.105f,1.499f,-0.610f,-7.141f,1.335f,-0.786f,-7.183f,1.163f,-0.962f,-7.240f,0.986f,-1.138f,-7.289f,0.802f,-1.314f,-7.336f,0.611f,-1.490f,-7.349f,0.414f,-1.667f,-7.301f,0.211f,3.969f,-6.392f,-3.517f,3.793f,-6.496f,-3.514f,3.617f,-6.594f,-3.504f,3.441f,-6.675f,-3.488f,3.265f,-6.743f,-3.465f,3.089f,-6.792f,-3.436f,2.913f,-6.833f,-3.401f,2.736f,-6.875f,-3.359f,2.560f,-6.909f,-3.310f,2.384f,-6.927f,-3.256f,2.208f,-6.950f,-3.194f,2.032f,-6.971f,-3.126f,1.856f,-6.974f,-3.052f,1.680f,-6.977f,-2.971f,1.504f,-6.982f,-2.884f,1.327f,-6.986f,-2.791f,1.151f,-6.984f,-2.691f,0.975f,-6.994f,-2.584f,0.799f,-6.999f,-2.471f,0.623f,-7.000f,-2.352f,0.447f,-7.007f,-2.226f,0.271f,-7.014f,-2.093f,0.095f,-7.029f,-1.954f,-0.082f,-7.049f,-1.809f,-0.258f,-7.072f,-1.657f,-0.434f,-7.105f,-1.499f,-0.610f,-7.141f,-1.335f,-0.786f,-7.183f,-1.163f,-0.962f,-7.240f,-0.986f,-1.138f,-7.289f,-0.802f,-1.314f,-7.336f,-0.611f,-1.490f,-7.349f,-0.414f,-1.667f,-7.301f,-0.211f};
                case "R2T1DaniyaMd10011":return new float[]{3.608f,-5.734f,3.482f,3.445f,-5.722f,3.479f,3.283f,-5.783f,3.469f,3.120f,-5.844f,3.453f,2.958f,-5.904f,3.431f,2.795f,-5.944f,3.402f,2.633f,-5.982f,3.367f,2.470f,-6.010f,3.325f,2.308f,-6.039f,3.277f,2.145f,-6.050f,3.223f,1.983f,-6.056f,3.162f,1.820f,-6.057f,3.095f,1.658f,-6.042f,3.022f,1.495f,-6.030f,2.942f,1.333f,-6.013f,2.856f,1.170f,-5.994f,2.763f,1.008f,-5.969f,2.664f,0.845f,-5.938f,2.558f,0.683f,-5.903f,2.446f,0.520f,-5.869f,2.328f,0.358f,-5.835f,2.203f,0.195f,-5.801f,2.072f,0.033f,-5.766f,1.935f,-0.130f,-5.735f,1.791f,-0.292f,-5.710f,1.641f,-0.455f,-5.687f,1.484f,-0.617f,-5.688f,1.321f,-0.780f,-5.700f,1.152f,-0.942f,-5.707f,0.976f,-1.105f,-5.723f,0.794f,-1.267f,-5.766f,0.605f,-1.430f,-5.781f,0.410f,-1.592f,-5.747f,0.209f,3.608f,-5.734f,-3.482f,3.445f,-5.722f,-3.479f,3.283f,-5.783f,-3.469f,3.120f,-5.844f,-3.453f,2.958f,-5.904f,-3.431f,2.795f,-5.944f,-3.402f,2.633f,-5.982f,-3.367f,2.470f,-6.010f,-3.325f,2.308f,-6.039f,-3.277f,2.145f,-6.050f,-3.223f,1.983f,-6.056f,-3.162f,1.820f,-6.057f,-3.095f,1.658f,-6.042f,-3.022f,1.495f,-6.030f,-2.942f,1.333f,-6.013f,-2.856f,1.170f,-5.994f,-2.763f,1.008f,-5.969f,-2.664f,0.845f,-5.938f,-2.558f,0.683f,-5.903f,-2.446f,0.520f,-5.869f,-2.328f,0.358f,-5.835f,-2.203f,0.195f,-5.801f,-2.072f,0.033f,-5.766f,-1.935f,-0.130f,-5.735f,-1.791f,-0.292f,-5.710f,-1.641f,-0.455f,-5.687f,-1.484f,-0.617f,-5.688f,-1.321f,-0.780f,-5.700f,-1.152f,-0.942f,-5.707f,-0.976f,-1.105f,-5.723f,-0.794f,-1.267f,-5.766f,-0.605f,-1.430f,-5.781f,-0.410f,-1.592f,-5.747f,-0.209f};
                case "R2T1JingranMd10011":return new float[]{1.782f,-6.194f,4.062f,1.582f,-6.221f,4.059f,1.383f,-6.242f,4.047f,1.184f,-6.238f,4.029f,0.985f,-6.232f,4.003f,0.785f,-6.221f,3.969f,0.586f,-6.206f,3.928f,0.387f,-6.186f,3.880f,0.188f,-6.162f,3.824f,-0.012f,-6.145f,3.760f,-0.211f,-6.126f,3.689f,-0.410f,-6.107f,3.611f,-0.609f,-6.092f,3.525f,-0.808f,-6.076f,3.432f,-1.008f,-6.061f,3.331f,-1.207f,-6.044f,3.223f,-1.406f,-6.029f,3.108f,-1.605f,-6.019f,2.985f,-1.805f,-6.002f,2.854f,-2.004f,-5.983f,2.716f,-2.203f,-5.966f,2.571f,-2.402f,-5.964f,2.418f,-2.601f,-5.963f,2.257f,-2.801f,-5.974f,2.090f,-3.000f,-5.988f,1.914f,-3.199f,-6.018f,1.732f,-3.398f,-6.036f,1.541f,-3.598f,-6.097f,1.344f,-3.797f,-6.167f,1.139f,-3.996f,-6.240f,0.926f,-4.195f,-6.327f,0.706f,-4.395f,-6.382f,0.479f,-4.594f,-6.280f,0.244f,1.782f,-6.194f,-4.062f,1.582f,-6.221f,-4.059f,1.383f,-6.242f,-4.047f,1.184f,-6.238f,-4.029f,0.985f,-6.232f,-4.003f,0.785f,-6.221f,-3.969f,0.586f,-6.206f,-3.928f,0.387f,-6.186f,-3.880f,0.188f,-6.162f,-3.824f,-0.012f,-6.145f,-3.760f,-0.211f,-6.126f,-3.689f,-0.410f,-6.107f,-3.611f,-0.609f,-6.092f,-3.525f,-0.808f,-6.076f,-3.432f,-1.008f,-6.061f,-3.331f,-1.207f,-6.044f,-3.223f,-1.406f,-6.029f,-3.108f,-1.605f,-6.019f,-2.985f,-1.805f,-6.002f,-2.854f,-2.004f,-5.983f,-2.716f,-2.203f,-5.966f,-2.571f,-2.402f,-5.964f,-2.418f,-2.602f,-5.963f,-2.257f,-2.801f,-5.974f,-2.090f,-3.000f,-5.988f,-1.914f,-3.199f,-6.018f,-1.732f,-3.398f,-6.036f,-1.541f,-3.598f,-6.097f,-1.344f,-3.797f,-6.167f,-1.139f,-3.996f,-6.240f,-0.926f,-4.195f,-6.327f,-0.706f,-4.395f,-6.382f,-0.479f,-4.594f,-6.280f,-0.244f};
                case "R2T1KakaluoMd10011":return new float[]{2.964f,-7.278f,3.944f,2.729f,-7.313f,3.940f,2.493f,-7.347f,3.930f,2.258f,-7.381f,3.911f,2.022f,-7.399f,3.886f,1.787f,-7.410f,3.853f,1.551f,-7.402f,3.814f,1.316f,-7.389f,3.767f,1.080f,-7.362f,3.712f,0.845f,-7.338f,3.651f,0.609f,-7.320f,3.582f,0.374f,-7.297f,3.506f,0.138f,-7.287f,3.423f,-0.097f,-7.280f,3.332f,-0.333f,-7.278f,3.234f,-0.568f,-7.276f,3.129f,-0.804f,-7.282f,3.017f,-1.039f,-7.290f,2.898f,-1.274f,-7.302f,2.771f,-1.510f,-7.319f,2.637f,-1.745f,-7.261f,2.496f,-1.981f,-7.222f,2.347f,-2.216f,-7.222f,2.192f,-2.452f,-7.222f,2.029f,-2.687f,-7.237f,1.859f,-2.923f,-7.257f,1.681f,-3.158f,-7.287f,1.497f,-3.394f,-7.331f,1.305f,-3.629f,-7.388f,1.106f,-3.865f,-7.463f,0.899f,-4.100f,-7.523f,0.686f,-4.336f,-7.530f,0.465f,-4.571f,-7.366f,0.237f,2.964f,-7.278f,-3.944f,2.728f,-7.313f,-3.940f,2.493f,-7.347f,-3.929f,2.258f,-7.381f,-3.911f,2.022f,-7.399f,-3.886f,1.787f,-7.410f,-3.853f,1.551f,-7.402f,-3.814f,1.316f,-7.389f,-3.767f,1.080f,-7.362f,-3.712f,0.845f,-7.338f,-3.651f,0.609f,-7.320f,-3.582f,0.374f,-7.297f,-3.506f,0.138f,-7.287f,-3.423f,-0.097f,-7.280f,-3.332f,-0.333f,-7.278f,-3.234f,-0.568f,-7.276f,-3.129f,-0.804f,-7.282f,-3.017f,-1.039f,-7.290f,-2.898f,-1.274f,-7.302f,-2.771f,-1.510f,-7.319f,-2.637f,-1.745f,-7.261f,-2.496f,-1.981f,-7.222f,-2.347f,-2.216f,-7.222f,-2.192f,-2.452f,-7.222f,-2.029f,-2.687f,-7.237f,-1.859f,-2.923f,-7.257f,-1.681f,-3.158f,-7.287f,-1.497f,-3.394f,-7.331f,-1.305f,-3.629f,-7.388f,-1.106f,-3.865f,-7.463f,-0.899f,-4.100f,-7.523f,-0.686f,-4.336f,-7.530f,-0.465f,-4.571f,-7.366f,-0.237f};
                case "R2T1YinlinMd10011":return new float[]{4.291f,-5.539f,3.294f,4.109f,-5.689f,3.291f,3.926f,-5.820f,3.282f,3.744f,-5.926f,3.267f,3.561f,-6.014f,3.246f,3.379f,-6.082f,3.218f,3.197f,-6.151f,3.185f,3.014f,-6.216f,3.146f,2.832f,-6.285f,3.100f,2.650f,-6.339f,3.049f,2.467f,-6.397f,2.992f,2.285f,-6.440f,2.928f,2.102f,-6.483f,2.859f,1.920f,-6.512f,2.783f,1.738f,-6.540f,2.701f,1.555f,-6.557f,2.614f,1.373f,-6.571f,2.520f,1.190f,-6.574f,2.420f,1.008f,-6.579f,2.314f,0.826f,-6.583f,2.202f,0.643f,-6.585f,2.084f,0.461f,-6.588f,1.960f,0.279f,-6.591f,1.830f,0.096f,-6.603f,1.694f,-0.086f,-6.622f,1.552f,-0.269f,-6.649f,1.404f,-0.451f,-6.680f,1.250f,-0.633f,-6.709f,1.090f,-0.816f,-6.733f,0.923f,-0.998f,-6.773f,0.751f,-1.181f,-6.821f,0.573f,-1.363f,-6.848f,0.388f,-1.545f,-6.818f,0.198f,4.291f,-5.539f,-3.294f,4.109f,-5.689f,-3.291f,3.926f,-5.820f,-3.282f,3.744f,-5.926f,-3.267f,3.561f,-6.014f,-3.246f,3.379f,-6.082f,-3.218f,3.197f,-6.151f,-3.185f,3.014f,-6.216f,-3.146f,2.832f,-6.285f,-3.100f,2.650f,-6.339f,-3.049f,2.467f,-6.397f,-2.992f,2.285f,-6.440f,-2.928f,2.102f,-6.483f,-2.859f,1.920f,-6.512f,-2.783f,1.738f,-6.540f,-2.701f,1.555f,-6.557f,-2.614f,1.373f,-6.571f,-2.520f,1.190f,-6.574f,-2.420f,1.008f,-6.579f,-2.314f,0.826f,-6.583f,-2.202f,0.643f,-6.585f,-2.084f,0.461f,-6.588f,-1.960f,0.278f,-6.591f,-1.830f,0.096f,-6.603f,-1.694f,-0.086f,-6.622f,-1.552f,-0.269f,-6.649f,-1.404f,-0.451f,-6.680f,-1.250f,-0.633f,-6.709f,-1.090f,-0.816f,-6.733f,-0.923f,-0.998f,-6.773f,-0.751f,-1.181f,-6.821f,-0.573f,-1.363f,-6.848f,-0.388f,-1.545f,-6.818f,-0.198f};
                case "R2T1YuanwuMd10011":return new float[]{3.673f,-5.864f,3.386f,3.415f,-5.989f,3.383f,3.156f,-6.058f,3.374f,2.897f,-6.119f,3.358f,2.638f,-6.167f,3.336f,2.380f,-6.204f,3.308f,2.121f,-6.205f,3.274f,1.862f,-6.193f,3.234f,1.604f,-6.163f,3.187f,1.345f,-6.115f,3.134f,1.086f,-6.065f,3.075f,0.828f,-6.047f,3.010f,0.569f,-6.037f,2.938f,0.310f,-6.039f,2.861f,0.052f,-6.050f,2.777f,-0.207f,-6.057f,2.687f,-0.466f,-6.063f,2.590f,-0.724f,-6.037f,2.488f,-0.983f,-6.063f,2.379f,-1.242f,-6.100f,2.264f,-1.500f,-6.127f,2.143f,-1.759f,-6.127f,2.015f,-2.018f,-6.135f,1.882f,-2.276f,-6.179f,1.742f,-2.535f,-6.244f,1.596f,-2.794f,-6.337f,1.443f,-3.053f,-6.434f,1.285f,-3.311f,-6.546f,1.120f,-3.570f,-6.628f,0.949f,-3.829f,-6.676f,0.772f,-4.087f,-6.633f,0.589f,-4.346f,-6.489f,0.399f,-4.605f,-6.073f,0.203f,3.673f,-5.864f,-3.386f,3.415f,-5.989f,-3.383f,3.156f,-6.058f,-3.374f,2.897f,-6.119f,-3.358f,2.638f,-6.167f,-3.336f,2.380f,-6.204f,-3.308f,2.121f,-6.205f,-3.274f,1.862f,-6.193f,-3.234f,1.604f,-6.163f,-3.187f,1.345f,-6.115f,-3.134f,1.086f,-6.065f,-3.075f,0.828f,-6.047f,-3.010f,0.569f,-6.037f,-2.938f,0.310f,-6.039f,-2.861f,0.052f,-6.050f,-2.777f,-0.207f,-6.057f,-2.687f,-0.466f,-6.063f,-2.590f,-0.724f,-6.037f,-2.488f,-0.983f,-6.063f,-2.379f,-1.242f,-6.100f,-2.264f,-1.500f,-6.127f,-2.143f,-1.759f,-6.127f,-2.015f,-2.018f,-6.135f,-1.882f,-2.276f,-6.179f,-1.742f,-2.535f,-6.244f,-1.596f,-2.794f,-6.337f,-1.443f,-3.053f,-6.434f,-1.285f,-3.311f,-6.546f,-1.120f,-3.570f,-6.628f,-0.949f,-3.829f,-6.676f,-0.772f,-4.087f,-6.641f,-0.589f,-4.346f,-6.489f,-0.399f,-4.605f,-6.065f,-0.203f};
                case "R2T1JinxiMd10011":return new float[]{4.044f,-6.025f,3.522f,3.857f,-6.166f,3.519f,3.670f,-6.257f,3.509f,3.483f,-6.325f,3.493f,3.296f,-6.397f,3.471f,3.109f,-6.459f,3.442f,2.922f,-6.520f,3.406f,2.736f,-6.567f,3.364f,2.549f,-6.612f,3.315f,2.362f,-6.645f,3.260f,2.175f,-6.685f,3.199f,1.988f,-6.720f,3.131f,1.801f,-6.742f,3.057f,1.614f,-6.761f,2.976f,1.427f,-6.777f,2.889f,1.240f,-6.793f,2.795f,1.053f,-6.810f,2.695f,0.866f,-6.832f,2.588f,0.679f,-6.851f,2.475f,0.492f,-6.875f,2.355f,0.305f,-6.889f,2.229f,0.118f,-6.907f,2.096f,-0.068f,-6.924f,1.957f,-0.255f,-6.941f,1.812f,-0.442f,-6.959f,1.660f,-0.629f,-6.992f,1.501f,-0.816f,-7.031f,1.337f,-1.003f,-7.072f,1.165f,-1.190f,-7.139f,0.987f,-1.377f,-7.221f,0.803f,-1.564f,-7.290f,0.612f,-1.751f,-7.347f,0.415f,-1.938f,-7.287f,0.211f,4.044f,-6.025f,-3.522f,3.857f,-6.166f,-3.519f,3.670f,-6.257f,-3.509f,3.483f,-6.325f,-3.493f,3.296f,-6.397f,-3.471f,3.109f,-6.459f,-3.441f,2.922f,-6.520f,-3.406f,2.736f,-6.567f,-3.364f,2.549f,-6.612f,-3.315f,2.362f,-6.645f,-3.260f,2.175f,-6.685f,-3.199f,1.988f,-6.720f,-3.131f,1.801f,-6.742f,-3.057f,1.614f,-6.761f,-2.976f,1.427f,-6.777f,-2.889f,1.240f,-6.793f,-2.795f,1.053f,-6.810f,-2.695f,0.866f,-6.832f,-2.588f,0.679f,-6.851f,-2.475f,0.492f,-6.875f,-2.355f,0.305f,-6.889f,-2.229f,0.118f,-6.907f,-2.096f,-0.068f,-6.924f,-1.957f,-0.255f,-6.941f,-1.812f,-0.442f,-6.959f,-1.660f,-0.629f,-6.992f,-1.501f,-0.816f,-7.031f,-1.337f,-1.003f,-7.072f,-1.165f,-1.190f,-7.139f,-0.987f,-1.377f,-7.221f,-0.803f,-1.564f,-7.290f,-0.612f,-1.751f,-7.347f,-0.415f,-1.938f,-7.287f,-0.211f};
                case "R2T1JinxiMd20011":return new float[]{3.202f,-6.191f,3.509f,3.015f,-6.331f,3.506f,2.829f,-6.422f,3.496f,2.642f,-6.490f,3.480f,2.455f,-6.563f,3.457f,2.268f,-6.625f,3.428f,2.081f,-6.686f,3.393f,1.894f,-6.733f,3.351f,1.707f,-6.778f,3.303f,1.520f,-6.810f,3.248f,1.333f,-6.850f,3.187f,1.146f,-6.885f,3.119f,0.959f,-6.907f,3.045f,0.772f,-6.925f,2.965f,0.585f,-6.942f,2.878f,0.398f,-6.957f,2.784f,0.211f,-6.975f,2.684f,0.024f,-6.996f,2.578f,-0.163f,-7.015f,2.465f,-0.349f,-7.038f,2.346f,-0.536f,-7.052f,2.220f,-0.723f,-7.070f,2.088f,-0.910f,-7.087f,1.950f,-1.097f,-7.104f,1.805f,-1.284f,-7.122f,1.654f,-1.471f,-7.155f,1.496f,-1.658f,-7.194f,1.331f,-1.845f,-7.235f,1.161f,-2.032f,-7.302f,0.984f,-2.219f,-7.383f,0.800f,-2.406f,-7.452f,0.610f,-2.593f,-7.509f,0.413f,-2.780f,-7.449f,0.211f,3.202f,-6.191f,-3.509f,3.015f,-6.331f,-3.506f,2.829f,-6.422f,-3.496f,2.642f,-6.490f,-3.480f,2.455f,-6.563f,-3.457f,2.268f,-6.625f,-3.428f,2.081f,-6.686f,-3.393f,1.894f,-6.733f,-3.351f,1.707f,-6.778f,-3.303f,1.520f,-6.810f,-3.248f,1.333f,-6.850f,-3.187f,1.146f,-6.885f,-3.119f,0.959f,-6.907f,-3.045f,0.772f,-6.925f,-2.965f,0.585f,-6.942f,-2.878f,0.398f,-6.957f,-2.784f,0.211f,-6.975f,-2.684f,0.024f,-6.996f,-2.578f,-0.163f,-7.015f,-2.465f,-0.349f,-7.038f,-2.346f,-0.536f,-7.052f,-2.220f,-0.723f,-7.070f,-2.088f,-0.910f,-7.087f,-1.950f,-1.097f,-7.104f,-1.805f,-1.284f,-7.122f,-1.654f,-1.471f,-7.155f,-1.496f,-1.658f,-7.194f,-1.331f,-1.845f,-7.235f,-1.161f,-2.032f,-7.302f,-0.984f,-2.219f,-7.383f,-0.800f,-2.406f,-7.452f,-0.610f,-2.593f,-7.509f,-0.413f,-2.780f,-7.449f,-0.211f};
                case "R2T1XiangLiYaoMd10011":return new float[]{3.314f,-5.924f,3.737f,3.105f,-5.958f,3.734f,2.896f,-6.015f,3.724f,2.687f,-6.051f,3.706f,2.478f,-6.087f,3.682f,2.269f,-6.115f,3.652f,2.060f,-6.148f,3.614f,1.851f,-6.173f,3.569f,1.642f,-6.191f,3.518f,1.433f,-6.215f,3.459f,1.224f,-6.217f,3.394f,1.015f,-6.220f,3.322f,0.806f,-6.217f,3.243f,0.597f,-6.207f,3.158f,0.388f,-6.201f,3.065f,0.179f,-6.184f,2.965f,-0.030f,-6.169f,2.859f,-0.239f,-6.151f,2.746f,-0.448f,-6.133f,2.626f,-0.656f,-6.116f,2.499f,-0.865f,-6.102f,2.365f,-1.074f,-6.092f,2.224f,-1.283f,-6.084f,2.077f,-1.492f,-6.086f,1.922f,-1.701f,-6.094f,1.761f,-1.910f,-6.121f,1.593f,-2.119f,-6.149f,1.418f,-2.328f,-6.193f,1.236f,-2.537f,-6.244f,1.048f,-2.746f,-6.322f,0.852f,-2.955f,-6.399f,0.650f,-3.164f,-6.484f,0.440f,-3.373f,-6.480f,0.224f,3.308f,-5.951f,-3.696f,3.100f,-5.984f,-3.692f,2.891f,-6.038f,-3.682f,2.682f,-6.075f,-3.665f,2.473f,-6.110f,-3.641f,2.264f,-6.141f,-3.611f,2.056f,-6.172f,-3.574f,1.847f,-6.196f,-3.529f,1.638f,-6.214f,-3.479f,1.429f,-6.234f,-3.421f,1.220f,-6.234f,-3.356f,1.012f,-6.234f,-3.285f,0.803f,-6.231f,-3.207f,0.594f,-6.221f,-3.122f,0.385f,-6.215f,-3.031f,0.177f,-6.197f,-2.932f,-0.032f,-6.185f,-2.827f,-0.241f,-6.165f,-2.715f,-0.450f,-6.147f,-2.597f,-0.659f,-6.129f,-2.471f,-0.867f,-6.114f,-2.339f,-1.076f,-6.104f,-2.200f,-1.285f,-6.095f,-2.054f,-1.494f,-6.096f,-1.901f,-1.703f,-6.104f,-1.742f,-1.911f,-6.130f,-1.575f,-2.120f,-6.159f,-1.402f,-2.329f,-6.201f,-1.223f,-2.538f,-6.250f,-1.036f,-2.747f,-6.327f,-0.843f,-2.955f,-6.403f,-0.642f,-3.164f,-6.486f,-0.435f,-3.373f,-6.481f,-0.222f};
                case "R2T1AogusitaMd10011":return new float[]{1.615f,-5.327f,4.547f,1.429f,-5.377f,4.543f,1.243f,-5.386f,4.531f,1.057f,-5.402f,4.510f,0.871f,-5.409f,4.481f,0.685f,-5.429f,4.443f,0.499f,-5.430f,4.397f,0.313f,-5.441f,4.343f,0.127f,-5.450f,4.280f,-0.059f,-5.453f,4.209f,-0.245f,-5.456f,4.130f,-0.431f,-5.449f,4.042f,-0.617f,-5.434f,3.946f,-0.803f,-5.425f,3.842f,-0.989f,-5.414f,3.729f,-1.175f,-5.401f,3.608f,-1.361f,-5.381f,3.479f,-1.547f,-5.359f,3.341f,-1.733f,-5.333f,3.195f,-1.919f,-5.313f,3.040f,-2.105f,-5.301f,2.878f,-2.291f,-5.298f,2.706f,-2.477f,-5.298f,2.527f,-2.663f,-5.304f,2.339f,-2.849f,-5.320f,2.143f,-3.035f,-5.344f,1.938f,-3.221f,-5.371f,1.725f,-3.407f,-5.406f,1.504f,-3.593f,-5.443f,1.275f,-3.779f,-5.494f,1.037f,-3.965f,-5.578f,0.790f,-4.151f,-5.665f,0.536f,-4.337f,-5.639f,0.273f,1.615f,-5.327f,-4.547f,1.429f,-5.377f,-4.543f,1.243f,-5.386f,-4.531f,1.057f,-5.402f,-4.510f,0.871f,-5.409f,-4.480f,0.685f,-5.429f,-4.443f,0.499f,-5.430f,-4.397f,0.313f,-5.441f,-4.343f,0.127f,-5.450f,-4.280f,-0.059f,-5.453f,-4.209f,-0.245f,-5.456f,-4.130f,-0.431f,-5.449f,-4.042f,-0.617f,-5.434f,-3.946f,-0.803f,-5.425f,-3.842f,-0.989f,-5.414f,-3.729f,-1.175f,-5.401f,-3.608f,-1.361f,-5.381f,-3.479f,-1.547f,-5.359f,-3.341f,-1.733f,-5.333f,-3.195f,-1.919f,-5.313f,-3.040f,-2.105f,-5.301f,-2.878f,-2.291f,-5.298f,-2.706f,-2.477f,-5.298f,-2.527f,-2.663f,-5.304f,-2.339f,-2.849f,-5.320f,-2.143f,-3.035f,-5.344f,-1.938f,-3.221f,-5.371f,-1.725f,-3.407f,-5.406f,-1.504f,-3.593f,-5.443f,-1.275f,-3.779f,-5.494f,-1.037f,-3.965f,-5.577f,-0.790f,-4.151f,-5.665f,-0.536f,-4.337f,-5.639f,-0.273f};
                case "R2T1BulingMd10011":return new float[]{3.313f,-5.141f,3.962f,3.147f,-5.221f,3.958f,2.980f,-5.305f,3.947f,2.814f,-5.361f,3.929f,2.647f,-5.417f,3.903f,2.481f,-5.456f,3.871f,2.314f,-5.490f,3.831f,2.148f,-5.514f,3.783f,1.982f,-5.542f,3.729f,1.815f,-5.554f,3.667f,1.649f,-5.570f,3.598f,1.482f,-5.581f,3.522f,1.316f,-5.591f,3.438f,1.149f,-5.592f,3.347f,0.983f,-5.592f,3.249f,0.817f,-5.581f,3.143f,0.650f,-5.569f,3.031f,0.484f,-5.542f,2.911f,0.317f,-5.513f,2.783f,0.151f,-5.481f,2.649f,-0.015f,-5.447f,2.507f,-0.182f,-5.414f,2.358f,-0.348f,-5.386f,2.201f,-0.515f,-5.363f,2.038f,-0.681f,-5.340f,1.867f,-0.848f,-5.330f,1.689f,-1.014f,-5.330f,1.503f,-1.180f,-5.329f,1.311f,-1.347f,-5.342f,1.110f,-1.513f,-5.349f,0.903f,-1.680f,-5.357f,0.689f,-1.846f,-5.345f,0.467f,-2.012f,-5.311f,0.238f,3.314f,-5.129f,-3.988f,3.147f,-5.210f,-3.984f,2.981f,-5.292f,-3.973f,2.814f,-5.347f,-3.955f,2.648f,-5.402f,-3.930f,2.481f,-5.441f,-3.897f,2.315f,-5.475f,-3.856f,2.149f,-5.498f,-3.809f,1.982f,-5.527f,-3.754f,1.816f,-5.539f,-3.692f,1.649f,-5.555f,-3.622f,1.483f,-5.567f,-3.545f,1.316f,-5.577f,-3.461f,1.150f,-5.579f,-3.369f,0.984f,-5.579f,-3.271f,0.817f,-5.569f,-3.164f,0.651f,-5.557f,-3.051f,0.484f,-5.531f,-2.930f,0.318f,-5.504f,-2.802f,0.151f,-5.471f,-2.666f,-0.015f,-5.439f,-2.524f,-0.182f,-5.406f,-2.374f,-0.348f,-5.379f,-2.216f,-0.514f,-5.356f,-2.051f,-0.681f,-5.334f,-1.879f,-0.847f,-5.325f,-1.700f,-1.014f,-5.325f,-1.513f,-1.180f,-5.326f,-1.319f,-1.347f,-5.338f,-1.118f,-1.513f,-5.346f,-0.909f,-1.680f,-5.354f,-0.693f,-1.846f,-5.342f,-0.470f,-2.012f,-5.310f,-0.239f};
                case "R2T1RebeccaMd10011":return new float[]{3.278f,-5.782f,2.968f,3.113f,-5.889f,2.966f,2.949f,-5.960f,2.957f,2.785f,-6.019f,2.944f,2.620f,-6.067f,2.925f,2.456f,-6.103f,2.900f,2.292f,-6.133f,2.870f,2.127f,-6.150f,2.835f,1.963f,-6.167f,2.794f,1.799f,-6.171f,2.748f,1.634f,-6.177f,2.696f,1.470f,-6.160f,2.639f,1.306f,-6.139f,2.576f,1.141f,-6.108f,2.508f,0.977f,-6.068f,2.434f,0.813f,-6.013f,2.355f,0.648f,-5.943f,2.271f,0.484f,-5.920f,2.181f,0.320f,-5.896f,2.085f,0.155f,-5.872f,1.985f,-0.009f,-5.839f,1.878f,-0.173f,-5.813f,1.767f,-0.338f,-5.786f,1.650f,-0.502f,-5.762f,1.527f,-0.666f,-5.754f,1.399f,-0.831f,-5.748f,1.265f,-0.995f,-5.748f,1.126f,-1.159f,-5.743f,0.982f,-1.324f,-5.740f,0.832f,-1.488f,-5.764f,0.677f,-1.652f,-5.778f,0.516f,-1.817f,-5.777f,0.350f,-1.981f,-5.705f,0.178f,3.278f,-5.784f,-2.953f,3.113f,-5.891f,-2.950f,2.949f,-5.962f,-2.942f,2.785f,-6.021f,-2.928f,2.620f,-6.069f,-2.909f,2.456f,-6.106f,-2.885f,2.292f,-6.136f,-2.855f,2.127f,-6.153f,-2.820f,1.963f,-6.171f,-2.779f,1.799f,-6.174f,-2.733f,1.634f,-6.180f,-2.681f,1.470f,-6.164f,-2.625f,1.306f,-6.143f,-2.562f,1.141f,-6.112f,-2.494f,0.977f,-6.071f,-2.421f,0.813f,-6.016f,-2.343f,0.648f,-5.945f,-2.259f,0.484f,-5.921f,-2.169f,0.320f,-5.898f,-2.074f,0.155f,-5.875f,-1.974f,-0.009f,-5.843f,-1.868f,-0.173f,-5.816f,-1.757f,-0.338f,-5.788f,-1.641f,-0.502f,-5.765f,-1.519f,-0.666f,-5.757f,-1.391f,-0.831f,-5.751f,-1.259f,-0.995f,-5.749f,-1.120f,-1.159f,-5.745f,-0.977f,-1.324f,-5.742f,-0.828f,-1.488f,-5.766f,-0.673f,-1.652f,-5.778f,-0.513f,-1.817f,-5.777f,-0.348f,-1.981f,-5.705f,-0.177f};
                case "R2T1PlayerMaleMd10011":return new float[]{2.159f,-6.165f,3.635f,1.941f,-6.271f,3.632f,1.723f,-6.359f,3.622f,1.506f,-6.426f,3.605f,1.288f,-6.476f,3.582f,1.070f,-6.522f,3.552f,0.853f,-6.562f,3.515f,0.635f,-6.585f,3.472f,0.417f,-6.612f,3.421f,0.199f,-6.623f,3.365f,-0.018f,-6.626f,3.301f,-0.236f,-6.605f,3.231f,-0.454f,-6.589f,3.155f,-0.672f,-6.536f,3.071f,-0.889f,-6.486f,2.981f,-1.107f,-6.435f,2.884f,-1.325f,-6.385f,2.781f,-1.543f,-6.333f,2.671f,-1.760f,-6.278f,2.554f,-1.978f,-6.228f,2.430f,-2.196f,-6.187f,2.300f,-2.413f,-6.179f,2.163f,-2.631f,-6.186f,2.020f,-2.849f,-6.193f,1.870f,-3.067f,-6.188f,1.713f,-3.284f,-6.182f,1.549f,-3.502f,-6.192f,1.379f,-3.720f,-6.229f,1.202f,-3.938f,-6.275f,1.019f,-4.155f,-6.339f,0.829f,-4.373f,-6.420f,0.632f,-4.591f,-6.508f,0.428f,-4.808f,-6.517f,0.218f,2.159f,-6.164f,-3.635f,1.941f,-6.271f,-3.632f,1.723f,-6.360f,-3.622f,1.506f,-6.426f,-3.605f,1.288f,-6.476f,-3.582f,1.070f,-6.520f,-3.552f,0.853f,-6.562f,-3.515f,0.635f,-6.585f,-3.471f,0.417f,-6.608f,-3.421f,0.199f,-6.615f,-3.365f,-0.018f,-6.627f,-3.301f,-0.236f,-6.610f,-3.231f,-0.454f,-6.589f,-3.154f,-0.672f,-6.536f,-3.071f,-0.889f,-6.486f,-2.981f,-1.107f,-6.435f,-2.884f,-1.325f,-6.385f,-2.781f,-1.543f,-6.331f,-2.671f,-1.760f,-6.278f,-2.554f,-1.978f,-6.228f,-2.430f,-2.196f,-6.187f,-2.300f,-2.413f,-6.180f,-2.163f,-2.631f,-6.188f,-2.020f,-2.849f,-6.193f,-1.870f,-3.067f,-6.188f,-1.713f,-3.284f,-6.182f,-1.549f,-3.502f,-6.197f,-1.379f,-3.720f,-6.229f,-1.202f,-3.938f,-6.275f,-1.019f,-4.155f,-6.339f,-0.829f,-4.373f,-6.420f,-0.632f,-4.591f,-6.508f,-0.428f,-4.808f,-6.517f,-0.218f};
                case "R2T1PlayerMaleMd20011":return new float[]{2.159f,-6.165f,3.635f,1.941f,-6.271f,3.632f,1.723f,-6.359f,3.622f,1.506f,-6.426f,3.605f,1.288f,-6.476f,3.582f,1.070f,-6.522f,3.552f,0.853f,-6.562f,3.515f,0.635f,-6.585f,3.472f,0.417f,-6.612f,3.421f,0.199f,-6.623f,3.365f,-0.018f,-6.626f,3.301f,-0.236f,-6.605f,3.231f,-0.454f,-6.589f,3.155f,-0.672f,-6.536f,3.071f,-0.889f,-6.486f,2.981f,-1.107f,-6.435f,2.884f,-1.325f,-6.385f,2.781f,-1.543f,-6.333f,2.671f,-1.760f,-6.278f,2.554f,-1.978f,-6.228f,2.430f,-2.196f,-6.187f,2.300f,-2.413f,-6.179f,2.163f,-2.631f,-6.186f,2.020f,-2.849f,-6.193f,1.870f,-3.067f,-6.188f,1.713f,-3.284f,-6.182f,1.549f,-3.502f,-6.192f,1.379f,-3.720f,-6.229f,1.202f,-3.938f,-6.275f,1.019f,-4.155f,-6.339f,0.829f,-4.373f,-6.420f,0.632f,-4.591f,-6.508f,0.428f,-4.808f,-6.517f,0.218f,2.159f,-6.164f,-3.635f,1.941f,-6.271f,-3.632f,1.723f,-6.360f,-3.622f,1.506f,-6.426f,-3.605f,1.288f,-6.476f,-3.582f,1.070f,-6.520f,-3.552f,0.853f,-6.562f,-3.515f,0.635f,-6.585f,-3.471f,0.417f,-6.608f,-3.421f,0.199f,-6.615f,-3.365f,-0.018f,-6.627f,-3.301f,-0.236f,-6.610f,-3.231f,-0.454f,-6.589f,-3.154f,-0.672f,-6.536f,-3.071f,-0.889f,-6.486f,-2.981f,-1.107f,-6.435f,-2.884f,-1.325f,-6.385f,-2.781f,-1.543f,-6.331f,-2.671f,-1.760f,-6.278f,-2.554f,-1.978f,-6.228f,-2.430f,-2.196f,-6.187f,-2.300f,-2.413f,-6.180f,-2.163f,-2.631f,-6.188f,-2.020f,-2.849f,-6.193f,-1.870f,-3.067f,-6.188f,-1.713f,-3.284f,-6.182f,-1.549f,-3.502f,-6.197f,-1.379f,-3.720f,-6.229f,-1.202f,-3.938f,-6.275f,-1.019f,-4.155f,-6.339f,-0.829f,-4.373f,-6.420f,-0.632f,-4.591f,-6.508f,-0.428f,-4.808f,-6.517f,-0.218f};
                case "R2T1PlayerFemaleMd10011":return new float[]{4.191f,-5.375f,3.578f,4.008f,-5.522f,3.575f,3.825f,-5.637f,3.565f,3.641f,-5.736f,3.548f,3.458f,-5.830f,3.525f,3.275f,-5.912f,3.496f,3.092f,-5.990f,3.460f,2.909f,-6.052f,3.417f,2.726f,-6.117f,3.368f,2.543f,-6.163f,3.312f,2.360f,-6.212f,3.249f,2.177f,-6.244f,3.180f,1.994f,-6.272f,3.105f,1.810f,-6.294f,3.023f,1.627f,-6.317f,2.934f,1.444f,-6.333f,2.839f,1.261f,-6.354f,2.737f,1.078f,-6.365f,2.629f,0.895f,-6.372f,2.514f,0.712f,-6.384f,2.392f,0.529f,-6.393f,2.264f,0.346f,-6.408f,2.129f,0.163f,-6.430f,1.988f,-0.021f,-6.458f,1.840f,-0.204f,-6.494f,1.686f,-0.387f,-6.520f,1.525f,-0.570f,-6.553f,1.358f,-0.753f,-6.604f,1.184f,-0.936f,-6.660f,1.003f,-1.119f,-6.734f,0.816f,-1.302f,-6.806f,0.622f,-1.485f,-6.855f,0.422f,-1.668f,-6.833f,0.215f,4.190f,-5.376f,-3.578f,4.007f,-5.524f,-3.574f,3.824f,-5.638f,-3.565f,3.641f,-5.737f,-3.548f,3.458f,-5.830f,-3.525f,3.275f,-5.912f,-3.496f,3.092f,-5.991f,-3.459f,2.908f,-6.053f,-3.417f,2.725f,-6.117f,-3.368f,2.542f,-6.163f,-3.312f,2.359f,-6.212f,-3.249f,2.176f,-6.242f,-3.180f,1.993f,-6.271f,-3.105f,1.810f,-6.295f,-3.023f,1.627f,-6.317f,-2.934f,1.444f,-6.333f,-2.839f,1.261f,-6.354f,-2.737f,1.078f,-6.365f,-2.629f,0.895f,-6.372f,-2.514f,0.712f,-6.384f,-2.392f,0.529f,-6.393f,-2.264f,0.345f,-6.408f,-2.129f,0.162f,-6.430f,-1.988f,-0.021f,-6.458f,-1.840f,-0.204f,-6.494f,-1.686f,-0.387f,-6.520f,-1.525f,-0.570f,-6.553f,-1.358f,-0.753f,-6.603f,-1.184f,-0.936f,-6.660f,-1.003f,-1.119f,-6.733f,-0.816f,-1.302f,-6.806f,-0.622f,-1.485f,-6.856f,-0.422f,-1.668f,-6.833f,-0.215f};
                case "R2T1PlayerFemaleMd20011":return new float[]{4.191f,-5.375f,3.578f,4.008f,-5.522f,3.575f,3.825f,-5.637f,3.565f,3.641f,-5.736f,3.548f,3.458f,-5.830f,3.525f,3.275f,-5.912f,3.496f,3.092f,-5.990f,3.460f,2.909f,-6.052f,3.417f,2.726f,-6.117f,3.368f,2.543f,-6.163f,3.312f,2.360f,-6.212f,3.249f,2.177f,-6.244f,3.180f,1.994f,-6.273f,3.105f,1.810f,-6.294f,3.023f,1.627f,-6.317f,2.934f,1.444f,-6.333f,2.839f,1.261f,-6.355f,2.737f,1.078f,-6.365f,2.629f,0.895f,-6.372f,2.514f,0.712f,-6.384f,2.392f,0.529f,-6.393f,2.264f,0.346f,-6.408f,2.129f,0.163f,-6.431f,1.988f,-0.020f,-6.458f,1.840f,-0.204f,-6.494f,1.686f,-0.387f,-6.520f,1.525f,-0.570f,-6.553f,1.358f,-0.753f,-6.604f,1.184f,-0.936f,-6.660f,1.003f,-1.119f,-6.734f,0.816f,-1.302f,-6.806f,0.622f,-1.485f,-6.855f,0.422f,-1.668f,-6.833f,0.215f,4.190f,-5.376f,-3.578f,4.007f,-5.524f,-3.574f,3.824f,-5.638f,-3.565f,3.641f,-5.737f,-3.548f,3.458f,-5.830f,-3.525f,3.275f,-5.912f,-3.496f,3.092f,-5.991f,-3.460f,2.908f,-6.053f,-3.417f,2.725f,-6.117f,-3.368f,2.542f,-6.163f,-3.312f,2.359f,-6.212f,-3.249f,2.176f,-6.242f,-3.180f,1.993f,-6.271f,-3.105f,1.810f,-6.295f,-3.023f,1.627f,-6.317f,-2.934f,1.444f,-6.333f,-2.839f,1.261f,-6.354f,-2.737f,1.078f,-6.365f,-2.629f,0.895f,-6.372f,-2.514f,0.712f,-6.384f,-2.392f,0.529f,-6.393f,-2.264f,0.345f,-6.408f,-2.129f,0.162f,-6.430f,-1.988f,-0.021f,-6.458f,-1.840f,-0.204f,-6.494f,-1.686f,-0.387f,-6.520f,-1.525f,-0.570f,-6.553f,-1.358f,-0.753f,-6.604f,-1.184f,-0.936f,-6.660f,-1.003f,-1.119f,-6.733f,-0.816f,-1.302f,-6.806f,-0.622f,-1.485f,-6.856f,-0.422f,-1.668f,-6.833f,-0.215f};
                case "R2T1XinMd10011":return new float[]{1.910f,-5.309f,3.762f,1.726f,-5.342f,3.758f,1.543f,-5.361f,3.748f,1.359f,-5.378f,3.731f,1.175f,-5.391f,3.706f,0.991f,-5.399f,3.675f,0.807f,-5.403f,3.637f,0.623f,-5.406f,3.593f,0.440f,-5.408f,3.541f,0.256f,-5.404f,3.482f,0.072f,-5.396f,3.416f,-0.112f,-5.379f,3.344f,-0.296f,-5.360f,3.264f,-0.480f,-5.342f,3.178f,-0.664f,-5.320f,3.085f,-0.847f,-5.288f,2.985f,-1.031f,-5.264f,2.878f,-1.215f,-5.243f,2.764f,-1.399f,-5.222f,2.643f,-1.583f,-5.203f,2.515f,-1.767f,-5.192f,2.380f,-1.950f,-5.180f,2.239f,-2.134f,-5.171f,2.090f,-2.318f,-5.171f,1.935f,-2.502f,-5.187f,1.773f,-2.686f,-5.208f,1.604f,-2.870f,-5.243f,1.427f,-3.053f,-5.286f,1.244f,-3.237f,-5.345f,1.054f,-3.421f,-5.401f,0.858f,-3.605f,-5.473f,0.654f,-3.789f,-5.510f,0.443f,-3.973f,-5.460f,0.226f,1.910f,-5.309f,-3.762f,1.726f,-5.342f,-3.758f,1.543f,-5.361f,-3.748f,1.359f,-5.378f,-3.731f,1.175f,-5.391f,-3.706f,0.991f,-5.399f,-3.675f,0.807f,-5.404f,-3.637f,0.623f,-5.406f,-3.593f,0.440f,-5.408f,-3.541f,0.256f,-5.404f,-3.482f,0.072f,-5.396f,-3.416f,-0.112f,-5.379f,-3.344f,-0.296f,-5.360f,-3.264f,-0.480f,-5.342f,-3.178f,-0.663f,-5.320f,-3.085f,-0.847f,-5.288f,-2.985f,-1.031f,-5.264f,-2.878f,-1.215f,-5.243f,-2.764f,-1.399f,-5.223f,-2.643f,-1.583f,-5.203f,-2.515f,-1.767f,-5.192f,-2.380f,-1.950f,-5.180f,-2.239f,-2.134f,-5.171f,-2.090f,-2.318f,-5.171f,-1.935f,-2.502f,-5.187f,-1.773f,-2.686f,-5.208f,-1.604f,-2.870f,-5.243f,-1.427f,-3.053f,-5.286f,-1.244f,-3.237f,-5.345f,-1.054f,-3.421f,-5.401f,-0.858f,-3.605f,-5.473f,-0.654f,-3.789f,-5.510f,-0.443f,-3.973f,-5.460f,-0.226f};
                case "R2T1ShenXinMd10011":return new float[]{1.870f,-5.363f,3.665f,1.687f,-5.390f,3.661f,1.505f,-5.408f,3.651f,1.322f,-5.421f,3.634f,1.140f,-5.428f,3.611f,0.957f,-5.434f,3.581f,0.775f,-5.437f,3.544f,0.592f,-5.436f,3.500f,0.409f,-5.437f,3.449f,0.227f,-5.434f,3.392f,0.044f,-5.422f,3.328f,-0.138f,-5.402f,3.258f,-0.321f,-5.382f,3.180f,-0.504f,-5.363f,3.096f,-0.686f,-5.342f,3.005f,-0.869f,-5.310f,2.908f,-1.051f,-5.286f,2.803f,-1.234f,-5.265f,2.692f,-1.416f,-5.243f,2.575f,-1.599f,-5.227f,2.450f,-1.782f,-5.214f,2.319f,-1.964f,-5.200f,2.181f,-2.147f,-5.193f,2.036f,-2.329f,-5.195f,1.885f,-2.512f,-5.209f,1.727f,-2.695f,-5.229f,1.562f,-2.877f,-5.262f,1.391f,-3.060f,-5.306f,1.212f,-3.242f,-5.362f,1.027f,-3.425f,-5.416f,0.835f,-3.607f,-5.488f,0.637f,-3.790f,-5.520f,0.432f,-3.973f,-5.464f,0.220f,1.870f,-5.363f,-3.665f,1.687f,-5.390f,-3.661f,1.505f,-5.408f,-3.651f,1.322f,-5.421f,-3.634f,1.140f,-5.428f,-3.611f,0.957f,-5.434f,-3.580f,0.775f,-5.437f,-3.543f,0.592f,-5.436f,-3.500f,0.409f,-5.437f,-3.449f,0.227f,-5.434f,-3.392f,0.044f,-5.422f,-3.328f,-0.138f,-5.402f,-3.258f,-0.321f,-5.382f,-3.180f,-0.504f,-5.364f,-3.096f,-0.686f,-5.342f,-3.005f,-0.869f,-5.310f,-2.908f,-1.051f,-5.286f,-2.803f,-1.234f,-5.265f,-2.692f,-1.416f,-5.243f,-2.575f,-1.599f,-5.227f,-2.450f,-1.782f,-5.215f,-2.319f,-1.964f,-5.200f,-2.181f,-2.147f,-5.193f,-2.036f,-2.329f,-5.195f,-1.885f,-2.512f,-5.209f,-1.727f,-2.695f,-5.229f,-1.562f,-2.877f,-5.262f,-1.391f,-3.060f,-5.306f,-1.212f,-3.242f,-5.362f,-1.027f,-3.425f,-5.416f,-0.835f,-3.607f,-5.488f,-0.637f,-3.790f,-5.520f,-0.432f,-3.973f,-5.464f,-0.220f};
                case "R2T1SuomingMd10011":return new float[]{2.892f,-5.039f,4.517f,2.735f,-5.056f,4.513f,2.578f,-5.077f,4.501f,2.421f,-5.097f,4.480f,2.264f,-5.116f,4.451f,2.107f,-5.127f,4.414f,1.950f,-5.150f,4.368f,1.793f,-5.170f,4.314f,1.635f,-5.183f,4.252f,1.478f,-5.209f,4.182f,1.321f,-5.215f,4.103f,1.164f,-5.235f,4.016f,1.007f,-5.256f,3.920f,0.850f,-5.252f,3.817f,0.693f,-5.247f,3.705f,0.536f,-5.236f,3.584f,0.379f,-5.224f,3.456f,0.222f,-5.217f,3.319f,0.065f,-5.211f,3.174f,-0.092f,-5.200f,3.020f,-0.249f,-5.195f,2.859f,-0.406f,-5.190f,2.689f,-0.563f,-5.184f,2.510f,-0.720f,-5.173f,2.324f,-0.877f,-5.162f,2.129f,-1.034f,-5.150f,1.926f,-1.191f,-5.148f,1.714f,-1.348f,-5.170f,1.494f,-1.506f,-5.187f,1.266f,-1.663f,-5.236f,1.030f,-1.820f,-5.273f,0.785f,-1.977f,-5.339f,0.532f,-2.134f,-5.354f,0.271f,2.892f,-5.039f,-4.517f,2.735f,-5.056f,-4.513f,2.578f,-5.077f,-4.501f,2.421f,-5.097f,-4.480f,2.264f,-5.116f,-4.451f,2.107f,-5.127f,-4.414f,1.950f,-5.150f,-4.368f,1.793f,-5.170f,-4.314f,1.636f,-5.183f,-4.252f,1.478f,-5.209f,-4.181f,1.321f,-5.215f,-4.103f,1.164f,-5.236f,-4.016f,1.007f,-5.256f,-3.920f,0.850f,-5.252f,-3.817f,0.693f,-5.247f,-3.705f,0.536f,-5.236f,-3.584f,0.379f,-5.224f,-3.456f,0.222f,-5.217f,-3.319f,0.065f,-5.211f,-3.174f,-0.092f,-5.200f,-3.020f,-0.249f,-5.195f,-2.859f,-0.406f,-5.190f,-2.689f,-0.563f,-5.184f,-2.510f,-0.720f,-5.173f,-2.324f,-0.877f,-5.162f,-2.129f,-1.034f,-5.150f,-1.926f,-1.191f,-5.148f,-1.714f,-1.348f,-5.170f,-1.494f,-1.505f,-5.187f,-1.266f,-1.663f,-5.236f,-1.030f,-1.820f,-5.273f,-0.785f,-1.977f,-5.339f,-0.532f,-2.134f,-5.354f,-0.271f};
                case "R2T1YangyangMd10011":return new float[]{3.884f,-5.699f,2.842f,3.707f,-5.850f,2.840f,3.530f,-5.975f,2.832f,3.353f,-6.087f,2.819f,3.176f,-6.195f,2.801f,2.998f,-6.287f,2.777f,2.821f,-6.366f,2.748f,2.644f,-6.441f,2.715f,2.467f,-6.493f,2.675f,2.290f,-6.535f,2.631f,2.113f,-6.569f,2.581f,1.936f,-6.604f,2.527f,1.759f,-6.632f,2.467f,1.582f,-6.652f,2.401f,1.405f,-6.671f,2.331f,1.227f,-6.674f,2.255f,1.050f,-6.676f,2.174f,0.873f,-6.676f,2.088f,0.696f,-6.680f,1.997f,0.519f,-6.683f,1.900f,0.342f,-6.694f,1.799f,0.165f,-6.703f,1.692f,-0.012f,-6.714f,1.580f,-0.189f,-6.727f,1.462f,-0.367f,-6.743f,1.339f,-0.544f,-6.774f,1.212f,-0.721f,-6.797f,1.079f,-0.898f,-6.824f,0.940f,-1.075f,-6.859f,0.797f,-1.252f,-6.909f,0.648f,-1.429f,-6.942f,0.494f,-1.606f,-6.966f,0.335f,-1.783f,-6.931f,0.171f,3.884f,-5.699f,-2.842f,3.707f,-5.850f,-2.840f,3.530f,-5.975f,-2.832f,3.353f,-6.087f,-2.819f,3.176f,-6.195f,-2.801f,2.998f,-6.287f,-2.777f,2.821f,-6.366f,-2.748f,2.644f,-6.441f,-2.715f,2.467f,-6.493f,-2.675f,2.290f,-6.535f,-2.631f,2.113f,-6.569f,-2.581f,1.936f,-6.604f,-2.527f,1.759f,-6.632f,-2.467f,1.582f,-6.652f,-2.401f,1.404f,-6.671f,-2.331f,1.227f,-6.674f,-2.255f,1.050f,-6.676f,-2.174f,0.873f,-6.676f,-2.088f,0.696f,-6.680f,-1.997f,0.519f,-6.683f,-1.900f,0.342f,-6.694f,-1.799f,0.165f,-6.703f,-1.692f,-0.012f,-6.714f,-1.580f,-0.189f,-6.727f,-1.462f,-0.367f,-6.743f,-1.339f,-0.544f,-6.774f,-1.212f,-0.721f,-6.797f,-1.079f,-0.898f,-6.824f,-0.940f,-1.075f,-6.859f,-0.797f,-1.252f,-6.909f,-0.648f,-1.429f,-6.942f,-0.494f,-1.606f,-6.966f,-0.335f,-1.783f,-6.930f,-0.171f};
                case "R2T1YangyangwumaoMd10011":return new float[]{3.884f,-5.699f,2.842f,3.707f,-5.850f,2.840f,3.530f,-5.975f,2.832f,3.353f,-6.087f,2.819f,3.176f,-6.195f,2.801f,2.998f,-6.287f,2.777f,2.821f,-6.366f,2.749f,2.644f,-6.441f,2.715f,2.467f,-6.493f,2.675f,2.290f,-6.535f,2.631f,2.113f,-6.569f,2.582f,1.936f,-6.603f,2.527f,1.759f,-6.632f,2.467f,1.582f,-6.652f,2.402f,1.404f,-6.671f,2.331f,1.227f,-6.674f,2.255f,1.050f,-6.676f,2.175f,0.873f,-6.676f,2.088f,0.696f,-6.679f,1.997f,0.519f,-6.683f,1.901f,0.342f,-6.694f,1.799f,0.165f,-6.703f,1.692f,-0.012f,-6.714f,1.580f,-0.190f,-6.727f,1.462f,-0.367f,-6.743f,1.340f,-0.544f,-6.774f,1.212f,-0.721f,-6.797f,1.079f,-0.898f,-6.824f,0.940f,-1.075f,-6.859f,0.797f,-1.252f,-6.909f,0.648f,-1.429f,-6.942f,0.494f,-1.606f,-6.966f,0.335f,-1.784f,-6.930f,0.171f,3.884f,-5.699f,-2.842f,3.707f,-5.850f,-2.840f,3.530f,-5.975f,-2.832f,3.353f,-6.087f,-2.819f,3.176f,-6.195f,-2.801f,2.998f,-6.287f,-2.777f,2.821f,-6.366f,-2.748f,2.644f,-6.441f,-2.714f,2.467f,-6.493f,-2.675f,2.290f,-6.535f,-2.631f,2.113f,-6.569f,-2.581f,1.936f,-6.603f,-2.527f,1.759f,-6.632f,-2.467f,1.582f,-6.652f,-2.401f,1.404f,-6.671f,-2.331f,1.227f,-6.674f,-2.255f,1.050f,-6.676f,-2.174f,0.873f,-6.676f,-2.088f,0.696f,-6.679f,-1.997f,0.519f,-6.683f,-1.900f,0.342f,-6.694f,-1.799f,0.165f,-6.703f,-1.692f,-0.012f,-6.714f,-1.579f,-0.190f,-6.727f,-1.462f,-0.367f,-6.743f,-1.339f,-0.544f,-6.774f,-1.212f,-0.721f,-6.797f,-1.079f,-0.898f,-6.824f,-0.940f,-1.075f,-6.859f,-0.797f,-1.252f,-6.909f,-0.648f,-1.429f,-6.942f,-0.494f,-1.606f,-6.966f,-0.335f,-1.784f,-6.930f,-0.171f};
                case "R2T1QiushuiMd10011":return new float[]{2.698f,-6.534f,3.630f,2.457f,-6.608f,3.627f,2.215f,-6.672f,3.617f,1.974f,-6.717f,3.600f,1.733f,-6.758f,3.577f,1.491f,-6.787f,3.547f,1.250f,-6.807f,3.510f,1.009f,-6.828f,3.467f,0.767f,-6.832f,3.417f,0.526f,-6.838f,3.360f,0.285f,-6.819f,3.297f,0.043f,-6.803f,3.227f,-0.198f,-6.782f,3.150f,-0.440f,-6.746f,3.067f,-0.681f,-6.707f,2.977f,-0.922f,-6.657f,2.880f,-1.164f,-6.613f,2.777f,-1.405f,-6.550f,2.667f,-1.646f,-6.493f,2.550f,-1.888f,-6.475f,2.427f,-2.129f,-6.465f,2.297f,-2.370f,-6.476f,2.161f,-2.612f,-6.489f,2.017f,-2.853f,-6.504f,1.867f,-3.094f,-6.507f,1.711f,-3.336f,-6.524f,1.547f,-3.577f,-6.547f,1.377f,-3.818f,-6.571f,1.201f,-4.060f,-6.602f,1.018f,-4.301f,-6.633f,0.828f,-4.542f,-6.655f,0.631f,-4.784f,-6.624f,0.428f,-5.025f,-6.515f,0.218f,2.698f,-6.534f,-3.630f,2.457f,-6.608f,-3.627f,2.215f,-6.672f,-3.617f,1.974f,-6.717f,-3.600f,1.733f,-6.758f,-3.577f,1.491f,-6.787f,-3.547f,1.250f,-6.807f,-3.510f,1.009f,-6.829f,-3.467f,0.767f,-6.832f,-3.417f,0.526f,-6.838f,-3.360f,0.285f,-6.819f,-3.297f,0.043f,-6.803f,-3.227f,-0.198f,-6.782f,-3.150f,-0.440f,-6.746f,-3.067f,-0.681f,-6.707f,-2.977f,-0.922f,-6.657f,-2.880f,-1.164f,-6.613f,-2.777f,-1.405f,-6.550f,-2.667f,-1.646f,-6.493f,-2.550f,-1.888f,-6.475f,-2.427f,-2.129f,-6.465f,-2.297f,-2.370f,-6.476f,-2.161f,-2.612f,-6.489f,-2.017f,-2.853f,-6.504f,-1.867f,-3.094f,-6.507f,-1.711f,-3.336f,-6.524f,-1.547f,-3.577f,-6.547f,-1.377f,-3.818f,-6.571f,-1.201f,-4.060f,-6.602f,-1.018f,-4.301f,-6.633f,-0.828f,-4.542f,-6.655f,-0.631f,-4.784f,-6.624f,-0.428f,-5.025f,-6.515f,-0.218f};
                case "R2T1JiyanMd10011":return new float[]{3.015f,-6.068f,4.062f,2.770f,-6.099f,4.058f,2.525f,-6.156f,4.047f,2.280f,-6.196f,4.028f,2.035f,-6.229f,4.002f,1.790f,-6.198f,3.968f,1.545f,-6.178f,3.927f,1.300f,-6.138f,3.879f,1.055f,-6.097f,3.823f,0.810f,-6.046f,3.760f,0.566f,-5.988f,3.689f,0.321f,-5.935f,3.610f,0.076f,-5.885f,3.525f,-0.169f,-5.841f,3.431f,-0.414f,-5.822f,3.331f,-0.659f,-5.814f,3.223f,-0.904f,-5.820f,3.107f,-1.149f,-5.844f,2.984f,-1.394f,-5.877f,2.854f,-1.639f,-5.896f,2.716f,-1.883f,-5.923f,2.570f,-2.128f,-5.954f,2.417f,-2.373f,-5.982f,2.257f,-2.618f,-6.016f,2.089f,-2.863f,-6.071f,1.914f,-3.108f,-6.132f,1.731f,-3.353f,-6.229f,1.541f,-3.598f,-6.343f,1.344f,-3.843f,-6.455f,1.139f,-4.088f,-6.552f,0.926f,-4.332f,-6.640f,0.706f,-4.577f,-6.629f,0.479f,-4.822f,-6.511f,0.244f,3.015f,-6.068f,-4.062f,2.770f,-6.099f,-4.058f,2.525f,-6.156f,-4.047f,2.280f,-6.196f,-4.028f,2.035f,-6.229f,-4.002f,1.790f,-6.198f,-3.968f,1.545f,-6.178f,-3.927f,1.300f,-6.138f,-3.879f,1.055f,-6.097f,-3.823f,0.810f,-6.046f,-3.760f,0.566f,-5.988f,-3.689f,0.321f,-5.935f,-3.610f,0.076f,-5.885f,-3.525f,-0.169f,-5.841f,-3.431f,-0.414f,-5.822f,-3.331f,-0.659f,-5.814f,-3.223f,-0.904f,-5.820f,-3.107f,-1.149f,-5.844f,-2.984f,-1.394f,-5.877f,-2.854f,-1.639f,-5.896f,-2.716f,-1.883f,-5.923f,-2.570f,-2.128f,-5.953f,-2.417f,-2.373f,-5.982f,-2.257f,-2.618f,-6.016f,-2.089f,-2.863f,-6.071f,-1.914f,-3.108f,-6.132f,-1.731f,-3.353f,-6.229f,-1.541f,-3.598f,-6.343f,-1.344f,-3.843f,-6.455f,-1.139f,-4.088f,-6.552f,-0.926f,-4.332f,-6.640f,-0.706f,-4.577f,-6.629f,-0.479f,-4.822f,-6.511f,-0.244f};
                case "R2T1JianxinMd10011":return new float[]{4.051f,-5.557f,3.532f,3.863f,-5.770f,3.528f,3.675f,-5.897f,3.519f,3.488f,-6.007f,3.502f,3.300f,-6.079f,3.480f,3.113f,-6.152f,3.450f,2.925f,-6.217f,3.415f,2.738f,-6.281f,3.373f,2.550f,-6.337f,3.324f,2.362f,-6.385f,3.269f,2.175f,-6.435f,3.207f,1.987f,-6.457f,3.139f,1.800f,-6.478f,3.065f,1.612f,-6.487f,2.984f,1.425f,-6.490f,2.896f,1.237f,-6.497f,2.802f,1.049f,-6.504f,2.702f,0.862f,-6.510f,2.595f,0.674f,-6.527f,2.481f,0.487f,-6.545f,2.361f,0.299f,-6.560f,2.235f,0.112f,-6.568f,2.102f,-0.076f,-6.573f,1.962f,-0.264f,-6.574f,1.817f,-0.451f,-6.589f,1.664f,-0.639f,-6.614f,1.505f,-0.826f,-6.641f,1.340f,-1.014f,-6.674f,1.168f,-1.201f,-6.718f,0.990f,-1.389f,-6.784f,0.805f,-1.577f,-6.858f,0.614f,-1.764f,-6.902f,0.416f,-1.952f,-6.895f,0.212f,4.051f,-5.544f,-3.598f,3.863f,-5.741f,-3.595f,3.676f,-5.870f,-3.585f,3.488f,-5.980f,-3.568f,3.301f,-6.051f,-3.545f,3.113f,-6.124f,-3.515f,2.925f,-6.189f,-3.479f,2.738f,-6.253f,-3.436f,2.550f,-6.312f,-3.386f,2.363f,-6.362f,-3.330f,2.175f,-6.413f,-3.268f,1.988f,-6.435f,-3.198f,1.800f,-6.457f,-3.122f,1.612f,-6.467f,-3.040f,1.425f,-6.470f,-2.951f,1.237f,-6.478f,-2.855f,1.050f,-6.488f,-2.752f,0.862f,-6.495f,-2.643f,0.674f,-6.513f,-2.528f,0.487f,-6.532f,-2.406f,0.299f,-6.542f,-2.277f,0.112f,-6.548f,-2.141f,-0.076f,-6.556f,-1.999f,-0.263f,-6.559f,-1.851f,-0.451f,-6.575f,-1.695f,-0.639f,-6.601f,-1.534f,-0.826f,-6.631f,-1.365f,-1.014f,-6.662f,-1.190f,-1.201f,-6.708f,-1.009f,-1.389f,-6.776f,-0.820f,-1.576f,-6.852f,-0.625f,-1.764f,-6.898f,-0.424f,-1.952f,-6.893f,-0.216f};
                case "R2T1XiakongMd10011":return new float[]{3.595f,-6.078f,3.335f,3.415f,-6.228f,3.332f,3.236f,-6.334f,3.323f,3.056f,-6.426f,3.308f,2.877f,-6.496f,3.286f,2.697f,-6.556f,3.259f,2.518f,-6.603f,3.225f,2.338f,-6.641f,3.185f,2.159f,-6.670f,3.139f,1.979f,-6.687f,3.087f,1.800f,-6.703f,3.029f,1.620f,-6.707f,2.965f,1.441f,-6.713f,2.894f,1.261f,-6.710f,2.818f,1.082f,-6.704f,2.735f,0.902f,-6.701f,2.646f,0.723f,-6.703f,2.551f,0.543f,-6.716f,2.450f,0.364f,-6.735f,2.343f,0.184f,-6.760f,2.230f,0.005f,-6.789f,2.111f,-0.175f,-6.821f,1.985f,-0.354f,-6.856f,1.853f,-0.534f,-6.892f,1.716f,-0.713f,-6.928f,1.572f,-0.893f,-6.970f,1.422f,-1.072f,-7.014f,1.266f,-1.251f,-7.055f,1.103f,-1.431f,-7.112f,0.935f,-1.610f,-7.178f,0.760f,-1.790f,-7.216f,0.580f,-1.969f,-7.261f,0.393f,-2.149f,-7.225f,0.200f,3.594f,-6.078f,-3.335f,3.415f,-6.228f,-3.332f,3.236f,-6.334f,-3.323f,3.056f,-6.426f,-3.308f,2.877f,-6.496f,-3.286f,2.697f,-6.556f,-3.259f,2.518f,-6.603f,-3.225f,2.338f,-6.641f,-3.185f,2.159f,-6.670f,-3.139f,1.979f,-6.687f,-3.087f,1.800f,-6.703f,-3.029f,1.620f,-6.707f,-2.965f,1.441f,-6.713f,-2.894f,1.261f,-6.710f,-2.818f,1.082f,-6.704f,-2.735f,0.902f,-6.701f,-2.646f,0.723f,-6.703f,-2.551f,0.543f,-6.716f,-2.450f,0.364f,-6.735f,-2.343f,0.184f,-6.760f,-2.230f,0.005f,-6.789f,-2.111f,-0.175f,-6.821f,-1.985f,-0.354f,-6.856f,-1.853f,-0.534f,-6.892f,-1.716f,-0.713f,-6.928f,-1.572f,-0.893f,-6.970f,-1.422f,-1.072f,-7.014f,-1.266f,-1.251f,-7.055f,-1.103f,-1.431f,-7.112f,-0.935f,-1.610f,-7.178f,-0.760f,-1.790f,-7.216f,-0.580f,-1.969f,-7.261f,-0.393f,-2.149f,-7.225f,-0.200f};
                case "R2T1KatixiyaMd10011":return new float[]{3.743f,-5.291f,4.084f,3.580f,-5.117f,4.080f,3.417f,-5.159f,4.069f,3.255f,-5.202f,4.050f,3.092f,-5.259f,4.024f,2.930f,-5.300f,3.990f,2.767f,-5.343f,3.949f,2.604f,-5.384f,3.900f,2.442f,-5.423f,3.844f,2.279f,-5.467f,3.780f,2.117f,-5.497f,3.709f,1.954f,-5.527f,3.630f,1.791f,-5.566f,3.544f,1.629f,-5.589f,3.450f,1.466f,-5.612f,3.349f,1.303f,-5.619f,3.240f,1.141f,-5.626f,3.124f,0.978f,-5.631f,3.000f,0.816f,-5.628f,2.869f,0.653f,-5.630f,2.731f,0.490f,-5.620f,2.584f,0.328f,-5.609f,2.431f,0.165f,-5.591f,2.269f,0.003f,-5.579f,2.101f,-0.160f,-5.570f,1.925f,-0.323f,-5.551f,1.741f,-0.485f,-5.547f,1.550f,-0.648f,-5.553f,1.351f,-0.810f,-5.562f,1.145f,-0.973f,-5.572f,0.931f,-1.136f,-5.592f,0.710f,-1.298f,-5.623f,0.481f,-1.461f,-5.621f,0.245f,3.743f,-5.291f,-4.084f,3.580f,-5.103f,-4.080f,3.417f,-5.160f,-4.069f,3.255f,-5.202f,-4.050f,3.092f,-5.259f,-4.024f,2.930f,-5.300f,-3.990f,2.767f,-5.343f,-3.949f,2.604f,-5.384f,-3.900f,2.442f,-5.423f,-3.844f,2.279f,-5.467f,-3.780f,2.117f,-5.497f,-3.709f,1.954f,-5.527f,-3.630f,1.791f,-5.566f,-3.544f,1.629f,-5.589f,-3.450f,1.466f,-5.612f,-3.349f,1.303f,-5.619f,-3.240f,1.141f,-5.626f,-3.124f,0.978f,-5.631f,-3.000f,0.816f,-5.628f,-2.869f,0.653f,-5.630f,-2.731f,0.490f,-5.620f,-2.584f,0.328f,-5.609f,-2.431f,0.165f,-5.591f,-2.269f,0.003f,-5.579f,-2.101f,-0.160f,-5.570f,-1.925f,-0.323f,-5.551f,-1.741f,-0.485f,-5.546f,-1.550f,-0.648f,-5.553f,-1.351f,-0.810f,-5.562f,-1.145f,-0.973f,-5.572f,-0.931f,-1.136f,-5.592f,-0.710f,-1.298f,-5.623f,-0.481f,-1.461f,-5.621f,-0.245f};
                case "R2T1FuludelisiMd10011":return new float[]{4.169f,-8.458f,4.831f,3.926f,-8.571f,4.827f,3.683f,-8.655f,4.813f,3.441f,-8.717f,4.791f,3.198f,-8.762f,4.760f,2.956f,-8.800f,4.720f,2.713f,-8.830f,4.672f,2.470f,-8.859f,4.614f,2.228f,-8.881f,4.547f,1.985f,-8.894f,4.472f,1.742f,-8.905f,4.388f,1.500f,-8.900f,4.295f,1.257f,-8.897f,4.193f,1.014f,-8.875f,4.082f,0.772f,-8.856f,3.962f,0.529f,-8.825f,3.833f,0.287f,-8.795f,3.696f,0.044f,-8.746f,3.550f,-0.199f,-8.697f,3.394f,-0.441f,-8.651f,3.230f,-0.684f,-8.608f,3.057f,-0.927f,-8.570f,2.875f,-1.169f,-8.544f,2.685f,-1.412f,-8.528f,2.485f,-1.655f,-8.530f,2.277f,-1.897f,-8.538f,2.059f,-2.140f,-8.570f,1.833f,-2.383f,-8.604f,1.598f,-2.625f,-8.639f,1.354f,-2.868f,-8.686f,1.101f,-3.110f,-8.751f,0.840f,-3.353f,-8.757f,0.569f,-3.596f,-8.702f,0.290f,4.169f,-8.453f,-4.845f,3.926f,-8.565f,-4.841f,3.683f,-8.649f,-4.827f,3.441f,-8.710f,-4.805f,3.198f,-8.755f,-4.774f,2.956f,-8.792f,-4.734f,2.713f,-8.822f,-4.685f,2.470f,-8.850f,-4.627f,2.228f,-8.873f,-4.561f,1.985f,-8.886f,-4.485f,1.742f,-8.897f,-4.400f,1.500f,-8.892f,-4.307f,1.257f,-8.889f,-4.205f,1.014f,-8.868f,-4.094f,0.772f,-8.849f,-3.973f,0.529f,-8.819f,-3.844f,0.287f,-8.789f,-3.707f,0.044f,-8.741f,-3.560f,-0.199f,-8.692f,-3.404f,-0.441f,-8.646f,-3.240f,-0.684f,-8.604f,-3.066f,-0.927f,-8.566f,-2.884f,-1.169f,-8.541f,-2.692f,-1.412f,-8.525f,-2.492f,-1.655f,-8.527f,-2.283f,-1.897f,-8.535f,-2.065f,-2.140f,-8.568f,-1.839f,-2.383f,-8.602f,-1.603f,-2.625f,-8.638f,-1.358f,-2.868f,-8.685f,-1.105f,-3.110f,-8.750f,-0.842f,-3.353f,-8.756f,-0.571f,-3.596f,-8.702f,-0.291f};
                case "R2T1YounuoMd10011":return new float[]{2.676f,-6.865f,4.229f,2.498f,-6.987f,4.225f,2.320f,-7.079f,4.213f,2.142f,-7.152f,4.194f,1.964f,-7.205f,4.167f,1.786f,-7.243f,4.132f,1.608f,-7.288f,4.089f,1.430f,-7.322f,4.039f,1.252f,-7.355f,3.980f,1.075f,-7.385f,3.914f,0.897f,-7.417f,3.841f,0.719f,-7.443f,3.759f,0.541f,-7.463f,3.670f,0.363f,-7.474f,3.573f,0.185f,-7.485f,3.468f,0.007f,-7.490f,3.355f,-0.171f,-7.498f,3.235f,-0.349f,-7.499f,3.107f,-0.527f,-7.506f,2.971f,-0.705f,-7.511f,2.827f,-0.883f,-7.512f,2.676f,-1.061f,-7.523f,2.517f,-1.239f,-7.534f,2.350f,-1.417f,-7.547f,2.175f,-1.595f,-7.567f,1.993f,-1.773f,-7.600f,1.803f,-1.951f,-7.643f,1.605f,-2.128f,-7.682f,1.399f,-2.306f,-7.728f,1.185f,-2.484f,-7.779f,0.964f,-2.662f,-7.825f,0.735f,-2.840f,-7.874f,0.498f,-3.018f,-7.890f,0.254f,2.676f,-6.865f,-4.229f,2.498f,-6.987f,-4.225f,2.320f,-7.079f,-4.213f,2.142f,-7.152f,-4.194f,1.964f,-7.205f,-4.167f,1.786f,-7.244f,-4.132f,1.608f,-7.288f,-4.089f,1.430f,-7.322f,-4.038f,1.252f,-7.355f,-3.980f,1.075f,-7.385f,-3.914f,0.897f,-7.417f,-3.840f,0.719f,-7.443f,-3.759f,0.541f,-7.463f,-3.670f,0.363f,-7.474f,-3.573f,0.185f,-7.485f,-3.468f,0.007f,-7.490f,-3.355f,-0.171f,-7.498f,-3.235f,-0.349f,-7.499f,-3.107f,-0.527f,-7.506f,-2.971f,-0.705f,-7.511f,-2.827f,-0.883f,-7.512f,-2.676f,-1.061f,-7.523f,-2.517f,-1.239f,-7.534f,-2.350f,-1.417f,-7.547f,-2.175f,-1.595f,-7.567f,-1.993f,-1.773f,-7.600f,-1.803f,-1.951f,-7.643f,-1.605f,-2.128f,-7.682f,-1.399f,-2.306f,-7.728f,-1.185f,-2.484f,-7.779f,-0.964f,-2.662f,-7.825f,-0.735f,-2.840f,-7.874f,-0.498f,-3.018f,-7.890f,-0.254f};
                case "R2T1QiuyuanMd10011":return new float[]{3.070f,-6.673f,3.831f,2.842f,-6.682f,3.828f,2.614f,-6.700f,3.817f,2.386f,-6.744f,3.800f,2.158f,-6.776f,3.775f,1.931f,-6.795f,3.744f,1.703f,-6.805f,3.705f,1.475f,-6.788f,3.659f,1.247f,-6.774f,3.606f,1.019f,-6.743f,3.547f,0.791f,-6.715f,3.480f,0.563f,-6.692f,3.406f,0.335f,-6.666f,3.325f,0.107f,-6.644f,3.237f,-0.121f,-6.623f,3.142f,-0.349f,-6.594f,3.040f,-0.577f,-6.574f,2.931f,-0.805f,-6.544f,2.815f,-1.033f,-6.514f,2.692f,-1.261f,-6.495f,2.562f,-1.489f,-6.477f,2.425f,-1.717f,-6.470f,2.280f,-1.945f,-6.457f,2.129f,-2.172f,-6.472f,1.971f,-2.400f,-6.490f,1.806f,-2.628f,-6.535f,1.633f,-2.856f,-6.588f,1.454f,-3.084f,-6.648f,1.267f,-3.312f,-6.722f,1.074f,-3.540f,-6.832f,0.874f,-3.768f,-6.918f,0.666f,-3.996f,-6.880f,0.451f,-4.224f,-6.653f,0.230f,3.070f,-6.673f,-3.831f,2.842f,-6.682f,-3.828f,2.614f,-6.700f,-3.817f,2.386f,-6.744f,-3.800f,2.158f,-6.776f,-3.775f,1.930f,-6.795f,-3.743f,1.703f,-6.805f,-3.705f,1.475f,-6.788f,-3.659f,1.247f,-6.774f,-3.606f,1.019f,-6.743f,-3.547f,0.791f,-6.715f,-3.480f,0.563f,-6.692f,-3.406f,0.335f,-6.666f,-3.325f,0.107f,-6.644f,-3.237f,-0.121f,-6.623f,-3.142f,-0.349f,-6.594f,-3.040f,-0.577f,-6.574f,-2.931f,-0.805f,-6.544f,-2.815f,-1.033f,-6.514f,-2.692f,-1.261f,-6.495f,-2.562f,-1.489f,-6.477f,-2.425f,-1.717f,-6.470f,-2.280f,-1.945f,-6.466f,-2.129f,-2.172f,-6.474f,-1.971f,-2.400f,-6.498f,-1.806f,-2.628f,-6.535f,-1.633f,-2.856f,-6.588f,-1.454f,-3.084f,-6.648f,-1.267f,-3.312f,-6.735f,-1.074f,-3.540f,-6.832f,-0.874f,-3.768f,-6.918f,-0.666f,-3.996f,-6.880f,-0.451f,-4.224f,-6.653f,-0.230f};
                case "R2T1XigelikaMd10011":return new float[]{3.360f,-5.806f,3.416f,3.191f,-5.872f,3.413f,3.022f,-5.940f,3.404f,2.853f,-5.991f,3.388f,2.684f,-6.035f,3.366f,2.515f,-6.074f,3.338f,2.346f,-6.107f,3.303f,2.177f,-6.134f,3.263f,2.008f,-6.160f,3.215f,1.839f,-6.169f,3.162f,1.670f,-6.169f,3.103f,1.501f,-6.169f,3.037f,1.332f,-6.166f,2.965f,1.163f,-6.163f,2.886f,0.994f,-6.147f,2.802f,0.825f,-6.131f,2.711f,0.656f,-6.105f,2.613f,0.487f,-6.088f,2.510f,0.318f,-6.070f,2.400f,0.149f,-6.051f,2.284f,-0.020f,-6.024f,2.162f,-0.189f,-6.000f,2.033f,-0.358f,-5.976f,1.898f,-0.527f,-5.953f,1.757f,-0.696f,-5.934f,1.610f,-0.865f,-5.924f,1.456f,-1.034f,-5.931f,1.296f,-1.203f,-5.933f,1.130f,-1.372f,-5.954f,0.958f,-1.541f,-5.990f,0.779f,-1.710f,-6.010f,0.594f,-1.879f,-6.033f,0.403f,-2.048f,-5.973f,0.205f,3.360f,-5.806f,-3.416f,3.191f,-5.872f,-3.413f,3.022f,-5.940f,-3.404f,2.853f,-5.991f,-3.388f,2.684f,-6.035f,-3.366f,2.515f,-6.074f,-3.338f,2.346f,-6.107f,-3.303f,2.177f,-6.134f,-3.262f,2.008f,-6.160f,-3.215f,1.839f,-6.169f,-3.162f,1.670f,-6.169f,-3.103f,1.501f,-6.169f,-3.037f,1.332f,-6.166f,-2.965f,1.163f,-6.163f,-2.886f,0.994f,-6.147f,-2.802f,0.825f,-6.131f,-2.711f,0.656f,-6.105f,-2.613f,0.487f,-6.088f,-2.510f,0.318f,-6.070f,-2.400f,0.149f,-6.051f,-2.284f,-0.020f,-6.024f,-2.162f,-0.189f,-6.000f,-2.033f,-0.358f,-5.976f,-1.898f,-0.527f,-5.953f,-1.757f,-0.696f,-5.934f,-1.610f,-0.865f,-5.924f,-1.456f,-1.034f,-5.931f,-1.296f,-1.203f,-5.933f,-1.130f,-1.372f,-5.954f,-0.958f,-1.541f,-5.990f,-0.779f,-1.710f,-6.010f,-0.594f,-1.879f,-6.033f,-0.403f,-2.048f,-5.973f,-0.205f};
                case "R2T1QingxiaoMd10011":return new float[]{2.238f,-5.565f,3.686f,2.048f,-5.633f,3.682f,1.858f,-5.691f,3.672f,1.668f,-5.735f,3.655f,1.479f,-5.757f,3.631f,1.289f,-5.767f,3.601f,1.099f,-5.773f,3.564f,0.909f,-5.766f,3.520f,0.719f,-5.761f,3.469f,0.529f,-5.755f,3.412f,0.339f,-5.751f,3.347f,0.149f,-5.746f,3.276f,-0.041f,-5.741f,3.198f,-0.230f,-5.727f,3.114f,-0.420f,-5.713f,3.022f,-0.610f,-5.699f,2.924f,-0.800f,-5.679f,2.819f,-0.990f,-5.646f,2.708f,-1.180f,-5.619f,2.589f,-1.370f,-5.594f,2.464f,-1.560f,-5.572f,2.332f,-1.750f,-5.554f,2.194f,-1.939f,-5.534f,2.048f,-2.129f,-5.520f,1.896f,-2.319f,-5.510f,1.737f,-2.509f,-5.514f,1.571f,-2.699f,-5.519f,1.399f,-2.889f,-5.529f,1.219f,-3.079f,-5.549f,1.033f,-3.269f,-5.588f,0.840f,-3.459f,-5.616f,0.641f,-3.648f,-5.626f,0.434f,-3.838f,-5.526f,0.221f,2.239f,-5.565f,-3.685f,2.049f,-5.633f,-3.682f,1.859f,-5.690f,-3.672f,1.669f,-5.735f,-3.655f,1.479f,-5.757f,-3.631f,1.290f,-5.767f,-3.601f,1.100f,-5.773f,-3.564f,0.910f,-5.766f,-3.520f,0.720f,-5.761f,-3.469f,0.530f,-5.755f,-3.411f,0.340f,-5.752f,-3.347f,0.150f,-5.746f,-3.276f,-0.040f,-5.741f,-3.198f,-0.230f,-5.728f,-3.114f,-0.420f,-5.713f,-3.022f,-0.610f,-5.699f,-2.924f,-0.800f,-5.679f,-2.819f,-0.990f,-5.646f,-2.708f,-1.179f,-5.620f,-2.589f,-1.369f,-5.594f,-2.464f,-1.559f,-5.572f,-2.332f,-1.749f,-5.554f,-2.193f,-1.939f,-5.535f,-2.048f,-2.129f,-5.522f,-1.896f,-2.319f,-5.513f,-1.737f,-2.509f,-5.514f,-1.571f,-2.699f,-5.519f,-1.398f,-2.889f,-5.531f,-1.219f,-3.079f,-5.549f,-1.033f,-3.269f,-5.588f,-0.840f,-3.458f,-5.616f,-0.641f,-3.648f,-5.626f,-0.434f,-3.838f,-5.532f,-0.221f};
                case "R2T1JueyuanMd10011":return new float[]{2.782f,-6.159f,3.266f,2.637f,-6.283f,3.263f,2.491f,-6.368f,3.254f,2.345f,-6.418f,3.239f,2.200f,-6.465f,3.218f,2.054f,-6.491f,3.191f,1.908f,-6.519f,3.158f,1.763f,-6.538f,3.119f,1.617f,-6.547f,3.074f,1.471f,-6.558f,3.023f,1.326f,-6.561f,2.966f,1.180f,-6.556f,2.903f,1.034f,-6.552f,2.834f,0.889f,-6.528f,2.759f,0.743f,-6.505f,2.678f,0.597f,-6.480f,2.591f,0.452f,-6.439f,2.498f,0.306f,-6.400f,2.400f,0.161f,-6.366f,2.295f,0.015f,-6.351f,2.184f,-0.131f,-6.362f,2.067f,-0.276f,-6.350f,1.944f,-0.422f,-6.324f,1.815f,-0.568f,-6.296f,1.680f,-0.713f,-6.278f,1.539f,-0.859f,-6.263f,1.392f,-1.005f,-6.250f,1.239f,-1.150f,-6.261f,1.080f,-1.296f,-6.273f,0.915f,-1.442f,-6.283f,0.745f,-1.587f,-6.323f,0.568f,-1.733f,-6.334f,0.385f,-1.879f,-6.311f,0.196f,2.782f,-6.159f,-3.266f,2.637f,-6.283f,-3.263f,2.491f,-6.368f,-3.254f,2.345f,-6.418f,-3.239f,2.200f,-6.465f,-3.218f,2.054f,-6.491f,-3.191f,1.908f,-6.519f,-3.158f,1.763f,-6.538f,-3.119f,1.617f,-6.547f,-3.074f,1.471f,-6.558f,-3.023f,1.326f,-6.561f,-2.966f,1.180f,-6.556f,-2.903f,1.034f,-6.552f,-2.834f,0.889f,-6.528f,-2.759f,0.743f,-6.506f,-2.678f,0.597f,-6.480f,-2.591f,0.452f,-6.440f,-2.498f,0.306f,-6.400f,-2.400f,0.161f,-6.366f,-2.295f,0.015f,-6.351f,-2.184f,-0.131f,-6.363f,-2.067f,-0.276f,-6.350f,-1.944f,-0.422f,-6.324f,-1.815f,-0.568f,-6.296f,-1.680f,-0.713f,-6.278f,-1.539f,-0.859f,-6.263f,-1.392f,-1.005f,-6.250f,-1.239f,-1.150f,-6.261f,-1.080f,-1.296f,-6.273f,-0.915f,-1.442f,-6.283f,-0.745f,-1.587f,-6.323f,-0.568f,-1.733f,-6.334f,-0.385f,-1.879f,-6.311f,-0.196f};
                case "R2T1DengDengMd10011":return new float[]{3.313f,-5.667f,3.093f,3.155f,-5.777f,3.090f,2.998f,-5.855f,3.081f,2.840f,-5.918f,3.067f,2.683f,-5.968f,3.047f,2.525f,-6.008f,3.022f,2.368f,-6.038f,2.990f,2.210f,-6.067f,2.954f,2.053f,-6.080f,2.911f,1.895f,-6.096f,2.863f,1.738f,-6.102f,2.809f,1.580f,-6.103f,2.749f,1.423f,-6.091f,2.684f,1.265f,-6.073f,2.613f,1.108f,-6.043f,2.536f,0.950f,-6.007f,2.454f,0.793f,-5.979f,2.366f,0.635f,-5.945f,2.272f,0.478f,-5.918f,2.173f,0.320f,-5.890f,2.068f,0.163f,-5.859f,1.957f,0.005f,-5.830f,1.841f,-0.152f,-5.800f,1.719f,-0.310f,-5.771f,1.591f,-0.467f,-5.743f,1.457f,-0.625f,-5.726f,1.318f,-0.782f,-5.715f,1.174f,-0.940f,-5.701f,1.023f,-1.097f,-5.715f,0.867f,-1.255f,-5.741f,0.705f,-1.412f,-5.773f,0.538f,-1.569f,-5.755f,0.364f,-1.727f,-5.712f,0.186f,3.313f,-5.667f,-3.092f,3.155f,-5.777f,-3.089f,2.998f,-5.855f,-3.081f,2.840f,-5.918f,-3.067f,2.683f,-5.968f,-3.047f,2.525f,-6.008f,-3.021f,2.368f,-6.038f,-2.990f,2.210f,-6.067f,-2.953f,2.053f,-6.080f,-2.911f,1.895f,-6.096f,-2.862f,1.738f,-6.102f,-2.808f,1.580f,-6.103f,-2.749f,1.423f,-6.091f,-2.684f,1.265f,-6.073f,-2.613f,1.108f,-6.043f,-2.536f,0.950f,-6.007f,-2.454f,0.793f,-5.979f,-2.366f,0.635f,-5.945f,-2.272f,0.478f,-5.918f,-2.173f,0.320f,-5.890f,-2.068f,0.163f,-5.859f,-1.957f,0.005f,-5.830f,-1.840f,-0.152f,-5.800f,-1.718f,-0.310f,-5.771f,-1.591f,-0.467f,-5.743f,-1.457f,-0.625f,-5.726f,-1.318f,-0.782f,-5.715f,-1.173f,-0.940f,-5.701f,-1.023f,-1.097f,-5.715f,-0.867f,-1.255f,-5.740f,-0.705f,-1.412f,-5.773f,-0.538f,-1.569f,-5.755f,-0.364f,-1.727f,-5.712f,-0.186f};
                case "R2T1ShouanrenMd10011":return new float[]{2.798f,-6.224f,3.797f,2.619f,-6.313f,3.793f,2.440f,-6.396f,3.783f,2.262f,-6.473f,3.765f,2.083f,-6.539f,3.741f,1.905f,-6.592f,3.710f,1.726f,-6.651f,3.671f,1.547f,-6.696f,3.626f,1.369f,-6.745f,3.574f,1.190f,-6.781f,3.514f,1.012f,-6.822f,3.448f,0.833f,-6.854f,3.375f,0.654f,-6.878f,3.295f,0.476f,-6.905f,3.208f,0.297f,-6.920f,3.114f,0.119f,-6.938f,3.013f,-0.060f,-6.950f,2.905f,-0.239f,-6.956f,2.790f,-0.417f,-6.954f,2.668f,-0.596f,-6.949f,2.539f,-0.774f,-6.945f,2.403f,-0.953f,-6.944f,2.260f,-1.132f,-6.944f,2.110f,-1.310f,-6.957f,1.953f,-1.489f,-6.974f,1.789f,-1.667f,-6.994f,1.618f,-1.846f,-7.000f,1.441f,-2.025f,-7.016f,1.256f,-2.203f,-7.057f,1.064f,-2.382f,-7.126f,0.866f,-2.560f,-7.182f,0.660f,-2.739f,-7.230f,0.447f,-2.918f,-7.199f,0.228f,2.798f,-6.224f,-3.797f,2.619f,-6.313f,-3.793f,2.440f,-6.396f,-3.783f,2.262f,-6.473f,-3.765f,2.083f,-6.539f,-3.741f,1.905f,-6.592f,-3.709f,1.726f,-6.651f,-3.671f,1.547f,-6.696f,-3.626f,1.369f,-6.745f,-3.574f,1.190f,-6.781f,-3.514f,1.012f,-6.822f,-3.448f,0.833f,-6.854f,-3.375f,0.654f,-6.878f,-3.295f,0.476f,-6.905f,-3.208f,0.297f,-6.920f,-3.113f,0.119f,-6.938f,-3.012f,-0.060f,-6.950f,-2.904f,-0.239f,-6.956f,-2.789f,-0.417f,-6.954f,-2.667f,-0.596f,-6.949f,-2.538f,-0.774f,-6.945f,-2.403f,-0.953f,-6.943f,-2.260f,-1.132f,-6.944f,-2.110f,-1.310f,-6.956f,-1.953f,-1.489f,-6.974f,-1.789f,-1.667f,-6.994f,-1.618f,-1.846f,-7.000f,-1.441f,-2.025f,-7.016f,-1.256f,-2.203f,-7.057f,-1.064f,-2.382f,-7.126f,-0.866f,-2.560f,-7.182f,-0.660f,-2.739f,-7.229f,-0.447f,-2.918f,-7.199f,-0.228f};
                case "R2T1FeiBiMd10011":return new float[]{4.531f,-5.512f,3.826f,4.355f,-5.593f,3.822f,4.179f,-5.665f,3.812f,4.003f,-5.722f,3.794f,3.827f,-5.775f,3.770f,3.651f,-5.804f,3.738f,3.475f,-5.831f,3.700f,3.299f,-5.851f,3.654f,3.123f,-5.867f,3.601f,2.947f,-5.869f,3.542f,2.771f,-5.871f,3.475f,2.596f,-5.861f,3.401f,2.420f,-5.849f,3.320f,2.244f,-5.822f,3.232f,2.068f,-5.801f,3.138f,1.892f,-5.779f,3.036f,1.716f,-5.760f,2.927f,1.540f,-5.738f,2.811f,1.364f,-5.718f,2.688f,1.188f,-5.704f,2.558f,1.012f,-5.686f,2.421f,0.836f,-5.668f,2.277f,0.660f,-5.651f,2.126f,0.485f,-5.628f,1.968f,0.309f,-5.597f,1.803f,0.133f,-5.582f,1.631f,-0.043f,-5.583f,1.452f,-0.219f,-5.593f,1.266f,-0.395f,-5.606f,1.072f,-0.571f,-5.613f,0.872f,-0.747f,-5.628f,0.665f,-0.923f,-5.637f,0.451f,-1.099f,-5.627f,0.230f,4.531f,-5.512f,-3.826f,4.355f,-5.593f,-3.822f,4.179f,-5.665f,-3.812f,4.003f,-5.722f,-3.794f,3.827f,-5.775f,-3.770f,3.651f,-5.804f,-3.738f,3.475f,-5.831f,-3.699f,3.299f,-5.851f,-3.654f,3.123f,-5.867f,-3.601f,2.947f,-5.869f,-3.541f,2.771f,-5.871f,-3.475f,2.596f,-5.861f,-3.401f,2.420f,-5.849f,-3.320f,2.244f,-5.822f,-3.232f,2.068f,-5.801f,-3.137f,1.892f,-5.779f,-3.036f,1.716f,-5.760f,-2.927f,1.540f,-5.738f,-2.811f,1.364f,-5.718f,-2.688f,1.188f,-5.704f,-2.558f,1.012f,-5.686f,-2.421f,0.836f,-5.668f,-2.277f,0.660f,-5.651f,-2.126f,0.485f,-5.628f,-1.968f,0.309f,-5.597f,-1.803f,0.133f,-5.582f,-1.631f,-0.043f,-5.583f,-1.452f,-0.219f,-5.593f,-1.266f,-0.395f,-5.606f,-1.072f,-0.571f,-5.613f,-0.872f,-0.747f,-5.628f,-0.665f,-0.923f,-5.636f,-0.451f,-1.099f,-5.627f,-0.230f};
                case "R2T1ZanniMd10011":return new float[]{2.123f,-5.632f,3.191f,1.943f,-5.714f,3.188f,1.763f,-5.788f,3.179f,1.583f,-5.847f,3.164f,1.402f,-5.887f,3.144f,1.222f,-5.921f,3.117f,1.042f,-5.947f,3.085f,0.862f,-5.965f,3.047f,0.682f,-5.972f,3.003f,0.502f,-5.977f,2.953f,0.321f,-5.964f,2.898f,0.141f,-5.952f,2.836f,-0.039f,-5.931f,2.769f,-0.219f,-5.910f,2.696f,-0.399f,-5.882f,2.617f,-0.579f,-5.856f,2.532f,-0.759f,-5.838f,2.441f,-0.940f,-5.823f,2.344f,-1.120f,-5.808f,2.242f,-1.300f,-5.798f,2.133f,-1.480f,-5.783f,2.019f,-1.660f,-5.777f,1.899f,-1.840f,-5.774f,1.773f,-2.021f,-5.772f,1.641f,-2.201f,-5.772f,1.504f,-2.381f,-5.779f,1.360f,-2.561f,-5.795f,1.211f,-2.741f,-5.811f,1.055f,-2.921f,-5.826f,0.894f,-3.102f,-5.865f,0.727f,-3.282f,-5.892f,0.555f,-3.462f,-5.886f,0.376f,-3.642f,-5.825f,0.191f,2.114f,-5.635f,-3.196f,1.934f,-5.718f,-3.193f,1.754f,-5.790f,-3.184f,1.574f,-5.848f,-3.169f,1.394f,-5.889f,-3.149f,1.214f,-5.922f,-3.122f,1.034f,-5.947f,-3.090f,0.855f,-5.963f,-3.052f,0.675f,-5.971f,-3.008f,0.495f,-5.974f,-2.958f,0.315f,-5.962f,-2.902f,0.135f,-5.950f,-2.841f,-0.045f,-5.929f,-2.773f,-0.225f,-5.908f,-2.700f,-0.404f,-5.881f,-2.621f,-0.584f,-5.855f,-2.536f,-0.764f,-5.836f,-2.445f,-0.944f,-5.821f,-2.348f,-1.124f,-5.806f,-2.245f,-1.304f,-5.796f,-2.137f,-1.484f,-5.780f,-2.022f,-1.664f,-5.775f,-1.902f,-1.843f,-5.772f,-1.776f,-2.023f,-5.769f,-1.644f,-2.203f,-5.770f,-1.506f,-2.383f,-5.778f,-1.362f,-2.563f,-5.793f,-1.213f,-2.743f,-5.810f,-1.057f,-2.923f,-5.825f,-0.896f,-3.102f,-5.864f,-0.729f,-3.282f,-5.892f,-0.555f,-3.462f,-5.886f,-0.377f,-3.642f,-5.825f,-0.192f};
                case "R2T1ZanniMd20011":return new float[]{2.123f,-5.632f,3.191f,1.943f,-5.714f,3.188f,1.763f,-5.788f,3.179f,1.583f,-5.847f,3.164f,1.402f,-5.887f,3.144f,1.222f,-5.921f,3.117f,1.042f,-5.947f,3.085f,0.862f,-5.965f,3.047f,0.682f,-5.972f,3.003f,0.502f,-5.977f,2.953f,0.321f,-5.964f,2.898f,0.141f,-5.952f,2.836f,-0.039f,-5.931f,2.769f,-0.219f,-5.910f,2.696f,-0.399f,-5.882f,2.617f,-0.579f,-5.856f,2.532f,-0.759f,-5.838f,2.441f,-0.940f,-5.823f,2.344f,-1.120f,-5.808f,2.242f,-1.300f,-5.798f,2.133f,-1.480f,-5.783f,2.019f,-1.660f,-5.777f,1.899f,-1.840f,-5.774f,1.773f,-2.021f,-5.772f,1.641f,-2.201f,-5.772f,1.504f,-2.381f,-5.779f,1.360f,-2.561f,-5.795f,1.211f,-2.741f,-5.811f,1.055f,-2.921f,-5.826f,0.894f,-3.102f,-5.865f,0.727f,-3.282f,-5.892f,0.555f,-3.462f,-5.886f,0.376f,-3.642f,-5.825f,0.191f,2.114f,-5.635f,-3.196f,1.934f,-5.718f,-3.193f,1.754f,-5.790f,-3.184f,1.574f,-5.848f,-3.169f,1.394f,-5.889f,-3.149f,1.214f,-5.922f,-3.122f,1.034f,-5.947f,-3.090f,0.855f,-5.963f,-3.052f,0.675f,-5.971f,-3.008f,0.495f,-5.974f,-2.958f,0.315f,-5.962f,-2.902f,0.135f,-5.950f,-2.841f,-0.045f,-5.929f,-2.773f,-0.225f,-5.908f,-2.700f,-0.404f,-5.881f,-2.621f,-0.584f,-5.855f,-2.536f,-0.764f,-5.836f,-2.445f,-0.944f,-5.821f,-2.348f,-1.124f,-5.806f,-2.245f,-1.304f,-5.796f,-2.137f,-1.484f,-5.780f,-2.022f,-1.664f,-5.775f,-1.902f,-1.843f,-5.772f,-1.776f,-2.023f,-5.769f,-1.644f,-2.203f,-5.770f,-1.506f,-2.383f,-5.778f,-1.362f,-2.563f,-5.793f,-1.213f,-2.743f,-5.810f,-1.057f,-2.923f,-5.825f,-0.896f,-3.102f,-5.864f,-0.729f,-3.282f,-5.892f,-0.555f,-3.462f,-5.886f,-0.377f,-3.642f,-5.825f,-0.192f};
                case "R2T1QianXiaMd10011":return new float[]{3.781f,-5.889f,4.011f,3.598f,-5.954f,4.007f,3.416f,-6.023f,3.996f,3.233f,-6.091f,3.978f,3.051f,-6.161f,3.952f,2.868f,-6.231f,3.919f,2.685f,-6.295f,3.878f,2.503f,-6.355f,3.830f,2.320f,-6.412f,3.775f,2.138f,-6.464f,3.713f,1.955f,-6.518f,3.643f,1.773f,-6.567f,3.565f,1.590f,-6.612f,3.481f,1.408f,-6.642f,3.389f,1.225f,-6.669f,3.289f,1.042f,-6.691f,3.182f,0.860f,-6.712f,3.068f,0.677f,-6.727f,2.947f,0.495f,-6.736f,2.818f,0.312f,-6.734f,2.682f,0.130f,-6.734f,2.538f,-0.053f,-6.738f,2.387f,-0.235f,-6.745f,2.229f,-0.418f,-6.755f,2.063f,-0.600f,-6.779f,1.890f,-0.783f,-6.800f,1.710f,-0.966f,-6.834f,1.522f,-1.148f,-6.876f,1.327f,-1.331f,-6.923f,1.124f,-1.513f,-6.977f,0.914f,-1.696f,-7.033f,0.697f,-1.878f,-7.069f,0.473f,-2.061f,-7.015f,0.241f,3.774f,-5.892f,-4.011f,3.592f,-5.956f,-4.007f,3.410f,-6.026f,-3.996f,3.227f,-6.093f,-3.978f,3.045f,-6.163f,-3.952f,2.863f,-6.232f,-3.919f,2.680f,-6.296f,-3.878f,2.498f,-6.356f,-3.830f,2.315f,-6.412f,-3.775f,2.133f,-6.465f,-3.713f,1.951f,-6.518f,-3.643f,1.768f,-6.567f,-3.565f,1.586f,-6.611f,-3.481f,1.404f,-6.641f,-3.389f,1.221f,-6.669f,-3.289f,1.039f,-6.690f,-3.182f,0.857f,-6.711f,-3.068f,0.674f,-6.726f,-2.947f,0.492f,-6.735f,-2.818f,0.310f,-6.733f,-2.682f,0.127f,-6.733f,-2.538f,-0.055f,-6.737f,-2.387f,-0.237f,-6.744f,-2.229f,-0.420f,-6.755f,-2.063f,-0.602f,-6.778f,-1.890f,-0.784f,-6.799f,-1.710f,-0.967f,-6.833f,-1.522f,-1.149f,-6.876f,-1.327f,-1.331f,-6.923f,-1.124f,-1.514f,-6.977f,-0.914f,-1.696f,-7.032f,-0.697f,-1.878f,-7.069f,-0.473f,-2.061f,-7.015f,-0.241f};
                case "R2T1QianXiaMd20011":return new float[]{3.781f,-5.889f,4.011f,3.598f,-5.954f,4.007f,3.416f,-6.023f,3.996f,3.233f,-6.091f,3.978f,3.051f,-6.161f,3.952f,2.868f,-6.231f,3.919f,2.685f,-6.295f,3.878f,2.503f,-6.355f,3.830f,2.320f,-6.412f,3.775f,2.138f,-6.464f,3.713f,1.955f,-6.518f,3.643f,1.773f,-6.567f,3.565f,1.590f,-6.612f,3.481f,1.408f,-6.642f,3.389f,1.225f,-6.669f,3.289f,1.042f,-6.691f,3.182f,0.860f,-6.712f,3.068f,0.677f,-6.727f,2.947f,0.495f,-6.736f,2.818f,0.312f,-6.734f,2.682f,0.130f,-6.734f,2.538f,-0.053f,-6.738f,2.387f,-0.235f,-6.745f,2.229f,-0.418f,-6.755f,2.063f,-0.600f,-6.779f,1.890f,-0.783f,-6.800f,1.710f,-0.966f,-6.834f,1.522f,-1.148f,-6.876f,1.327f,-1.331f,-6.923f,1.124f,-1.513f,-6.977f,0.914f,-1.696f,-7.033f,0.697f,-1.878f,-7.069f,0.473f,-2.061f,-7.015f,0.241f,3.774f,-5.892f,-4.011f,3.592f,-5.956f,-4.007f,3.410f,-6.026f,-3.996f,3.227f,-6.093f,-3.978f,3.045f,-6.163f,-3.952f,2.863f,-6.232f,-3.919f,2.680f,-6.296f,-3.878f,2.498f,-6.356f,-3.830f,2.315f,-6.412f,-3.775f,2.133f,-6.465f,-3.713f,1.951f,-6.518f,-3.643f,1.768f,-6.567f,-3.565f,1.586f,-6.611f,-3.481f,1.404f,-6.641f,-3.389f,1.221f,-6.669f,-3.289f,1.039f,-6.690f,-3.182f,0.857f,-6.711f,-3.068f,0.674f,-6.726f,-2.947f,0.492f,-6.735f,-2.818f,0.310f,-6.733f,-2.682f,0.127f,-6.733f,-2.538f,-0.055f,-6.737f,-2.387f,-0.237f,-6.744f,-2.229f,-0.420f,-6.755f,-2.063f,-0.602f,-6.778f,-1.890f,-0.784f,-6.799f,-1.710f,-0.967f,-6.833f,-1.522f,-1.149f,-6.876f,-1.327f,-1.331f,-6.923f,-1.124f,-1.514f,-6.977f,-0.914f,-1.696f,-7.032f,-0.697f,-1.878f,-7.069f,-0.473f,-2.061f,-7.015f,-0.241f};
                case "R2T1LinnaeaMd10011":return new float[]{4.529f,-6.021f,3.841f,4.342f,-6.109f,3.837f,4.154f,-6.181f,3.827f,3.966f,-6.243f,3.809f,3.778f,-6.303f,3.784f,3.590f,-6.357f,3.753f,3.402f,-6.405f,3.714f,3.214f,-6.452f,3.668f,3.026f,-6.495f,3.615f,2.838f,-6.531f,3.555f,2.650f,-6.561f,3.488f,2.462f,-6.595f,3.414f,2.274f,-6.606f,3.333f,2.086f,-6.624f,3.245f,1.898f,-6.634f,3.150f,1.711f,-6.640f,3.047f,1.523f,-6.653f,2.938f,1.335f,-6.658f,2.822f,1.147f,-6.660f,2.698f,0.959f,-6.673f,2.568f,0.771f,-6.688f,2.430f,0.583f,-6.713f,2.286f,0.395f,-6.739f,2.134f,0.207f,-6.773f,1.976f,0.019f,-6.809f,1.810f,-0.169f,-6.854f,1.637f,-0.357f,-6.900f,1.457f,-0.545f,-6.961f,1.271f,-0.732f,-7.029f,1.077f,-0.920f,-7.103f,0.876f,-1.108f,-7.192f,0.668f,-1.296f,-7.276f,0.453f,-1.484f,-7.260f,0.230f,4.529f,-6.021f,-3.841f,4.342f,-6.109f,-3.837f,4.154f,-6.181f,-3.827f,3.966f,-6.243f,-3.809f,3.778f,-6.303f,-3.784f,3.590f,-6.357f,-3.753f,3.402f,-6.405f,-3.714f,3.214f,-6.452f,-3.668f,3.026f,-6.495f,-3.615f,2.838f,-6.531f,-3.555f,2.650f,-6.561f,-3.488f,2.462f,-6.595f,-3.414f,2.274f,-6.606f,-3.333f,2.086f,-6.624f,-3.245f,1.898f,-6.634f,-3.150f,1.711f,-6.640f,-3.047f,1.523f,-6.653f,-2.938f,1.335f,-6.658f,-2.822f,1.147f,-6.660f,-2.698f,0.959f,-6.673f,-2.568f,0.771f,-6.688f,-2.430f,0.583f,-6.713f,-2.286f,0.395f,-6.739f,-2.134f,0.207f,-6.773f,-1.976f,0.019f,-6.809f,-1.810f,-0.169f,-6.853f,-1.637f,-0.357f,-6.900f,-1.457f,-0.545f,-6.961f,-1.270f,-0.732f,-7.029f,-1.077f,-0.920f,-7.103f,-0.876f,-1.108f,-7.192f,-0.668f,-1.296f,-7.276f,-0.453f,-1.484f,-7.260f,-0.230f};
                case "R2T1LinnaeaMd20011":return new float[]{4.529f,-6.021f,3.841f,4.342f,-6.109f,3.837f,4.154f,-6.181f,3.827f,3.966f,-6.243f,3.809f,3.778f,-6.303f,3.784f,3.590f,-6.357f,3.753f,3.402f,-6.405f,3.714f,3.214f,-6.452f,3.668f,3.026f,-6.495f,3.615f,2.838f,-6.531f,3.555f,2.650f,-6.561f,3.488f,2.462f,-6.595f,3.414f,2.274f,-6.606f,3.333f,2.086f,-6.624f,3.245f,1.898f,-6.634f,3.150f,1.711f,-6.640f,3.047f,1.523f,-6.653f,2.938f,1.335f,-6.658f,2.822f,1.147f,-6.660f,2.698f,0.959f,-6.673f,2.568f,0.771f,-6.688f,2.430f,0.583f,-6.713f,2.286f,0.395f,-6.739f,2.134f,0.207f,-6.773f,1.976f,0.019f,-6.809f,1.810f,-0.169f,-6.854f,1.637f,-0.357f,-6.900f,1.457f,-0.545f,-6.961f,1.271f,-0.732f,-7.029f,1.077f,-0.920f,-7.103f,0.876f,-1.108f,-7.192f,0.668f,-1.296f,-7.276f,0.453f,-1.484f,-7.260f,0.230f,4.529f,-6.021f,-3.841f,4.342f,-6.109f,-3.837f,4.154f,-6.181f,-3.827f,3.966f,-6.243f,-3.809f,3.778f,-6.303f,-3.784f,3.590f,-6.357f,-3.753f,3.402f,-6.405f,-3.714f,3.214f,-6.452f,-3.668f,3.026f,-6.495f,-3.615f,2.838f,-6.531f,-3.555f,2.650f,-6.561f,-3.488f,2.462f,-6.595f,-3.414f,2.274f,-6.606f,-3.333f,2.086f,-6.624f,-3.245f,1.898f,-6.634f,-3.150f,1.711f,-6.640f,-3.047f,1.523f,-6.653f,-2.938f,1.335f,-6.658f,-2.822f,1.147f,-6.660f,-2.698f,0.959f,-6.673f,-2.568f,0.771f,-6.688f,-2.430f,0.583f,-6.713f,-2.286f,0.395f,-6.739f,-2.134f,0.207f,-6.773f,-1.976f,0.019f,-6.809f,-1.810f,-0.169f,-6.853f,-1.637f,-0.357f,-6.900f,-1.457f,-0.545f,-6.961f,-1.271f,-0.732f,-7.029f,-1.077f,-0.920f,-7.103f,-0.876f,-1.108f,-7.192f,-0.668f,-1.296f,-7.276f,-0.453f,-1.484f,-7.260f,-0.230f};
                case "R2T1LuhesiMd10011":return new float[]{2.566f,-6.721f,3.279f,2.333f,-6.766f,3.276f,2.100f,-6.785f,3.267f,1.868f,-6.802f,3.252f,1.635f,-6.807f,3.231f,1.402f,-6.811f,3.204f,1.169f,-6.814f,3.171f,0.936f,-6.819f,3.131f,0.703f,-6.793f,3.086f,0.470f,-6.775f,3.035f,0.237f,-6.757f,2.978f,0.004f,-6.722f,2.915f,-0.229f,-6.681f,2.846f,-0.462f,-6.635f,2.770f,-0.695f,-6.586f,2.689f,-0.928f,-6.537f,2.602f,-1.161f,-6.473f,2.508f,-1.394f,-6.402f,2.409f,-1.627f,-6.333f,2.304f,-1.860f,-6.298f,2.192f,-2.093f,-6.297f,2.075f,-2.326f,-6.300f,1.952f,-2.559f,-6.314f,1.822f,-2.792f,-6.339f,1.687f,-3.025f,-6.369f,1.545f,-3.258f,-6.411f,1.398f,-3.491f,-6.471f,1.244f,-3.724f,-6.536f,1.085f,-3.957f,-6.586f,0.919f,-4.190f,-6.629f,0.748f,-4.423f,-6.656f,0.570f,-4.656f,-6.625f,0.386f,-4.888f,-6.428f,0.197f,2.566f,-6.721f,-3.279f,2.333f,-6.766f,-3.276f,2.100f,-6.785f,-3.267f,1.868f,-6.802f,-3.252f,1.635f,-6.807f,-3.231f,1.402f,-6.811f,-3.204f,1.169f,-6.814f,-3.171f,0.936f,-6.819f,-3.131f,0.703f,-6.793f,-3.086f,0.470f,-6.775f,-3.035f,0.237f,-6.757f,-2.978f,0.004f,-6.722f,-2.915f,-0.229f,-6.681f,-2.846f,-0.462f,-6.635f,-2.770f,-0.695f,-6.586f,-2.689f,-0.928f,-6.537f,-2.602f,-1.161f,-6.473f,-2.508f,-1.394f,-6.402f,-2.409f,-1.627f,-6.333f,-2.304f,-1.860f,-6.298f,-2.192f,-2.093f,-6.297f,-2.075f,-2.326f,-6.300f,-1.952f,-2.559f,-6.314f,-1.822f,-2.792f,-6.339f,-1.687f,-3.025f,-6.369f,-1.545f,-3.258f,-6.411f,-1.398f,-3.491f,-6.471f,-1.244f,-3.724f,-6.536f,-1.085f,-3.957f,-6.586f,-0.919f,-4.190f,-6.629f,-0.748f,-4.423f,-6.656f,-0.570f,-4.656f,-6.625f,-0.386f,-4.888f,-6.428f,-0.197f};
                case "R2T1LucyMd10011":return new float[]{3.713f,-5.723f,4.329f,3.517f,-5.748f,4.325f,3.322f,-5.793f,4.313f,3.126f,-5.842f,4.293f,2.930f,-5.898f,4.265f,2.734f,-5.958f,4.230f,2.538f,-6.017f,4.186f,2.342f,-6.081f,4.134f,2.146f,-6.140f,4.075f,1.951f,-6.202f,4.007f,1.755f,-6.255f,3.932f,1.559f,-6.310f,3.848f,1.363f,-6.349f,3.757f,1.167f,-6.394f,3.657f,0.971f,-6.424f,3.550f,0.776f,-6.447f,3.435f,0.580f,-6.454f,3.312f,0.384f,-6.467f,3.181f,0.188f,-6.481f,3.041f,-0.008f,-6.486f,2.894f,-0.204f,-6.485f,2.739f,-0.400f,-6.490f,2.577f,-0.595f,-6.495f,2.406f,-0.791f,-6.516f,2.227f,-0.987f,-6.545f,2.040f,-1.183f,-6.583f,1.845f,-1.379f,-6.625f,1.643f,-1.575f,-6.668f,1.432f,-1.771f,-6.713f,1.213f,-1.966f,-6.770f,0.987f,-2.162f,-6.834f,0.753f,-2.358f,-6.885f,0.510f,-2.554f,-6.896f,0.260f,3.713f,-5.723f,-4.329f,3.517f,-5.748f,-4.325f,3.322f,-5.793f,-4.313f,3.126f,-5.842f,-4.293f,2.930f,-5.898f,-4.265f,2.734f,-5.958f,-4.230f,2.538f,-6.017f,-4.186f,2.342f,-6.081f,-4.134f,2.146f,-6.140f,-4.075f,1.951f,-6.202f,-4.007f,1.755f,-6.254f,-3.932f,1.559f,-6.310f,-3.848f,1.363f,-6.352f,-3.757f,1.167f,-6.393f,-3.657f,0.971f,-6.423f,-3.550f,0.776f,-6.451f,-3.435f,0.580f,-6.458f,-3.312f,0.384f,-6.467f,-3.181f,0.188f,-6.481f,-3.041f,-0.008f,-6.486f,-2.894f,-0.204f,-6.485f,-2.739f,-0.400f,-6.490f,-2.577f,-0.595f,-6.495f,-2.406f,-0.791f,-6.516f,-2.227f,-0.987f,-6.545f,-2.040f,-1.183f,-6.583f,-1.845f,-1.379f,-6.625f,-1.643f,-1.575f,-6.668f,-1.432f,-1.771f,-6.713f,-1.213f,-1.966f,-6.770f,-0.987f,-2.162f,-6.834f,-0.753f,-2.358f,-6.885f,-0.510f,-2.554f,-6.896f,-0.260f};
                case "R2T1LiliMd10011":return new float[]{3.741f,-5.400f,3.443f,3.571f,-5.424f,3.440f,3.402f,-5.453f,3.430f,3.233f,-5.477f,3.414f,3.063f,-5.503f,3.392f,2.894f,-5.523f,3.364f,2.725f,-5.540f,3.329f,2.555f,-5.555f,3.288f,2.386f,-5.568f,3.241f,2.216f,-5.582f,3.187f,2.047f,-5.598f,3.127f,1.878f,-5.605f,3.060f,1.708f,-5.602f,2.988f,1.539f,-5.602f,2.909f,1.370f,-5.603f,2.823f,1.200f,-5.572f,2.732f,1.031f,-5.542f,2.634f,0.861f,-5.511f,2.529f,0.692f,-5.474f,2.419f,0.523f,-5.437f,2.302f,0.353f,-5.404f,2.179f,0.184f,-5.379f,2.049f,0.015f,-5.360f,1.913f,-0.155f,-5.342f,1.771f,-0.324f,-5.329f,1.622f,-0.494f,-5.321f,1.468f,-0.663f,-5.323f,1.306f,-0.832f,-5.327f,1.139f,-1.002f,-5.334f,0.965f,-1.171f,-5.349f,0.785f,-1.340f,-5.359f,0.598f,-1.510f,-5.380f,0.406f,-1.679f,-5.337f,0.207f,3.741f,-5.400f,-3.443f,3.571f,-5.424f,-3.440f,3.402f,-5.453f,-3.430f,3.233f,-5.477f,-3.414f,3.063f,-5.503f,-3.392f,2.894f,-5.523f,-3.364f,2.724f,-5.540f,-3.329f,2.555f,-5.555f,-3.288f,2.386f,-5.568f,-3.241f,2.216f,-5.582f,-3.187f,2.047f,-5.598f,-3.127f,1.878f,-5.605f,-3.060f,1.708f,-5.602f,-2.988f,1.539f,-5.602f,-2.909f,1.370f,-5.603f,-2.823f,1.200f,-5.572f,-2.732f,1.031f,-5.542f,-2.634f,0.861f,-5.511f,-2.529f,0.692f,-5.474f,-2.419f,0.523f,-5.437f,-2.302f,0.353f,-5.404f,-2.179f,0.184f,-5.379f,-2.049f,0.015f,-5.360f,-1.913f,-0.155f,-5.342f,-1.771f,-0.324f,-5.329f,-1.622f,-0.494f,-5.321f,-1.468f,-0.663f,-5.323f,-1.306f,-0.832f,-5.327f,-1.139f,-1.002f,-5.334f,-0.965f,-1.171f,-5.349f,-0.785f,-1.340f,-5.359f,-0.598f,-1.510f,-5.379f,-0.406f,-1.679f,-5.337f,-0.207f};
                case "R2T1TaohuaMd10011":return new float[]{3.613f,-5.881f,3.366f,3.430f,-6.025f,3.363f,3.247f,-6.127f,3.354f,3.064f,-6.219f,3.338f,2.881f,-6.289f,3.317f,2.698f,-6.359f,3.289f,2.515f,-6.417f,3.255f,2.332f,-6.475f,3.215f,2.149f,-6.521f,3.168f,1.966f,-6.567f,3.116f,1.783f,-6.600f,3.057f,1.600f,-6.625f,2.992f,1.417f,-6.645f,2.921f,1.234f,-6.657f,2.844f,1.051f,-6.669f,2.761f,0.868f,-6.678f,2.671f,0.685f,-6.688f,2.575f,0.502f,-6.690f,2.473f,0.319f,-6.699f,2.365f,0.136f,-6.709f,2.251f,-0.047f,-6.722f,2.130f,-0.230f,-6.730f,2.004f,-0.413f,-6.737f,1.871f,-0.596f,-6.747f,1.732f,-0.779f,-6.764f,1.586f,-0.962f,-6.785f,1.435f,-1.145f,-6.807f,1.277f,-1.328f,-6.797f,1.114f,-1.511f,-6.838f,0.944f,-1.694f,-6.871f,0.767f,-1.877f,-6.887f,0.585f,-2.060f,-6.895f,0.397f,-2.243f,-6.570f,0.202f,3.613f,-5.881f,-3.366f,3.430f,-6.025f,-3.363f,3.247f,-6.127f,-3.354f,3.064f,-6.220f,-3.338f,2.881f,-6.289f,-3.317f,2.698f,-6.359f,-3.289f,2.515f,-6.417f,-3.255f,2.332f,-6.475f,-3.215f,2.149f,-6.521f,-3.168f,1.966f,-6.567f,-3.116f,1.783f,-6.600f,-3.057f,1.600f,-6.625f,-2.992f,1.417f,-6.645f,-2.921f,1.234f,-6.657f,-2.844f,1.051f,-6.669f,-2.761f,0.868f,-6.678f,-2.671f,0.685f,-6.688f,-2.575f,0.502f,-6.694f,-2.473f,0.319f,-6.702f,-2.365f,0.136f,-6.709f,-2.251f,-0.047f,-6.722f,-2.130f,-0.230f,-6.730f,-2.003f,-0.413f,-6.740f,-1.871f,-0.596f,-6.754f,-1.732f,-0.779f,-6.768f,-1.586f,-0.962f,-6.785f,-1.435f,-1.145f,-6.806f,-1.277f,-1.328f,-6.797f,-1.114f,-1.511f,-6.838f,-0.944f,-1.694f,-6.864f,-0.767f,-1.877f,-6.895f,-0.585f,-2.060f,-6.890f,-0.397f,-2.243f,-6.576f,-0.202f};
                case "R2T1MicaiMd10011":return new float[]{4.120f,-6.148f,3.071f,3.942f,-6.311f,3.068f,3.763f,-6.435f,3.060f,3.585f,-6.543f,3.046f,3.407f,-6.634f,3.026f,3.228f,-6.713f,3.000f,3.050f,-6.780f,2.969f,2.872f,-6.836f,2.933f,2.693f,-6.883f,2.890f,2.515f,-6.922f,2.843f,2.337f,-6.950f,2.789f,2.158f,-6.969f,2.730f,1.980f,-6.976f,2.665f,1.802f,-6.968f,2.594f,1.623f,-6.952f,2.518f,1.445f,-6.924f,2.437f,1.267f,-6.931f,2.349f,1.088f,-6.930f,2.256f,0.910f,-6.931f,2.158f,0.732f,-6.924f,2.053f,0.553f,-6.918f,1.943f,0.375f,-6.914f,1.828f,0.197f,-6.917f,1.707f,0.018f,-6.926f,1.580f,-0.160f,-6.942f,1.447f,-0.338f,-6.961f,1.309f,-0.517f,-6.979f,1.165f,-0.695f,-6.998f,1.016f,-0.873f,-7.049f,0.861f,-1.052f,-7.092f,0.700f,-1.230f,-7.116f,0.534f,-1.408f,-7.110f,0.362f,-1.587f,-7.068f,0.184f,4.120f,-6.148f,-3.069f,3.942f,-6.311f,-3.066f,3.763f,-6.435f,-3.058f,3.585f,-6.543f,-3.044f,3.407f,-6.635f,-3.024f,3.228f,-6.714f,-2.999f,3.050f,-6.780f,-2.968f,2.872f,-6.836f,-2.931f,2.693f,-6.884f,-2.889f,2.515f,-6.923f,-2.841f,2.337f,-6.950f,-2.787f,2.158f,-6.969f,-2.728f,1.980f,-6.976f,-2.663f,1.802f,-6.969f,-2.593f,1.623f,-6.953f,-2.517f,1.445f,-6.924f,-2.435f,1.267f,-6.931f,-2.348f,1.088f,-6.931f,-2.255f,0.910f,-6.931f,-2.156f,0.732f,-6.924f,-2.052f,0.553f,-6.918f,-1.942f,0.375f,-6.914f,-1.827f,0.197f,-6.917f,-1.705f,0.018f,-6.926f,-1.579f,-0.160f,-6.942f,-1.446f,-0.338f,-6.961f,-1.308f,-0.517f,-6.979f,-1.165f,-0.695f,-6.998f,-1.015f,-0.873f,-7.049f,-0.860f,-1.052f,-7.092f,-0.700f,-1.230f,-7.116f,-0.533f,-1.408f,-7.110f,-0.362f,-1.587f,-7.068f,-0.184f};
                case "R2T1ChunMd10011":return new float[]{3.949f,-5.943f,3.338f,3.763f,-6.089f,3.334f,3.577f,-6.193f,3.325f,3.392f,-6.287f,3.310f,3.206f,-6.368f,3.288f,3.020f,-6.440f,3.261f,2.834f,-6.507f,3.227f,2.648f,-6.540f,3.187f,2.462f,-6.572f,3.141f,2.276f,-6.600f,3.089f,2.091f,-6.629f,3.031f,1.905f,-6.658f,2.967f,1.719f,-6.689f,2.896f,1.533f,-6.712f,2.820f,1.347f,-6.733f,2.737f,1.161f,-6.750f,2.648f,0.975f,-6.752f,2.553f,0.789f,-6.755f,2.452f,0.604f,-6.760f,2.345f,0.418f,-6.767f,2.232f,0.232f,-6.781f,2.112f,0.046f,-6.790f,1.986f,-0.140f,-6.799f,1.855f,-0.326f,-6.811f,1.717f,-0.512f,-6.827f,1.573f,-0.697f,-6.843f,1.423f,-0.883f,-6.858f,1.266f,-1.069f,-6.871f,1.104f,-1.255f,-6.889f,0.936f,-1.441f,-6.920f,0.761f,-1.627f,-6.963f,0.580f,-1.813f,-6.979f,0.393f,-1.999f,-6.930f,0.200f,3.949f,-5.943f,-3.337f,3.763f,-6.089f,-3.334f,3.577f,-6.193f,-3.325f,3.392f,-6.287f,-3.310f,3.206f,-6.368f,-3.288f,3.020f,-6.440f,-3.261f,2.834f,-6.507f,-3.227f,2.648f,-6.540f,-3.187f,2.462f,-6.572f,-3.141f,2.276f,-6.600f,-3.089f,2.090f,-6.629f,-3.031f,1.905f,-6.658f,-2.967f,1.719f,-6.689f,-2.896f,1.533f,-6.712f,-2.820f,1.347f,-6.733f,-2.737f,1.161f,-6.750f,-2.648f,0.975f,-6.752f,-2.553f,0.789f,-6.755f,-2.452f,0.604f,-6.760f,-2.345f,0.418f,-6.767f,-2.231f,0.232f,-6.781f,-2.112f,0.046f,-6.790f,-1.986f,-0.140f,-6.799f,-1.855f,-0.326f,-6.811f,-1.717f,-0.512f,-6.827f,-1.573f,-0.697f,-6.843f,-1.423f,-0.883f,-6.858f,-1.266f,-1.069f,-6.871f,-1.104f,-1.255f,-6.889f,-0.936f,-1.441f,-6.920f,-0.761f,-1.627f,-6.963f,-0.580f,-1.813f,-6.979f,-0.393f,-1.999f,-6.930f,-0.200f};
                case "R2T1LuokekeMd10011":return new float[]{2.902f,-5.889f,3.729f,2.749f,-5.968f,3.726f,2.595f,-6.045f,3.716f,2.441f,-6.113f,3.699f,2.287f,-6.173f,3.675f,2.134f,-6.224f,3.644f,1.980f,-6.268f,3.606f,1.826f,-6.301f,3.562f,1.673f,-6.337f,3.510f,1.519f,-6.360f,3.452f,1.365f,-6.383f,3.387f,1.212f,-6.402f,3.315f,1.058f,-6.414f,3.236f,0.904f,-6.420f,3.151f,0.751f,-6.422f,3.058f,0.597f,-6.421f,2.959f,0.443f,-6.414f,2.853f,0.290f,-6.397f,2.740f,0.136f,-6.380f,2.620f,-0.018f,-6.362f,2.494f,-0.171f,-6.348f,2.360f,-0.325f,-6.326f,2.220f,-0.479f,-6.301f,2.072f,-0.632f,-6.277f,1.918f,-0.786f,-6.268f,1.758f,-0.940f,-6.269f,1.590f,-1.093f,-6.286f,1.415f,-1.247f,-6.309f,1.234f,-1.401f,-6.326f,1.045f,-1.554f,-6.359f,0.850f,-1.708f,-6.401f,0.648f,-1.862f,-6.440f,0.439f,-2.015f,-6.444f,0.224f,2.902f,-5.888f,-3.729f,2.748f,-5.968f,-3.726f,2.595f,-6.045f,-3.716f,2.441f,-6.113f,-3.699f,2.287f,-6.173f,-3.675f,2.134f,-6.224f,-3.644f,1.980f,-6.268f,-3.606f,1.826f,-6.301f,-3.562f,1.673f,-6.337f,-3.510f,1.519f,-6.360f,-3.452f,1.365f,-6.383f,-3.387f,1.212f,-6.402f,-3.315f,1.058f,-6.414f,-3.236f,0.904f,-6.420f,-3.151f,0.751f,-6.422f,-3.058f,0.597f,-6.421f,-2.959f,0.443f,-6.414f,-2.853f,0.290f,-6.397f,-2.740f,0.136f,-6.380f,-2.620f,-0.018f,-6.362f,-2.493f,-0.171f,-6.348f,-2.360f,-0.325f,-6.326f,-2.220f,-0.479f,-6.301f,-2.072f,-0.632f,-6.277f,-1.918f,-0.786f,-6.268f,-1.757f,-0.940f,-6.269f,-1.590f,-1.093f,-6.286f,-1.415f,-1.247f,-6.309f,-1.234f,-1.401f,-6.326f,-1.045f,-1.554f,-6.359f,-0.850f,-1.708f,-6.401f,-0.648f,-1.862f,-6.440f,-0.439f,-2.015f,-6.444f,-0.224f};
                case "R2T1KanteleilaMd10011":return new float[]{2.082f,-5.756f,4.055f,1.895f,-5.812f,4.052f,1.708f,-5.868f,4.041f,1.520f,-5.895f,4.022f,1.333f,-5.926f,3.996f,1.146f,-5.954f,3.962f,0.959f,-5.963f,3.921f,0.772f,-5.967f,3.873f,0.585f,-5.969f,3.817f,0.397f,-5.969f,3.754f,0.210f,-5.956f,3.683f,0.023f,-5.945f,3.605f,-0.164f,-5.924f,3.519f,-0.351f,-5.899f,3.426f,-0.539f,-5.875f,3.326f,-0.726f,-5.850f,3.218f,-0.913f,-5.824f,3.102f,-1.100f,-5.798f,2.980f,-1.287f,-5.771f,2.849f,-1.474f,-5.752f,2.712f,-1.662f,-5.735f,2.566f,-1.849f,-5.723f,2.414f,-2.036f,-5.713f,2.254f,-2.223f,-5.713f,2.086f,-2.410f,-5.716f,1.911f,-2.597f,-5.718f,1.729f,-2.785f,-5.722f,1.539f,-2.972f,-5.732f,1.342f,-3.159f,-5.753f,1.137f,-3.346f,-5.776f,0.925f,-3.533f,-5.820f,0.705f,-3.721f,-5.864f,0.478f,-3.908f,-5.841f,0.243f,2.082f,-5.756f,-4.056f,1.895f,-5.813f,-4.052f,1.708f,-5.868f,-4.041f,1.520f,-5.895f,-4.022f,1.333f,-5.926f,-3.996f,1.146f,-5.943f,-3.962f,0.959f,-5.963f,-3.922f,0.772f,-5.967f,-3.873f,0.584f,-5.969f,-3.817f,0.397f,-5.969f,-3.754f,0.210f,-5.956f,-3.683f,0.023f,-5.945f,-3.605f,-0.164f,-5.924f,-3.519f,-0.351f,-5.899f,-3.426f,-0.539f,-5.875f,-3.326f,-0.726f,-5.850f,-3.218f,-0.913f,-5.824f,-3.102f,-1.100f,-5.798f,-2.980f,-1.287f,-5.771f,-2.849f,-1.474f,-5.752f,-2.712f,-1.662f,-5.735f,-2.566f,-1.849f,-5.723f,-2.414f,-2.036f,-5.713f,-2.254f,-2.223f,-5.713f,-2.086f,-2.410f,-5.716f,-1.911f,-2.598f,-5.718f,-1.729f,-2.785f,-5.722f,-1.539f,-2.972f,-5.732f,-1.342f,-3.159f,-5.753f,-1.137f,-3.346f,-5.776f,-0.925f,-3.533f,-5.820f,-0.705f,-3.721f,-5.864f,-0.478f,-3.908f,-5.841f,-0.243f};
                case "R2T1FuluoluoMd10011":return new float[]{3.589f,-5.165f,4.261f,3.413f,-5.229f,4.257f,3.237f,-5.307f,4.246f,3.061f,-5.385f,4.226f,2.885f,-5.442f,4.199f,2.709f,-5.502f,4.164f,2.533f,-5.572f,4.121f,2.357f,-5.625f,4.070f,2.181f,-5.684f,4.011f,2.005f,-5.736f,3.945f,1.829f,-5.793f,3.870f,1.653f,-5.843f,3.788f,1.477f,-5.892f,3.698f,1.301f,-5.936f,3.600f,1.125f,-5.978f,3.495f,0.949f,-6.009f,3.381f,0.773f,-6.037f,3.260f,0.597f,-6.052f,3.131f,0.421f,-6.065f,2.994f,0.245f,-6.080f,2.849f,0.069f,-6.097f,2.697f,-0.107f,-6.117f,2.536f,-0.283f,-6.140f,2.368f,-0.459f,-6.172f,2.192f,-0.635f,-6.214f,2.008f,-0.811f,-6.256f,1.816f,-0.987f,-6.308f,1.617f,-1.163f,-6.367f,1.410f,-1.339f,-6.444f,1.195f,-1.515f,-6.543f,0.972f,-1.691f,-6.599f,0.741f,-1.867f,-6.663f,0.502f,-2.043f,-6.574f,0.256f,3.589f,-5.165f,-4.261f,3.413f,-5.229f,-4.257f,3.237f,-5.307f,-4.246f,3.061f,-5.385f,-4.226f,2.885f,-5.444f,-4.199f,2.709f,-5.508f,-4.164f,2.533f,-5.572f,-4.121f,2.357f,-5.624f,-4.070f,2.181f,-5.683f,-4.011f,2.005f,-5.736f,-3.945f,1.829f,-5.793f,-3.870f,1.653f,-5.843f,-3.788f,1.477f,-5.892f,-3.698f,1.301f,-5.936f,-3.600f,1.125f,-5.978f,-3.495f,0.949f,-6.009f,-3.381f,0.773f,-6.037f,-3.260f,0.597f,-6.052f,-3.131f,0.421f,-6.065f,-2.994f,0.245f,-6.080f,-2.849f,0.069f,-6.097f,-2.697f,-0.107f,-6.118f,-2.536f,-0.283f,-6.142f,-2.368f,-0.459f,-6.169f,-2.192f,-0.635f,-6.205f,-2.008f,-0.811f,-6.256f,-1.816f,-0.987f,-6.306f,-1.617f,-1.163f,-6.363f,-1.410f,-1.339f,-6.449f,-1.195f,-1.515f,-6.543f,-0.972f,-1.691f,-6.601f,-0.741f,-1.867f,-6.663f,-0.502f,-2.043f,-6.574f,-0.256f};
                case "R2T1XuanlingMd10011":return new float[]{3.840f,-5.676f,3.366f,3.666f,-5.825f,3.363f,3.491f,-5.949f,3.353f,3.316f,-6.044f,3.338f,3.142f,-6.135f,3.316f,2.967f,-6.213f,3.288f,2.793f,-6.288f,3.254f,2.618f,-6.345f,3.214f,2.443f,-6.400f,3.168f,2.269f,-6.422f,3.115f,2.094f,-6.447f,3.057f,1.920f,-6.471f,2.992f,1.745f,-6.495f,2.921f,1.570f,-6.520f,2.843f,1.396f,-6.534f,2.760f,1.221f,-6.551f,2.670f,1.047f,-6.558f,2.575f,0.872f,-6.561f,2.473f,0.697f,-6.568f,2.365f,0.523f,-6.577f,2.250f,0.348f,-6.590f,2.130f,0.174f,-6.604f,2.003f,-0.001f,-6.619f,1.870f,-0.176f,-6.638f,1.731f,-0.350f,-6.663f,1.586f,-0.525f,-6.687f,1.435f,-0.699f,-6.721f,1.277f,-0.874f,-6.765f,1.113f,-1.048f,-6.832f,0.943f,-1.223f,-6.910f,0.767f,-1.398f,-6.973f,0.585f,-1.572f,-7.013f,0.397f,-1.747f,-6.978f,0.202f,3.840f,-5.676f,-3.365f,3.666f,-5.825f,-3.362f,3.491f,-5.949f,-3.353f,3.316f,-6.044f,-3.338f,3.142f,-6.135f,-3.316f,2.967f,-6.213f,-3.288f,2.793f,-6.288f,-3.254f,2.618f,-6.345f,-3.214f,2.443f,-6.400f,-3.168f,2.269f,-6.422f,-3.115f,2.094f,-6.447f,-3.056f,1.920f,-6.471f,-2.992f,1.745f,-6.495f,-2.921f,1.570f,-6.520f,-2.843f,1.396f,-6.534f,-2.760f,1.221f,-6.551f,-2.670f,1.047f,-6.558f,-2.575f,0.872f,-6.561f,-2.473f,0.697f,-6.568f,-2.364f,0.523f,-6.577f,-2.250f,0.348f,-6.590f,-2.130f,0.174f,-6.604f,-2.003f,-0.001f,-6.619f,-1.870f,-0.176f,-6.638f,-1.731f,-0.350f,-6.663f,-1.586f,-0.525f,-6.687f,-1.435f,-0.699f,-6.721f,-1.277f,-0.874f,-6.765f,-1.113f,-1.048f,-6.832f,-0.943f,-1.223f,-6.910f,-0.767f,-1.398f,-6.973f,-0.585f,-1.572f,-7.012f,-0.397f,-1.747f,-6.978f,-0.202f};
                default:return null;
            }
        }
        // Generated from the lower eyelid and cheek surfaces in head space.
        // Per eye: lateral, depth, height, fitted trail depth, yaw, length scale.
        private static float[] TearFit(string path)
        {
            switch(path.Substring(path.LastIndexOf('.')+1)){
                case "R2T1AnnaMd10011":return new float[]{3.0048f,6.1787f,1.4739f,6.2687f,22.1884f,0.2919f,-3.0048f,6.1787f,1.4739f,6.2687f,22.1880f,0.2919f};
                case "R2T1LuxierMd10011":return new float[]{3.2114f,5.7880f,3.0282f,5.8780f,26.5736f,0.2603f,-3.1792f,5.7890f,3.0282f,5.8790f,26.2662f,0.2603f};
                case "R2T1AimoxishiMd10011":return new float[]{2.9831f,5.8040f,3.4511f,5.8940f,22.4568f,0.2852f,-2.9823f,5.9046f,3.4512f,5.9946f,22.4491f,0.2852f};
                case "R2T1SanhuaMd10011":return new float[]{3.4663f,5.1104f,4.2846f,5.2080f,19.2379f,0.3162f,-3.4663f,5.1104f,4.2846f,5.2081f,19.2379f,0.3162f};
                case "R2T1SanhuaMd20011":return new float[]{3.4663f,5.1104f,4.2846f,5.2080f,19.2379f,0.3162f,-3.4663f,5.1104f,4.2846f,5.2081f,19.2379f,0.3162f};
                case "R2T1BaiLianMd10011":return new float[]{3.9236f,4.9785f,2.4174f,5.0820f,9.3432f,0.3025f,-3.9231f,4.9785f,2.4174f,5.0825f,9.3428f,0.3025f};
                case "R2T1LingyangMd10011":return new float[]{3.5889f,6.8672f,2.8435f,6.9657f,17.7144f,0.3357f,-3.5888f,6.8902f,2.8114f,6.9881f,16.8794f,0.3342f};
                case "R2T1ZhezhiMd10011":return new float[]{3.8427f,5.6374f,3.0154f,5.7412f,17.5393f,0.3131f,-3.8296f,5.6414f,3.0149f,5.7457f,17.7125f,0.3134f};
                case "R2T1YouHuMd10011":return new float[]{4.1264f,5.7208f,2.6581f,5.8200f,6.3935f,0.3004f,-4.1524f,5.7161f,2.6532f,5.8140f,6.0898f,0.3002f};
                case "R2T1KamolaMd10011":return new float[]{3.7444f,4.9866f,3.4322f,5.0768f,8.3801f,0.3017f,-3.7440f,4.9866f,3.4322f,5.0768f,8.3803f,0.3017f};
                case "R2T1KamolaMd20011":return new float[]{3.7444f,4.9866f,3.4322f,5.0768f,8.3801f,0.3017f,-3.7440f,4.9866f,3.4323f,5.0768f,8.3814f,0.3017f};
                case "R2T1TaidaonvMd10011":return new float[]{3.8449f,5.5647f,2.1504f,5.6589f,0.6704f,0.3412f,-3.8449f,5.5580f,2.1802f,5.6507f,1.2380f,0.3412f};
                case "R2T1TaidaonvMd20011":return new float[]{3.8450f,5.5647f,2.1503f,5.6589f,0.6694f,0.3412f,-3.8449f,5.5580f,2.1802f,5.6507f,1.2380f,0.3412f};
                case "R2T1LuoselaMd10011":return new float[]{4.1070f,5.7690f,2.0464f,5.8665f,-4.5623f,0.3636f,-4.1073f,5.7690f,2.0464f,5.8665f,-4.5619f,0.3636f};
                case "R2T1SuisuiMd10011":return new float[]{4.1906f,5.4796f,3.9069f,5.5785f,7.4174f,0.3870f,-4.1904f,5.4796f,3.9069f,5.5785f,7.4178f,0.3870f};
                case "R2T1MaxiaofangMd10011":return new float[]{3.3956f,5.9117f,3.7288f,6.0277f,18.6415f,0.3150f,-3.3956f,5.9117f,3.7288f,6.0277f,18.6422f,0.3150f};
                case "R2T1AnkeMd10011":return new float[]{3.1292f,6.0075f,3.0884f,6.1556f,18.0842f,0.3140f,-3.1292f,6.0074f,3.0884f,6.1556f,18.0843f,0.3140f};
                case "R2T1BaerMd10011":return new float[]{4.0223f,6.2740f,3.3897f,6.3709f,2.0588f,0.3414f,-4.0222f,6.2740f,3.3897f,6.3709f,2.0589f,0.3414f};
                case "R2T1ChangLiMd10011":return new float[]{3.8991f,5.3499f,2.1566f,5.4430f,5.9983f,0.3430f,-3.8984f,5.3501f,2.1566f,5.4431f,6.0012f,0.3430f};
                case "R2T1ChangLiMd20011":return new float[]{3.8990f,5.3500f,2.1566f,5.4431f,5.9990f,0.3430f,-3.8985f,5.3502f,2.1566f,5.4432f,6.0019f,0.3430f};
                case "R2T1BulanteMd10011":return new float[]{4.0565f,6.4388f,1.7260f,6.5197f,7.0031f,0.3867f,-4.0563f,6.4388f,1.7260f,6.5197f,7.0035f,0.3867f};
                case "R2T1LupaMd10011":return new float[]{4.0674f,6.3451f,3.1359f,6.4398f,17.2351f,0.3125f,-4.0674f,6.3452f,3.1359f,6.4398f,17.2343f,0.3125f};
                case "R2T1CalbrenaMd10011":return new float[]{3.8544f,5.3478f,1.9404f,5.4426f,5.2321f,0.3212f,-3.8544f,5.3478f,1.9404f,5.4426f,5.2319f,0.3212f};
                case "R2T1MoneMd10011":return new float[]{3.1478f,5.7714f,3.8506f,5.8678f,9.6153f,0.3460f,-3.1477f,5.7714f,3.8506f,5.8678f,9.6152f,0.3460f};
                case "R2T1MoneMd20011":return new float[]{3.1478f,5.7714f,3.8506f,5.8678f,9.6157f,0.3460f,-3.1477f,5.7714f,3.8506f,5.8678f,9.6156f,0.3460f};
                case "R2T1AimisiMd10011":return new float[]{3.5171f,6.3172f,3.9694f,6.4137f,17.0050f,0.3122f,-3.5171f,6.3172f,3.9694f,6.4137f,17.0049f,0.3122f};
                case "R2T1DaniyaMd10011":return new float[]{3.4821f,5.6588f,3.6080f,5.7055f,7.4950f,0.3011f,-3.4820f,5.6588f,3.6079f,5.7055f,7.4947f,0.3011f};
                case "R2T1JingranMd10011":return new float[]{4.0623f,6.1186f,1.7815f,6.2180f,-8.4167f,0.3233f,-4.0623f,6.1186f,1.7815f,6.2180f,-8.4165f,0.3233f};
                case "R2T1KakaluoMd10011":return new float[]{3.9440f,7.2030f,2.9640f,7.3012f,-1.7492f,0.4053f,-3.9440f,7.2030f,2.9640f,7.3012f,-1.7493f,0.4053f};
                case "R2T1YinlinMd10011":return new float[]{3.2940f,5.4643f,4.2910f,5.5683f,24.6043f,0.3283f,-3.2939f,5.4643f,4.2910f,5.5683f,24.6043f,0.3283f};
                case "R2T1YuanwuMd10011":return new float[]{3.3861f,5.7894f,3.6732f,5.8846f,9.5943f,0.3460f,-3.3861f,5.7894f,3.6732f,5.8846f,9.5942f,0.3460f};
                case "R2T1JinxiMd10011":return new float[]{3.5223f,5.9499f,4.0441f,6.0478f,17.5110f,0.3577f,-3.5223f,5.9499f,4.0441f,6.0478f,17.5110f,0.3577f};
                case "R2T1JinxiMd20011":return new float[]{3.5089f,6.1156f,3.2024f,6.2134f,17.5512f,0.3578f,-3.5089f,6.1157f,3.2024f,6.2134f,17.5512f,0.3578f};
                case "R2T1XiangLiYaoMd10011":return new float[]{3.7373f,5.8492f,3.3137f,5.9467f,0.6162f,0.4478f,-3.6957f,5.8760f,3.3084f,5.9748f,0.7372f,0.4478f};
                case "R2T1AogusitaMd10011":return new float[]{4.5473f,5.2518f,1.6151f,5.3517f,-8.1439f,0.3015f,-4.5473f,5.2520f,1.6151f,5.3518f,-8.1517f,0.3016f};
                case "R2T1BulingMd10011":return new float[]{3.9616f,5.0657f,3.3129f,5.1696f,10.0772f,0.3032f,-3.9881f,5.0544f,3.3137f,5.1579f,9.7760f,0.3029f};
                case "R2T1RebeccaMd10011":return new float[]{2.9684f,5.7070f,3.2776f,5.8055f,13.7054f,0.3073f,-2.9525f,5.7093f,3.2776f,5.8075f,13.7554f,0.3073f};
                case "R2T1PlayerMaleMd10011":return new float[]{3.6350f,6.0896f,2.1589f,6.1877f,11.0752f,0.3476f,-3.6350f,6.0894f,2.1589f,6.1875f,11.0829f,0.3476f};
                case "R2T1PlayerMaleMd20011":return new float[]{3.6350f,6.0896f,2.1589f,6.1877f,11.0752f,0.3476f,-3.6350f,6.0894f,2.1589f,6.1875f,11.0830f,0.3476f};
                case "R2T1PlayerFemaleMd10011":return new float[]{3.5779f,5.3002f,4.1907f,5.3983f,22.3271f,0.3227f,-3.5777f,5.3013f,4.1900f,5.3996f,22.2928f,0.3226f};
                case "R2T1PlayerFemaleMd20011":return new float[]{3.5778f,5.3002f,4.1907f,5.3984f,22.3272f,0.3227f,-3.5778f,5.3013f,4.1900f,5.3997f,22.2927f,0.3226f};
                case "R2T1XinMd10011":return new float[]{3.7617f,5.2343f,1.9102f,5.3256f,-2.9642f,0.4057f,-3.7617f,5.2343f,1.9103f,5.3256f,-2.9631f,0.4057f};
                case "R2T1ShenXinMd10011":return new float[]{3.6646f,5.2882f,1.8701f,5.3869f,-4.5547f,0.4492f,-3.6646f,5.2882f,1.8701f,5.3869f,-4.5550f,0.4492f};
                case "R2T1SuomingMd10011":return new float[]{4.5174f,4.9639f,2.8919f,5.0685f,-7.9017f,0.3014f,-4.5174f,4.9639f,2.8920f,5.0685f,-7.8995f,0.3014f};
                case "R2T1YangyangMd10011":return new float[]{2.8424f,5.6241f,3.8840f,5.7192f,27.9071f,0.3378f,-2.8424f,5.6241f,3.8840f,5.7192f,27.9071f,0.3378f};
                case "R2T1YangyangwumaoMd10011":return new float[]{2.8425f,5.6240f,3.8840f,5.7192f,27.9062f,0.3378f,-2.8423f,5.6241f,3.8840f,5.7192f,27.9062f,0.3378f};
                case "R2T1QiushuiMd10011":return new float[]{3.6302f,6.4593f,2.6980f,6.5550f,5.4511f,0.4284f,-3.6302f,6.4593f,2.6980f,6.5550f,5.4510f,0.4284f};
                case "R2T1JiyanMd10011":return new float[]{4.0616f,5.9926f,3.0146f,6.0856f,1.2208f,0.2986f,-4.0616f,5.9926f,3.0146f,6.0856f,1.2207f,0.2986f};
                case "R2T1JianxinMd10011":return new float[]{3.5315f,5.4820f,4.0505f,5.6067f,25.1987f,0.3299f,-3.5979f,5.4688f,4.0509f,5.5896f,24.0253f,0.3268f};
                case "R2T1XiakongMd10011":return new float[]{3.3353f,6.0033f,3.5945f,6.1113f,21.0375f,0.3198f,-3.3352f,6.0033f,3.5945f,6.1114f,21.0375f,0.3198f};
                case "R2T1KatixiyaMd10011":return new float[]{4.0839f,5.2162f,3.7426f,5.1649f,-1.7234f,0.2986f,-4.0839f,5.2162f,3.7426f,5.1573f,-1.7235f,0.2986f};
                case "R2T1FuludelisiMd10011":return new float[]{4.8312f,8.3830f,4.1688f,8.4802f,9.7303f,0.3461f,-4.8452f,8.3783f,4.1687f,8.4755f,9.5581f,0.3460f};
                case "R2T1YounuoMd10011":return new float[]{4.2288f,6.7900f,2.6761f,6.9100f,11.3711f,0.3045f,-4.2287f,6.7901f,2.6761f,6.9100f,11.3710f,0.3045f};
                case "R2T1QiuyuanMd10011":return new float[]{3.8314f,6.5976f,3.0702f,6.6944f,-2.9655f,0.3843f,-3.8314f,6.5976f,3.0702f,6.6945f,-2.9662f,0.3843f};
                case "R2T1XigelikaMd10011":return new float[]{3.4162f,5.7305f,3.3600f,5.8247f,9.2375f,0.3456f,-3.4162f,5.7305f,3.3600f,5.8247f,9.2373f,0.3456f};
                case "R2T1QingxiaoMd10011":return new float[]{3.6856f,5.4903f,2.2381f,5.5877f,4.4779f,0.2994f,-3.6854f,5.4901f,2.2392f,5.5875f,4.4945f,0.2994f};
                case "R2T1JueyuanMd10011":return new float[]{3.2660f,6.0843f,2.7822f,6.2011f,12.8558f,0.3062f,-3.2659f,6.0843f,2.7822f,6.2011f,12.8558f,0.3062f};
                case "R2T1DengDengMd10011":return new float[]{3.0926f,5.5917f,3.3127f,5.7000f,13.4306f,0.3069f,-3.0923f,5.5916f,3.3128f,5.6999f,13.4341f,0.3069f};
                case "R2T1ShouanrenMd10011":return new float[]{3.7968f,6.1486f,2.7975f,6.2471f,12.4759f,0.3494f,-3.7966f,6.1485f,2.7975f,6.2470f,12.4753f,0.3494f};
                case "R2T1FeiBiMd10011":return new float[]{3.8260f,5.4370f,4.5306f,5.5311f,10.6263f,0.3037f,-3.8257f,5.4370f,4.5306f,5.5311f,10.6259f,0.3037f};
                case "R2T1ZanniMd10011":return new float[]{3.1907f,5.5571f,2.1231f,5.6546f,10.2316f,0.3467f,-3.1956f,5.5599f,2.1137f,5.6578f,10.0833f,0.3465f};
                case "R2T1ZanniMd20011":return new float[]{3.1907f,5.5571f,2.1231f,5.6546f,10.2316f,0.3467f,-3.1956f,5.5599f,2.1137f,5.6578f,10.0833f,0.3465f};
                case "R2T1QianXiaMd10011":return new float[]{4.0109f,5.8142f,3.7807f,5.9125f,10.6220f,0.4339f,-4.0109f,5.8166f,3.7743f,5.9149f,10.5439f,0.4338f};
                case "R2T1QianXiaMd20011":return new float[]{4.0109f,5.8142f,3.7807f,5.9125f,10.6220f,0.4339f,-4.0109f,5.8166f,3.7743f,5.9149f,10.5439f,0.4338f};
                case "R2T1LinnaeaMd10011":return new float[]{3.8407f,5.9458f,4.5295f,6.0419f,11.6223f,0.4136f,-3.8407f,5.9458f,4.5294f,6.0419f,11.6223f,0.4136f};
                case "R2T1LinnaeaMd20011":return new float[]{3.8407f,5.9458f,4.5295f,6.0419f,11.6223f,0.4136f,-3.8407f,5.9458f,4.5294f,6.0419f,11.6223f,0.4136f};
                case "R2T1LuhesiMd10011":return new float[]{3.2790f,6.6455f,2.5664f,6.7394f,-2.3235f,0.4908f,-3.2790f,6.6455f,2.5664f,6.7394f,-2.3235f,0.4908f};
                case "R2T1LucyMd10011":return new float[]{4.3290f,5.6484f,3.7133f,5.7384f,2.7509f,0.4056f,-4.3290f,5.6484f,3.7132f,5.7384f,2.7507f,0.4056f};
                case "R2T1LiliMd10011":return new float[]{3.4428f,5.3249f,3.7407f,5.4194f,-0.1727f,0.4904f,-3.4428f,5.3249f,3.7407f,5.4194f,-0.1728f,0.4904f};
                case "R2T1TaohuaMd10011":return new float[]{3.3662f,5.8059f,3.6130f,5.9007f,21.8930f,0.3217f,-3.3662f,5.8061f,3.6129f,5.9009f,21.8892f,0.3217f};
                case "R2T1MicaiMd10011":return new float[]{3.0709f,6.0731f,4.1199f,6.1804f,25.4203f,0.3305f,-3.0689f,6.0734f,4.1199f,6.1808f,25.4351f,0.3305f};
                case "R2T1ChunMd10011":return new float[]{3.3375f,5.8680f,3.9492f,5.9734f,20.5082f,0.3187f,-3.3375f,5.8680f,3.9492f,5.9734f,20.5082f,0.3187f};
                case "R2T1LuokekeMd10011":return new float[]{3.7295f,5.8136f,2.9022f,5.9074f,14.5353f,0.3084f,-3.7293f,5.8135f,2.9022f,5.9073f,14.5391f,0.3084f};
                case "R2T1KanteleilaMd10011":return new float[]{4.0555f,5.6809f,2.0820f,5.7802f,2.0175f,0.3414f,-4.0555f,5.6810f,2.0819f,5.7802f,2.0156f,0.3414f};
                case "R2T1FuluoluoMd10011":return new float[]{4.2614f,5.0896f,3.5889f,5.1888f,9.4345f,0.3891f,-4.2614f,5.0896f,3.5889f,5.1857f,10.0159f,0.3681f};
                case "R2T1XuanlingMd10011":return new float[]{3.3656f,5.6008f,3.8402f,5.7045f,24.2123f,0.3273f,-3.3654f,5.6008f,3.8402f,5.7045f,24.2123f,0.3273f};
                default:return null;
            }
        }

        private const string StudioCastKey="WuWaLive.StudioCast.37";
        private sealed class StudioActor
        {
            internal readonly int Slot;
            internal Layout CurrentLayout;
            private readonly Layout role;
            private readonly object resource;
            private CrossLoad mesh,graph,clip;
            private string studioGraph;
            private string DesiredMotion {get{return studioGraph!=null?"N|S|"+role.Idle:CurrentLayout.Motion;}}
            private object owner,component,anim,montage,renderer,slot,playingAsset;
            private string motion,expression,expectedPath;
            private long loadingSince,playingSince,staleSince;
            private uint startFrame;
            private int warmFrames,activeCue;
            private long lastCueTick;
            private float lead;
            private bool waiting;
            internal bool Shown;
            internal bool Ready {get{return Shown&&CurrentLayout!=null&&motion==DesiredMotion&&clip==null&&Position>=0;}}
            internal float Position=-1,Length;
            private bool paused,single;
            private float speed=1;
            private int seek;
            private Layout placed;
            private long placedUpdate;
            private Dictionary<string,object> channels;
            private readonly object[] names=new object[256];
            private readonly float[] weights=new float[256];
            private int count;
            private CrossPlayback borrowed, incoming, media;
            private long lastProgress, lastPose, lastReport;
            private float previousTime;
            private uint previousFrame;
            private bool driveTime;
            private readonly float[] poseSample = new float[36];
            private float[] previousSample;
            private int sampleCount, stillSamples;
            private Player presentation;
            private long sampleAt;
            private bool seekMedia,mediaDisabled;

            internal object Owner { get { return owner; } }
            internal Player TargetPresentation { get { return presentation; } }
            internal object Component { get { return component; } }
            internal object MeshAsset { get { return mesh == null ? null : mesh.ReadyAsset; } }
            internal object AnimInstance { get { return anim; } }
            internal Dictionary<string,object> FaceChannels { get { return channels; } }
            internal CrossPlayback Borrowed { get { return borrowed; } }
            internal CrossPlayback Media { get { return media; } }
            internal bool MediaDisabled { get { return mediaDisabled; } }
            internal int RoleId { get { return role.Id; } }
            internal string ExpectedPath { get { return expectedPath; } }
            internal bool HasPresentationEventsInternal()
            {
                if(playingAsset==null)return false;
                object list=api.Notifies(playingAsset);
                return (list!=null&&api.NotifyCount(list)>0)||!api.SimpleSequenceType.IsInstanceOfType(playingAsset);
            }

            internal StudioActor(int slotIndex, Layout selected)
            {
                Slot=slotIndex;
                role=selected;
                CurrentLayout=selected;
                resource=api.ResourceSystem();
            }
            internal void Load(long now)
            {
                if(resource==null)throw new InvalidOperationException("STUDIO_NO_RESOURCE");
                studioApi.RequireOwned(role);
                Trace("STUDIO_LOAD slot="+Slot+" role="+role.Id+" mesh="+role.Mesh);
                mesh=new CrossLoad(crossApi.MeshType,role.Mesh);
                mesh.Start(crossApi,resource);
                if(role.Graph=="@Studio37"){
                    studioGraph=StudioGraphFor(role.Mesh);
                    if(studioGraph==null)throw new InvalidOperationException("STUDIO_GRAPH_MISSING");
                }
                var graphPath=studioGraph??role.Graph;
                if(graphPath.Length!=0){
                    graph=new CrossLoad(studioApi.ClassType,graphPath);
                    graph.Start(crossApi,resource,studioApi.LoadClass);
                }
                // A graphless target needs a single-node instance before retargeting.
                // Keep it hidden at frame zero. Only the requested track can reveal it.
                LoadMotion(studioGraph!=null?"N|S|"+role.Idle:graph==null&&role.Motion.StartsWith("X|"+role.Id+"\t",StringComparison.Ordinal)?"N|S|"+role.Idle:role.Motion,now);
            }

            private void CancelIncoming()
            {
                try { if(clip!=null)clip.Cancel(resource); }
                finally {
                    if(incoming!=null)incoming.Mesh.Cancel(resource);
                    clip=null;
                    incoming=null;
                }
            }

            private void LoadMotion(string command,long now)
            {
                CancelIncoming();
                if(Shown&&Position>=0&&CurrentLayout.Cue==0)seek=CurrentLayout.Seek;
                loadingSince=now;motion=command;Position=-1;
                if(command.StartsWith("X|",StringComparison.Ordinal)){
                    if(crossControl==null||crossControl(19,0)!=1)throw new InvalidOperationException("STUDIO_CROSS_UNAVAILABLE");
                    var a=command.Substring(2).Split('\t');
                    bool restricted=a[3].StartsWith("K|",StringComparison.Ordinal);
                    bool seq=restricted||a[3].StartsWith("S|",StringComparison.Ordinal);
                    int id=int.Parse(a[0]);string path=seq?a[3].Substring(2):a[3];
                    if(restricted&&(!api.CanValidateRestrictedIdle||!RestrictedIdles.Contains(path,id)))
                        throw new InvalidOperationException("STUDIO_RESTRICTED");
                    incoming=new CrossPlayback(resource,id,a[1],a[2],path,seq,restricted,1,now);
                    incoming.Mesh.Start(crossApi,resource);
                    clip=incoming.Animation;
                }else{
                    string path=command.Substring(2);
                    bool restricted=path.StartsWith("K|",StringComparison.Ordinal);
                    bool seq=restricted||path.StartsWith("S|",StringComparison.Ordinal);
                    if(seq)path=path.Substring(2);
                    if(restricted&&(!api.CanValidateRestrictedIdle||!RestrictedIdles.Contains(path,role.Id)))
                        throw new InvalidOperationException("STUDIO_RESTRICTED");
                    clip=new CrossLoad(seq?api.SimpleSequenceType:api.MontageType,path);
                }
                expectedPath=incoming==null?command.Substring(command.StartsWith("N|/",StringComparison.Ordinal)?2:4):incoming.Path;
                clip.Start(crossApi,resource);
            }

            private void Create()
            {
                studioApi.RequireOwned(role);
                object actor=api.NativeActor(player.Actor);
                owner=crossApi.SpawnOwner(actor);
                if(!ValidObject(owner))throw new InvalidOperationException("STUDIO_NO_OWNER");
                component=crossApi.ConfigureVisibleProp(owner,mesh.ReadyAsset);
                if(!ValidObject(component))throw new InvalidOperationException("STUDIO_NO_MESH");
                studioApi.Place(owner,actor,CurrentLayout,Slot);
                placed=CurrentLayout;
                placedUpdate=studioUpdate;
                renderer=studioApi.Render(owner,component,role.Id);
                anim=crossApi.PrepareStudio(component,graph==null?null:graph.ReadyAsset);
                if(graph!=null&&!ValidObject(anim))throw new InvalidOperationException("STUDIO_NO_ANIM_INSTANCE");
                slot=anim;
                if(graph!=null&&!(studioGraph??role.Graph).Contains("_LvA")){
                    var linked=studioApi.LinkedPhysics.Invoke(component,new[]{api.CreateName("ABP_Base")});
                    if(ValidObject(linked))slot=linked;
                }
                // The guest has no gameplay animation controller, player entity, team or ability state.
                presentation=new Player { Role=role.Id,Mesh=mesh.ReadyAsset,MeshPath=role.Mesh,
                    MeshComponent=component,Skeleton=api.MeshSkeleton(mesh.ReadyAsset) };
                presentation.SkeletonPath=api.SkeletonPathName(presentation.Skeleton);
                channels=ReadChannels(mesh.ReadyAsset);
                if(graph==null)Trace("STUDIO_TARGET slot="+Slot+" role="+role.Id+" instance="+(ValidObject(anim)?anim.GetType().Name:"none"));
                if(Slot<FirstActor&&channels!=null&&reportFaceSchema!=null){
                    string[] list=new string[channels.Count];channels.Keys.CopyTo(list,0);Array.Sort(list,StringComparer.Ordinal);
                    reportFaceSchema(-role.Id,Slot,buffers.Write(7,role.Mesh),buffers.Write(8,string.Join("\n",list)));
                }
                startFrame=crossApi.readPoseFrame(component);
            }

            private bool StartDonor(CrossPlayback b,object src,object model,object asset)
            {
                b.Owner=crossApi.SpawnOwner(api.NativeActor(player.Actor));
                if(!ValidObject(b.Owner))throw new InvalidOperationException("STUDIO_PROXY_OWNER");
                b.Proxy=crossApi.ConfigureOwner(b.Owner,src);
                string error;
                if(!ValidObject(b.Proxy))throw new InvalidOperationException("STUDIO_PROXY_MESH");
                var source=crossApi.ReadRig(b.Proxy,out error);
                var target=crossApi.ReadRig(component,out error);
                if(source==null||target==null)throw new InvalidOperationException("STUDIO_RIG");
                b.TargetEval=crossApi.AcquireTargetEval(component);
                b.SourceTipNames=source.TipNames;
                b.Length=Length;
                b.Ratio=target.Height/source.Height;
                b.Generation=PublishCross(source,src,b.Proxy,target,component,model);
                if(b.Generation<=0){
                    CloseSlot(Slot,"STUDIO_RIG_REJECT");
                    return false;
                }
                staleSince=0;
                b.Node=crossApi.StartAnimation(b.Proxy,asset,true,1);
                b.Asset=asset;b.SourceMesh=src;
                if(!ValidObject(b.Node))throw new InvalidOperationException("STUDIO_PROXY_PLAY");
                studioApi.Autonomous(b.Proxy);
                return true;
            }

            private void Play(long now)
            {
                pairController.OnActorSwitchingAction(Slot);
                ReleasePlayback(incoming == null ? 34 : 35);
                borrowed=incoming;
                incoming=null;
                object asset=clip.ReadyAsset,model=mesh.ReadyAsset;
                object src=borrowed==null?model:borrowed.Mesh.ReadyAsset;
                if(!ValidObject(asset)||!ValidObject(model)||!ValidObject(src)||!clip.Type.IsInstanceOfType(asset)||
                   !string.Equals(api.PathName(model),role.Mesh,StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException("STUDIO_ASSET_MISMATCH");
                var skeleton=api.MeshSkeleton(src);
                if(borrowed!=null&&!string.Equals(api.SkeletonPathName(skeleton),borrowed.Skeleton,StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException("STUDIO_SOURCE_MISMATCH");
                bool seq=clip.Type==api.SimpleSequenceType;
                if(seq&&!string.Equals(api.SequencePathName(asset),expectedPath,StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException("STUDIO_CLIP_MISMATCH");
                string invalid=!ValidSkeleton(skeleton)?"INVALID_SKELETON":
                    !SameObject(skeleton,api.AssetSkeleton(asset))?"SKELETON_MISMATCH":
                    seq&&api.ForcesFlight(asset)?"FORCED_FLIGHT":
                    !(api.SequenceLength(asset)>0)?"EMPTY_CLIP":null;
                if(invalid!=null){
                    if(Slot<FirstActor)throw new InvalidOperationException("STUDIO_INVALID_CLIP");
                    Trace("ACTOR_CLIP_REJECT slot="+Slot+" role="+role.Id+" reason="+invalid+" asset="+expectedPath);
                    CloseSlot(Slot,"STUDIO_INVALID_CLIP");
                    return;
                }
                string reject=ValidateProxyAnimation(asset,seq,borrowed!=null?borrowed.Restricted:motion.StartsWith("N|K|",StringComparison.Ordinal),
                    api.SkeletonPathName(skeleton),skeleton);
                if(reject!=null)throw new InvalidOperationException(reject);
                if(owner==null)Create();
                playingAsset=asset;refreshReported=false;
                Length=api.SequenceLength(asset);
                if(borrowed!=null){
                    if(ValidObject(montage)&&ValidObject(slot)){
                        api.Stop(slot,.12f,montage);
                        montage=null;
                    }else if(single)crossApi.Rate(component,0);
                    if(!StartDonor(borrowed,src,model,asset))return;
                }else if(studioGraph!=null&&!seq){
                    throw new InvalidOperationException("STUDIO_NATIVE_REQUIRES_SEQUENCE");
                }else if(!seq||graph==null){
                    anim=crossApi.StartAnimation(component,asset,true,!Shown&&motion!=DesiredMotion?0:1);
                    if(!ValidObject(anim))throw new InvalidOperationException("STUDIO_SINGLE_NODE");
                    single=true;montage=null;
                }else{
                    object prior=montage;
                    montage=api.PlayStudioLoop(slot,asset);
                    if(!ValidObject(montage))throw new InvalidOperationException("STUDIO_SLOT_FAILED");
                    api.SetNextSection(slot,"Default","Default",montage);
                    if(ValidObject(prior)&&!SameObject(prior,montage))api.Stop(slot,.36f,prior);
                }
                studioApi.Autonomous(component);
                media=borrowed;
                if(media==null){
                    media=new CrossPlayback(resource,role.Id,api.SkeletonPathName(skeleton),role.Mesh,
                        expectedPath,seq,motion.StartsWith("N|K|",StringComparison.Ordinal),1,now);
                    media.Asset=asset;
                    media.Proxy=component;
                    media.SourceMesh=model;
                    media.Length=Length;
                    media.Ratio=1;
                }
                media.StudioOwner=owner;
                lastProgress=lastPose=lastReport=playingSince=now;
                previousFrame=crossApi.readPoseFrame(component);
                previousTime=0;
                sampleCount=stillSamples=0;
                sampleAt=now+250;
                driveTime=paused=seekMedia=mediaDisabled=false;
                speed=1;Position=-1;clip=null;
                Trace("STUDIO_PLAY slot="+Slot+" role="+role.Id+" asset="+motion);
            }

            private OralControl oral;
            private FaceMaterial blush;
            private readonly TearPair[] tears=new TearPair[3];
            private float[] anchors;
            private void UpdateFaceEffects(long now)
            {
                if(CurrentLayout.TongueReach>0&&oral==null)oral=new OralControl();
                if(oral!=null){
                    oral.Update(component,mesh.ReadyAsset,CurrentLayout,now);
                    if(CurrentLayout.TongueReach==0)oral=null;
                }
                int mask=CurrentLayout.FaceEffects;
                if((mask&1)!=0){
                    if(blush==null)blush=new FaceMaterial();
                    blush.Tick(now,owner,component,resource,
                        "/Game/Aki/Sequence/Seq_Fx/DA_CheekColorChange_RunTime.DA_CheekColorChange_RunTime");
                }else if(blush!=null){blush.Clear(resource);blush=null;}
                for(int i=0;i<tears.Length;++i){
                    if(i==2?(mask&4)!=0&&CurrentLayout.TrailMotion:(mask&(2<<i))!=0){
                        bool motion=i==1&&CurrentLayout.TrailMotion;
                        if(tears[i]!=null&&tears[i].Dynamic!=motion){tears[i].Clear(resource);tears[i]=null;}
                        if(tears[i]==null){
                            if(anchors==null)anchors=TearFit(role.Mesh);
                            tears[i]=new TearPair(motion,i==2?DropPath(role.Mesh):null);
                        }
                        tears[i].Tick(now,owner,component,resource,anchors,i==1,CurrentLayout.TrailLength);
                    }else if(tears[i]!=null){tears[i].Clear(resource);tears[i]=null;}
                }
            }
            private void Face()
            {
                if(channels==null||!ValidObject(component))return;
                bool animValid=ValidObject(anim);
                if(expression!=CurrentLayout.Face){
                    expression=CurrentLayout.Face;
                    for(int i=0;i<count;++i)Write(names[i],0);
                    count=0;
                    if(expression.StartsWith("M|",StringComparison.Ordinal)&&expression!="M|CLEAR"){
                        int id;bool blink;Dictionary<string,bool> keys;
                        count=BuildRecipe(expression,channels,Capabilities(channels),out id,out blink,out keys);
                        Array.Copy(recipeMorphNames,names,count);Array.Copy(recipeMorphWeights,weights,count);
                    }

                }
                for(int i=0;i<count;++i){
                    if(animValid)api.SetAnimMorph(anim,names[i],weights[i]);
                    if(weights[i]>0f)api.SetMeshMorph(component,names[i],weights[i],true);
                }
            }
            private void Write(object name,float value)
            {
                if(ValidObject(anim))api.SetAnimMorph(anim,name,value);
                if(ValidObject(component))api.SetMeshMorph(component,name,value,true);
            }
            private void TickMedia(bool enabled)
            {
                if(mediaDisabled || !Shown || media==null || crossFxApi==null || Position<0 || DesiredMotion!=motion)return;
                bool inHand = pairController.InvolvedInHand(Slot, layouts[0]);
                // Independent actors also use Automatic for face control. Only automatic companions mute media.
                if((Slot<FirstActor && CurrentLayout.Automatic)||inHand||waiting||(!enabled && borrowed!=null && borrowed.Role!=role.Id)){
                    if(media.Fx!=null){ media.Fx.Dispose();media.Fx=null; }
                    return;
                }
                if(media.Fx==null){
                    media.Fx=crossFxApi.Acquire(media,presentation);
                }
                if(media.Fx==null)return;
                if(seekMedia){media.Fx.SeekStudio(Position);seekMedia=false;}
                media.Fx.Tick(Position,Length,paused,false,CurrentLayout.Rate);
            }

            private void SetTime(object proxy,float time)
            {
                if(proxy!=null)crossApi.Seek(proxy,time);
                else api.SetPosition(slot,montage,time);
            }

            private bool refreshReported;
            // Keep the normal engine clock while it advances. Correct only an observed stall.
            private float Advance(long now,object proxy,float position)
            {
                uint frame=crossApi.readPoseFrame(component);
                if(frame!=previousFrame){lastPose=now;previousFrame=frame;}
                if(paused || CurrentLayout.Paused || CurrentLayout.Seek!=seek || speed==0 || now<=lastProgress){
                    lastProgress=lastPose=now;
                    previousTime=position;
                    return position;
                }
                if(!driveTime && Math.Abs(position-previousTime)>.00001f)lastProgress=now;
                long interval=now-lastProgress;
                if(!driveTime && interval>=250){
                    driveTime=true;
                    Trace("STUDIO_CLOCK_STALL slot="+Slot+" role="+role.Id+" pos="+position+" frame="+frame);
                }
                if(driveTime){
                    position=(previousTime+Math.Min(interval,250)*.001f*speed)%Length;
                    SetTime(proxy,position);
                    lastProgress=now;
                }
                if(now-lastPose>=250){
                    studioApi.Refresh(component);
                    lastPose=now;
                    if(!refreshReported){
                        refreshReported=true;
                        Trace("STUDIO_POSE_REFRESH slot="+Slot+" role="+role.Id+" frame="+frame+" pos="+position);
                    }
                }
                previousTime=position;
                return position;
            }

            private void ObservePose(long now)
            {
                if(now<sampleAt || paused || !Ready)return;
                sampleAt=now+250;
                crossApi.StudioPose(component,poseSample);
                if(previousSample==null)previousSample=new float[poseSample.Length];
                float delta=0;
                for(int i=0;i<poseSample.Length;++i)
                    delta=Math.Max(delta,Math.Abs(poseSample[i]-previousSample[i]));
                Array.Copy(poseSample,previousSample,poseSample.Length);
                if(sampleCount++==0)return;
                stillSamples=delta<.00001f?stillSamples+1:0;
                // A long restricted idle can advance its montage without contributing to the slot.
                // Keep the visible graph (including hair/cloth) and feed it a separately evaluated pose.
                if(stillSamples==4 && borrowed==null && media.Restricted && graph!=null &&
                    crossControl!=null && crossControl(19,0)==1){
                    Trace("STUDIO_SLOT_STILL slot="+Slot+" role="+role.Id+" pos="+Position+" frame="+previousFrame);
                    borrowed=media;
                    if(!StartDonor(borrowed,mesh.ReadyAsset,mesh.ReadyAsset,playingAsset))return;
                    crossApi.Seek(borrowed.Proxy,Position);
                    crossApi.Rate(borrowed.Proxy,speed);
                    previousTime=Position;
                    lastProgress=playingSince=now;
                    driveTime=false;
                }
                if(now-lastReport>=1500 && (now-playingSince<5500 || delta==0)){
                    lastReport=now;
                    Trace("STUDIO_PROGRESS slot="+Slot+" role="+role.Id+" pos="+Position+" length="+Length+
                        " rate="+speed+" frame="+crossApi.readPoseFrame(component)+" delta="+delta+
                        " source="+media.SourceFrame+" driven="+driveTime);
                }
            }

            private void Timeline(long now)
            {
                object proxy=borrowed!=null?borrowed.Proxy:single?component:null;
                if(borrowed!=null&&(!ValidObject(borrowed.Owner)||!ValidObject(proxy)||!crossApi.PlaybackMatches(proxy,borrowed.Node,borrowed.Asset)))
                {
                    CloseSlot(Slot,"STUDIO_PROXY_LOST");
                    return;
                }
                float pos=Advance(now,proxy,proxy!=null?crossApi.GetPosition(proxy):api.GetPosition(slot,montage));
                if(borrowed!=null){
                    var b=borrowed;
                    if(b.TargetEval!=null)b.TargetEval.Maintain();
                    if(!paused)crossApi.Sample(b,true);
                    int status=guestControl(4,b.Generation);
                    if(status==4 && b.Written){
                        if(staleSince==0){
                            staleSince=now;
                            Trace("STUDIO_SOURCE_STALE slot="+Slot+" generation="+b.Generation+
                                " source="+b.SourceFrame+" proxy="+crossApi.readPoseFrame(proxy)+
                                " target="+previousFrame+" reject="+guestControl(12,b.Generation));
                            studioApi.Refresh(proxy);
                        }
                        if(now-staleSince<3000)return;
                    }
                    if(status<1 || status==4 || (status<3 && now-playingSince>3000)){
                        Trace("STUDIO_NO_RETARGET slot="+Slot+" generation="+b.Generation+" status="+status+
                            " source="+b.SourceFrame+" proxy="+crossApi.readPoseFrame(proxy)+
                            " target="+previousFrame+" reject="+guestControl(12,b.Generation));
                        CloseSlot(Slot,"STUDIO_NO_RETARGET");
                        return;
                    }
                    if(staleSince!=0 && status==3){
                        Trace("STUDIO_SOURCE_RESUMED slot="+Slot+" ms="+(now-staleSince));
                        staleSince=0;
                        driveTime=false;
                        lastProgress=now;
                    }
                    if(status<3)return;
                    if(!b.Written){
                        b.Written=true;
                        Trace("STUDIO_FIRST_WRITE slot="+Slot+" role="+role.Id+" source="+b.Role+" frame="+b.SourceFrame);
                        if(!CurrentLayout.Automatic&&crossFaceApi!=null)b.Face=new CrossFaceState(crossFaceApi,presentation,true);
                    }
                    if(b.Face!=null)b.Face.Sample(b.Node);
                }
                if(!Shown){
                    uint frame=crossApi.readPoseFrame(component);
                    if(frame!=startFrame){
                        startFrame=frame;
                        if(++warmFrames==1)studioApi.ResetCloth.Invoke(component,null);
                    }
                    if(warmFrames<5||now-playingSince<160||pos<=.08f){
                        if(now-playingSince>2500)CloseSlot(Slot,"NO_POSE");
                        return;
                    }
                    Layout master=layouts[0];
                    if(master!=null && pairController.TryEarlyPrepareHands(Slot,now,master)){
                        warmFrames=0;return;
                    }
                    if(master!=null && pairController.IsWaitingEarlyPrepare(Slot,master))return;
                    var linked=studioApi.LinkedPhysics.Invoke(component,new[]{api.CreateName("ABP_Phy")});
                    Trace("STUDIO_PHYSICS slot="+Slot+" linked="+ValidObject(linked));
                    crossApi.SetPropHidden(owner,false);Shown=true;
                    Trace("STUDIO_VISIBLE slot="+Slot+" role="+role.Id+" frames="+warmFrames+" ms="+(now-playingSince));
                }
                if(DesiredMotion!=motion)return;
                if(CurrentLayout.Cue==0){activeCue=0;waiting=false;}
                if(CurrentLayout.Cue!=0&&activeCue!=CurrentLayout.Cue){
                    // Motion loading can span several ticks. Start both tracks on the same update.
                    if(primarySeek!=CurrentLayout.MainSeek){Position=pos%Length;return;}
                    activeCue=CurrentLayout.Cue;
                    lead=CurrentLayout.Delay-CurrentLayout.MainTime;
                    waiting=lead>0;
                    lastCueTick=now;
                    Trace("STUDIO_DUET slot="+Slot+" cue="+activeCue+" delay="+CurrentLayout.Delay+" hold="+CurrentLayout.Paused);
                }
                if(CurrentLayout.Paused)lastCueTick=now;
                if(waiting&&!CurrentLayout.Paused){
                    lead-=Math.Max(0,now-lastCueTick)*.001f*CurrentLayout.Rate;
                    lastCueTick=now;
                    waiting=lead>0;
                }
                bool hold=CurrentLayout.Paused||waiting;
                if(CurrentLayout.Seek!=seek){
                    seek=CurrentLayout.Seek;
                    float requested=CurrentLayout.Cue!=0?CurrentLayout.Time%Length:CurrentLayout.Time;
                    if(CurrentLayout.Step!=0)requested+=CurrentLayout.Step*api.FrameInterval(playingAsset,requested);
                    pos=BoundTime(requested,Length);
                    SetTime(proxy,pos);
                    previousTime=pos;
                    stillSamples=0;
                    seekMedia=true;
                    if(borrowed!=null){
                        guestControl(3,borrowed.Generation);
                        borrowed.SourceFrame=0;
                        crossApi.Rate(proxy,0);paused=false;speed=0;
                        Position=pos;return;
                    }
                }
                if(paused!=hold||speed!=CurrentLayout.Rate){
                    speed=CurrentLayout.Rate;
                    if(proxy!=null){
                        crossApi.Rate(proxy,hold?0:speed);
                        if(borrowed!=null)guestControl(hold?2:3,borrowed.Generation);
                    }else{
                        crossApi.MontageRate.Invoke(slot,new object[]{montage,speed});
                        if(paused!=hold){
                            if(paused)api.Resume(slot,montage);else api.Pause(slot,montage);
                        }
                    }
                    if(Slot>=FirstActor && paused!=hold)
                        Trace("ACTOR_POSE slot="+Slot+" hold="+hold+" pos="+pos+" length="+Length);
                    paused=hold;
                }
                Position=pos%Length;
            }
            internal bool Away;
            internal bool PlacementSettled(int expected)
            {
                return placed!=null && placed.Placement>=expected && studioUpdate>placedUpdate;
            }

            internal void PublishLivePose()
            {
                if(placed==null)return;
                float side=0,forward=0,height=0,yaw=0;
                object playerActor=api.NativeActor(player.Actor);
                bool valid=Ready && ValidObject(owner) && ValidObject(component) && ValidObject(playerActor) &&
                    ValidObject(player.MeshComponent) && studioApi.RelativePose(playerActor,component,out side,out forward,out height,out yaw);
                studioLivePose(Slot,placed.Session,placed.Placement,side,forward,height,yaw,valid?1:0);
            }
            internal void OnPlayerMotion(bool walking)
            {
                if(walking&&!Away){
                    Trace("STUDIO_WAIT slot="+Slot+" role="+role.Id);
                    Away=true;
                }
                if(walking){activeCue=0;waiting=false;}
            }
            internal void Tick(long now,bool crossEffects)
            {
                if(owner!=null&&(!ValidObject(owner)||!ValidObject(component)||!ValidObject(renderer)||
                   (anim!=null&&(!ValidObject(anim)||!SameObject(anim,api.MeshAnimation(component)))))){
                    CloseSlot(Slot,"OWNER_LOST");return;
                }
                if(Shown&&motion!=DesiredMotion)LoadMotion(DesiredMotion,now);
                if(clip!=null){
                    if(mesh.Failed||(graph!=null&&graph.Failed)||clip.Failed||(incoming!=null&&incoming.Mesh.Failed)||now-loadingSince>LoadTimeoutMs){
                        CloseSlot(Slot,"LOAD_FAILED");return;
                    }
                    if(mesh.ReadyAsset==null||(graph!=null&&graph.ReadyAsset==null)||clip.ReadyAsset==null||
                       (incoming!=null&&incoming.Mesh.ReadyAsset==null)){
                        if(borrowed!=null && !paused && ValidObject(borrowed.Proxy))crossApi.Sample(borrowed,true);
                        return;
                    }
                    Play(now);
                    if(studios[Slot]!=this)return;
                    if(!Shown&&motion!=DesiredMotion){
                        LoadMotion(DesiredMotion,now);
                        return;
                    }
                }
                if(montage!=null&&borrowed==null&&(!ValidObject(montage)||!ValidObject(slot)||(!paused&&!api.IsPlaying(slot,montage)))){
                    CloseSlot(Slot,"PLAYBACK_STOPPED");return;
                }
                if(placed!=CurrentLayout){
                    if(placed.Placement!=CurrentLayout.Placement){
                        studioApi.Place(owner,api.NativeActor(player.Actor),CurrentLayout,Slot);
                        if(Away)Trace("STUDIO_RETURN slot="+Slot+" role="+role.Id);
                        Away=false;
                        placedUpdate=studioUpdate;
                        studioApi.ResetCloth.Invoke(component,null);
                        studioApi.Refresh(component);
                    }
                    placed=CurrentLayout;
                }
                Timeline(now);
                if(studios[Slot]!=this)return;
                Face();
                if(!Ready)return;
                if(Slot>=FirstActor)UpdateFaceEffects(now);
                ObservePose(now);
                if(studios[Slot]!=this)return;
                try { TickMedia(crossEffects); }
                catch(TargetInvocationException error){
                    Trace(Describe("STUDIO_MEDIA_FAILED",error));
                    if(media.Fx!=null)media.Fx.Dispose();
                    media.Fx=null;
                    mediaDisabled=true;
                }
            }
            private void ReleasePlayback(int operation)
            {
                var prior=media;media=null;
                try { if(prior!=null && prior.Fx!=null)prior.Fx.Dispose(); }
                finally { ReleaseBorrowed(operation); }
            }
            private void ReleaseBorrowed(int operation)
            {
                var b=borrowed;borrowed=null;
                if(b==null)return;
                if(b.Generation>0)guestControl(operation,b.Generation);
                try {
                    try { if(b.Face!=null)b.Face.Restore(); }
                    finally { if(b.TargetEval!=null)b.TargetEval.Restore(); }
                }
                finally {
                    try { b.Mesh.Cancel(resource); }
                    finally { crossApi.DestroyOwner(b.Owner,b.Proxy); }
                }
            }

            internal bool NativeGraph {get{return studioGraph!=null;}}
            private bool leased,disposeRequested;
            internal object[] AcquireStudioGraph()
            {
                if(studioGraph==null||leased||disposeRequested||!Ready||!ValidObject(owner)||!ValidObject(component)||
                   !ValidObject(anim)||!SameObject(anim,crossApi.CurrentStudioAnimation(component)))return null;
                object savedAnim=anim;
                var engine=api.MontageType.Assembly;
                var gameplay=engine.GetType("UnrealEngine.UGameplayStatics",true);
                var parameters=new[]{engine.GetType("UnrealEngine.UObject",true),typeof(int)};
                var pawn=gameplay.GetMethod("GetPlayerPawn",parameters);
                var controller=gameplay.GetMethod("GetPlayerController",parameters);
                if(pawn==null||controller==null)throw new MissingMethodException("Studio player context");
                var args=new object[]{owner,0};
                var objects=new[]{owner,component,MeshAsset,api.MeshSkeleton(MeshAsset),savedAnim,
                    pawn.Invoke(null,args),controller.Invoke(null,args)};
                var ids=new long[objects.Length];
                for(int k=0;k<objects.Length;k++){
                    if(!ValidObject(objects[k]))return null;
                    ids[k]=api.NativePointer(objects[k]).ToInt64();
                }
                var savedCast=AppDomain.CurrentDomain.GetData(StudioCastKey);
                Func<bool> current=delegate {
                    return leased&&!disposeRequested&&studios[Slot]==this&&
                        Object.ReferenceEquals(savedCast,AppDomain.CurrentDomain.GetData(StudioCastKey))&&
                        ValidObject(owner)&&ValidObject(component)&&ValidObject(savedAnim)&&
                        SameObject(savedAnim,crossApi.CurrentStudioAnimation(component));
                };
                Action release=delegate {
                    if(!leased)return;
                    leased=false;
                    if(disposeRequested)Dispose();
                };
                leased=true;
                return new object[]{RoleId,role.Mesh,ids,current,release};
            }

            internal void Dispose()
            {
                if(leased){disposeRequested=true;return;}
                try
                {
                    try {
                        try {
                            try { if(oral!=null)oral.Clear(); }
                            finally { if(blush!=null)blush.Clear(resource); }
                        }
                        finally {
                            try { if(tears[0]!=null)tears[0].Clear(resource); }
                            finally {
                                try { if(tears[1]!=null)tears[1].Clear(resource); }
                                finally { if(tears[2]!=null)tears[2].Clear(resource); }
                            }
                        }
                    } finally {
                        try { ReleasePlayback(7); }
                        finally { CancelIncoming(); }
                    }
                }
                finally
                {
                    try
                    {
                        try { if (graph != null) graph.Cancel(resource); }
                        finally { if (mesh != null) mesh.Cancel(resource); }
                    }
                    finally
                    {
                        try
                        {
                            if (ValidObject(slot) && ValidObject(montage)) api.Stop(slot, 0f, montage);
                        }
                        finally { crossApi.DestroyOwner(owner, null); }
                    }
                }
            }
        }

        // Manages physical multi-character interaction (2-actor pairs & 1..6-actor MMD ensembles),
        // mirror sync, and synchronized facial expressions.
        private sealed class StudioPairController
        {
            private const int MaxCast = 6;
            private int boundCount;
            private readonly int[] boundSlots = new int[] { -99, -99, -99, -99, -99, -99 };
            private readonly object[] castComp = new object[MaxCast];
            private readonly object[] castAnim = new object[MaxCast];
            private readonly Dictionary<string,object>[] castMap = new Dictionary<string,object>[MaxCast];
            private readonly CrossTargetEvalState[] castEval = new CrossTargetEvalState[MaxCast];
            private readonly int[] expectedPlacements = new int[MaxCast];
            private bool paired, failedPair;
            private int performanceKind;
            private CrossPlayback cradle;
            private object cradleResource;
            private bool handPlaced;
            private int movedSlot,expectedPlacement;
            private long handSince, handTick, firstHandSample;
            private int motionMicros;
            private float handTime, releaseTime = -1;
            private static readonly string[] expressionKeys={
                "Pupil_L","Pupil_R","Pupil_Up","Pupil_Down",
                "Pupil_Out_L","Pupil_In_L","Pupil_Up_L","Pupil_Down_L",
                "Pupil_In_R","Pupil_Out_R","Pupil_Up_R","Pupil_Down_R",
                "E_Close","E_Close_L","E_Close_R","E_Smile_L","E_Smile_R",
                "M_Smile_L","M_Smile_R","B_Up_Add","E_Stare","M_OpenSmall",
                "B_Anger","B_Down_Add","A","I","U","E","O",
                "B_Happy","B_Cheerful","M_Laugh","Pupil_Scale"};
            private static readonly string[] wwExpressionKeys={
                "M_Puff","M_Smile_L","M_Smile_R","M_OpenSmall","M_pout_Up","M_pout_Down","E_Close","E_Close_L","E_Close_R","E_Smile_L","E_Smile_R","B_Happy","B_Sad","B_Anger","P_Nose_Up","P_Nose_Down","P_M_jawLeft","P_M_jawRight","Pupil_Up","Pupil_Down","Pupil_L","Pupil_R","Pupil_Scale","M_Laugh","A","Aa","B_AH_L","B_AH_R","B_Anger_L","B_Anger_R","B_Cheerful","B_Cheerful_L","B_Cheerful_R","B_Down_Add","B_Down_Add_L","B_Down_Add_R","B_Flat","B_Flat_L","B_Flat_R","B_Happy_L","B_Happy_R","B_Inside_Add","B_Puzzled_L","B_Puzzled_R","B_Sad_L","B_Sad_R","B_Up_Add","B_Up_Add_L","B_Up_Add_R","C_Down_Face","C_M_Distant","C_Up_Face","C_ZL_Face","C_ZR_Face","E","E_Anger","E_Anger_L","E_Anger_R","E_Blephar","E_Blephar_L","E_Blephar_R","E_Focus","E_Insipid","E_Sad","E_Sad_L","E_Sad_R","E_Squint_L","E_Squint_R","E_Stare","E_Stare_L","E_Stare_R","I","L_B","L_B_U","L_F","L_F_U","L_K_01","L_P","L_UP","L_Up","L_Up_U","M_A","M_Anger","M_Close","M_Ennui_L","M_Ennui_R","M_Nutcracker","M_O","M_Scared","M_ScaredTooth","M_Scared_Down_L","M_Scared_Down_R","M_Scared_Up_L","M_Scared_Up_R","M_Squint_L","M_Squint_R","M_Trapezoid","M_meow_L","M_meow_R","O","P_M_Down_Add","P_M_Forward","P_M_LMove_Add","P_M_L_Add","P_M_MidPoint_Add","P_M_MidPoint_Down","P_M_MidPoint_Up","P_M_RMove_Add","P_M_R_Add","P_M_Scale_Add","P_M_Stretch_L","P_M_Stretch_R","P_M_UpDownView_Add","P_M_Up_Add","P_M_ZL_Add","P_M_ZR_Add","Pupil_Down_L","Pupil_Down_R","Pupil_In_L","Pupil_In_R","Pupil_Out_L","Pupil_Out_R","Pupil_Up_L","Pupil_Up_R","R_B","R_B_U","R_F","R_F_U","R_K_01","R_P","R_Up","R_Up_U","S_01","S_02","S_03","S_04","S_05","S_06","S_07","S_08","S_09","S_10","S_11","S_12","S_13","S_14","S_14_0","S_15","S_16","S_17","S_18","S_19","S_20","S_21","S_22","S_23","S_24","S_25","S_26","S_27","S_28","S_29","S_30","S_31","S_32","S_33","S_34","S_35","S_36","S_37","S_38","S_39","S_40","S_41","S_42","S_43","S_44","S_45","U","UTooth"};
            private static readonly byte[] wwExpressionGroups={
                2,2,2,2,2,2,1,1,1,1,1,3,3,3,2,2,2,2,0,0,0,0,0,2,2,2,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,2,2,2,2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,0,0,0,0,0,0,0,0,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2};
            private readonly object[] activeV2Names=new object[MaxCast*wwExpressionKeys.Length];
            private readonly float[] beforeV2=new float[MaxCast*wwExpressionKeys.Length];
            private readonly object[] activeNames=new object[MaxCast*expressionKeys.Length];
            private readonly float[] beforeExpression=new float[MaxCast*expressionKeys.Length];
            private readonly string[] manualFace=new string[MaxCast];
            private readonly bool[] manualGroup=new bool[MaxCast*4];
            private readonly float[] lastBlinkClock=new float[]{-1f,-1f,-1f,-1f,-1f,-1f};
            private readonly float[] autoBlinkStart=new float[]{-1f,-1f,-1f,-1f,-1f,-1f};
            private readonly bool[] mirrorBound = new bool[MaxStudios];
            private readonly bool[] mirrorFailed = new bool[MaxStudios];
            private readonly object[] mirrorComp = new object[MaxStudios];
            private readonly CrossTargetEvalState[] mirrorEval = new CrossTargetEvalState[MaxStudios];

            private bool BoundContains(int slot)
            {
                for(int k=0;k<boundCount;++k)if(boundSlots[k]==slot)return true;
                return false;
            }
            private bool BoundContainsMesh(object mesh)
            {
                for(int k=0;k<boundCount;++k)if(SameObject(mesh,castComp[k]))return true;
                return false;
            }
            private bool MatchesBound(Layout master)
            {
                if(master==null||boundCount!=master.CastCount)return false;
                for(int k=0;k<boundCount;++k)if(boundSlots[k]!=master.CastSlot(k))return false;
                return true;
            }

            internal CrossTargetEvalState Evaluation(object target)
            {
                if(target==null)return null;
                for(int k=0;k<boundCount;++k)
                    if(ReferenceEquals(target,castComp[k])&&castEval[k]!=null)return castEval[k];
                for(int i=0;i<MaxStudios;++i)
                    if(ReferenceEquals(target,mirrorComp[i])&&mirrorEval[i]!=null)return mirrorEval[i];
                return null;
            }

            internal bool InvolvedInHand(int slot, Layout master)
            {
                return master!=null && master.CastContains(slot);
            }

            internal void OnActorSwitchingAction(int slot)
            {
                if(paired && BoundContains(slot)) guestControl(41,0);
                if(slot>=0&&slot<MaxStudios) mirrorFailed[slot]=false;
            }

            internal void OnSlotClosed(int slot)
            {
                ClearMirrorSlot(slot);
                if(BoundContains(slot)) StopPair();
            }

            internal void ClearMirrorSlot(int slot)
            {
                if(slot<0||slot>=MaxStudios)return;
                bool wasBound=mirrorBound[slot];
                mirrorBound[slot]=false;
                mirrorFailed[slot]=false;
                mirrorComp[slot]=null;
                var eval=mirrorEval[slot];
                mirrorEval[slot]=null;
                if(wasBound && guestControl!=null) guestControl(42,slot);
                if(eval!=null) eval.Restore();
            }

            internal void ClearMirrors()
            {
                for(int i=0;i<MaxStudios;++i) ClearMirrorSlot(i);
            }

            internal void OnPlayerMotion(Layout master, bool walking, bool interruptHand)
            {
                if(master==null)return;
                bool playerInvolved = master.CastContains(-1) || BoundContains(-1);
                if(!playerInvolved)return;
                if((walking||interruptHand) && master.Hand!=0){
                    EndHands(master, walking?"HAND_DONE":"HAND_LOST");
                }else if(walking && (paired||failedPair)) StopPair();
            }

            private static bool Resolve(int actorId, bool allowUnshown,
                out object meshComp, out object meshAsset, out object animInst,
                out Dictionary<string,object> faceMap, out CrossPlayback activeCross)
            {
                meshComp = meshAsset = animInst = null;
                faceMap = null;
                activeCross = null;
                if(actorId==-1){
                    if(!ValidObject(player.MeshComponent)||!ValidObject(player.Mesh))return false;
                    meshComp=player.MeshComponent;
                    meshAsset=player.Mesh;
                    animInst=player.Animation;
                    faceMap=morphNames;
                    activeCross=cross;
                    return true;
                }
                if(actorId<0||actorId>=MaxStudios)return false;
                StudioActor st=studios[actorId];
                if(st==null||(!allowUnshown&&!st.Ready)||!ValidObject(st.Component)||!ValidObject(st.MeshAsset))return false;
                meshComp=st.Component;
                meshAsset=st.MeshAsset;
                animInst=st.AnimInstance;
                faceMap=st.FaceChannels;
                activeCross=st.Borrowed;
                return true;
            }

            internal bool TryEarlyPrepareHands(int slot, long now, Layout master)
            {
                if(master.Hand==0||master.Hand==3||handPlaced||failedPair)return false;
                if(!master.CastContains(slot))return false;
                PrepareHands(now, master, true);
                return handPlaced;
            }

            internal bool IsWaitingEarlyPrepare(int slot, Layout master)
            {
                if(master.Hand==0||master.Hand==3||handPlaced||failedPair)return false;
                if(!master.CastContains(slot))return false;
                return studioReasons[0]=="HAND_PREPARE";
            }

            private void ReleaseCradle()
            {
                var b=cradle; cradle=null;
                object res=cradleResource; cradleResource=null;
                if(b==null)return;
                try { if(res!=null)b.Mesh.Cancel(res); }
                finally {
                    try { if(res!=null)b.Animation.Cancel(res); }
                    finally { crossApi.DestroyOwner(b.Owner,b.Proxy); }
                }
            }

            private object stagePawn, stageMesh;
            private PropertyInfo pawnHidden, meshHidden, meshVisible;
            private bool hadHiddenPawn,hadHiddenMesh,hadVisibleMesh;
            private IntPtr pawnAddress,meshAddress;
            private void HideSpectator()
            {
                object actor=api.NativeActor(player.Actor),mesh=player.MeshComponent;
                if(!ValidObject(actor)||!ValidObject(mesh)||BoundContainsMesh(mesh))return;
                if(stagePawn!=null)return;
                pawnHidden=actor.GetType().GetProperty("bHidden");
                meshVisible=mesh.GetType().GetProperty("bVisible");
                meshHidden=mesh.GetType().GetProperty("bHiddenInGame");
                if(pawnHidden==null||meshHidden==null||meshVisible==null){Trace("DUET_VISIBILITY_UNAVAILABLE");return;}
                hadHiddenPawn=(bool)pawnHidden.GetValue(actor,null);
                hadHiddenMesh=(bool)meshHidden.GetValue(mesh,null);
                hadVisibleMesh=(bool)meshVisible.GetValue(mesh,null);
                pawnAddress=api.NativePointer(actor);
                meshAddress=api.NativePointer(mesh);
                stagePawn=actor;stageMesh=mesh;
                crossApi.SetPropHidden(actor,true);
                crossApi.SetStageVisibility(mesh,false,true);
                Trace("DUET_HIDE spectator role="+player.Role);
            }
            private void RestoreSpectator()
            {
                if(stagePawn==null)return;
                if(ValidObject(stageMesh)&&api.NativePointer(stageMesh)==meshAddress)
                    crossApi.SetStageVisibility(stageMesh,hadVisibleMesh,hadHiddenMesh);
                if(ValidObject(stagePawn)&&api.NativePointer(stagePawn)==pawnAddress)
                    crossApi.SetPropHidden(stagePawn,hadHiddenPawn);
                stagePawn=stageMesh=null;
                Trace("DUET_RESTORE spectator");
            }
            private object busName;
            private float savedMusic;
            private bool usingTrack;
            private bool ReadMusic(out float value)
            {
                var request=new object[]{null,0,studioApi.globalMusic,0f,studioApi.globalMusic,null,busName};
                studioApi.musicRead.Invoke(null,request);
                value=(float)request[3];
                return (request[4].Equals(studioApi.globalMusic)||Convert.ToInt32(request[4])==0)&&value>=0&&value<=100;
            }
            private void MuteMusic()
            {
                if(studioApi.musicRead==null||studioApi.musicWrite==null){Trace("DUET_BGM unavailable");return;}
                busName=api.CreateName("volume_music");
                float initial;
                if(!ReadMusic(out initial)||initial==0){Trace("DUET_BGM unchanged");return;}
                savedMusic=initial;
                studioApi.musicWrite.Invoke(null,new object[]{null,0f,0,null,busName});
                Trace("DUET_BGM muted from="+initial);
            }
            private void RestoreMusic()
            {
                if(savedMusic<=0)return;
                float current;
                if(ReadMusic(out current)&&current>0)Trace("DUET_BGM external change");
                else{
                    studioApi.musicWrite.Invoke(null,new object[]{null,savedMusic,150,null,busName});
                    Trace("DUET_BGM restored="+savedMusic);
                }
                savedMusic=0;
            }
            private long clothReport;
            private static readonly string[] clothChannels={
                "Kawaii_alpha_S01","Kawaii_alpha_S02","Kawaii_alpha_S03","Kawaii_alpha_S04",
                "Kawaii_alpha_S05","Kawaii_alpha_S06","Kawaii_alpha_S07","Kawaii_alpha_S08",
                "Kawaii_alpha_chazhi","Kawaii_alpha_jianxin"};
            private static void CurveStatus(object instance,int side,string kind)
            {
                if(!ValidObject(instance)){
                    Trace("DUET_GRAPH side="+side+" kind="+kind+" unavailable");return;
                }
                var values=new string[clothChannels.Length];
                for(int i=0;i<values.Length;i++){
                    var name=api.CreateName(clothChannels[i]);
                    float value=(float)crossPhysicsApi.Curve.Invoke(instance,new[]{name});
                    values[i]=value.ToString("0.###",CultureInfo.InvariantCulture);
                }
                Trace("DUET_GRAPH side="+side+" kind="+kind+" class="+api.NativeClassPath(instance)+
                    " S01_S08_chazhi_jianxin="+string.Join(",",values));
            }
            private static void ClothStatus(object mesh,int side)
            {
                var c=crossPhysicsApi;
                if(c==null||!ValidObject(mesh))return;
                var main=crossApi.CurrentStudioAnimation(mesh);
                var linked=studioApi.LinkedPhysics.Invoke(mesh,new[]{api.CreateName("ABP_Phy")});
                var post=c.PostInstance.Invoke(mesh,null);
                CurveStatus(main,side,"main");
                CurveStatus(linked,side,"linked");
                CurveStatus(post,side,"post");
                Trace("DUET_CLOTH side="+side+" poseFrame="+crossApi.readPoseFrame(mesh)+" post="+ValidObject(c.PostInstance.Invoke(mesh,null))+
                    " postDisabled="+c.PostDisabled.Invoke(mesh,null)+" kuro="+c.KuroCloth.GetValue(mesh,null)+
                    " disabled="+c.ClothDisabled.GetValue(mesh,null)+" suspended="+c.Suspended.Invoke(mesh,null)+
                    " blend="+c.ClothWeight.GetValue(mesh,null));
            }
            internal void StopPair()
            {
                usingTrack=false;
                try { try { RestoreMusic(); } finally { RestoreSpectator(); } }
                finally { ReleasePair(); }
            }
            private Func<int,object[]> publishedCast;
            private void ReleasePair()
            {
                if(publishedCast!=null&&Object.ReferenceEquals(AppDomain.CurrentDomain.GetData(StudioCastKey),publishedCast))
                    AppDomain.CurrentDomain.SetData(StudioCastKey,null);
                publishedCast=null;
                try { ReleaseCradle(); }
                finally {
                    if(paired)guestControl(40,0);
                    for(int k=0;k<MaxCast;++k){
                        var ev=castEval[k];
                        castEval[k]=null;
                        if(ev!=null){try { ev.Restore(); } catch {}}
                    }
                }
                ClearEyes();
                for(int k=0;k<MaxCast;++k){
                    castComp[k]=castAnim[k]=null;
                    castMap[k]=null;
                    boundSlots[k]=-99;
                    expectedPlacements[k]=0;
                }
                boundCount=0;
                if(studioReasons[0]=="PAIR_UNAVAILABLE")studioReasons[0]="";
                paired=failedPair=false;
                handPlaced=false;
                handTick=handSince=firstHandSample=0;
                handTime=0;releaseTime=-1;

            }

            private void EndHands(Layout master, string reason)
            {
                Trace("STUDIO_"+(master!=null?master.ActionName:"HAND")+"_END "+reason+" time="+handTime+" release="+releaseTime);
                StopPair();
                studioReasons[0]=reason;
            }

            internal void Tick(long now, Layout master)
            {
                int aId=master.PairA, bId=master.PairB;
                if((paired||failedPair) && !MatchesBound(master)) StopPair();

                if(master.Hand!=0){
                    if(aId<FirstActor)ClearMirrors();
                    if(aId==bId&&!master.SoloDance&&master.EnsembleSlots==null){ if(paired||failedPair)StopPair(); return; }
                    if(master.Hand==3&&!handPlaced){EndHands(master,"HAND_DONE");return;}
                    if(!handPlaced&&!failedPair)PrepareHands(now,master,false);
                    else if(handPlaced)UpdateHands(now,master);
                    return;
                }
                if(studioReasons[0]=="HAND_DONE")studioReasons[0]="";
                handSince=0;
                if(paired||failedPair)StopPair();
                UpdateRigBindings(0,FirstActor);
            }

            private static int PublishMirror(int slot, CrossRigData target, object targetMeshAsset, object targetComponent)
            {
                if(mirrorBegin==null || target==null)return 0;
                GCHandle t=GCHandle.Alloc(target.Words,GCHandleType.Pinned);
                try{
                    IntPtr tp=t.AddrOfPinnedObject();
                    int stride=CrossBindings.BoneNames.Length*sizeof(int);
                    return mirrorBegin(slot,api.NativePointer(targetComponent),api.NativePointer(targetMeshAsset),
                        target.Count,tp,IntPtr.Add(tp,stride),IntPtr.Add(tp,stride*2),
                        IntPtr.Add(tp,stride*14),target.UpperNeck);
                }finally{t.Free();}
            }

            internal void UpdateRigBindings(int first,int end,Layout cast=null)
            {
                bool editing=first==FirstActor;
                for(int slot=first;slot<end;++slot){
                    if(InvolvedInHand(slot,cast)){ClearMirrorSlot(slot);continue;}
                    Layout lo=layouts[slot];
                    StudioActor sb=studios[slot];
                    if(lo!=null && (editing?lo.BoneEdit:lo.Mirror) && sb!=null && sb.Ready){
                        bool canMirror=editing||!sb.MediaDisabled && (sb.Media!=null && sb.Media.Fx!=null
                            ? !sb.Media.Fx.RequiresOriginalSide : !sb.HasPresentationEventsInternal());
                        if(!canMirror){
                            if(studioReasons[slot]!="PAIR_PROPS"){
                                Trace("STUDIO_MIRROR_KEEP_PROPS slot="+slot+" role="+sb.RoleId+" asset="+sb.ExpectedPath);
                                studioReasons[slot]="PAIR_PROPS";
                            }
                            ClearMirrorSlot(slot);
                            continue;
                        }
                        if(studioReasons[slot]=="PAIR_PROPS")studioReasons[slot]="";
                        if(mirrorBound[slot] && ReferenceEquals(mirrorComp[slot],sb.Component)){
                            if(mirrorEval[slot]!=null)mirrorEval[slot].Maintain();
                            continue;
                        }
                        if(mirrorFailed[slot])continue;
                        ClearMirrorSlot(slot);
                        if(mirrorBegin==null)continue;
                        int hook=crossControl(19,0);
                        if(hook==0)continue;
                        string error;
                        var rig=crossApi.ReadRig(sb.Component,out error);
                        if(hook!=1||rig==null||PublishMirror(slot,rig,sb.MeshAsset,sb.Component)!=1){
                            mirrorFailed[slot]=true;
                            studioReasons[slot]="PAIR_UNAVAILABLE";
                            Trace((editing?"ACTOR_BONES_UNAVAILABLE slot=":"STUDIO_MIRROR_UNAVAILABLE slot=")+slot+" hook="+hook+" "+error);
                            continue;
                        }
                        mirrorComp[slot]=sb.Component;
                        mirrorBound[slot]=true;
                        var cr=sb.Borrowed;
                        mirrorEval[slot]=cr!=null&&cr.TargetEval!=null?cr.TargetEval.Share():crossApi.AcquireTargetEval(sb.Component);
                        if(studioReasons[slot]=="PAIR_UNAVAILABLE")studioReasons[slot]="";
                        Trace((editing?"ACTOR_BONES_READY slot=":"STUDIO_MIRROR_READY slot=")+slot+" role="+sb.RoleId);
                    }else{
                        if(studioReasons[slot]=="PAIR_PROPS"||studioReasons[slot]=="PAIR_UNAVAILABLE")studioReasons[slot]="";
                        ClearMirrorSlot(slot);
                    }
                }
            }

            private bool BindPair(Layout master, bool allowUnshown)
            {
                int count=master.CastCount;
                if(count<1||count>MaxCast)return false;
                var mc=new object[count];
                var ma=new object[count];
                var an=new object[count];
                var mp=new Dictionary<string,object>[count];
                var cr=new CrossPlayback[count];
                for(int k=0;k<count;++k){
                    if(!Resolve(master.CastSlot(k),allowUnshown,out mc[k],out ma[k],out an[k],out mp[k],out cr[k]))return false;
                }

                if(!paired){
                    int hook=crossControl(19,0);
                    if(hook==0)return false;
                    string error;
                    var rig0=crossApi.ReadRig(mc[0],out error);
                    var rig1=count==1?rig0:crossApi.ReadRig(mc[1],out error);
                    object mc1=count==1?mc[0]:mc[1];
                    object ma1=count==1?ma[0]:ma[1];
                    if(hook!=1||PublishCross(rig0,ma[0],mc[0],rig1,mc1,ma1,pairBegin)!=1){
                        failedPair=true;studioReasons[0]="PAIR_UNAVAILABLE";
                        Trace("STUDIO_PAIR_UNAVAILABLE a="+master.PairA+" b="+master.PairB+" hook="+hook+" "+error);return false;
                    }
                    for(int k=2;k<count;++k){
                        var rigK=crossApi.ReadRig(mc[k],out error);
                        if(rigK==null||PublishMirror(100+k,rigK,ma[k],mc[k])!=1){
                            guestControl(40,0);
                            failedPair=true;studioReasons[0]="PAIR_UNAVAILABLE";
                            Trace("STUDIO_ENSEMBLE_UNAVAILABLE idx="+k+" slot="+master.CastSlot(k)+" "+error);return false;
                        }
                    }
                    boundCount=count;
                    for(int k=0;k<count;++k){
                        boundSlots[k]=master.CastSlot(k);
                        castComp[k]=mc[k];
                        castAnim[k]=an[k];
                        castMap[k]=mp[k];
                        castEval[k]=cr[k]!=null&&cr[k].TargetEval!=null?cr[k].TargetEval.Share():crossApi.AcquireTargetEval(mc[k]);
                    }
                    paired=true;
                    Trace("STUDIO_PAIR_READY count="+count+" a="+master.PairA+" b="+master.PairB);
                }
                for(int k=0;k<boundCount;++k)if(castEval[k]!=null)castEval[k].Maintain();
                return true;
            }

            private bool PrepareCradle(long now, Layout master, object meshA)
            {
                if(cradle==null){
                    cradleResource=api.ResourceSystem();
                    if(cradleResource==null){EndHands(master,"HAND_LOST");return false;}
                    bool male=api.PathName(meshA).IndexOf("/Male",StringComparison.OrdinalIgnoreCase)>=0;
                    string actor=male?"MaleM/Nanzhu":"FemaleM/Nvzhu";
                    string key=male?"R2T1PlayerMaleMd10011":"R2T1PlayerFemaleMd10011";
                    string root="/Game/Aki/Character/Role/"+actor+"/"+key+"/Model/"+key;
                    string path="/Game/Aki/Sequence/SequenceAnim/DialogAnim/"+actor+"/Body/Dongbu/GongzhuBao01_Loop.GongzhuBao01_Loop";
                    cradle=new CrossPlayback(cradleResource,male?1309:1310,root+"_Skeleton."+key+"_Skeleton",
                        root+"."+key,path,true,false,1,now);
                    cradle.Mesh.Start(crossApi,cradleResource);
                    cradle.Animation.Start(crossApi,cradleResource);
                }
                var b=cradle;
                if(b.Mesh.Failed||b.Animation.Failed){
                    Trace("STUDIO_CARRY_LOAD_FAILED "+b.Path);
                    EndHands(master,"HAND_LOST");return false;
                }
                var src=b.Mesh.ReadyAsset;
                var asset=b.Animation.ReadyAsset;
                if(src==null||asset==null)return false;
                if(b.Proxy==null){
                    var skeleton=api.MeshSkeleton(src);
                    if(!ValidSkeleton(skeleton)||!SameObject(skeleton,api.AssetSkeleton(asset))||
                       !string.Equals(api.SkeletonPathName(skeleton),b.Skeleton,StringComparison.OrdinalIgnoreCase)||
                       !string.Equals(api.SequencePathName(asset),b.Path,StringComparison.OrdinalIgnoreCase)||
                       api.ForcesFlight(asset)||!(api.SequenceLength(asset)>0)||
                       ValidateProxyAnimation(asset,true,false,b.Skeleton,skeleton)!=null){
                        Trace("STUDIO_CARRY_CLIP_REJECT "+b.Path);
                        EndHands(master,"HAND_LOST");return false;
                    }
                    b.Owner=crossApi.SpawnOwner(api.NativeActor(player.Actor));
                    if(!ValidObject(b.Owner)){EndHands(master,"HAND_LOST");return false;}
                    b.Proxy=crossApi.ConfigureOwner(b.Owner,src);
                    if(!ValidObject(b.Proxy)){EndHands(master,"HAND_LOST");return false;}
                    string error;
                    var rig=crossApi.ReadRig(b.Proxy,out error);
                    if(rig==null){Trace("STUDIO_CARRY_RIG "+error);EndHands(master,"HAND_LOST");return false;}
                    Buffer.BlockCopy(rig.Words,CrossBindings.BoneNames.Length*2*sizeof(int),
                        b.SamplePose,24*12*sizeof(float),24*12*sizeof(float));
                    b.Asset=asset;b.Length=api.SequenceLength(asset);
                    b.Node=crossApi.StartAnimation(b.Proxy,asset,true,0);
                    if(!ValidObject(b.Node)){EndHands(master,"HAND_LOST");return false;}
                    studioApi.Autonomous(b.Proxy);
                    b.SourceFrame=crossApi.readPoseFrame(b.Proxy);
                    Trace("STUDIO_CARRY_SOURCE "+b.Path+" length="+b.Length);
                    return false;
                }
                if(!ValidObject(b.Proxy)||!crossApi.PlaybackMatches(b.Proxy,b.Node,b.Asset)){
                    EndHands(master,"HAND_LOST");return false;
                }
                return crossApi.SampleCradle(b);
            }

            private int PublishHands(Layout master, ref HandWorld a, ref HandWorld b)
            {
                if(master.Kind!=2)
                    return handFrame(ref a,ref b,handTime,releaseTime,master.Session,master.Kind,IntPtr.Zero);
                if(cradle==null||!ValidObject(cradle.Proxy)||!crossApi.PlaybackMatches(cradle.Proxy,cradle.Node,cradle.Asset))return -1;
                if(master.Hand==1){
                    if(crossApi.readPoseFrame(cradle.Proxy)!=cradle.SourceFrame&&!crossApi.SampleCradle(cradle))return -1;
                    crossApi.Seek(cradle.Proxy,handTime%cradle.Length);
                }
                var pose=GCHandle.Alloc(cradle.SamplePose,GCHandleType.Pinned);
                try { return handFrame(ref a,ref b,handTime,releaseTime,master.Session,master.Kind,pose.AddrOfPinnedObject()); }
                finally { pose.Free(); }
            }

            private void PrepareHands(long now, Layout master, bool allowUnshown)
            {
                if(handSince==0){handSince=now;studioReasons[0]="HAND_PREPARE";}
                if(softApi==null||now-handSince>2400){EndHands(master,"HAND_LOST");return;}
                if(!BindPair(master,allowUnshown))return;
                int count=master.CastCount;
                var mc=new object[count];
                var ma=new object[count];
                object an;Dictionary<string,object> mp;CrossPlayback cr;
                for(int k=0;k<count;++k){
                    if(!Resolve(master.CastSlot(k),allowUnshown,out mc[k],out ma[k],out an,out mp,out cr))return;
                }
                if(master.Kind==2 && !PrepareCradle(now,master,ma[0]))return;
                int moved=master.PairB>=0?master.PairB:master.PairA;
                int expected=studios[moved].CurrentLayout.Placement+1;
                for(int k=1;k<count;++k){
                    int sk=master.CastSlot(k);
                    expectedPlacements[k]=sk>=0&&sk<MaxStudios&&studios[sk]!=null?studios[sk].CurrentLayout.Placement+1:0;
                }
                guestControl(41,0);
                ClearEyes();
                var a=softApi.ReadHandWorld(mc[0]);
                var b=count==1?a:softApi.ReadHandWorld(mc[1]);
                if(ensembleWorld!=null){
                    for(int k=2;k<count;++k){
                        var wk=softApi.ReadHandWorld(mc[k]);
                        ensembleWorld(k,ref wk);
                    }
                }
                int side=handFrame(ref a,ref b,-1,-1,master.Session,master.Kind,IntPtr.Zero);
                if(side<=0){EndHands(master,"HAND_RANGE");return;}
                movedSlot=moved;
                expectedPlacement=expected;
                handPlaced=true;
                if(master.Kind==11&&count>=1&&count<=MaxCast){
                    var nativeActors=new List<StudioActor>();
                    for(int k=0;k<count;++k){
                        int sk=master.CastSlot(k);
                        if(sk>=FirstActor&&sk<MaxStudios&&studios[sk]!=null&&studios[sk].NativeGraph)
                            nativeActors.Add(studios[sk]);
                    }
                    if(nativeActors.Count>0){
                        publishedCast=delegate(int roleIndex){
                            if(!paired||!handPlaced||roleIndex<0||roleIndex>=nativeActors.Count)return null;
                            return nativeActors[roleIndex].AcquireStudioGraph();
                        };
                        AppDomain.CurrentDomain.SetData(StudioCastKey,publishedCast);
                    }
                }
                Trace("STUDIO_"+master.ActionName+(master.Kind==0?"_PLACE side=":"_PLACE forward=")+side*(master.Kind==3?-.01f:.01f)+
                    " count="+count+" pair="+master.PairA+"->"+master.PairB);
            }

            private void UpdateHands(long now, Layout master)
            {
                int count=master.CastCount;
                if(handTick==0){
                    var moved=studios[movedSlot];
                    if(moved==null || now-handSince>2400){EndHands(master,"HAND_LOST");return;}
                    if(!moved.PlacementSettled(expectedPlacement))return;
                    for(int k=2;k<count;++k){
                        int sk=master.CastSlot(k);
                        var mk=sk>=0&&sk<MaxStudios?studios[sk]:null;
                        if(mk==null){EndHands(master,"HAND_LOST");return;}
                        if(expectedPlacements[k]>0&&!mk.PlacementSettled(expectedPlacements[k]))return;
                    }
                }
                var mc=new object[count];
                object ma,an;Dictionary<string,object> mp;CrossPlayback cr;
                for(int k=0;k<count;++k){
                    if(!Resolve(master.CastSlot(k),false,out mc[k],out ma,out an,out mp,out cr)){
                        if(handTick!=0)EndHands(master,"HAND_LOST");
                        return;
                    }
                }
                if(!BindPair(master,false)){
                    EndHands(master,"HAND_LOST");return;
                }
                for(int k=0;k<count;++k){
                    if(!SameObject(castComp[k],mc[k])){EndHands(master,"HAND_LOST");return;}
                }
                bool playerInvolved = master.CastContains(-1);
                if(playerInvolved && handTick!=0 && (pending!=null||activeMontage!=null||cross!=null)){
                    EndHands(master,"HAND_LOST");return;
                }
                var worlds=new HandWorld[count];
                for(int k=0;k<count;++k)worlds[k]=softApi.ReadHandWorld(mc[k]);
                // Subtract in double precision before passing relative positions to the render camera.
                var origin=master.PairA==-1?worlds[0]:(master.PairB==-1&&count>=2)?worlds[1]:softApi.ReadHandWorld(player.MeshComponent);
                for(int k=0;k<count;++k){
                    worlds[k].X-=origin.X;worlds[k].Y-=origin.Y;worlds[k].Z-=origin.Z;
                }
                var a=worlds[0];
                var b=count==1?worlds[0]:worlds[1];
                if(ensembleWorld!=null){
                    for(int k=2;k<count;++k)ensembleWorld(k,ref worlds[k]);
                }
                int stamp=guestControl(44,0);
                int elapsed=unchecked(stamp-motionMicros)&0x7fffffff;
                float dt=handTick==0?0:Math.Min(80000,elapsed)*.000001f;
                dt*=master.InteractionRate;
                float stopAt=master.Kind==6?1.43f:master.Kind==9?2.87f:master.Kind==10?17.73f:float.PositiveInfinity;
                if(master.Hand==3||(master.Kind>=9&&releaseTime>=0)||(master.Hand==1&&handTime>=stopAt))
                    releaseTime=releaseTime<0?0:releaseTime+dt;
                else if(master.Hand==1)handTime+=dt;
                if(releaseTime>=master.ReleaseEnd){EndHands(master,"HAND_DONE");return;}
                if(firstHandSample==0)firstHandSample=now;
                int result=PublishHands(master,ref a,ref b);
                if(master.Kind==11 && result==2){EndHands(master,"HAND_DONE");return;}
                if(result<0){
                    if(result==-2 && handTick==0 && handTime==0 && now-firstHandSample<250)return;
                    Trace("STUDIO_"+master.ActionName+"_FRAME_FAILED result="+result+" pair="+master.PairA+"->"+master.PairB+" time="+handTime);
                    EndHands(master,result==-2?"HAND_RANGE":"HAND_LOST");return;
                }
                performanceKind=master.Kind;
                const long neutral=2048L;
                guestControl(41,neutral|(neutral<<12)|(neutral<<24)|(neutral<<36)|(1L<<49));
                if(result==0||(playerInvolved&&(pending!=null||activeMontage!=null||cross!=null))){
                    if(now-handSince>2400)EndHands(master,"HAND_LOST");
                    return;
                }
                if(master.Kind==11&&!playerInvolved){
                    if(handTick==0)clothReport=0;
                    if(guestControl(49,0)!=0){
                        if(stagePawn==null)HideSpectator();
                    }else RestoreSpectator();
                    bool enabled=guestControl(48,0)!=0;
                    if(enabled!=usingTrack){
                        if(enabled)MuteMusic();else RestoreMusic();
                        usingTrack=enabled;
                    }
                }
                if(master.Kind==11&&now>=clothReport){
                    clothReport=now+3000;
                    for(int k=0;k<boundCount;++k)ClothStatus(castComp[k],k);
                }
                motionMicros=stamp;
                handTick=now;
                string phase=master.Phase(handTime,releaseTime);
                if(!studioReasons[0].EndsWith(phase,StringComparison.Ordinal)){
                    studioReasons[0]=master.ActionName+phase;
                    Trace("STUDIO_"+studioReasons[0]+" count="+count+" pair="+master.PairA+"->"+master.PairB+" t="+handTime);
                }
            }

            private static float Ramp(float time,float from,float to)
            {
                float x=Math.Max(0,Math.Min(1,(time-from)/(to-from)));
                return x*x*(3-2*x);
            }

            private void WriteExpression(int side,object name,float value)
            {
                if(side<0||side>=MaxCast)return;
                object instance=castAnim[side];
                object target=castComp[side];
                if(ValidObject(instance))api.SetAnimMorph(instance,name,value);
                if(ValidObject(target))api.SetMeshMorph(target,name,value,true);
            }

            private void ClearEyes()
            {
                for(int index=0;index<activeNames.Length;++index){
                    if(activeNames[index]==null)continue;
                    WriteExpression(index/expressionKeys.Length,activeNames[index],beforeExpression[index]);
                    activeNames[index]=null;
                }
                for(int index=0;index<activeV2Names.Length;++index){
                    if(activeV2Names[index]==null)continue;
                    WriteExpression(index/wwExpressionKeys.Length,activeV2Names[index],beforeV2[index]);
                    activeV2Names[index]=null;
                }
                for(int s=0;s<MaxCast;++s){
                    manualFace[s]=null;
                    lastBlinkClock[s]=-1f;
                    autoBlinkStart[s]=-1f;
                }
            }

            private void Expression(int side)
            {
                if(side<0||side>=boundCount)return;
                var map=castMap[side];
                int slot=boundSlots[side];
                if(map==null||slot<FirstActor||studios[slot]==null)return;
                string manual=studios[slot].CurrentLayout.Face;
                int start=side*4;
                if(manualFace[side]!=manual){
                    manualFace[side]=manual;
                    manualGroup[start]=manual.Contains("Pupil_");
                    manualGroup[start+1]=manual.Contains("E_");
                    manualGroup[start+2]=manual.Contains("M_")||manual.Contains("UTooth=")||manual.Contains("O=")||
                        manual.Contains("A=")||manual.Contains("Aa=")||manual.Contains("I=")||manual.Contains("E=")||manual.Contains("U=");
                    manualGroup[start+3]=manual.Contains("B_");
                }
                if(performanceKind==11){
                    DanceExpression(side,map,manual,start);
                    return;
                }
                if(side>=2)return;
                // Native gaze is the residual after turning the head, in signed thousandths.
                int gaze=guestControl(43,side);
                float x=(short)(gaze&65535)*.001f,y=(short)(gaze>>16)*.001f;
                int k=performanceKind;
                float t=Math.Max(0,handTime-(side==0?0f:.24f));
                float fade=Ramp(t,0,.34f)*(1-Ramp(releaseTime,0,k==6?.57f:1.03f));
                float meet=Ramp(t,Layout.reachEnds[k]*.72f,Layout.holdStarts[k]);
                float reaction=Ramp(t,.24f,.74f)-Ramp(t,.89f,1.56f);
                float beat=(t+side*.83f)%(side==0?5.83f:6.41f);
                float blink=Ramp(beat,3.01f,3.12f)-Ramp(beat,3.14f,3.30f);
                float ease=Ramp(t,1.35f,2.26f)-Ramp(t,3.54f,4.68f);
                float close=k==1?.88f*ease:k==5&&side==1?.55f*ease:k==4&&side==1?.34f*ease:0;
                float delight=k==6?Ramp(t,.44f,1.06f):meet;
                float smile=(k==6?.46f:k==5&&side==1?.37f:k==7&&side==0?.10f:k==8?.21f:.26f)*delight;
                // A delayed smile follows the shared glance during the hold.
                float glance=Math.Max(0,t-2.6f)%7.9f;
                smile+=(Ramp(glance,.65f,1.36f)-Ramp(glance,2.17f,3.24f))*(k==7?.035f:.095f);
                smile*=.91f+.09f*(float)Math.Sin(t*1.64f);
                float surprise=side==1&&(k==2||k==4||k==7)?reaction:0;
                // Trial 08: B gestures through the opening, A takes over near 10s.
                float speech=0;
                if(k==9){
                    float reply=Ramp(t,1.02f,1.58f)-Ramp(t,2.28f,2.83f);
                    blink=Math.Max(blink,Ramp(t,1.28f,1.38f)-Ramp(t,1.40f,1.55f));
                    smile=.14f*meet+(side==0?.19f:.28f)*reply;
                    reaction*=side==0?.42f:1.25f;
                }else if(k==10){
                    float clock=handTime;
                    float answer=Ramp(clock,9.86f,10.18f)-Ramp(clock,12.39f,12.74f);
                    float tail=Ramp(clock,16.18f,16.47f)-Ramp(clock,17.08f,17.52f);
                    float explain=Ramp(clock,.76f,1.13f)-Ramp(clock,9.43f,9.83f)
                        +Ramp(clock,12.76f,13.06f)-Ramp(clock,15.91f,16.14f);
                    speech=side==0?answer+tail:explain;
                    float pause=Ramp(clock,4.55f,4.82f)-Ramp(clock,5.36f,5.61f)
                        +Ramp(clock,7.27f,7.56f)-Ramp(clock,8.23f,8.44f);
                    speech*=1-pause;
                    float ack=side==0?Ramp(t,3.83f,4.38f)-Ramp(t,5.25f,6.24f)
                        +Ramp(t,15.11f,15.62f)-Ramp(t,16.97f,17.66f):
                        Ramp(t,11.13f,11.73f)-Ramp(t,12.42f,13.04f);
                    reaction=.45f*reaction+ack;
                    smile=.095f*meet+.29f*ack+.055f*speech;
                    close=.13f*ack;
                }
                for(int j=0;j<22;++j){
                    int index=side*expressionKeys.Length+j;
                    int group=j<12?0:j==17||j==18||j==21?2:j==19?3:1;
                    string key=expressionKeys[j];
                    if(manualGroup[start+group]){
                        // Face() has already written manual keys. Release only our other channels.
                        if(activeNames[index]!=null&&!manual.Contains(key+"="))
                            WriteExpression(side,activeNames[index],beforeExpression[index]);
                        activeNames[index]=null;
                        continue;
                    }
                    object name;
                    if(!map.TryGetValue(key,out name))continue;
                    if(j<4&&map.ContainsKey(expressionKeys[j+4]))continue;
                    if((j==13||j==14)&&map.ContainsKey("E_Close"))continue;
                    float v;
                    if(j<12)v=Math.Max(0,j%4==0?-x:j%4==1?x:j%4==2?y:-y);
                    else if(j<=14)v=Math.Max(close,blink);
                    else if(j<=16)v=smile*.65f;
                    else if(j<=18)v=smile;
                    else if(j==19)v=.12f*reaction+.11f*surprise;
                    else if(j==20)v=.20f*surprise;
                    else if(k==10){
                        v=speech*
                          (.073f+.036f*(float)Math.Sin(15*t)+.029f*(float)Math.Sin(22*t));
                    }else v=.14f*surprise;
                    if(activeNames[index]==null){
                        if(v*fade<=0)continue;
                        activeNames[index]=name;
                        beforeExpression[index]=(float)crossFaceApi.Read.Invoke(castComp[side],new[]{name});
                    }
                    float baseValue=beforeExpression[index];
                    WriteExpression(side,name,baseValue+(Math.Max(baseValue,v)-baseValue)*fade);
                }
            }

            private readonly float[] danceWeights=new float[12];
            // Smooth eyelid contrast curve: keeps resting eyes crisp (<0.08 -> 0) and turns half-amplitude
            // mocap/VMD blinks (0.45..0.75) into clean, unmistakable full blinks instead of tiny squints.
            private static float ShapeBlink(float raw)
            {
                if(raw<=0.08f)return 0f;
                if(raw>=0.58f)return 1f;
                float t=(raw-0.08f)/0.50f;
                return t*t*(3f-2f*t);
            }
            // Natural physiological blink fill-in ONLY during long authored staring droughts (>= 4.3s / 4.8s).
            // Never overrides authored blinks or active winks; resets immediately on seek/restart.
            private float DanceAutoBlink(int side,float authoredClose,float authoredWink)
            {
                float t=handTime;
                if(lastBlinkClock[side]<0f||t<lastBlinkClock[side]-0.2f){
                    lastBlinkClock[side]=t;
                    autoBlinkStart[side]=-1f;
                }
                if(authoredClose>=0.75f||authoredWink>=0.50f){
                    lastBlinkClock[side]=t;
                    if(autoBlinkStart[side]>=0f&&t-autoBlinkStart[side]>0.22f)autoBlinkStart[side]=-1f;
                    return 0f;
                }
                float interval=4.3f+(side%3)*0.45f+(side/3)*0.25f;
                if(autoBlinkStart[side]<0f&&t-lastBlinkClock[side]>=interval)
                    autoBlinkStart[side]=t;
                if(autoBlinkStart[side]>=0f){
                    float e=t-autoBlinkStart[side];
                    if(e>=0.20f){
                        lastBlinkClock[side]=t;
                        autoBlinkStart[side]=-1f;
                        return 0f;
                    }
                    if(e<0.07f)return Ramp(e,0f,0.07f);
                    if(e<0.105f)return 1f;
                    return 1f-Ramp(e,0.105f,0.20f);
                }
                return 0f;
            }
            private void DanceExpressionV2(int side,Dictionary<string,object> map,string manual,int start)
            {
                int n=wwExpressionKeys.Length;
                bool separate=map.ContainsKey("E_Close_L")&&map.ContainsKey("E_Close_R");
                int w1=guestControl(46,side*45+1);
                int w2=guestControl(46,side*45+2);
                float rawC=((w1>>16)&255)/255f;
                float rawL=((w1>>24)&255)/255f;
                float rawR=(w2&255)/255f;
                float biRaw=Math.Max(rawC,Math.Min(rawL,rawR));
                float biShaped=ShapeBlink(biRaw);
                float winkL=Math.Max(0f,rawL-biRaw);
                float winkR=Math.Max(0f,rawR-biRaw);
                float winkShapedL=winkL>0.25f?ShapeBlink(winkL):0f;
                float winkShapedR=winkR>0.25f?ShapeBlink(winkR):0f;
                float autoBlink=DanceAutoBlink(side,biShaped,Math.Max(winkShapedL,winkShapedR));
                float closeAll=Math.Max(biShaped,autoBlink);
                float closeL=Math.Max(ShapeBlink(Math.Max(rawL,rawC)),autoBlink);
                float closeR=Math.Max(ShapeBlink(Math.Max(rawR,rawC)),autoBlink);
                for(int w=0;w<45;++w){
                    int packed=guestControl(46,side*45+w);
                    for(int j=0;j<4;++j){
                        int cid=4*w+j;
                        if(cid>=n)break;
                        if(cid==6&&separate)continue;
                        string key=wwExpressionKeys[cid];
                        object name;
                        if(!map.TryGetValue(key,out name))continue;
                        int index=side*n+cid;
                        int group=wwExpressionGroups[cid];
                        if(manualGroup[start+group]){
                            if(activeV2Names[index]!=null&&!manual.Contains(key+"="))WriteExpression(side,name,beforeV2[index]);
                            activeV2Names[index]=null;
                            continue;
                        }
                        float v=((packed>>(8*j))&255)/255f;
                        if(cid==6&&!separate)v=closeAll;
                        else if(cid==7&&separate)v=closeL;
                        else if(cid==8&&separate)v=closeR;
                        // On E_Close-only rigs (52/74 characters), route genuine single-eye winks (E_Close_L/R diff)
                        // to E_Smile_L/R (matching Face Editor BuildRecipe) instead of half-squinting both eyes.
                        // Never touches mouth-corner smile (M_Smile_L/R).
                        else if(cid==9&&!separate&&winkShapedL>0f)v=Math.Max(v,winkShapedL*0.90f);
                        else if(cid==10&&!separate&&winkShapedR>0f)v=Math.Max(v,winkShapedR*0.90f);
                        if(activeV2Names[index]==null){
                            if(v<=0.001f)continue;
                            activeV2Names[index]=name;
                            beforeV2[index]=(float)crossFaceApi.Read.Invoke(castComp[side],new[]{name});
                        }
                        WriteExpression(side,name,v);
                    }
                }
            }
            private void DanceExpression(int side,Dictionary<string,object> map,string manual,int start)
            {
                if(guestControl(47,side)!=0){
                    DanceExpressionV2(side,map,manual,start);
                    return;
                }
                for(int i=0;i<3;++i){
                    int word=guestControl(45,side*3+i);
                    for(int j=0;j<4;++j)danceWeights[i*4+j]=((word>>(8*j))&255)/255f;
                }
                var w=danceWeights;
                // Stay faithful to authored VMD weights: zero blink inflation, mild mouth/brow readability lift.
                for(int j=2;j<w.Length;++j)w[j]+=w[j]*(1-w[j])*.15f;
                bool separate=map.ContainsKey("E_Close_L")&&map.ContainsKey("E_Close_R");
                for(int j=12;j<expressionKeys.Length;++j){
                    object name;
                    string key=expressionKeys[j];
                    if(!map.TryGetValue(key,out name))continue;
                    int index=side*expressionKeys.Length+j;
                    int group=j==19||j==22||j==23||j==29||j==30?3:j<=16||j==20||j==32?1:2;
                    if(manualGroup[start+group]){
                        if(activeNames[index]!=null&&!manual.Contains(key+"="))WriteExpression(side,name,beforeExpression[index]);
                        activeNames[index]=null;
                        continue;
                    }
                    float v;
                    switch(j){
                    case 12: if(separate)continue;v=(w[0]+w[1])*.5f;break;
                    case 13: case 14: if(!separate)continue;v=w[j-13];break;
                    // Do NOT map mouth-corner smile (w[2]) onto closed smiling crescent eyes (E_Smile_L/R)!
                    case 15: case 16: continue;
                    case 17: case 18: v=w[2];break;
                    case 19: v=Math.Max(w[4],w[11]*0.5f);break;
                    case 20: v=w[11];break;
                    case 21:
                        v=0;
                        for(int k=0;k<5;++k)if(!map.ContainsKey(expressionKeys[24+k]))v=Math.Max(v,w[6+k]*.95f);
                        break;
                    case 22: v=w[3];break;
                    case 23: v=w[5];break;
                    case 24: case 25: case 26: case 27: case 28: v=w[j-18];break;
                    // Keep B_Happy/B_Cheerful/M_Laugh reserved for manual face recipes so songs keep their true mood.
                    case 29: case 30: case 31: continue;
                    case 32: v=Math.Min(0.35f,w[11]*0.35f);break; // Pupil_Scale only on genuine surprise peaks
                    default: continue;
                    }
                    if(activeNames[index]==null){
                        if(v<=0)continue;
                        activeNames[index]=name;
                        beforeExpression[index]=(float)crossFaceApi.Read.Invoke(castComp[side],new[]{name});
                    }
                    WriteExpression(side,name,v);
                }
            }

            internal void Eyes()
            {
                if(!paired||!handPlaced||handTick==0||crossFaceApi==null||boundCount<=0)return;
                for(int s=0;s<boundCount;++s){
                    if(ValidObject(castComp[s]))Expression(s);
                }
            }
        }

        private sealed partial class CrossBindings
        {
            internal void SetStageVisibility(object mesh,bool show,bool hide)
            {
                visible.Invoke(mesh,new object[]{show,false});
                hidden.Invoke(mesh,new object[]{hide,false});
            }
            internal bool SampleCradle(CrossPlayback state)
            {
                uint frame=readPoseFrame(state.Proxy);
                if(frame==0||frame==state.SourceFrame)return false;
                completeEvaluation(state.Proxy);
                frame=readPoseFrame(state.Proxy);
                for(int j=0;j<24;++j)readSocket(state.Proxy,sampleNames[j],state.SamplePose,j*12);
                if(readPoseFrame(state.Proxy)!=frame)return false;
                state.SourceFrame=frame;
                return true;
            }
            private object[] studioBones;
            internal void StudioPose(object mesh,float[] sample)
            {
                if(studioBones==null)studioBones=new[]{api.CreateName("Bip001Head"),api.CreateName("Bip001LHand"),api.CreateName("Bip001RHand")};
                completeEvaluation(mesh);
                for(int i=0;i<studioBones.Length;++i)readSocket(mesh,studioBones[i],sample,i*12);
            }

            internal object CurrentStudioAnimation(object mesh){return getInstance.Invoke(mesh,null);}
            internal object PrepareStudio(object mesh, object graph)
            {
                EnableGuest(mesh);
                if(graph==null){
                    // A donor supplies the body pose. Keep an evaluated instance on the target for morphs.
                    studioApi.SetMode.Invoke(mesh,new[]{studioApi.SingleNode});
                    return getInstance.Invoke(mesh,null);
                }
                studioApi.SetMode.Invoke(mesh, new[] { studioApi.Blueprint });
                studioApi.SetClass.Invoke(mesh, new[] { studioApi.StackClass.GetValue(graph, null) });
                object instance = getInstance.Invoke(mesh, null);
                if (!ValidObject(instance)) return null;
                setRootMotion.Invoke(instance, new[] { studioApi.IgnoreRoot });
                return instance;
            }
            internal void EnableGuest(object mesh)
            {
                visible.Invoke(mesh, new object[] { true, true });
                hidden.Invoke(mesh, new object[] { false, true });
                shadow.Invoke(mesh, new object[] { true });
                mainPass.Invoke(mesh, new object[] { true });
                physics.Invoke(mesh, new object[] { false });
                ConfigureEvaluation(mesh);
                crossPhysicsApi.SetPostDisabled.Invoke(mesh, new object[] { false });
                disableCloth.SetValue(mesh, false, null);
                crossPhysicsApi.ClothWeight.SetValue(mesh, 1f, null);
                if ((bool)crossPhysicsApi.Suspended.Invoke(mesh, null)) crossPhysicsApi.Resume.Invoke(mesh, null);
                studioApi.ResetCloth.Invoke(mesh, null);
            }

            internal object AttachRenderer(object owner)
            {
                object cls = studioApi.RenderSubclass.Invoke(null, new[] { studioApi.RenderClass.Invoke(null, null) });
                return studioApi.AddComponent.Invoke(owner, new[] { cls, (object)false, identity.GetValue(null),
                    (object)false, api.CreateName("None") });
            }
        }

        private sealed class StudioBindings
        {
            private readonly Action<object,bool> outside;
            private readonly Action<object,float,bool> forceUpdate;
            internal void Autonomous(object mesh){outside(mesh,false);}
            internal void Refresh(object mesh){forceUpdate(mesh,0f,false);}
            internal readonly Type ClassType;
            internal readonly MethodInfo LoadClass, SetMode, SetClass, ResetCloth, LinkedPhysics, RenderSubclass, RenderClass, AddComponent;
            internal readonly PropertyInfo StackClass;
            internal readonly object Blueprint, SingleNode, IgnoreRoot;
            private readonly MethodInfo location, rotation, right, move, renderInit, renderMesh, checkRender, numMaterials;
            private readonly MethodInfo getRole, getModel, setStencil;
            private readonly PropertyInfo roleConfig, meshId, stencil;
            private readonly PropertyInfo roster, skins, modelMesh;
            private readonly MethodInfo officialRoles, roleId, roleSkins, skinLocked, skinRole, skinMesh, assetPath;
            private long nextRosterRead;
            private string publishedRoster = "";

            private void PublishRoster(string data)
            {
                if(studioSlotPoll==null || data==publishedRoster)return;
                // The native picker consumes this complete snapshot synchronously, outside the 8 KiB layout buffers.
                IntPtr text=Marshal.StringToHGlobalAnsi(data);
                try { studioSlotPoll(-1,0,0,0,0,0,0,0,IntPtr.Zero,IntPtr.Zero,text); }
                finally { Marshal.FreeHGlobal(text); }
                publishedRoster=data;
            }
            internal void ClearRoster()
            {
                nextRosterRead=0;
                PublishRoster("");
            }
            private static int CanonicalRoleId(int id)
            {
                if(id==1406||id==1501||id==1605)return 1309;
                if(id==1408||id==1502||id==1604)return 1310;
                return id;
            }
            private static string CanonicalMeshLeaf(string path)
            {
                if(string.IsNullOrEmpty(path))return "";
                int dot=path.LastIndexOf('.');
                int slash=path.LastIndexOf('/');
                int start=dot>slash?dot+1:slash+1;
                string leaf=(start>0&&start<path.Length?path.Substring(start):path).ToLowerInvariant();
                if(leaf.EndsWith("_body",StringComparison.Ordinal))leaf=leaf.Substring(0,leaf.Length-5);
                else if(leaf.EndsWith("_1",StringComparison.Ordinal))leaf=leaf.Substring(0,leaf.Length-2);
                return leaf;
            }
            private static bool SameOwnedKey(string a,string b)
            {
                int ta=a.IndexOf('\t'),tb=b.IndexOf('\t');
                if(ta<=0||tb<=0)return false;
                int ra,rb;
                if(!int.TryParse(a.Substring(0,ta),NumberStyles.Integer,CultureInfo.InvariantCulture,out ra))return false;
                if(!int.TryParse(b.Substring(0,tb),NumberStyles.Integer,CultureInfo.InvariantCulture,out rb))return false;
                if(CanonicalRoleId(ra)!=CanonicalRoleId(rb))return false;
                string la=CanonicalMeshLeaf(a.Substring(ta+1));
                string lb=CanonicalMeshLeaf(b.Substring(tb+1));
                return la.Length>0&&string.Equals(la,lb,StringComparison.Ordinal);
            }
            private static void AddKey(List<string> keys,int cid,string path)
            {
                if(string.IsNullOrEmpty(path))return;
                string entry=cid.ToString(CultureInfo.InvariantCulture)+"\t"+path;
                for(int i=0;i<keys.Count;++i)if(SameOwnedKey(keys[i],entry))return;
                keys.Add(entry);
            }
            private static void AddAlternateForms(List<string> keys,int cid,string path)
            {
                string leaf=CanonicalMeshLeaf(path);
                if(cid==1409&&leaf=="r2t1katixiyamd10011")
                    AddKey(keys,1409,"/Game/Aki/Character/Role/FemaleZ/Fuludelisi/R2T1FuludelisiMd10011/Model/R2T1FuludelisiMd10011.R2T1FuludelisiMd10011");
                else if(cid==1210&&leaf=="r2t1aimisimd10011")
                    AddKey(keys,1210,"/Game/Aki/Character/Role/FemaleZ2/AimisiGD/R2T1AimisiGDMd10011/Model/R2T1AimisiGDMd10011.R2T1AimisiGDMd10011");
                else if(cid==1311&&leaf=="r2t1xinmd10011")
                    AddKey(keys,1311,"/Game/Aki/Character/Role/FemaleXL/XinyuehuShen/R2T1ShenXinMd10011/Model/R2T1ShenXinMd10011.R2T1ShenXinMd10011");
                else if(cid==1402&&leaf=="r2t1yangyangmd10011")
                    AddKey(keys,1402,"/Game/Aki/Character/Role/FemaleM/Yangyang/R2T1YangyangwumaoMd10011/Model/R2T1YangyangwumaoMd10011.R2T1YangyangwumaoMd10011");
            }
            internal void RefreshRoster(long now)
            {
                if(now<nextRosterRead)return;
                var keys=ReadRoster(0);
                string joined=string.Join("\n",keys.ToArray());
                if(joined!=publishedRoster&&joined.Length>0)
                    Trace("ROSTER_SYNC entries="+keys.Count);
                PublishRoster(joined);
                nextRosterRead=now+2000;
            }
            internal void RequireOwned(Layout selected)
            {
                int cid=CanonicalRoleId(selected.Id);
                string key=cid.ToString(CultureInfo.InvariantCulture)+"\t"+selected.Mesh;
                foreach(string owned in ReadRoster(cid))
                    if(SameOwnedKey(key,owned))return;
                throw new InvalidOperationException("STUDIO_NOT_OWNED");
            }
            private List<string> ReadRoster(int only)
            {
                var keys=new List<string>();
                object model=roster.GetValue(null,null);
                object outfits=skins.GetValue(null,null);
                object config=roleConfig.GetValue(null,null);
                if(model==null||config==null)return keys;
                int onlyCanonical=only!=0?CanonicalRoleId(only):0;
                foreach(object role in (Array)officialRoles.Invoke(model,null)){
                    int id=(int)roleId.Invoke(role,null);
                    int cid=CanonicalRoleId(id);
                    if(onlyCanonical!=0&&cid!=onlyCanonical)continue;
                    object info=getRole.Invoke(config,new object[]{id});
                    if(info==null)continue;
                    string basePath=AddMesh(keys,cid,(int)meshId.GetValue(info,null));
                    if(!string.IsNullOrEmpty(basePath))AddAlternateForms(keys,cid,basePath);
                    if(outfits==null)continue;
                    var skinList=roleSkins.Invoke(outfits,new object[]{id}) as System.Collections.IEnumerable;
                    if(skinList==null)continue;
                    foreach(object skin in skinList){
                        if((bool)skinLocked.Invoke(skin,null)||CanonicalRoleId((int)skinRole.Invoke(skin,null))!=cid)continue;
                        AddMesh(keys,cid,(int)skinMesh.Invoke(skin,null));
                    }
                }
                return keys;
            }
            private string AddMesh(List<string> keys,int cid,int modelId)
            {
                if(modelId<=0)return null;
                object data=getModel.Invoke(null,new object[]{modelId});
                if(data==null)return null;
                object mesh=modelMesh.GetValue(data,null);
                if(mesh==null)return null;
                string path=(string)assetPath.Invoke(mesh,null);
                if(!string.IsNullOrEmpty(path))AddKey(keys,cid,path);
                return path;
            }
            private readonly object renderType;
            private readonly ConstructorInfo vector, transform;
            private readonly Type hit;
            private readonly FieldInfo px, py, pz, dx, dy;

            internal readonly FaceMaterialApi Materials;
            internal readonly TearApi Tears;
            internal readonly MethodInfo musicRead,musicWrite;
            internal readonly object globalMusic;
            internal StudioBindings(Assembly game, Assembly core, Assembly engine)
            {
                Type ak=engine.GetType("UnrealEngine.UAkGameplayStatics");
                Type rt=engine.GetType("UnrealEngine.ERTPCValueType");
                if(ak!=null&&rt!=null){
                    musicRead=ak.GetMethod("GetRTPCValue",BindingFlags.Static|BindingFlags.Public);
                    musicWrite=ak.GetMethod("SetRTPCValue",BindingFlags.Static|BindingFlags.Public);
                    globalMusic=Enum.Parse(rt,"Global");
                }
                Type controller=engine.GetType("UnrealEngine.APlayerController");
                Type point=engine.GetType("UnrealEngine.FVector2D");
                if(controller!=null&&point!=null){
                    project=BoneType(engine,"UGameplayStatics").GetMethod("D_ProjectWorldToScreen",new[]{controller,BoneType(engine,"FVectorDouble").MakeByRefType(),point.MakeByRefType(),typeof(bool)});
                    viewSize=controller.GetMethod("GetViewportSize",new[]{typeof(int).MakeByRefType(),typeof(int).MakeByRefType()});
                    screenX=point.GetField("X");screenY=point.GetField("Y");
                }
                ClassType = BoneType(engine, "UClass");
                Type stack = BoneType(engine, "UClassStackOnlyPtr");
                Type actor = BoneType(engine, "AActor"), mesh = BoneType(engine, "USkeletalMeshComponent");
                Type scene = BoneType(engine, "UActorComponent"), mode = BoneType(engine, "EAnimationMode");
                Type render = game.GetType("CharRenderingComponent", true);
                Type kind = game.GetType("AkiClient.Game.Aki.Render.RuntimeBP.Character.Manager.ECharacterRenderingType", true);
                Type subclass = BoneType(engine, "TSubclassOf`1").MakeGenericType(scene);
                Type tr = BoneType(engine, "FTransformDouble"), rot = BoneType(engine, "FRotator");
                Type vec = BoneType(engine, "FVectorDouble"), axis = BoneType(engine, "FVector");
                hit = BoneType(engine, "FHitResult");
                Type resources = core.GetType("ResourceSystem") ?? core.GetType("Aki.Core.ResourceSystem", true);
                LoadClass = CrossBindings.LoadMethod(resources, ClassType);
                try { Tears=new TearApi(engine); }
                catch(Exception error){
                    if(!IsBindingFailure(error))throw;
                    Trace(Describe("TEAR_BIND",error));
                }
                try { Materials=new FaceMaterialApi(engine,resources); }
                catch(Exception error){
                    if(!IsBindingFailure(error))throw;
                    Trace(Describe("FACE_FX_BIND",error));
                }
                StackClass = BoneProperty(ClassType, "ClassStackOnlyPtr", stack, false);
                Blueprint = Enum.Parse(mode, "AnimationBlueprint");
                SingleNode = Enum.Parse(mode, "AnimationSingleNode");
                IgnoreRoot = Enum.Parse(BoneType(engine, "ERootMotionMode"), "IgnoreRootMotion");
                SetMode = BoneMethod(mesh, "SetAnimationMode", typeof(void), mode);
                SetClass = BoneMethod(mesh, "SetAnimClass", typeof(void), stack);
                LinkedPhysics = BoneMethod(mesh, "GetLinkedAnimGraphInstanceByTag",
                    BoneType(engine, "UAnimInstance"), BoneType(engine, "FName"));
                outside=GameApi.Call<Action<object,bool>>(BoneMethod(mesh,"SetKuroOnlyTickOutside",typeof(void),typeof(bool)));
                forceUpdate=GameApi.Call<Action<object,float,bool>>(BoneMethod(mesh,"ForceUpdateAnimation",typeof(void),typeof(float),typeof(bool)));
                ResetCloth = BoneMethod(mesh, "ForceClothNextUpdateTeleportAndReset", typeof(void));
                location = BoneMethod(mesh, "D_K2_GetComponentLocation", vec);
                rotation = BoneMethod(mesh, "K2_GetComponentRotation", rot);
                right = BoneMethod(actor, "GetActorRightVector", axis);
                move = BoneMethod(actor, "D_K2_SetActorTransform", typeof(bool), tr.MakeByRefType(),
                    typeof(bool), hit.MakeByRefType(), typeof(bool));
                vector = vec.GetConstructor(new[] { typeof(double), typeof(double), typeof(double) });
                transform = tr.GetConstructor(new[] { rot.MakeByRefType(), vec.MakeByRefType() });
                if (vector == null || transform == null) throw new MissingMethodException("Studio world transform");
                px = BoneField(vec, "X", typeof(double)); py = BoneField(vec, "Y", typeof(double));
                pz = BoneField(vec, "Z", typeof(double));
                dx = BoneField(axis, "X", typeof(float)); dy = BoneField(axis, "Y", typeof(float));
                RenderClass = render.GetMethod("StaticClass", BindingFlags.Public | BindingFlags.Static | BindingFlags.DeclaredOnly);
                if (RenderClass == null || RenderClass.ReturnType != stack) throw new MissingMethodException("CharRenderingComponent.StaticClass");
                RenderSubclass = CrossBindings.StaticMethod(subclass, "op_Implicit", subclass, stack);
                AddComponent = BoneMethod(actor, "AddComponentByClass", scene, subclass, typeof(bool),
                    BoneType(engine, "FTransform").MakeByRefType(), typeof(bool), BoneType(engine, "FName"));
                renderType = Enum.Parse(kind, "Default");
                renderInit = BoneMethod(render, "Init", typeof(void), kind);
                renderMesh = BoneMethod(render, "AddComponent", typeof(void), typeof(string), BoneType(engine, "UMeshComponent"));
                checkRender = BoneMethod(render, "CheckInit", typeof(bool));
                numMaterials = BoneMethod(mesh, "GetNumMaterials", typeof(int));
                Type roles = game.GetType("CSharpScript.Game.Module.RoleUi.RoleConfig", true);
                roleConfig = roles.GetProperty("Instance", BindingFlags.Public | BindingFlags.Static);
                getRole = roles.GetMethod("GetRoleConfig", new[] { typeof(int) });
                getModel = game.GetType("ModelUtil", true).GetMethod("GetModelConfig", new[] { typeof(int) });
                if (roleConfig == null || getRole == null || getModel == null || !getModel.IsStatic)
                    throw new MissingMethodException("Studio model config");
                meshId = BoneProperty(Nullable.GetUnderlyingType(getRole.ReturnType) ?? getRole.ReturnType, "MeshId", typeof(int), false);
                Type roleModel=game.GetType("RoleModel",true);
                Type instance=game.GetType("RoleInstance",true);
                Type skinModel=game.GetType("RoleSkinModel",true);
                Type skin=game.GetType("RoleSkinData",true);
                roster=CrossWeaponModels.Singleton(roleModel);
                skins=CrossWeaponModels.Singleton(skinModel);
                officialRoles=BoneMethod(roleModel,"GetOfficialRoleList",instance.MakeArrayType());
                roleId=BoneMethod(instance,"GetRoleId",typeof(int));
                roleSkins=BoneMethod(skinModel,"GetRoleSkinDataList",typeof(List<>).MakeGenericType(skin),typeof(int));
                skinLocked=BoneMethod(skin,"IsLocked",typeof(bool));
                skinRole=BoneMethod(skin,"GetRoleId",typeof(int));
                skinMesh=BoneMethod(skin,"GetRoleMeshId",typeof(int));
                modelMesh=CrossWeaponModels.Property(getModel.ReturnType,"\u7f51\u683c\u4f53");
                assetPath=BoneMethod(modelMesh.PropertyType,"ToAssetPathName",typeof(string));
                stencil = BoneProperty(getModel.ReturnType, "ToonCustomStencilValue", typeof(int), false);
                setStencil = BoneMethod(mesh, "SetToonCustomStencilValue", typeof(void), typeof(int));
            }

            private bool PlayerRight(object actor,out double rx,out double ry)
            {
                object r=right.Invoke(actor,null);
                rx=(float)dx.GetValue(r);ry=(float)dy.GetValue(r);
                double length=Math.Sqrt(rx*rx+ry*ry);
                if(!(length>0))return false;
                rx/=length;ry/=length;
                return true;
            }

            internal bool RelativePose(object actor,object component,out float side,out float forward,out float height,out float yaw)
            {
                side=forward=height=yaw=0;
                double rx,ry;
                if(!PlayerRight(actor,out rx,out ry))return false;
                object origin=location.Invoke(player.MeshComponent,null);
                object guest=location.Invoke(component,null);
                double x=(double)px.GetValue(guest)-(double)px.GetValue(origin);
                double y=(double)py.GetValue(guest)-(double)py.GetValue(origin);
                side=(float)(x*rx+y*ry);
                forward=(float)(x*ry-y*rx);
                height=(float)((double)pz.GetValue(guest)-(double)pz.GetValue(origin));
                object pr=rotation.Invoke(player.MeshComponent,null);
                object gr=rotation.Invoke(component,null);
                var field=pr.GetType().GetField("Yaw");
                yaw=((float)field.GetValue(gr)-(float)field.GetValue(pr))%360f;
                if(yaw>180f)yaw-=360f;
                if(yaw<=-180f)yaw+=360f;
                return true;
            }

            private readonly MethodInfo project,viewSize;
            private readonly FieldInfo screenX,screenY;
            private long nextGuide;
            private object ahead,rightAxis,upAxis;
            internal void PublishGuide(long now)
            {
                if(originId==0||now<nextGuide||project==null||viewSize==null||screenX==null||screenY==null)return;
                if(stageGuide(originId,-1,0,0,0,0)==0){nextGuide=now+75;return;}
                nextGuide=now+16;
                try {
                    var pc=ResolveStandalonePlayerController();
                    if(pc==null)return;
                    if(ahead==null){
                        double ox=(double)px.GetValue(stageLocation),oy=(double)py.GetValue(stageLocation),oz=(double)pz.GetValue(stageLocation);
                        ahead=vector.Invoke(new object[]{ox+stageRightY*100,oy-stageRightX*100,oz});
                        rightAxis=vector.Invoke(new object[]{ox+stageRightX*100,oy+stageRightY*100,oz});
                        upAxis=vector.Invoke(new object[]{ox,oy,oz+100});
                    }
                    object[] size={0,0},center={pc,stageLocation,null,false},front={pc,ahead,null,false};
                    viewSize.Invoke(pc,size);
                    int w=(int)size[0],h=(int)size[1];
                    if(w<=0||h<=0||!(bool)project.Invoke(null,center)){
                        stageGuide(originId,0,0,0,0,0);return;
                    }
                    float x=(float)screenX.GetValue(center[2])/w,y=(float)screenY.GetValue(center[2])/h;
                    object[] side={pc,rightAxis,null,false},up={pc,upAxis,null,false};
                    bool direction=(bool)project.Invoke(null,front);
                    stageGuide(originId,1,x,y,direction?(float)screenX.GetValue(front[2])/w:x,direction?(float)screenY.GetValue(front[2])/h:y);
                    bool horizontal=(bool)project.Invoke(null,side),vertical=(bool)project.Invoke(null,up);
                    stageGuide(originId,2,horizontal?(float)screenX.GetValue(side[2])/w:x,horizontal?(float)screenY.GetValue(side[2])/h:y,
                        vertical?(float)screenX.GetValue(up[2])/w:x,vertical?(float)screenY.GetValue(up[2])/h:y);
                }catch(TargetInvocationException e){
                    Trace(Describe("GUIDE_PROJECT_FAILED",e));nextGuide=now+1000;
                }
            }
            private int originId;
            private object stageLocation,stageRotation;
            private double stageRightX,stageRightY;

            internal void CaptureOrigin(int id)
            {
                if(id==originId)return;
                if(!PlayerRight(api.NativeActor(player.Actor),out stageRightX,out stageRightY))
                    throw new InvalidOperationException("STUDIO_PLACEMENT_AXES");
                stageLocation=location.Invoke(player.MeshComponent,null);
                stageRotation=rotation.Invoke(player.MeshComponent,null);
                ahead=rightAxis=upAxis=null;originId=id;
                Trace("ACTOR_STAGE_ORIGIN id="+id);
            }

            internal void Place(object owner, object actor, Layout p0, int slot)
            {
                var anchor=p0.Hand!=0 && p0.PairDistance>0 && p0.PairB==slot && p0.PairA>=0 && p0.PairA<MaxStudios
                    ? studios[p0.PairA] : null;
                bool companionAnchor=anchor!=null && ValidObject(anchor.Component);
                object originComponent=companionAnchor?anchor.Component:player.MeshComponent;
                bool independent=p0.Origin!=0;
                object origin=independent?stageLocation:location.Invoke(originComponent,null);
                object rot=independent?System.Runtime.CompilerServices.RuntimeHelpers.GetObjectValue(stageRotation):rotation.Invoke(originComponent,null);
                var yaw=rot.GetType().GetField("Yaw");
                double rx,ry;
                float side=p0.Side,forward=p0.Forward,height=p0.Height,yawOffset=p0.Yaw;
                if(independent){
                    rx=stageRightX;ry=stageRightY;
                }else if(companionAnchor){
                    if(!ValidObject(player.MeshComponent)||!PlayerRight(actor,out rx,out ry))
                        throw new InvalidOperationException("STUDIO_PLACEMENT_AXES");
                    object playerRot=rotation.Invoke(player.MeshComponent,null);
                    double delta=((float)yaw.GetValue(rot)-(float)yaw.GetValue(playerRot))*(Math.PI/180);
                    double c=Math.Cos(delta), s=Math.Sin(delta), prx=rx, pry=ry;
                    rx=prx*c-pry*s; ry=prx*s+pry*c;
                    side=p0.Kind==0?p0.PairDistance:0;
                    forward=p0.Kind==0?0:p0.Kind==3?-p0.PairDistance:p0.PairDistance;
                    height=0;
                    yawOffset=p0.PairYaw;
                }else if(!PlayerRight(actor,out rx,out ry)){
                    throw new InvalidOperationException("STUDIO_PLACEMENT_AXES");
                }
                double x=(double)px.GetValue(origin)+side*rx+forward*ry;
                double y=(double)py.GetValue(origin)+side*ry-forward*rx;
                double z=(double)pz.GetValue(origin);
                if(p0.Snap && !companionAnchor){
                    double? floor=cinemaBindings==null?null:cinemaBindings.Floor(actor,owner,x,y,z);
                    studioReasons[slot]=floor.HasValue?"":"NO_GROUND";
                    if(floor.HasValue)z=floor.Value;
                }else studioReasons[slot]="";
                object p=vector.Invoke(new object[]{x,y,z+height});
                yaw.SetValue(rot,(float)yaw.GetValue(rot)+yawOffset);
                object pose=transform.Invoke(new[]{rot,p});
                if (!(bool)move.Invoke(owner, new[] { pose, (object)false, Activator.CreateInstance(hit), (object)true }))
                    throw new InvalidOperationException("STUDIO_PLACEMENT_FAILED");
            }

            internal object Render(object owner, object mesh, int role)
            {
                int slots = (int)numMaterials.Invoke(mesh, null);
                if (slots <= 0) throw new InvalidOperationException("STUDIO_NO_MATERIALS");
                object render = crossApi.AttachRenderer(owner);
                if (!ValidObject(render)) throw new InvalidOperationException("STUDIO_RENDER_CREATE");
                renderInit.Invoke(render, new[] { renderType });
                if (!(bool)checkRender.Invoke(render, null)) throw new InvalidOperationException("STUDIO_RENDER_INIT");
                renderMesh.Invoke(render, new object[] { "CharacterMesh0", mesh });
                object info = getRole.Invoke(roleConfig.GetValue(null, null), new object[] { role });
                object value = 0;
                string fallback = "";
                if (info == null) fallback = " fallback=no_role_config";
                else
                {
                    object config = getModel.Invoke(null, new[] { meshId.GetValue(info, null) });
                    if (config == null) fallback = " fallback=no_model_config";
                    else value = stencil.GetValue(config, null);
                }
                setStencil.Invoke(mesh, new[] { value });
                Trace("STUDIO_RENDER materials=" + slots + " stencil=" + value + fallback);
                return render;
            }
        }
    }
}




