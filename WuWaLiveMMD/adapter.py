import numpy as np
from pathlib import Path
from vmd import sample, CENTER, GROOVE

I=np.array([0.,0.,0.,1.])
UP=np.array([0.,0.,1.])
FWD=np.array([1.,0.,0.])
RIGHT=np.array([0.,1.,0.])
def dot(a,b):return (a*b).sum(-1,keepdims=True)
def length(a):return np.linalg.norm(a,axis=-1,keepdims=True)
def norm(a):return a/np.maximum(length(a),1e-12)
def inv(q):return q*[-1,-1,-1,1]
def mul(a,b):
    v,w=a[...,:3],a[...,3:]
    x,y=b[...,:3],b[...,3:]
    return np.concatenate([w*x+y*v+np.cross(v,x),w*y-dot(v,x)],-1)
def rot(q,v):
    x=q[...,:3]
    return v+2*np.cross(x,np.cross(x,v)+v*q[...,3:])
def arc(a,b):
    a,b=norm(a),norm(b)
    v=np.concatenate([np.cross(a,b),1+dot(a,b)],-1)
    if np.any(length(v)<1e-7):raise ValueError('Ambiguous half turn')
    return norm(v)
def safe_arc(a,b,fallback):
    a,b=norm(a),norm(b)
    v=np.concatenate([np.cross(a,b),1+dot(a,b)],-1)
    lv=length(v)
    bad=(lv<1e-5)
    if np.any(bad):
        fb=fallback-a*dot(fallback,a)
        fb=np.where(length(fb)<1e-5,np.cross(a,UP),fb)
        fb=np.where(length(fb)<1e-5,np.cross(a,FWD),fb)
        fb_q=np.concatenate([norm(fb),np.zeros_like(lv)],-1)
        return np.where(bad,fb_q,norm(v))
    return norm(v)
def soft_clamp(x,lo,hi,margin):
    # Identity inside [lo+margin, hi-margin]; smooth C1 tanh compression near anatomical limits.
    lo_i,hi_i=lo+margin,hi-margin
    hi_excess=np.maximum(0.,x-hi_i)
    lo_excess=np.maximum(0.,lo_i-x)
    out=x
    if margin>1e-6:
        out=np.where(x>hi_i,hi_i+margin*np.tanh(hi_excess/margin),out)
        out=np.where(x<lo_i,lo_i-margin*np.tanh(lo_excess/margin),out)
    else:
        out=np.clip(x,lo,hi)
    return out
def clamp_rot_angle(q,max_rad,margin_rad):
    # Soft-clamps total quaternion rotation angle (preserving axis, zero discontinuity).
    q=norm(q)
    sgn=np.where(q[...,3:4]<0,-1.,1.)
    q=q*sgn
    v=q[...,:3]
    vn=length(v)
    ang=2*np.arctan2(vn,np.clip(q[...,3:4],0.,1.))
    # The angle is a magnitude. A soft lower bound at zero amplifies axis reversals.
    clamped=soft_clamp(ang,-max_rad,max_rad,margin_rad)
    ratio=np.where(vn>1e-7,np.sin(clamped*0.5)/np.maximum(vn,1e-7),1.)
    return norm(np.concatenate([v*ratio,np.cos(clamped*0.5)],-1))
def stage(v):
    return v[...,[2,0,1]]*[-1,-1,1]

def rigs():
    path=Path(__file__).resolve().parent/'input.txt'
    with path.open() as f:
        for line in f:
            model,n,neck,*ids=map(int,line.split())
            raw=np.array([list(map(float,next(f).split())) for _ in range(n)])
            ix=np.array(ids[:54])
            parent=raw[:,0].astype(int)
            q=norm(raw[:,1:5])
            p=raw[:,5:8].copy()
            scales=raw[:,8:].copy()
            for j in range(1,n):
                k=parent[j]
                p[j]=p[k]+rot(q[k],p[j]*scales[k])
                q[j]=mul(q[k],q[j])
                scales[j]*=scales[k]
            # An extra short metacarpal can precede three real phalanges.
            for j in range(24,54,3):
                a,b,c=ix[j:j+3]
                children=np.flatnonzero(parent==c)
                if len(children)==1 and length(p[a]-p[parent[a]])<.5*length(p[b]-p[a]):
                    ix[j:j+3]=[b,c,children[0]]
            right=p[ix[20]]-p[ix[16]]
            right[2]=0
            yaw=np.arctan2(-right[0],right[1])
            basis=np.array([0.,0.,np.sin(yaw/2),np.cos(yaw/2)])
            yield model,(ix,parent,rot(inv(basis),p),mul(inv(basis),q),basis)

class Source:
    def __init__(self,file,frames):
        bones,self.morphs,switch=file
        self.frames=frames=np.asarray(frames)
        self.repairs=[]
        self.values={}
        self.enabled={}
        self.missing=np.tile(np.r_[np.zeros(3),I],(len(frames),1))
        for name in ('左足IK','右足IK'):
            active=np.full(len(frames),name in bones)
            for t,on in sorted(switch.get(name,{}).items()):
                active[frames>=t]=on and name in bones
            self.enabled[name]=active
        self.bones=bones
        root=self.get('全ての親')
        center=self.get(CENTER)
        groove=self.get(GROOVE)
        self.root=root[:,:3]
        self.heading=root[:,3:]
        self.turn=mul(self.heading,center[:,3:])
        self.pos=self.root+rot(self.heading,center[:,:3])+rot(self.turn,groove[:,:3])
        self.turn=mul(self.turn,groove[:,3:])
    def get(self,name):
        if name not in self.bones:return self.missing
        if name not in self.values:
            track=self.bones[name]
            if len(track[0])==1:
                data=np.tile(sample(track,0),(len(self.frames),1))
            else:
                data=np.array([sample(track,t) for t in self.frames])
            data[:,:3]=stage(data[:,:3])
            data[:,3:6]=stage(data[:,3:6])
            if np.min(length(data[:,3:]))<1e-6:raise ValueError(name)
            data[:,3:]=norm(data[:,3:])
            if name.endswith('捩') or name not in ('全ての親',CENTER,GROOVE):
                # Repair transient 1-4 frame gimbal/quaternion flip spikes where both ends return to the same pose.
                is_twist=name.endswith('捩')
                keys=track[0]
                if len(keys)>=3:
                    quats=norm(np.array([track[1][k][0][3:] for k in keys]))
                    dot_thresh=.5 if is_twist else .35
                    end_thresh=.995 if is_twist else .96
                    max_span=5 if is_twist else 4
                    jumps=np.flatnonzero(abs(dot(quats[1:],quats[:-1])).ravel()<dot_thresh)
                    consumed=-1
                    for i,j in zip(jumps,jumps[1:]):
                        if i<=consumed:continue
                        a,b=keys[i],keys[j+1]
                        if b-a>max_span or j-i>4:continue
                        left,right=quats[i],quats[j+1]
                        if abs(left@right)<end_thresh:continue
                        window=(self.frames>a)&(self.frames<b)
                        u=((self.frames[window]-a)/(b-a))[:,None]
                        fixed=norm(left*(1-u)+right*np.sign(left@right)*u)
                        data[window,3:6]=stage(fixed[:,:3])
                        data[window,6]=fixed[:,3]
                        consumed=j
                        self.repairs.append((name,keys[i+1],keys[j]))
            self.values[name]=data
        return self.values[name]
    def q(self,*names):
        result=I
        for name in names:result=mul(result,self.get(name)[:,3:])
        return result

def source_arm_axis(src,side,lateral):
    # Some exports key the forearm on every beat but leave its twist at zero.
    # A fixed upper-arm twist axis still identifies the authored arm slope.
    for suffix in ('手捩','腕捩'):
        roll=src.q(side+suffix)[:,:3]
        useful=roll[length(roll).ravel()>.02]
        if len(useful)<8:continue
        unit=norm(useful)
        values,axes=np.linalg.eigh(unit.T@unit/len(unit))
        axis=axes[:,-1]*np.sign(axes[:,-1]@lateral)
        if values[-1]<=.98 or axis@lateral<=.5:continue
        if suffix=='腕捩' and (abs(axis[0])>.25 or axis[2]>.1):continue
        return axis
    return lateral

def solve(src,rig,origin,horizontal):
    ix,parent,rest,bind,basis=rig
    r=rest[ix]
    n=len(src.frames)
    p=np.zeros((n,54,3))
    q=np.zeros((n,54,4))
    local=np.zeros_like(q)
    # Canonical MMD hip-to-ankle height is an estimate when no PMX is supplied.
    scale=(r[2,2]-r[[18,22],2].mean())/9.5
    travel=(src.pos-origin)*[horizontal,horizontal,scale]
    travel[:,2]-=min(r[19,2],r[23,2])
    slots={j:i for i,j in enumerate(ix)}
    def put(i,delta):
        j=ix[i]
        k=parent[j]
        if k<0:
            p[:,i]=r[i]+travel
            q[:,i]=bind[j]
            local[:,i]=mul(basis,q[:,i])
            return
        ancestor=k
        while ancestor not in slots:ancestor=parent[ancestor]
        a=slots[ancestor]
        inherited=mul(q[:,a],inv(bind[ancestor]))
        p[:,i]=p[:,a]+rot(inherited,r[i]-r[a])
        q[:,i]=mul(delta,bind[j])
        local[:,i]=mul(inv(mul(inherited,bind[k])),q[:,i])
    put(0,I)
    put(1,I)
    waist=mul(src.turn,src.q('腰'))
    hip=mul(waist,src.q('下半身'))
    put(2,hip)
    torso=mul(waist,src.q('上半身'))
    put(3,torso)
    chest=mul(torso,src.q('上半身2'))
    put(4,chest)
    chest=mul(chest,src.q('上半身3'))
    put(5,chest)
    neck=mul(chest,clamp_rot_angle(src.q('首'),np.radians(75),np.radians(12)))
    put(6,neck)
    put(7,mul(neck,clamp_rot_angle(src.q('頭'),np.radians(75),np.radians(12))))
    for h,side in enumerate('左右'):
        j=8+4*h
        lateral=np.array([0.,2*h-1.,0.])
        shoulder=mul(chest,src.q(side+'肩P',side+'肩',side+'肩C'))
        put(j,shoulder)
        # Soft-clamp extreme twist (>110 deg) so forearm/wrist roll never wraps past +-180 deg branch cut.
        ua_tw=clamp_rot_angle(src.q(side+'腕捩'),np.radians(110),np.radians(15))
        fa_tw=clamp_rot_angle(src.q(side+'手捩'),np.radians(110),np.radians(15))
        upper=mul(shoulder,mul(src.q(side+'腕'),ua_tw))
        lower=mul(upper,mul(src.q(side+'ひじ'),fa_tw))
        hand=mul(lower,src.q(side+'手首'))
        arm_axis=source_arm_axis(src,side,lateral)
        for i,d in [(j+1,upper),(j+2,lower)]:
            put(i,mul(d,arc(r[i+1]-r[i],arm_axis)))
        palm=arc(r[30+h*15]-r[j+3],arm_axis)
        put(j+3,mul(hand,palm))
        for finger,label in enumerate(['親指','人指','中指','薬指','小指']):
            turn=hand
            for k in range(3):
                turn=mul(turn,src.q(side+label+str(k+int(finger!=0))))
                put(24+h*15+3*finger+k,mul(turn,palm))
        j=16+4*h
        thigh=mul(hip,src.q(side+'足'))
        shin=mul(thigh,src.q(side+'ひざ'))
        ankle=mul(shin,src.q(side+'足首'))
        ik=side+'足IK'
        on=src.enabled[ik][:,None]
        if on.any():
            control=src.get(ik)
            base=src.get(ik+'親')
            offset=base[:,:3]+rot(base[:,3:],control[:,:3])+lateral*.85
            goal=src.root+rot(src.heading,offset)
            start=rot(hip,r[j]-r[2])
            reach=(goal-src.pos)*scale-start
            reach[:,2]+=r[j+2,2]-r[2,2]
            a,b=r[j+1]-r[j],r[j+2]-r[j+1]
            la,lb=np.linalg.norm(a),np.linalg.norm(b)
            d=np.clip(length(reach),abs(la-lb)+.001,la+lb-.001)
            ray=norm(reach)
            along=(la*la-lb*lb+d*d)/(2*d)
            # Anatomically consistent knee pole with frame-to-frame parallel transport:
            # cross(ray, thigh_right) uses character RIGHT (+Y) for BOTH legs (never asymmetric lateral +-Y),
            # smoothly sweeping from +FWD (hanging leg) to +UP (high forward kick) with zero 180-deg flips.
            pole=rot(thigh,FWD)
            proj=pole-ray*dot(pole,ray)
            proj_len=length(proj)
            thigh_right=rot(thigh,RIGHT)
            sagittal=np.cross(ray,thigh_right)
            sag_len=length(sagittal)
            fb_pole=rot(hip,FWD)
            fb_proj=fb_pole-ray*dot(fb_pole,ray)
            fb_len=length(fb_proj)
            bend=np.zeros_like(ray)
            prev=None
            for t in range(n):
                rt=ray[t]
                pl=float(proj_len[t,0])
                sl=float(sag_len[t,0])
                if pl>=.25:
                    cand=proj[t]/pl
                else:
                    s_vec=sagittal[t]/max(sl,1e-12) if sl>.15 else (fb_proj[t]/max(float(fb_len[t,0]),1e-12))
                    if pl>.05:
                        p_vec=proj[t]/pl
                        if float(p_vec@s_vec)<0:s_vec=-s_vec
                        wp=(pl-.05)/.20
                        wp=wp*wp*(3.-2.*wp)
                        v=p_vec*wp+s_vec*(1.-wp)
                        vn=float(np.linalg.norm(v))
                        cand=v/vn if vn>1e-6 else s_vec
                    else:
                        cand=s_vec
                if prev is not None and bool(on[t,0]) and bool(on[t-1,0]):
                    pt=prev-rt*float(prev@rt)
                    ptn=float(np.linalg.norm(pt))
                    if ptn>1e-6:
                        pt=pt/ptn
                        if pl<.35:
                            if float(cand@pt)<0.:
                                cand=pt
                            else:
                                wt=pl/.35
                                wt=wt*wt*(3.-2.*wt)
                                v=cand*wt+pt*(1.-wt)
                                vn=float(np.linalg.norm(v))
                                cand=v/vn if vn>1e-6 else pt
                cand=cand-rt*float(cand@rt)
                cn=float(np.linalg.norm(cand))
                if cn<1e-6:
                    cand=np.cross(rt,RIGHT)
                    if np.linalg.norm(cand)<1e-6:cand=np.cross(rt,FWD)
                    cand=cand/np.linalg.norm(cand)
                else:
                    cand=cand/cn
                bend[t]=cand
                prev=cand if bool(on[t,0]) else None
            knee=ray*along+bend*np.sqrt(np.maximum(0,la*la-along*along))
            thigh=np.where(on,mul(safe_arc(rot(thigh,a),knee,bend),thigh),thigh)
            shin=np.where(on,mul(safe_arc(rot(shin,b),ray*d-knee,bend),shin),shin)
            # True MMD 1-bone Toe-IK Aim from shin frame: FootIK drives ankle position + child ToeIK direction,
            # never blindly copying flipped upside-down FootIK roll onto the ankle!
            q_ik_w=mul(src.heading,mul(base[:,3:],control[:,3:]))
            toe_rest=r[j+3]-r[j+2]
            toe_ik_pos=src.get(side+'つま先IK')[:,:3]*scale
            target_toe=rot(q_ik_w,toe_rest+toe_ik_pos)
            shin_base=mul(shin,src.q(side+'足首')) if (side+'足首' in src.bones) else shin
            neutral_toe=rot(shin_base,toe_rest)
            ankle_aim=mul(safe_arc(neutral_toe,target_toe,rot(shin_base,lateral)),shin_base)
            ankle=np.where(on,ankle_aim,ankle)
        put(j,thigh)
        put(j+1,shin)
        put(j+2,ankle)
        put(j+3,mul(ankle,src.q(side+'足先EX')))
    # The lab stage is flat. Keep the source lift and only correct below-plane toes.
    depth=np.maximum(0,-p[:,[19,23],2].min(axis=1))
    lift=depth.copy()
    for k in range(1,7):
        fade=.5+.5*np.cos(np.pi*k/7)
        lift[k:]=np.maximum(lift[k:],depth[:-k]*fade)
        lift[:-k]=np.maximum(lift[:-k],depth[k:]*fade)
    travel[:,2]+=lift
    p[:,:,2]+=lift[:,None]
    # Store adjacent samples in the same quaternion hemisphere.
    signs=np.where(dot(local[1:],local[:-1])<0,-1,1)
    local[1:]*=np.cumprod(signs,axis=0)
    return p,local,rot(basis,travel)

