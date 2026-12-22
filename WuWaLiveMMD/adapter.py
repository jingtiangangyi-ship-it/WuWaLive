import numpy as np
from pathlib import Path
from vmd import sample, CENTER, GROOVE

I=np.array([0.,0.,0.,1.])
UP=np.array([0.,0.,1.])
FWD=np.array([1.,0.,0.])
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
            if name.endswith('捩'):
                # A brief roll excursion must have a large jump at both ends,
                # close endpoints and no comparable turn inside the excursion.
                keys=track[0]
                quats=norm(np.array([track[1][k][0][3:] for k in keys]))
                jumps=np.flatnonzero(abs(dot(quats[1:],quats[:-1])).ravel()<.5)
                consumed=-1
                for i,j in zip(jumps,jumps[1:]):
                    if i<=consumed:continue
                    a,b=keys[i],keys[j+1]
                    if b-a>5 or j-i>4:continue
                    left,right=quats[i],quats[j+1]
                    if abs(left@right)<.995:continue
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
    neck=mul(chest,src.q('首'))
    put(6,neck)
    put(7,mul(neck,src.q('頭')))
    for h,side in enumerate('左右'):
        j=8+4*h
        lateral=np.array([0.,2*h-1.,0.])
        shoulder=mul(chest,src.q(side+'肩P',side+'肩',side+'肩C'))
        put(j,shoulder)
        upper=mul(shoulder,src.q(side+'腕',side+'腕捩'))
        lower=mul(upper,src.q(side+'ひじ',side+'手捩'))
        hand=mul(lower,src.q(side+'手首'))
        # Estimate the source arm slope from a consistent forearm roll axis.
        roll=src.q(side+'手捩')[:,:3]
        useful=roll[length(roll).ravel()>.02]
        arm_axis=lateral
        if len(useful)>=8:
            unit=norm(useful)
            values,axes=np.linalg.eigh(unit.T@unit/len(unit))
            axis=axes[:,-1]
            if values[-1]>.98 and abs(axis@lateral)>.5:
                arm_axis=axis*np.sign(axis@lateral)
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
            pole=rot(thigh,FWD)
            bend=norm(pole-ray*dot(pole,ray))
            knee=ray*along+bend*np.sqrt(np.maximum(0,la*la-along*along))
            thigh=np.where(on,mul(arc(rot(thigh,a),knee),thigh),thigh)
            shin=np.where(on,mul(arc(rot(shin,b),ray*d-knee),shin),shin)
            ankle=np.where(on,mul(src.heading,mul(base[:,3:],control[:,3:])),ankle)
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

