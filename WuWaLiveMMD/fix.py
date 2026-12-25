from adapter import *
rig=dict(rigs())

def acc(q,ix,basis):
 c=q[:,ix[:24]].astype(float)
 c[:,0]=mul(inv(basis),c[:,0])
 for j in range(1,24):
  c[:,j]=mul(c[:,5 if j in (8,12) else 2 if j in (16,20) else j-1],c[:,j])
 return c
def evalpart(model,q,ix,ref,pos,src):
 _,parent,rest,bind,basis=rig[model]
 assert np.all(parent[ix[[17,18,19,21,22,23]]]==ix[[16,17,18,20,21,22]])
 c=acc(q,ix,basis)
 for side,j in zip('左右',(16,20)):
  k,u,v=ix[j+1:j+4]
  thigh=c[:,j]
  shin=c[:,j+1]
  foot=c[:,j+2]
  leg=ref[u,5:8].astype(float)
  # hinge direction from thigh frame without imposing a twist around the shin
  refshin=mul(thigh,ref[k,1:5])
  axis=rot(shin,leg)
  new_shin=mul(arc(rot(refshin,leg),axis),refshin)
  desired=foot
  ik=side+'足IK'
  use_fk=src.enabled[ik].any() and np.max(abs(src.q(ik+'親',ik)[:,:3]))<1e-5 and any(side+suffix in src.bones for suffix in ('足首','足','ひざ'))
  if use_fk:
   fk=mul(mul(c[:,2],inv(bind[ix[2]])),src.q(side+'足',side+'ひざ',side+'足首'))
   desired=np.where(src.enabled[ik][:,None],mul(fk,bind[u]),foot)
  # express foot rotation relative to neutral ankle in calf space
  dq=mul(mul(inv(new_shin),desired),inv(ref[u,1:5]))
  ax=norm(leg)
  tw=norm(np.concatenate((ax*dot(dq[:,:3],ax),dq[:,3:]),axis=1))
  angle=(2*np.arctan2(dot(tw[:,:3],ax),tw[:,3:])+np.pi)%(2*np.pi)-np.pi
  limit=np.radians(20)
  turn=np.sign(angle)*np.maximum(abs(angle)-limit,0)
  corrective=np.sign(turn)*np.minimum(abs(turn),np.radians(14))
  new_shin=mul(new_shin,np.hstack([ax*np.sin(corrective/2),np.cos(corrective/2)]))
  residual=turn-corrective
  local=mul(mul(inv(new_shin),desired),inv(ref[u,1:5]))
  local=mul(np.hstack([-ax*np.sin(residual/2),np.cos(residual/2)]),local)
  q[:,k]=mul(inv(thigh),new_shin)
  q[:,u]=mul(local,ref[u,1:5])
  newfoot=mul(new_shin,q[:,u])
  assert np.max(abs(axis-rot(new_shin,leg)))<.001
  toe=ref[v,5:8]
  if use_fk or np.max(abs(residual))>=1e-6:
   old=rot(foot,toe)
   new=rot(newfoot,toe)
   # Keep the contact height, let lifted toes follow the animated ankle.
   weight=np.clip(1-pos[:,j+3,2:3]/length(toe),0,1)
   weight=weight*weight*(3-2*weight)
   z=new[:,2:3]+weight*(old[:,2:3]-new[:,2:3])
   z=np.maximum(z,-pos[:,j+2,2:3])
   # Use the foot yaw when its toe vector becomes vertical.
   heading=mul(newfoot,inv(bind[u]))
   heading[:,:2]=0
   level=rot(mul(norm(heading),bind[u]),toe)
   horizontal=norm(level[:,:2])*length(old[:,:2])
   target=norm(horizontal*weight+new[:,:2]*(1-weight))*np.sqrt(np.maximum(0,dot(old,old)-z*z))
   goal=np.column_stack((target,z))
   q[:,u]=norm(mul(inv(new_shin),mul(arc(new,goal),newfoot)))
   assert np.max(abs(rot(mul(new_shin,q[:,u]),toe)[:,2:3]-z))<.001


   local=q[:,u].astype(float)
   local[1:]*=np.cumprod(np.where(dot(local[1:],local[:-1])<0,-1,1),axis=0)
   kernel=np.hanning(13)
   local=norm(np.column_stack([np.convolve(np.pad(t,6,mode='edge'),kernel,'valid') for t in local.T]))
   actual=mul(new_shin,local)
   tip=rot(actual,toe)
   contact=weight**6
   z=np.maximum(-pos[:,j+2,2:3],contact*z+(1-contact)*tip[:,2:3])
   goal=np.column_stack((norm(tip[:,:2])*np.sqrt(np.maximum(0,dot(tip,tip)-z*z)),z))
   q[:,u]=norm(mul(inv(new_shin),mul(arc(tip,goal),actual)))


   # Yaw about stage up leaves toe height and ankle position unchanged.
   # Solve for the nearest yaw giving the requested local axial angle.
   current=mul(q[:,u],inv(ref[u,1:5]))
   up=rot(inv(new_shin),UP)
   tangent=mul(np.column_stack((up,np.zeros(len(up)))),current)
   a=dot(current[:,:3],ax)
   b=current[:,3:]
   angle=(2*np.arctan2(a,b)+np.pi)%(2*np.pi)-np.pi
   goal=np.tan(np.clip(angle,-limit,limit)/2)
   sensitivity=dot(tangent[:,:3],ax)-goal*tangent[:,3:]
   correction=2*np.arctan((goal*b-a)*sensitivity/(sensitivity**2+.035))
   correction=np.clip(correction,-limit,limit)
   yaw=np.column_stack((up*np.sin(correction/2),np.cos(correction/2)))
   q[:,u]=norm(mul(yaw,q[:,u]))
   assert np.max(abs(rot(mul(new_shin,q[:,u]),toe)[:,2:3]-z))<.001

  # Anatomical ankle soft joint limits (pitch / roll / twist in bind calf frame) to guarantee
  # no wild VMD keyframe or contact lift can ever break or over-invert the ankle!
  dq_an=mul(q[:,u],inv(ref[u,1:5]))
  toe_in_shin=rot(ref[u,1:5],toe)
  ax_fwd=norm(toe_in_shin-ax*dot(toe_in_shin,ax))
  # Sign ax_lat so positive pitch = plantarflexion (pointing toe down along +ax), negative = dorsiflexion!
  ax_lat=norm(np.cross(ax_fwd,ax))
  tw_an=norm(np.concatenate((ax*dot(dq_an[:,:3],ax),dq_an[:,3:]),axis=1))
  tw_deg=(2*np.arctan2(dot(tw_an[:,:3],ax),tw_an[:,3:])+np.pi)%(2*np.pi)-np.pi
  sw_an=mul(dq_an,inv(tw_an))
  sw_sgn=np.where(sw_an[:,3:4]<0,-1.,1.)
  sw_an=sw_an*sw_sgn
  sw_vn=length(sw_an[:,:3])
  sw_ang=2*np.arctan2(sw_vn,np.clip(sw_an[:,3:4],0.,1.))
  sw_vec=np.where(sw_vn>1e-7,sw_an[:,:3]/np.maximum(sw_vn,1e-7)*sw_ang,0.)
  pitch=dot(sw_vec,ax_lat)
  roll=dot(sw_vec,ax_fwd)
  # Generous anatomical range: dorsiflexion -58 deg, plantarflexion +78 deg, roll +-34 deg, twist +-24 deg
  pitch_c=soft_clamp(pitch,np.radians(-58),np.radians(78),np.radians(10))
  roll_c=soft_clamp(roll,np.radians(-34),np.radians(34),np.radians(8))
  tw_c=soft_clamp(tw_deg,np.radians(-24),np.radians(24),np.radians(5))
  vec_c=ax_lat*pitch_c+ax_fwd*roll_c
  ang_c=length(vec_c)
  sw_c=np.where(ang_c>1e-7,np.concatenate((vec_c/np.maximum(ang_c,1e-7)*np.sin(ang_c/2),np.cos(ang_c/2)),axis=1),I)
  tw_cq=np.hstack([ax*np.sin(tw_c/2),np.cos(tw_c/2)])
  dq_clamped=norm(mul(sw_c,tw_cq))
  q[:,u]=norm(mul(dq_clamped,ref[u,1:5]))

def lift_floor(model,q,ix,ref,tr):
 # Re-apply smooth cosine floor contact lift after ankle joint clamping so toes never clip below z=0.
 from framing import fk
 _,_,_,_,basis=rig[model]
 toe_z=fk(model,q,ix,ref,tr)[:,[19,23],2].min(axis=1)
 depth=np.maximum(0.,-toe_z)
 if depth.max()>1e-5:
  lift=depth.copy()
  for k in range(1,7):
   fade=.5+.5*np.cos(np.pi*k/7)
   lift[k:]=np.maximum(lift[k:],depth[:-k]*fade)
   lift[:-k]=np.maximum(lift[:-k],depth[k:]*fade)
  delta=np.zeros_like(tr)
  delta[:,2]=lift
  tr=tr+rot(basis,delta)
 return tr
