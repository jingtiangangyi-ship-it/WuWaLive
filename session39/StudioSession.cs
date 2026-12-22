global using System;
global using System.Linq;
global using System.Collections.Generic;
global using System.Threading;
global using System.Threading.Tasks;
global using System.Net.Http;
using System.Text;
using Scene = WWPoser.Services.OwnedMmdPlaybackService;
namespace WWPoser.Services;

internal static class StudioSession
{
    static void Require(bool test,string why){if(!test)throw new InvalidDataException(why);}
    static string Tag(BinaryReader r)=>Encoding.ASCII.GetString(r.ReadBytes(4));
    static async Task<JsonObject> Actor(string root,string job,string album,int side,int slot,int frames,BinaryReader part,JsonObject rig,CancellationToken token)
    {
        var registry=new CharacterRegistry(root);
        var profile=registry.GetProfile(Contract.S(rig,"profile"));
        var model=Contract.S(rig,"model");
        var character=new Scene(root).CharacterCatalog().Select(Contract.S(rig,"character"));
        Require(character.ProfileId==Contract.S(rig,"profile"),"Studio profile changed");
        int n=part.ReadInt32();
        Require(n==Contract.I(profile,"bone_count")&&n>0&&n<=512,"Bone count");
        var body=rig["body"]!.Deserialize<int[]>()!;
        for(int i=0;i<24;i++)Require(part.ReadInt32()==body[i],"Motion rig");
        // F11 owns cast, audio and camera. Only the source VMD drives the native body.
        part.BaseStream.Seek(16L+12L*n+frames*(12L+16L*n),SeekOrigin.Current);
        string relative="actors/"+slot,dir=Path.Combine(job,relative);
        Directory.CreateDirectory(dir);
        string source=Path.Combine(dir,"source.vmd"),skel=Path.Combine(dir,"character_skeleton.json");
        File.Copy(Path.Combine(album,"source",side==0?"lead.vmd":"partner.vmd"),source);
        File.Copy(registry.ProfilePath(profile),Path.Combine(dir,"character_profile.json"));
        File.Copy(registry.SkeletonPath(profile),skel);
        string motion=Path.Combine(dir,"motion.wwlocal");
        var report=Path.Combine(dir,"body_report.json");
        var compiler=Path.Combine(AppContext.BaseDirectory,"mmd_body_compile.exe");
        var result=await ProcessRunner.RunAsync(compiler,
            ["--source",source,"--output",report,"--target-skeleton",skel,"--compiled",motion],dir,token);
        result.EnsureSuccess("身体动作编译失败");
        var clip=Contract.O(JsonData.ReadObject(report),"compiled_target_clip");
        Require(Contract.I(clip,"bone_count")==n,"Compiled rig mismatch");
        var duration=Contract.D(clip,"duration_seconds");
        var cfg=JsonSerializer.SerializeToNode(new {
            slot=slot,enabled=true,actor_directory=relative,character_id=character.CharacterId,
            role_id=character.RoleId,skin_id=character.SkinId,model_id=character.ModelId,
            profile_id=character.ProfileId,mesh_asset_name=character.ModelAssetName,studio_mesh_asset=model,studio_profile=Contract.S(rig,"studio_profile"),character_profile_file="character_profile.json",
            character_profile_sha256=JsonData.Digest(registry.ProfilePath(profile)),character_skeleton_file="character_skeleton.json",
            source_file="source.vmd",local_clip_file="motion.wwlocal",local_clip_sha256=JsonData.Digest(motion),
            bone_count=n,bone_names=clip["bone_names"],bone_parents=clip["parents"],
            frame_count=clip["frame_count"],fps=clip["fps"],
            canonical_position_mask=clip["canonical_position_mask"],canonical_local_positions=clip["canonical_local_positions"],
            canonical_rotation_mask=clip["canonical_rotation_mask"],canonical_local_rotations=clip["canonical_local_rotations"],
            clip_duration_seconds=duration,duration_seconds=duration,
            expression_enabled=false,camera_enabled=false,native_physics=true,physics_enabled=false
        })!.AsObject();
        CompiledMotionValidation.Validate(dir,cfg);
        JsonData.Write(Path.Combine(dir,"owned_mmd_config.json"),cfg);
        return cfg;
    }

    static async Task Prepare(string root,string job,string album,string file,int first,int second,ulong ticket,int mask,CancellationToken token)
    {
        var rigs=JsonData.ReadObject(Path.Combine(AppContext.BaseDirectory,"rigs.json"));
        var cast=new JsonArray();
        using var r=new BinaryReader(File.OpenRead(file));
        string magic=Tag(r);int frames=r.ReadInt32();
        Require(frames>=2&&frames<=100000,"Invalid frame count");
        bool split=magic=="WLV1";
        if(!split)Require(magic==(second<0?"WLS1":"WLD1")&&r.ReadInt32()==first&&r.ReadInt32()==second,"Cast mismatch");
        else Require(second>=0,"Solo slot mismatch");
        r.BaseStream.Seek(8L+32L*frames,SeekOrigin.Current);
        Require(mask>0&&mask<=(second<0?1:3),"Invalid native cast");
        for(int side=0;side<(second<0?1:2);side++){
            if((mask&(1<<side))==0){
                if(!split){
                    int bones=r.ReadInt32();
                    Require(bones>0&&bones<=512,"Local rig mismatch");
                    r.BaseStream.Seek(96L+16L+12L*bones+frames*(12L+16L*bones),SeekOrigin.Current);
                }
                continue;
            }
            int id=side==0?first:second;
            var rig=rigs[id.ToString()]?.AsObject()??throw new InvalidDataException("No native profile");
            if(split){
                using var part=new BinaryReader(File.OpenRead(Path.Combine(Path.GetDirectoryName(file)!,id+"-"+side+".part")));
                Require(Tag(part)=="WLP1"&&part.ReadInt32()==id&&part.ReadInt32()==side&&part.ReadInt32()==frames,"Slot mismatch");
                cast.Add(await Actor(root,job,album,side,cast.Count+1,frames,part,rig,token));
                Require(part.BaseStream.Position==part.BaseStream.Length,"Trailing part data");
            }else cast.Add(await Actor(root,job,album,side,cast.Count+1,frames,r,rig,token));
        }
        Require(r.BaseStream.Position==r.BaseStream.Length,"Clip length");
        var scene=new JsonObject{["actors"]=cast,["schema"]=3,["scope"]="mixed_actor_mmd",["actor_count"]=cast.Count,
            ["camera_anchor_slot"]=1,["duration_ms"]=0,["speed"]=1,["loop"]=false,["clip_duration_seconds"]=(frames-1)/60.0,
            ["duration_seconds"]=(frames-1)/60.0,["native_physics"]=true,["physics_enabled"]=false,["camera_mode"]=0,
            ["camera_enabled"]=false,["hide_scene_characters"]=false,["wuwalive_body36"]=true,["studio_ticket"]=ticket};
        Scene.ConfigureStage(scene,0,true,0);
        Scene.WriteActorsFile(job,scene);
        JsonData.Write(Path.Combine(job,"owned_mmd_config.json"),scene);
    }
    static async Task Play(string root,string job,CancellationToken token)
    {
        var scene=new Scene(root);
        try{
            var state=await scene.LaunchAsync(job,token,true);
            Require(Contract.True(state,"loaded"),"The native scene did not open.");
            var live=Contract.S(state,"session_dir");
            while(!Scene.Finished(live)&&!File.Exists(Path.Combine(live,"stop.flag")))
                await Task.Delay(100,token);
        }finally{
            await scene.FinishCurrentAsync();
        }
    }
    public static async Task<int> Main(string[] args)
    {
        if((args.Length!=8&&args.Length!=9)||args[0] is not ("check" or "play"))return 2;
        var root=Path.GetFullPath(args[1]);var job=Path.GetFullPath(args[2]);
        var ticket=ulong.Parse(args[7]);
        try{
            using var cancelled=new CancellationTokenSource();
            using var watch=new Timer(_=>{
                if(File.Exists(Path.Combine(job,"cancel.flag")))cancelled.Cancel();
            },null,0,100);
            await Prepare(root,job,args[3],args[4],int.Parse(args[5]),int.Parse(args[6]),ticket,args.Length==9?int.Parse(args[8]):(int.Parse(args[6])<0?1:3),cancelled.Token);
            if(args[0]=="check"){
                var live=new Scene(root).StageScene(job,true,null);
                Require(File.Exists(Path.Combine(live,"wuwalive_body36.flag")),"Missing marker");
                Require(Scene.Config(live)["studio_ticket"]!.GetValue<ulong>()==ticket,"Ticket mismatch");
                Console.WriteLine(live);
                return 0;
            }
            cancelled.Token.ThrowIfCancellationRequested();
            await Play(root,job,cancelled.Token);
            return 0;
        }catch(Exception error){
            File.WriteAllText(Path.Combine(job,"failure.txt"),error.ToString());
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }
}
