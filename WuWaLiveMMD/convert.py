"""Convert one or two selected MMD tracks into the native player format."""
from contextlib import nullcontext
from framing import fk
from fix import Source,evalpart,lift_floor,recover_bounce,stabilize_stance,refine_upper_body,arm_contact_turns,fit_hand_contacts,ground_motion,rig,solve,rot
import vmd, tempfile,subprocess
import hashlib, shutil, struct
import numpy as np
from pathlib import Path

from prepare import camera
from faces import export
models=rig
def allowed(first,second):
    # Unit-scale reference rigs at the same ground elevation.
    def geometry(m,j):
        ix,_,rest,*_=models[m]
        p=rest[ix].astype('f')
        arm=np.linalg.norm(np.diff(p[j:j+3],axis=0),axis=1).sum()
        return p[j,2],arm,.5*(p[9,2]+p[13,2])
    l,u,a=geometry(first,13)
    r,v,b=geometry(second,9)
    span=min(u,v)
    hand=max(l-.783*u,r-.783*v)<min(l,r)-.16*span
    hug=abs(a-b)<.69*span
    return bool(hand),bool(hug)

def matching_body(actors,target,cam,ids,n):
    # Camera, sound and facial overrides are exported separately. Reuse only
    # a current conversion of the same ordered actors and exact source files.
    library=Path(__file__).resolve().parent.parent/'WuWaLiveDances'
    solver=Path(__file__).resolve().parent/'xpbd/xpbd_solver.exe'
    if not library.is_dir() or not solver.is_file():return None
    def digest(path):
        with path.open('rb') as f:
            return hashlib.file_digest(f,'sha256').digest()
    names=('lead.vmd','partner.vmd')[:len(ids)]
    keys=[digest(Path(actor)) for actor in actors]
    for folder in library.glob('MMD-*'):
        clip=folder/target.name
        if folder.is_symlink() or not (folder/'.retarget-v3'/(clip.name+'.ok')).is_file():continue
        if not clip.is_file() or clip.is_symlink():continue
        if not cam and (folder/'source/camera.vmd').is_file():continue
        sources=[folder/'source'/name for name in names]
        if not all(src.is_file() and digest(src)==key for src,key in zip(sources,keys)):continue
        with clip.open('rb') as f:
            if f.read(8)!=struct.pack('<4si',b'WLS1' if len(ids)==1 else b'WLD1',n):continue
        check=subprocess.run([solver,'--check-clip',clip,str(ids[0]),str(ids[1] if len(ids)>1 else -1),'-1'],
                             creationflags=subprocess.CREATE_NO_WINDOW)
        if check.returncode==0:return clip
    return None

def convert(actors,cam,pcm,ids,output,overrides=(None,None,None,None)):
    solo=len(ids)==1
    if not solo and not all(allowed(*ids)):
        print('note: height/reach difference between paired models',ids,flush=True)
    files=vmd.load(None,actors)
    for bones,_,_ in files:
        if not any(x in bones for x in ('センター','下半身','上半身','左足','右足')):
            raise ValueError('缺少可识别的标准 MMD 身体骨骼')
    n=2*max(t[-1] for bones,_,_ in files for t,_ in bones.values())+1
    if not 2<=n<=108000 or any(n*(3+4*len(rig[m][1]))>128*1024*1024 for m in ids):
        raise ValueError("Clip exceeds WLD1 limits")
    src=[Source(f,np.arange(n)/2) for f in files]
    if solo:
        # Some takes put body displacement on the lower torso, not the center.
        take=src[0]
        take.pos+=rot(take.turn,rot(take.q('腰'),take.get('下半身')[:,:3]))
    origin=np.mean([s.pos[0] for s in src],axis=0)
    origin[2]=0
    refs={}
    with open('input.txt') as f:
        for line in f:
            m,count,*_=map(int,line.split())
            rows=[next(f) for _ in range(count)]
            if m in ids:refs[m]=np.array([row.split() for row in rows],'<f')
    heights=[]
    for m in ids:
        indices,_,rest,*_=rig[m]
        p=rest[indices]
        heights.append(p[2,2]-p[[18,22],2].mean())
    scale=float(np.mean(heights))/9.5
    view=np.zeros((n,8),dtype="<f")
    rate=48000 if pcm else 8000
    if not pcm:
        pcm=bytes(4*((n*rate+59)//60))
    if not 0<len(pcm)<=256*1024*1024 or len(pcm)%4:
        raise ValueError('PCM size outside WLD1 limits')
    export(Path.cwd(),actors,output,n,overrides)
    (output/'music.pcm').write_bytes(pcm)
    a,b=(ids[0],-1) if solo else ids
    target=output/(f'{a}.wls' if solo else f'{a}-{b}.wld')
    if cam:
        authored=camera(cam,n,origin,scale)
        if not np.isfinite(authored).all():raise ValueError('Nonfinite camera')
        view[:]=authored[:,:8]
        with (output/('-'.join(map(str,ids))+'.wlc')).open('wb') as lens:
            lens.write(struct.pack('<4si',b'WLC1',n))
            authored.tofile(lens)
    cached=matching_body(actors,target,cam,ids,n)
    if cached:
        with cached.open('rb') as src_file,target.open('wb') as dst:
            dst.write(struct.pack('<4s5i',b'WLS1' if solo else b'WLD1',n,a,b,rate,len(pcm)))
            src_file.seek(24)
            if cam:
                view.tofile(dst)
                src_file.seek(n*32,1)
            shutil.copyfileobj(src_file,dst)
        return target
    pair=[]
    for m,s in zip(ids,src):
        ix=rig[m][0]
        r=refs[m]
        _,local,tr=solve(s,rig[m],origin,scale)
        q=np.broadcast_to(r[:,1:5],(n,len(r),4)).copy()
        q[:,ix]=local
        pos=fk(m,q,ix,r,tr)
        clearance=evalpart(m,q,ix,r,pos,s)
        tr=lift_floor(m,q,ix,r,tr)
        solo_fk=solo and not any(track.any() for track in s.enabled.values())
        if solo_fk:
            recover_bounce(m,q,ix,fk(m,q,ix,r,tr),tr,s.pos[:,2]*scale,clearance)
        if not solo:
            from metrics import check_legs
            check_legs(m,q,ix,r,tr)
        pair.append((m,q,ix,r,view,tr))
    if not cam:
        points=np.concatenate([fk(m,q,ix,r,tr) for m,q,ix,r,_,tr in pair],axis=1)
        low=points.min(axis=(0,1))
        high=points.max(axis=(0,1))
        view[:,:3]=(high+low)/2
        view[:,3]=-1
        view[:,7]=45
        span=(high-low)/2
        view[:,6]=-(max(span[2]+24, (span[1]+25)*9/16)+.44*span[0])/np.tan(np.radians(22.5))
    if not solo:
        for (m,q,ix,_,_,_),take in zip(pair,src):
            refine_upper_body(m,q,ix,take)
        fit_hand_contacts([(m,q,ix,fk(m,q,ix,r,tr)) for m,q,ix,r,_,tr in pair])
        for (m,q,ix,r,_,tr),take in zip(pair,src):
            ground_motion(m,q,ix,fk(m,q,ix,r,tr),tr,take)
    with tempfile.TemporaryDirectory(dir='.') as tmp:
        path=Path(tmp)/'body'
        if not solo:
            with path.open('wb') as f:
                f.write(struct.pack('<3i',n,a,b))
                for m,q,ix,r,_,tr in pair:
                    ix[:54].astype('<i').tofile(f)
                    q[:,ix[:54]].astype('<f').tofile(f)
                    tr.astype('<f').tofile(f)
            # skin.exe reads narrow arguments. Its temporary path is always ASCII relative to this directory.
            subprocess.run([Path('skin.exe').resolve(),path.resolve().relative_to(Path.cwd())],
                           check=True,creationflags=subprocess.CREATE_NO_WINDOW)
        with target.open('wb') as f, (nullcontext() if solo else path.with_suffix('.local').open('rb')) as baked:
            if baked and struct.unpack('<3i',baked.read(12))!=(n,a,b):
                raise ValueError('Bake header mismatch')
            f.write(struct.pack('<4s5i',b'WLS1' if solo else b'WLD1',n,a,b,rate,len(pcm)))
            view.tofile(f)
            for m,q,ix,r,_,tr in pair:
                f.write(struct.pack('<25i',len(r),*ix[:24]))
                rig[m][-1].astype('<f').tofile(f)
                r[:,5:8].astype('<f').tofile(f)
                if solo:
                    # Refine only solo motion, after original framing and leg corrections.
                    if solo_fk:
                        stabilize_stance(m,q,ix,fk(m,q,ix,r,tr),tr,clearance)
                    refine_upper_body(m,q,ix,take)
                    fit_hand_contacts([(m,q,ix,fk(m,q,ix,r,tr))])
                    arm_contact_turns(m,q,ix,fk(m,q,ix,r,tr))
                    ground_motion(m,q,ix,fk(m,q,ix,r,tr),tr,take)
                    data=np.column_stack((tr,q.reshape(n,-1))).astype('<f')
                else:
                    if struct.unpack('<i',baked.read(4))[0]!=len(r):
                        raise ValueError('Bake rig mismatch')
                    data=np.fromfile(baked,'<f',n*(3+len(r)*4)).reshape(n,-1)
                    if not np.allclose(data[:,3:].reshape(q.shape)[:,ix[:24]],q[:,ix[:24]],atol=.0001):
                        raise ValueError('Fabric replaced a body joint')
                data.tofile(f)
    return target
