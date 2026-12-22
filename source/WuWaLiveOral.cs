using System;
using System.IO;
using System.Reflection;

namespace WuWaLive
{
    public static partial class LiveHost
    {
        // Only created by StudioActor for a private cast component on explicit edits.
        private sealed class OralControl
        {
            private sealed class Binding
            {
                internal readonly Type Array;
                internal readonly MethodInfo Usage,Enable,Apply,Levels,Sections,Zero,Set;
                internal readonly ConstructorInfo Vector;
                internal Binding(Assembly engine)
                {
                    Type mesh=BoneType(engine,"USkeletalMesh"),part=BoneType(engine,"USkinnedMeshComponent");
                    Type v=BoneType(engine,"FVector"),index=typeof(int);
                    Array=BoneType(engine,"TArray`1").MakeGenericType(v);
                    Vector=v.GetConstructor(new[]{typeof(float),typeof(float),typeof(float)});
                    if(Vector==null||!typeof(IDisposable).IsAssignableFrom(Array))throw new MissingMethodException("Oral vector");
                    Zero=BoneMethod(Array,"AddZeroed",index,index);
                    Set=BoneMethod(Array,"set_Item",typeof(void),index,v);
                    Levels=BoneMethod(part,"GetNumLODs",index);
                    Sections=BoneMethod(mesh,"GetNumSectionsAtLODIndex",index,index);
                    Usage=BoneMethod(part,"GetVertexOffsetUsage",index,index);
                    Enable=BoneMethod(part,"SetVertexOffsetUsage",typeof(void),index,index);
                    Apply=BoneMethod(part,"SetPreSkinningOffsets",typeof(void),index,Array);
                }
            }
            private sealed class Level
            {
                internal int Size,Sections;
                internal int[] Indices;
                internal float[] Data;
                internal Level(BinaryReader reader)
                {
                    Size=reader.ReadInt32();Sections=reader.ReadInt32();
                    int n=reader.ReadUInt16();
                    Indices=new int[n];Data=new float[n*15];
                    for(int j=0;j<n;j++){
                        Indices[j]=reader.ReadInt32();
                        for(int k=0;k<15;k++)Data[15*j+k]=reader.ReadSingle();
                    }
                }
            }
            private static Level[] Read(string path,int levels)
            {
                using(var r=new BinaryReader(typeof(LiveHost).Assembly.GetManifestResourceStream("WuWaLive.Oral"))){
                    while(r.BaseStream.Position<r.BaseStream.Length){
                        string name=r.ReadString();
                        int total=r.ReadByte(),n=r.ReadByte();
                        if(total==levels&&string.Equals(name,path,StringComparison.OrdinalIgnoreCase)){
                            var result=new Level[n];
                            for(int i=0;i<n;i++)result[i]=new Level(r);
                            return result;
                        }
                        for(int i=0;i<n;i++){
                            r.BaseStream.Seek(8,SeekOrigin.Current);
                            int count=r.ReadUInt16();
                            r.BaseStream.Seek(64*count,SeekOrigin.Current);
                        }
                    }
                }
                return null;
            }

            private object target,asset;
            private Binding binding;
            private Level[] data;
            private int enabled,lastReach,lastCurl,lastSide,lastArch,lastRoll;
            private long next;
            private bool blocked;

            private bool OwnsTarget()
            {
                return ValidObject(target)&&ValidObject(asset)&&SameObject(api.SkeletalMesh(target),asset);
            }
            private int Usage(int i){return (int)binding.Usage.Invoke(target,new object[]{i});}
            private void Release()
            {
                while(enabled>0){
                    int i=--enabled;
                    if(OwnsTarget()&&Usage(i)==1)binding.Enable.Invoke(target,new object[]{i,0});
                }
            }
            internal void Clear()
            {
                try { Release(); }
                catch(TargetInvocationException e){ Trace(Describe("ORAL_CLEAR_FAILED",e)); }
            }
            private bool Start(string path)
            {
                if(!OwnsTarget()||!string.Equals(api.PathName(asset),path,StringComparison.OrdinalIgnoreCase))return false;
                binding=new Binding(previewEngine);
                data=Read(path,(int)binding.Levels.Invoke(target,null));
                if(data==null)return false;
                for(int i=0;i<data.Length;i++){
                    if(Usage(i)!=0||(int)binding.Sections.Invoke(asset,new object[]{i})!=data[i].Sections)return false;
                }
                return true;
            }
            private void WriteLevel(int i,float reach,float curl,float side,float arch,float roll)
            {
                Level d=data[i];
                using(var offsets=(IDisposable)Activator.CreateInstance(binding.Array)){
                    binding.Zero.Invoke(offsets,new object[]{d.Size});
                    var args=new object[2];
                    var xyz=new object[3];
                    for(int j=0;j<d.Indices.Length;j++){
                        for(int k=0;k<3;k++){
                            int p=15*j+k;
                            xyz[k]=reach*(d.Data[p]+curl*d.Data[p+3]+side*d.Data[p+6]+arch*d.Data[p+9]+roll*d.Data[p+12]);
                        }
                        args[0]=d.Indices[j];args[1]=binding.Vector.Invoke(xyz);
                        binding.Set.Invoke(offsets,args);
                    }
                    if(i>=enabled){
                        binding.Enable.Invoke(target,new object[]{i,1});
                        enabled=i+1;
                        if(Usage(i)!=1)throw new InvalidOperationException("ORAL_USAGE_REJECTED");
                    }
                    binding.Apply.Invoke(target,new object[]{i,offsets});
                }
            }
            private void Stop(string reason)
            {
                blocked=true;
                Clear();
                Trace(reason);
            }
            internal void Update(object component,object mesh,Layout layout,long now)
            {
                int reach=layout.TongueReach,curl=layout.TongueCurl;
                if(reach==0){Clear();return;}
                int side=layout.TongueSide,arch=layout.TongueArch,roll=layout.TongueRoll;
                if(blocked||now<next||(reach==lastReach&&curl==lastCurl&&side==lastSide&&arch==lastArch&&roll==lastRoll))return;
                try {
                    if(target==null){
                        target=component;asset=mesh;
                        if(!Start(layout.Mesh)){Stop("ORAL_LAYOUT_OR_USAGE_UNAVAILABLE "+layout.Mesh);return;}
                    }else if(!OwnsTarget()||!SameObject(component,target)||!SameObject(asset,mesh)){
                        Stop("ORAL_COMPONENT_CHANGED");return;
                    }
                    for(int i=0;i<enabled;i++)if(Usage(i)!=1){Stop("ORAL_USAGE_CHANGED");return;}
                    for(int i=0;i<data.Length;i++)WriteLevel(i,reach*.01f,curl*.01f,side*.01f,arch*.01f,roll*.01f);
                    lastReach=reach;lastCurl=curl;lastSide=side;lastArch=arch;lastRoll=roll;next=now+33;
                }
                catch(TargetInvocationException e){Stop(Describe("ORAL_WRITE_FAILED",e));}
                catch(MissingMemberException e){Stop(Describe("ORAL_BIND_FAILED",e));}
                catch(InvalidOperationException e){Stop(Describe("ORAL_STATE_FAILED",e));}
            }
        }
    }
}
