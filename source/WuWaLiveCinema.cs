using System;
using System.Reflection;
using System.Reflection.Emit;
using System.Runtime.InteropServices;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        [StructLayout(LayoutKind.Sequential)]
        private struct CinemaFrame
        {
            public int Size, Operation;
            public long Now, Owner;
            public int Requested, Status, Shot;
            public float RootX, RootY, RootZ, HeadX, HeadY, HeadZ, Yaw;
            public float InitialX, InitialY, InitialZ, InitialPitch, InitialYaw, InitialRoll, InitialFov;
            public float X, Y, Z, Pitch, CameraYaw, Roll, Fov, Letterbox, CutFade, Distance, Fstop, BlurAmount, BlurRadius;
            public int HideHud, Dof;
            public IntPtr Landmarks;
            public uint Mask, Decisions;
            public float Vignette, Bloom;
        }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void CinemaStateFn(int active, int sequence, float x, float y, float z);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int CinemaPlanFn(ref CinemaFrame frame, IntPtr sweep);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int CinemaSweepFn(float ax, float ay, float az, float bx, float by, float bz, float radius);
        private static CinemaStateFn cinemaReport;
        private static CinemaPlanFn cinemaPlan;
        private static readonly CinemaSweepFn cinemaSweep = SweepCinema;
        private static readonly IntPtr cinemaSweepPointer = Marshal.GetFunctionPointerForDelegate(cinemaSweep);
        private static CinemaBindings cinemaBindings;
        private static string cinemaBindingStatus;
        private static object cinemaActor, cinemaController, cinemaPreviousTarget, stagePpvActor;
        private static bool stageHudHidden;
        private static Coordinates cinemaStartRoot;
        private static CinemaFrame cinemaInitial;
        private static int cinemaShot = -1, cinemaSequence;
        private static uint lastDecisions;
        private static long checkLinkAt;
        private static CinemaFrame beforeLink;
        private static bool cinemaArmed = true;

        public static void InitializeCinema(IntPtr report, IntPtr plan)
        {
            if(Marshal.SizeOf(typeof(CinemaFrame)) != 176)throw new InvalidOperationException("CINEMA_FRAME_LAYOUT");
            cinemaReport = (CinemaStateFn)Marshal.GetDelegateForFunctionPointer(report, typeof(CinemaStateFn));
            cinemaPlan = (CinemaPlanFn)Marshal.GetDelegateForFunctionPointer(plan, typeof(CinemaPlanFn));
        }
        public static string CinemaBindingStatus() { return cinemaBindingStatus; }
        private static void BindCinema(Assembly game, Assembly engine)
        {
            cinemaBindings = null;
            if (api.CinemaCameraStatus != "PASS") { cinemaBindingStatus = api.CinemaCameraStatus; return; }
            try { cinemaBindings = new CinemaBindings(game, engine); cinemaBindingStatus = "PASS ADAPTIVE_58_SHOT_CAMERA"; }
            catch (Exception error)
            {
                if (!IsBindingFailure(error)) throw;
                cinemaBindingStatus = Describe("CINEMA_BINDINGS_UNAVAILABLE", error);
            }
        }
        private static int SweepCinema(float ax,float ay,float az,float bx,float by,float bz,float radius)
        {
            try { return cinemaBindings.Clear(ax,ay,az,bx,by,bz,radius) ? 1 : 0; }
            catch(TargetInvocationException error) { lastError = Describe("CINEMA_TRACE_FAILED",error);Trace(lastError);return 0; }
        }
        private static void StopCinema()
        {
            object actor = cinemaActor;cinemaActor = null;cinemaShot = -1;
            try {
                if(actor != null && ValidObject(cinemaController) && ValidObject(cinemaPreviousTarget)) {
                    object target = cinemaBindings.ViewTarget.Invoke(cinemaController,null);
                    if(ValidObject(target) && api.NativePointer(target) == api.NativePointer(actor))cinemaBindings.Select(cinemaController,cinemaPreviousTarget);
                }
            }
            catch(TargetInvocationException error) { lastError = Describe("CINEMA_RESTORE_FAILED",error);Trace(lastError); }
            finally {
                cinemaController = cinemaPreviousTarget = null;
                try {
                    try { if(cinemaBindings != null)cinemaBindings.Release(); }
                    finally { if(ValidObject(actor))cinemaBindings.Destroy.Invoke(actor,null); }
                }
                catch(TargetInvocationException error) { lastError = Describe("CINEMA_RELEASE_FAILED",error);Trace(lastError); }
                finally {
                    if(cinemaPlan != null){var frame = new CinemaFrame { Size = 176,Operation = 0 };cinemaPlan(ref frame,IntPtr.Zero);}
                    if(cinemaReport != null)cinemaReport(0,0,0,0,0);
                }
            }
        }
        private static void StopStageOptics(long nowMs)
        {
            object ppv = stagePpvActor; stagePpvActor = null;
            if(ppv != null && cinemaBindings != null) {
                try {
                    if(ValidObject(ppv)) {
                        cinemaBindings.DisablePostProcess(ppv);
                        cinemaBindings.Destroy.Invoke(ppv, null);
                    }
                } catch {}
            }
            if(stageHudHidden && cinemaBindings != null) {
                stageHudHidden = false;
                try { cinemaBindings.Hud(0, nowMs); } catch {}
            }
        }
        private static void UpdateStageOptics(bool allowed, long nowMs)
        {
            if(!allowed || cinemaBindings == null || cinemaPlan == null) {
                StopStageOptics(nowMs);
                return;
            }
            object playerActor = player.Actor != null ? api.NativeActor(player.Actor) : null;
            if(!ValidObject(playerActor)) { StopStageOptics(nowMs); return; }
            try {
                var frame = new CinemaFrame { Size = 176, Operation = 2, Now = nowMs * 1000 + 1 };
                if(cinemaPlan(ref frame, IntPtr.Zero) == 0 || frame.Status == 0) {
                    StopStageOptics(nowMs);
                    return;
                }
                bool wantHud = frame.HideHud != 0;
                if(wantHud || stageHudHidden) {
                    cinemaBindings.Hud(frame.HideHud, nowMs);
                    stageHudHidden = wantHud;
                }
                bool wantPpv = frame.Dof != 0 || frame.Bloom > 0.005f || frame.Vignette > 0.005f;
                if(wantPpv && cinemaBindings.CanPostProcessVolume) {
                    if(!ValidObject(stagePpvActor)) stagePpvActor = cinemaBindings.SpawnPostProcess(playerActor);
                    if(ValidObject(stagePpvActor)) cinemaBindings.ApplyPostProcess(stagePpvActor, frame);
                } else if(stagePpvActor != null) {
                    object ppv = stagePpvActor; stagePpvActor = null;
                    try {
                        if(ValidObject(ppv)) {
                            cinemaBindings.DisablePostProcess(ppv);
                            cinemaBindings.Destroy.Invoke(ppv, null);
                        }
                    } catch {}
                }
            } catch {
                StopStageOptics(nowMs);
            }
        }
        private static void UpdateCinema(Config config,string blocked)
        {
            bool requested = config.IdleCinema == 1 && config.Enabled == 1;
            if(!requested)cinemaArmed = true;
            if(blocked != null) {
                cinemaArmed = false;
                if(cinemaActor != null)StopCinema();
                else if(requested && cinemaReport != null)cinemaReport(0,0,0,0,0);
                // Allow Stage Optics even while player walks/poses as long as plugin enabled & not hard-blocked!
                UpdateStageOptics(config.Enabled == 1 && blocked != "DISABLED" && blocked != "PLOT" && blocked != "COMBAT" && blocked != "PHOTO", clockMs());
                return;
            }
            if(!requested && cinemaActor == null) {
                UpdateStageOptics(config.Enabled == 1, clockMs());
                return;
            }
            StopStageOptics(clockMs());
            if(cinemaActor == null && !cinemaArmed)return;
            if(cinemaBindings == null || cinemaPlan == null || cinemaReport == null) {
                cinemaArmed = false;lastError = cinemaBindings == null ? cinemaBindingStatus : "CINEMA_BRIDGE_UNAVAILABLE";Trace(lastError);
                if(cinemaReport != null)cinemaReport(0,0,0,0,0);return;
            }
            object playerActor = api.NativeActor(player.Actor);
            if(!ValidObject(playerActor))return;
            try {
                bool entering=cinemaActor==null;
                if(cinemaActor == null) {
                    cinemaController = cinemaBindings.Controller.Invoke(null,new object[]{playerActor,0});
                    if(!ValidObject(cinemaController))throw new InvalidOperationException("CINEMA_CONTROLLER_UNAVAILABLE");
                    cinemaPreviousTarget = cinemaBindings.ViewTarget.Invoke(cinemaController,null);
                    if(!ValidObject(cinemaPreviousTarget))throw new InvalidOperationException("CINEMA_VIEW_TARGET_UNAVAILABLE");
                    cinemaInitial = cinemaBindings.ReadInitial(playerActor);
                    cinemaStartRoot = cinemaBindings.Root(player.MeshComponent);
                    cinemaActor = cinemaBindings.SpawnCamera(playerActor);
                    if(!ValidObject(cinemaActor))throw new InvalidOperationException("CINEMA_SPAWN_FAILED");
                    cinemaBindings.Prepare(playerActor,cinemaActor);cinemaShot = -1;cinemaSequence = 0;
                    checkLinkAt = 0;
                } else {
                    object target = cinemaBindings.ViewTarget.Invoke(cinemaController,null);
                    if(!ValidObject(target) || api.NativePointer(target) != api.NativePointer(cinemaActor)){cinemaArmed=false;StopCinema();return;}
                }
                var root = cinemaBindings.Root(player.MeshComponent);var head = api.HeadLocation(player.MeshComponent);
                var frame = cinemaInitial;
                frame.Size = 176;frame.Operation = 1;frame.Now = clockMs()*1000+1;frame.Owner = api.NativePointer(playerActor).ToInt64();frame.Requested = requested ? 1 : 0;
                frame.RootX=(float)root.X;frame.RootY=(float)root.Y;frame.RootZ=(float)root.Z;
                frame.HeadX=(float)head.X;frame.HeadY=(float)head.Y;frame.HeadZ=(float)head.Z;
                frame.Yaw=cinemaBindings.Heading(playerActor);
                frame.InitialX+=(float)(root.X-cinemaStartRoot.X);frame.InitialY+=(float)(root.Y-cinemaStartRoot.Y);frame.InitialZ+=(float)(root.Z-cinemaStartRoot.Z);
                cinemaBindings.Plan(player,ref frame);
                if(frame.Status == 0){if(requested){cinemaArmed=false;lastError="CINEMA_NO_CLEAR_SHOT";Trace(lastError);}StopCinema();return;}
                // Report movement during each continuous bridge, after the camera
                // manager has had time to follow the owned actor.
                if(frame.Status==1 && checkLinkAt!=0 && frame.Now>=checkLinkAt) {
                    var after=cinemaBindings.ReadInitial(playerActor);
                    double dx=after.InitialX-beforeLink.InitialX,dy=after.InitialY-beforeLink.InitialY,dz=after.InitialZ-beforeLink.InitialZ;
                    Trace("CINEMA_LINK shot="+(cinemaShot+1)+" manager_cm="+(int)Math.Sqrt(dx*dx+dy*dy+dz*dz)+
                        " manager_yaw_delta="+(int)Math.Abs(Math.IEEERemainder(after.InitialYaw-beforeLink.InitialYaw,360))+
                        " manager_fov="+(int)after.InitialFov);
                    checkLinkAt=0;
                }
                if(frame.Status==1 && frame.Shot!=cinemaShot && (frame.Decisions&64)!=0) {
                    beforeLink=cinemaBindings.ReadInitial(playerActor);
                    checkLinkAt=frame.Now+750000;
                }
                cinemaBindings.Apply(cinemaActor,frame);
                if(entering)cinemaBindings.Select(cinemaController,cinemaActor);
                if (frame.Status==1 && (frame.Shot!=cinemaShot || lastDecisions!=frame.Decisions)) {
                    Trace("CINEMA_VIEW shot="+(frame.Shot+1)+" mask="+frame.Mask.ToString("X")+
                        " decisions="+frame.Decisions+" fov="+(int)frame.Fov+" yaw="+(int)frame.CameraYaw+
                        " rel="+(int)(frame.X-frame.RootX)+","+(int)(frame.Y-frame.RootY)+","+(int)(frame.Z-frame.RootZ));
                    lastDecisions=frame.Decisions;
                }
                if(frame.Shot != cinemaShot && frame.Shot >= 0){cinemaShot=frame.Shot;++cinemaSequence;}
                cinemaBindings.Hud(frame.HideHud,clockMs());
                cinemaReport(frame.Status == 1 ? 1 : 0,cinemaSequence,frame.X,frame.Y,frame.Z);
            }
            catch(Exception error) {
                cinemaArmed=false;
                try { StopCinema(); }
                finally { lastError=Describe("CINEMA_FAILED",error);Trace(lastError); }
            }
        }

        private sealed partial class CrossFxState
        {
            internal void SampleCinemaProps(CinemaBindings bindings,ref CinemaFrame frame) {
                int slot=20;
                foreach(var cue in cues) {
                    if(cue.Handle==0 || cue.PropBoneNames==null || !ValidObject(cue.PropSkelMesh))continue;
                    int n=Math.Min(3,cue.PropBoneNames.Count);
                    for(int i=0;i<n;i++) {
                        int bone=n==1?0:i*(cue.PropBoneNames.Count-1)/(n-1);
                        bindings.Sample(cue.PropSkelMesh,cue.PropBoneNames[bone],slot++,ref frame);
                        if(slot==26)return;
                    }
                }
            }
        }

        private sealed class CinemaBindings
        {
            internal readonly MethodInfo Controller,ViewTarget,Destroy;
            private readonly MethodInfo spawn,move,blend,cameraComponentGet,fov,actorRotation,rootLocation,cameraRotation,cameraFov,trace,convertTrace,unwrapTrace,arrayAdd;
            private readonly ConstructorInfo vectorConstructor,rotationConstructor,scaleConstructor,transformConstructor;
            private readonly Type hitType,collisionType,blendType,ignoreType,traceType,drawType;
            private readonly Func<object> cameraClass;
            private readonly Func<object> ppvClass;
            private readonly PropertyInfo ppvSettings, ppvPriority, ppvWeight, ppvEnabled, ppvUnbound;
            internal bool CanPostProcessVolume { get { return ppvClass != null && ppvSettings != null && ppvUnbound != null && ppvEnabled != null && ppvWeight != null; } }
            private readonly PropertyInfo postProcess,postWeight,hitBlocking,hitPenetrating,hitTime,uiInstance,rootAlpha,uiLayerInstance;
            private readonly PropertyInfo[] dofValues,dofOverrides;
            private long nextFocusSample;
            private int sampleShot;
            private float[] pendingFocus;
            private readonly MethodInfo uiView,uiRoot,setAlpha,getBattleUnit;
            private readonly object battleView,pingView,interactHintView,pickInteractView,cameraCollision;
            private object context,ignore,hit,traceChannel,component,rootName;
            private Func<object,object,Coordinates> socket;
            private object cachedMesh;
            private object[] poseNames;
            private float[] landmarks;
            private PropertyInfo vignette, overrideVignette, bloom, overrideBloom;
            // Matches the Landmark order of the native cinema planner.
            private static readonly int[] bodySlots={2,6,9,10,11,13,14,15,17,21,18,22,29,44};
            private sealed class HudSlot { internal object Root; internal float BaseAlpha,AppliedAlpha; }
            private readonly System.Collections.Generic.List<HudSlot> hudSlots=new System.Collections.Generic.List<HudSlot>();
            private readonly System.Collections.Generic.List<object> activeRoots=new System.Collections.Generic.List<object>();
            private readonly float[] focusValues=new float[4];
            private float hudOpacity=1;
            private long hudTick;

            private static PropertyInfo Property(Type type,string name) {
                var result=type.GetProperty(name,BindingFlags.Public|BindingFlags.Instance|BindingFlags.Static|BindingFlags.FlattenHierarchy);
                if(result==null)throw new MissingMemberException(type.FullName,name);return result;
            }
            internal CinemaBindings(Assembly game,Assembly engine)
            {
                Type actor=BoneType(engine,"AActor"),controller=BoneType(engine,"APlayerController"),camera=BoneType(engine,"ACameraActor");
                Type vector=BoneType(engine,"FVectorDouble"),rotation=BoneType(engine,"FRotator"),scale=BoneType(engine,"FVector"),transform=BoneType(engine,"FTransformDouble");
                Type gameplay=BoneType(engine,"UGameplayStatics"),cameraComponent=BoneType(engine,"UCameraComponent"),uobject=BoneType(engine,"UObject"),system=BoneType(engine,"UKismetSystemLibrary");
                hitType=BoneType(engine,"FHitResult");collisionType=BoneType(engine,"ESpawnActorCollisionHandlingMethod");blendType=BoneType(engine,"EViewTargetBlendFunction");
                Controller=gameplay.GetMethod("GetPlayerController",new Type[]{uobject,typeof(int)});ViewTarget=controller.GetMethod("GetViewTarget",Type.EmptyTypes);
                if(Controller==null||ViewTarget==null)throw new MissingMethodException("Cinema controller/view target");
                Destroy=BoneMethod(actor,"K2_DestroyActor",typeof(void));actorRotation=BoneMethod(actor,"K2_GetActorRotation",rotation);
                move=BoneMethod(actor,"D_K2_SetActorLocationAndRotation",typeof(bool),vector,rotation,typeof(bool),hitType.MakeByRefType(),typeof(bool));
                blend=BoneMethod(controller,"SetViewTargetWithBlend",typeof(void),actor,typeof(float),blendType,typeof(float),typeof(bool),typeof(bool));
                cameraComponentGet=Property(camera,"CameraComponent").GetGetMethod();fov=BoneMethod(cameraComponent,"SetFieldOfView",typeof(void),typeof(float));
                rootLocation=BoneType(engine,"USkinnedMeshComponent").GetMethod("D_GetSocketLocation",new Type[]{BoneType(engine,"FName")});
                if(rootLocation==null)throw new MissingMethodException("D_GetSocketLocation");
                socket=GameApi.SocketReader(rootLocation);
                Type manager=BoneType(engine,"APlayerCameraManager");cameraRotation=BoneMethod(manager,"GetCameraRotation",rotation);cameraFov=BoneMethod(manager,"GetFOVAngle",typeof(float));
                postProcess=Property(cameraComponent,"PostProcessSettings");postWeight=Property(cameraComponent,"PostProcessBlendWeight");
                vignette=postProcess.PropertyType.GetProperty("VignetteIntensity");
                overrideVignette=postProcess.PropertyType.GetProperty("bOverride_VignetteIntensity");
                bloom=postProcess.PropertyType.GetProperty("BloomIntensity");
                overrideBloom=postProcess.PropertyType.GetProperty("bOverride_BloomIntensity");
                string[] dofNames={"DepthOfFieldFstop","DepthOfFieldFocalDistance","DepthOfFieldDepthBlurAmount","DepthOfFieldDepthBlurRadius"};
                dofValues=new PropertyInfo[4];dofOverrides=new PropertyInfo[4];
                for(int i=0;i<4;++i){dofValues[i]=Property(postProcess.PropertyType,dofNames[i]);dofOverrides[i]=Property(postProcess.PropertyType,"bOverride_"+dofNames[i]);}
                foreach(var method in system.GetMethods(BindingFlags.Public|BindingFlags.Static))if(method.Name=="D_SphereTraceSingle"&&method.GetParameters().Length==13)trace=method;
                if(trace==null)throw new MissingMethodException("D_SphereTraceSingle");
                var parameters=trace.GetParameters();ignoreType=parameters[6].ParameterType.GetElementType();traceType=parameters[4].ParameterType;drawType=parameters[7].ParameterType;
                arrayAdd=ignoreType.GetMethod("Add",new Type[]{actor});if(arrayAdd==null)throw new MissingMethodException("ActorsToIgnore.Add");
                hitBlocking=Property(hitType,"bBlockingHit");hitPenetrating=Property(hitType,"bStartPenetrating");hitTime=Property(hitType,"Time");
                convertTrace=BoneType(engine,"UKuroStaticLibrary").GetMethod("ConvertToTraceType");
                if(convertTrace==null)throw new MissingMethodException("ConvertToTraceType");
                cameraCollision=Enum.Parse(convertTrace.GetParameters()[0].ParameterType,"ECC_Camera");
                foreach(var method in convertTrace.ReturnType.GetMethods(BindingFlags.Public|BindingFlags.Static))if(method.Name=="op_Implicit"&&method.ReturnType==traceType)unwrapTrace=method;
                if(unwrapTrace==null)throw new MissingMethodException("Trace type conversion");
                Type ui=game.GetType("CSharpScript.Game.Ui.UiManager",true);uiInstance=Property(ui,"Instance");
                foreach(var method in ui.GetMethods(BindingFlags.Public|BindingFlags.Instance))if(method.Name=="GetViewByName"&&method.GetParameters().Length==1)uiView=method;
                if(uiView==null)throw new MissingMethodException("UiManager.GetViewByName");
                Type viewEnumType=uiView.GetParameters()[0].ParameterType;
                var battleName=viewEnumType.GetField("BattleView",BindingFlags.Public|BindingFlags.Static);
                if(battleName==null)throw new MissingFieldException("EUiViewName.BattleView");battleView=battleName.GetValue(null);
                var pingField=viewEnumType.GetField("PingView",BindingFlags.Public|BindingFlags.Static);if(pingField!=null)pingView=pingField.GetValue(null);
                var hintField=viewEnumType.GetField("InteractionHintView",BindingFlags.Public|BindingFlags.Static);if(hintField!=null)interactHintView=hintField.GetValue(null);
                var pickField=viewEnumType.GetField("PickInteractionView",BindingFlags.Public|BindingFlags.Static);if(pickField!=null)pickInteractView=pickField.GetValue(null);
                Type layerType=game.GetType("CSharpScript.Game.Ui.UiLayer",false);
                if(layerType!=null){
                    uiLayerInstance=layerType.GetProperty("Instance",BindingFlags.Public|BindingFlags.Static|BindingFlags.FlattenHierarchy);
                    getBattleUnit=layerType.GetMethod("GetBattleViewUnit",BindingFlags.Public|BindingFlags.Instance,null,new Type[]{typeof(int)},null);
                }
                uiRoot=uiView.ReturnType.GetMethod("GetRootItem",Type.EmptyTypes);if(uiRoot==null)throw new MissingMethodException("UiViewBase.GetRootItem");
                rootAlpha=Property(uiRoot.ReturnType,"Alpha");setAlpha=uiRoot.ReturnType.GetMethod("SetUIItemAlpha",new Type[]{typeof(float)});if(setAlpha==null)throw new MissingMethodException("SetUIItemAlpha");
                vectorConstructor=vector.GetConstructor(new Type[]{typeof(double),typeof(double),typeof(double)});rotationConstructor=rotation.GetConstructor(new Type[]{typeof(float),typeof(float),typeof(float)});
                scaleConstructor=scale.GetConstructor(new Type[]{typeof(float),typeof(float),typeof(float)});transformConstructor=transform.GetConstructor(new Type[]{rotation.MakeByRefType(),vector.MakeByRefType(),scale.MakeByRefType()});
                if(vectorConstructor==null||rotationConstructor==null||scaleConstructor==null||transformConstructor==null)throw new MissingMethodException("Cinema transform constructors");
                foreach(var method in gameplay.GetMethods(BindingFlags.Public|BindingFlags.Static))if(method.Name=="D_SpawnActorFromClassInLevel"&&method.GetParameters().Length==4)spawn=method;
                if(spawn==null)throw new MissingMethodException("D_SpawnActorFromClassInLevel");
                Type subclass=spawn.GetParameters()[1].ParameterType;MethodInfo staticClass=camera.GetMethod("StaticClass",BindingFlags.Public|BindingFlags.Static|BindingFlags.DeclaredOnly);
                if(staticClass==null)throw new MissingMethodException("ACameraActor.StaticClass");
                ConstructorInfo constructor=subclass.GetConstructor(new Type[]{staticClass.ReturnType});if(constructor==null)throw new MissingMethodException("TSubclassOf camera constructor");
                var factory=new DynamicMethod("WuWaLiveCameraClass",typeof(object),Type.EmptyTypes,typeof(LiveHost),true);var il=factory.GetILGenerator();
                il.Emit(OpCodes.Call,staticClass);il.Emit(OpCodes.Newobj,constructor);il.Emit(OpCodes.Box,subclass);il.Emit(OpCodes.Ret);cameraClass=(Func<object>)factory.CreateDelegate(typeof(Func<object>));
                try {
                    Type ppvType = engine.GetType("UnrealEngine.APostProcessVolume", false);
                    if (ppvType != null) {
                        MethodInfo ppvStatic = ppvType.GetMethod("StaticClass", BindingFlags.Public | BindingFlags.Static | BindingFlags.DeclaredOnly);
                        if (ppvStatic != null) {
                            var ppvFactory = new DynamicMethod("WuWaLivePpvClass", typeof(object), Type.EmptyTypes, typeof(LiveHost), true);
                            var pil = ppvFactory.GetILGenerator();
                            pil.Emit(OpCodes.Call, ppvStatic); pil.Emit(OpCodes.Newobj, constructor); pil.Emit(OpCodes.Box, subclass); pil.Emit(OpCodes.Ret);
                            ppvClass = (Func<object>)ppvFactory.CreateDelegate(typeof(Func<object>));
                            ppvSettings = ppvType.GetProperty("Settings", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                            ppvPriority = ppvType.GetProperty("Priority", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                            ppvWeight = ppvType.GetProperty("BlendWeight", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                            ppvEnabled = ppvType.GetProperty("bEnabled", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                            ppvUnbound = ppvType.GetProperty("bUnbound", BindingFlags.Public | BindingFlags.Instance | BindingFlags.FlattenHierarchy);
                        }
                    }
                } catch { ppvClass = null; }
            }
            internal object SpawnPostProcess(object world) {
                if (!CanPostProcessVolume) return null;
                object rotation=rotationConstructor.Invoke(new object[]{0f,0f,0f}),position=Vector(0,0,0),scale=scaleConstructor.Invoke(new object[]{1f,1f,1f});
                object transform=transformConstructor.Invoke(new object[]{rotation,position,scale});
                object actor = spawn.Invoke(null,new object[]{world,ppvClass(),transform,Enum.Parse(collisionType,"AlwaysSpawn")});
                if (ValidObject(actor)) {
                    ppvUnbound.SetValue(actor, true, null);
                    if (ppvPriority != null) ppvPriority.SetValue(actor, 10000f, null);
                    ppvEnabled.SetValue(actor, true, null);
                    ppvWeight.SetValue(actor, 1f, null);
                }
                return actor;
            }
            internal void DisablePostProcess(object actor) {
                if (!CanPostProcessVolume || !ValidObject(actor)) return;
                ppvWeight.SetValue(actor, 0f, null);
                ppvEnabled.SetValue(actor, false, null);
            }
            internal void ApplyPostProcess(object actor, CinemaFrame frame) {
                if (!CanPostProcessVolume || !ValidObject(actor)) return;
                ppvUnbound.SetValue(actor, true, null);
                if (ppvPriority != null) ppvPriority.SetValue(actor, 10000f, null);
                ppvEnabled.SetValue(actor, true, null);
                ppvWeight.SetValue(actor, 1f, null);
                object settings = ppvSettings.GetValue(actor, null);
                if (settings == null) return;
                if (vignette != null && overrideVignette != null) {
                    overrideVignette.SetValue(settings, frame.Vignette > 0.005f, null);
                    if (frame.Vignette > 0.005f) vignette.SetValue(settings, frame.Vignette, null);
                }
                if (bloom != null && overrideBloom != null) {
                    overrideBloom.SetValue(settings, frame.Bloom > 0.005f, null);
                    if (frame.Bloom > 0.005f) bloom.SetValue(settings, frame.Bloom, null);
                }
                float[] values = focusValues;
                values[0] = frame.Fstop; values[1] = frame.Distance;
                values[2] = frame.BlurAmount; values[3] = frame.BlurRadius;
                for (int i = 0; i < 4; ++i) {
                    dofOverrides[i].SetValue(settings, frame.Dof != 0, null);
                    if (frame.Dof != 0) dofValues[i].SetValue(settings, values[i], null);
                }
                ppvSettings.SetValue(actor, settings, null);
            }
            private object Vector(double x,double y,double z){return vectorConstructor.Invoke(new object[]{x,y,z});}
            internal object SpawnCamera(object world) {
                object rotation=rotationConstructor.Invoke(new object[]{0f,0f,0f}),position=Vector(0,0,0),scale=scaleConstructor.Invoke(new object[]{1f,1f,1f});
                object transform=transformConstructor.Invoke(new object[]{rotation,position,scale});
                return spawn.Invoke(null,new object[]{world,cameraClass(),transform,Enum.Parse(collisionType,"AlwaysSpawn")});
            }
            internal void Select(object controller,object target){blend.Invoke(controller,new object[]{target,0f,Enum.ToObject(blendType,0),1f,false,false});}
            internal CinemaFrame ReadInitial(object actor) {
                object manager=api.CameraManager(actor,0);if(!ValidObject(manager))throw new InvalidOperationException("CINEMA_CAMERA_MANAGER_UNAVAILABLE");
                var position=api.CameraLocation(manager);object rotation=cameraRotation.Invoke(manager,null);
                return new CinemaFrame{InitialX=(float)position.X,InitialY=(float)position.Y,InitialZ=(float)position.Z,InitialPitch=(float)Component(rotation,"Pitch"),InitialYaw=(float)Component(rotation,"Yaw"),InitialRoll=(float)Component(rotation,"Roll"),InitialFov=(float)cameraFov.Invoke(manager,null)};
            }
            internal Coordinates Root(object mesh) {
                if(rootName==null)rootName=api.CreateName("Root");
                return socket(mesh,rootName);
            }

            private void BindPose(Player subject) {
                cachedMesh=subject.Mesh;
                poseNames=new object[20];
                landmarks=new float[26*3];
                for(int i=0;i<bodySlots.Length;i++)poseNames[i]=api.CreateName(CrossBindings.BoneNames[bodySlots[i]]);
                if(crossApi==null)return;
                object mesh=subject.MeshComponent;
                int count=(int)crossApi.count.Invoke(mesh,null);
                var hair=new System.Collections.Generic.List<object>();
                for(int i=0;i<count;i++) {
                    object name=crossApi.boneName.Invoke(mesh,new object[]{i});
                    string key=name.ToString();
                    if(key.StartsWith("Bone_Hair",StringComparison.OrdinalIgnoreCase) ||
                        key.StartsWith("Hair",StringComparison.OrdinalIgnoreCase) ||
                        key.StartsWith("Hiar_",StringComparison.OrdinalIgnoreCase))hair.Add(name);
                }
                int n=Math.Min(6,hair.Count);
                for(int i=0;i<n;i++)poseNames[14+i]=hair[((2*i+1)*hair.Count)/(2*n)];
            }

            internal void Sample(object mesh,object name,int index,ref CinemaFrame frame) {
                Coordinates point=socket(mesh,name);
                if(!point.IsFinite)return;
                landmarks[index*3]=(float)point.X;
                landmarks[index*3+1]=(float)point.Y;
                landmarks[index*3+2]=(float)point.Z;
                frame.Mask|=1u<<index;
            }

            internal void Plan(Player subject,ref CinemaFrame frame) {
                if(poseNames==null || !SameObject(cachedMesh,subject.Mesh))BindPose(subject);
                for(int i=0;i<poseNames.Length;i++) {
                    if(poseNames[i]!=null)Sample(subject.MeshComponent,poseNames[i],i,ref frame);
                }
                if(cross!=null && cross.Fx!=null)cross.Fx.SampleCinemaProps(this,ref frame);
                var pin=GCHandle.Alloc(landmarks,GCHandleType.Pinned);
                try {
                    frame.Landmarks=pin.AddrOfPinnedObject();
                    if(cinemaPlan(ref frame,cinemaSweepPointer)!=1)throw new InvalidOperationException("CINEMA_PLANNER_FAILED");
                } finally {pin.Free();}
            }
            internal float Heading(object actor){return (float)Component(actorRotation.Invoke(actor,null),"Yaw");}
            internal void Prepare(object actor,object camera) {
                context=actor;component=cameraComponentGet.Invoke(camera,null);
                nextFocusSample=0;
                pendingFocus=null;
                ignore=Activator.CreateInstance(ignoreType);arrayAdd.Invoke(ignore,new object[]{actor});arrayAdd.Invoke(ignore,new object[]{camera});hit=Activator.CreateInstance(hitType);
                traceChannel=unwrapTrace.Invoke(null,new object[]{convertTrace.Invoke(null,new object[]{cameraCollision})});hudTick=clockMs();hudOpacity=1;
            }
            internal double? Floor(object actor,object guest,double x,double y,double z)
            {
                var ignored=Activator.CreateInstance(ignoreType);
                var floorHit=Activator.CreateInstance(hitType);
                try {
                    arrayAdd.Invoke(ignored,new[]{actor});
                    arrayAdd.Invoke(ignored,new[]{guest});
                    var channel=unwrapTrace.Invoke(null,new[]{convertTrace.Invoke(null,new[]{cameraCollision})});
                    object[] args={actor,Vector(x,y,z+120),Vector(x,y,z-300),2f,channel,false,ignored,
                        Enum.ToObject(drawType,0),floorHit,true,null,null,0f};
                    if(!(bool)trace.Invoke(null,args)||!(bool)hitBlocking.GetValue(args[8],null)||
                        (bool)hitPenetrating.GetValue(args[8],null))return null;
                    return z+118-420*(float)hitTime.GetValue(args[8],null);
                } finally {
                    if(floorHit is IDisposable)((IDisposable)floorHit).Dispose();
                    if(ignored is IDisposable)((IDisposable)ignored).Dispose();
                }
            }
            internal bool Clear(float ax,float ay,float az,float bx,float by,float bz,float radius) {
                bool blocked=(bool)trace.Invoke(null,new object[]{context,Vector(ax,ay,az),Vector(bx,by,bz),radius,traceChannel,false,ignore,Enum.ToObject(drawType,0),hit,true,null,null,0f});
                return !blocked&&!(bool)hitBlocking.GetValue(hit,null)&&!(bool)hitPenetrating.GetValue(hit,null)&&(float)hitTime.GetValue(hit,null)==1f;
            }
            internal void Apply(object actor,CinemaFrame frame) {
                object rotation=rotationConstructor.Invoke(new object[]{frame.Pitch,frame.CameraYaw,frame.Roll});
                if(!(bool)move.Invoke(actor,new object[]{Vector(frame.X,frame.Y,frame.Z),rotation,false,hit,true}))throw new InvalidOperationException("CINEMA_TRANSFORM_REJECTED");
                fov.Invoke(component,new object[]{frame.Fov});object settings=postProcess.GetValue(component,null);
                if(vignette!=null && overrideVignette!=null) {
                    overrideVignette.SetValue(settings,frame.Vignette>0,null);
                    if(frame.Vignette>0)vignette.SetValue(settings,frame.Vignette,null);
                }
                if(bloom!=null && overrideBloom!=null) {
                    overrideBloom.SetValue(settings,frame.Bloom>0,null);
                    if(frame.Bloom>0)bloom.SetValue(settings,frame.Bloom,null);
                }
                // Sample the owned component before rewriting it on the next
                // tick. This can reveal changes after Apply, not rendered pixels.
                if(pendingFocus!=null) {
                    int overrides=0;
                    bool retained=true;
                    float weight=(float)postWeight.GetValue(component,null);
                    for(int i=0;i<4;++i) {
                        if((bool)dofOverrides[i].GetValue(settings,null))overrides|=1<<i;
                        float actual=(float)dofValues[i].GetValue(settings,null);
                        retained&=Math.Abs(actual-pendingFocus[i])<.001f;
                        pendingFocus[i]=actual;
                    }
                    Trace("CINEMA_DOF shot="+sampleShot+" kept="+(retained&&overrides==15&&weight==1f?1:0)+
                        " flags="+overrides+" weight="+weight+" fstop="+pendingFocus[0]+" focus="+pendingFocus[1]+
                        " amount="+pendingFocus[2]+" radius="+pendingFocus[3]);
                    pendingFocus=null;
                }
                postWeight.SetValue(component,1f,null);
                float[] values=focusValues;
                values[0]=frame.Fstop;values[1]=frame.Distance;
                values[2]=frame.BlurAmount;values[3]=frame.BlurRadius;
                if(frame.Dof!=0 && (frame.Shot!=cinemaShot || frame.Now>=nextFocusSample)) {
                    pendingFocus=values;
                    sampleShot=frame.Shot+1;
                    nextFocusSample=frame.Now+2000000;
                }
                for(int i=0;i<4;++i){dofOverrides[i].SetValue(settings,frame.Dof!=0,null);if(frame.Dof!=0)dofValues[i].SetValue(settings,values[i],null);}
            }
            private void RestoreHud() {
                for(int i=0;i<hudSlots.Count;++i){
                    HudSlot slot=hudSlots[i];
                    try{
                        if(ValidObject(slot.Root)&&Math.Abs((float)rootAlpha.GetValue(slot.Root,null)-slot.AppliedAlpha)<0.02f)
                            setAlpha.Invoke(slot.Root,new object[]{slot.BaseAlpha});
                    }catch{}
                }
                hudSlots.Clear();
            }
            private void TrackHudItem(object item,System.Collections.Generic.List<object> activeRoots) {
                if(!ValidObject(item))return;
                for(int i=0;i<activeRoots.Count;++i)if(SameObject(activeRoots[i],item))return;
                activeRoots.Add(item);
            }
            private void TrackViewRoot(object manager,object viewName,System.Collections.Generic.List<object> activeRoots) {
                if(manager==null||viewName==null)return;
                try{
                    object view=uiView.Invoke(manager,new object[]{viewName});
                    if(view==null)return;
                    TrackHudItem(uiRoot.Invoke(view,null),activeRoots);
                }catch{}
            }
            private static object ReadMemberValue(object target,string name) {
                if(target==null)return null;
                Type t=target.GetType();
                PropertyInfo p=t.GetProperty(name,BindingFlags.Public|BindingFlags.NonPublic|BindingFlags.Instance|BindingFlags.FlattenHierarchy);
                if(p!=null&&p.GetGetMethod(true)!=null)return p.GetValue(target,null);
                FieldInfo f=t.GetField(name,BindingFlags.Public|BindingFlags.NonPublic|BindingFlags.Instance|BindingFlags.FlattenHierarchy);
                return f!=null?f.GetValue(target):null;
            }
            private void TrackBattleSubViews(object manager,System.Collections.Generic.List<object> activeRoots) {
                if(manager==null||battleView==null)return;
                try{
                    object battle=uiView.Invoke(manager,new object[]{battleView});
                    if(battle==null)return;
                    TrackHudItem(uiRoot.Invoke(battle,null),activeRoots);
                    var map=ReadMemberValue(battle,"PanelMap") as System.Collections.IDictionary;
                    if(map!=null){
                        object top=map.Contains(5)?map[5]:null;
                        if(top!=null){
                            object miniView=ReadMemberValue(top,"MiniMapView");
                            if(miniView!=null){
                                object miniRoot=uiRoot.Invoke(miniView,null);
                                TrackHudItem(miniRoot,activeRoots);
                                object mini=ReadMemberValue(miniView,"MiniMap");
                                if(mini!=null)TrackHudItem(uiRoot.Invoke(mini,null),activeRoots);
                            }
                        }
                    }
                }catch{}
            }
            internal void Hud(int hideMode,long now) {
                bool hide=hideMode!=0;
                bool externalOwnsMain=hideMode==2;
                float dt=(float)Math.Max(0,Math.Min(.05,(now-hudTick)/1000.0));hudTick=now;
                hudOpacity=hide?Math.Max(0,hudOpacity-dt/1.2f):Math.Min(1,hudOpacity+dt/.35f);
                if(!hide){
                    // Exit fade: only fade back roots we already own, never touch externally owned HUD roots.
                    for(int i=hudSlots.Count-1;i>=0;--i){
                        HudSlot slot=hudSlots[i];
                        try{
                            if(!ValidObject(slot.Root)){hudSlots.RemoveAt(i);continue;}
                            float current=(float)rootAlpha.GetValue(slot.Root,null);
                            if(Math.Abs(current-slot.AppliedAlpha)<0.02f){
                                slot.AppliedAlpha=slot.BaseAlpha*hudOpacity;
                                if(Math.Abs(current-slot.AppliedAlpha)>=0.0001f)
                                    setAlpha.Invoke(slot.Root,new object[]{slot.AppliedAlpha});
                            }
                        }catch{hudSlots.RemoveAt(i);}
                    }
                    if(hudOpacity>=1f)hudSlots.Clear();
                    return;
                }
                activeRoots.Clear();
                object manager=uiInstance.GetValue(null,null);
                // Interaction prompts are not managed by WuWaCamera ImmersiveHud, so Live always fades them cleanly.
                TrackViewRoot(manager,interactHintView,activeRoots);
                TrackViewRoot(manager,pickInteractView,activeRoots);
                if(!externalOwnsMain){
                    // Standalone fallback when WuWaCamera ImmersiveHud is absent or disabled.
                    TrackBattleSubViews(manager,activeRoots);
                    TrackViewRoot(manager,pingView,activeRoots);
                    if(uiLayerInstance!=null&&getBattleUnit!=null){
                        try{
                            object layer=uiLayerInstance.GetValue(null,null);
                            if(layer!=null)for(int u=0;u<4;++u)TrackHudItem(getBattleUnit.Invoke(layer,new object[]{u}),activeRoots);
                        }catch{}
                    }
                }
                // Restore any previously owned roots that left our ownership set (e.g. handed off to WuWaCamera).
                for(int i=hudSlots.Count-1;i>=0;--i){
                    HudSlot slot=hudSlots[i];
                    bool stillActive=false;
                    for(int j=0;j<activeRoots.Count;++j)if(SameObject(activeRoots[j],slot.Root)){stillActive=true;break;}
                    if(!stillActive){
                        try{
                            if(ValidObject(slot.Root)&&Math.Abs((float)rootAlpha.GetValue(slot.Root,null)-slot.AppliedAlpha)<0.02f)
                                setAlpha.Invoke(slot.Root,new object[]{slot.BaseAlpha});
                        }catch{}
                        hudSlots.RemoveAt(i);
                    }
                }
                for(int j=0;j<activeRoots.Count;++j){
                    object root=activeRoots[j];
                    HudSlot slot=null;
                    for(int i=0;i<hudSlots.Count;++i)if(SameObject(hudSlots[i].Root,root)){slot=hudSlots[i];break;}
                    if(slot==null){
                        float initial=(float)rootAlpha.GetValue(root,null);
                        slot=new HudSlot{Root=root,BaseAlpha=initial,AppliedAlpha=initial};
                        hudSlots.Add(slot);
                    }
                    float current=(float)rootAlpha.GetValue(slot.Root,null);
                    // Only accept external increases to BaseAlpha while hiding; never let external fades poison BaseAlpha to 0.
                    if(Math.Abs(current-slot.AppliedAlpha)>=0.02f&&current>slot.BaseAlpha)slot.BaseAlpha=current;
                    slot.AppliedAlpha=slot.BaseAlpha*hudOpacity;
                    if(Math.Abs(current-slot.AppliedAlpha)>=0.0001f)setAlpha.Invoke(slot.Root,new object[]{slot.AppliedAlpha});
                }
            }
            internal void Release() {
                try { RestoreHud(); }
                finally {
                    try { if(ignore is IDisposable)((IDisposable)ignore).Dispose(); }
                    finally {
                        try { if(hit is IDisposable)((IDisposable)hit).Dispose(); }
                        finally { context=ignore=hit=traceChannel=component=cachedMesh=null;poseNames=null;landmarks=null;hudSlots.Clear();activeRoots.Clear(); }
                    }
                }
            }
            internal static double Component(object value,string name){return Convert.ToDouble(value.GetType().GetField(name).GetValue(value));}
        }
    }
}
