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
 clearance=np.full(len(q),np.pi)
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
  # Remaining angular clearance for the optional solo stance adjustment.
  margin=np.minimum.reduce((pitch_c+np.radians(58),np.radians(78)-pitch_c,
                            np.radians(34)-abs(roll_c),np.radians(24)-abs(tw_c)))
  clearance=np.minimum(clearance,margin[:,0])
  vec_c=ax_lat*pitch_c+ax_fwd*roll_c
  ang_c=length(vec_c)
  sw_c=np.where(ang_c>1e-7,np.concatenate((vec_c/np.maximum(ang_c,1e-7)*np.sin(ang_c/2),np.cos(ang_c/2)),axis=1),I)
  tw_cq=np.hstack([ax*np.sin(tw_c/2),np.cos(tw_c/2)])
  dq_clamped=norm(mul(sw_c,tw_cq))
  q[:,u]=norm(mul(dq_clamped,ref[u,1:5]))
 return clearance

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

def recover_bounce(model,q,ix,pos,tr,source_z,clearance):
 # Solo FK only. Preserve the planted feet and keep the static height correction.
 _,_,rest,_,basis=rig[model]
 leg=rest[ix[2],2]-rest[ix[[18,22]],2].mean()
 lift=tr[:,2]-source_z+min(rest[ix[[19,23]],2])
 def fade(x):
  t=np.clip(x,0.,1.)
  return t*t*(3.-2.*t)
 standing=fade((pos[:,2,2]/leg-.6)/.3)
 supported=1.-fade(pos[:,[19,23],2].min(1)/(.04*leg))
 active=(standing*supported)>.5
 if not active.any():return
 offset=np.percentile(lift[active],25)
 excess=np.maximum(0.,lift-offset)
 # Limit the change to 1.2% of leg length. Fade out near a straight knee.
 drop=.012*leg*np.tanh(excess/(.012*leg))*standing*supported
 room=fade((clearance-np.radians(4))/np.radians(6))
 legs=[]
 for j in (16,20):
  a=pos[:,j+1]-pos[:,j]
  b=pos[:,j+2]-pos[:,j+1]
  legs.append((j,a,b))
  bend=length(np.cross(norm(a),norm(b)))[:,0]
  room*=fade((bend-.08)/.48)
 drop*=room
 if not drop.any():return
 # Anticipate contact changes without adding latency or increasing the allowed drop.
 kernel=np.hanning(11)
 smooth=np.convolve(np.pad(drop,5,mode='edge'),kernel/kernel.sum(),mode='valid')
 drop=np.minimum(drop,smooth)
 c=acc(q,ix,basis)
 for j,a,b in legs:
  contact=1.-fade((pos[:,j+3,2]/leg-.015)/.12)
  delta=drop*contact
  use=delta>1e-7
  if not use.any():continue
  a,b=a[use],b[use]
  target=a+b+delta[use,None]*UP
  ray=norm(target)
  # Use the original bend plane, keeping the ankle and foot orientation fixed.
  pole=norm(a-ray*dot(a,ray))
  solve_stance_leg(q,ix,c,j,use,a,b,target,ray,pole)
 tr[:,2]-=drop

def smooth_ramp(x):
 t=np.clip(x,0.,1.)
 return t*t*(3.-2.*t)

def solve_stance_leg(q,ix,c,j,use,a,b,target,ray,pole):
 along=(dot(target,target)+dot(a,a)-dot(b,b))/(2*length(target))
 knee=ray*along+pole*np.sqrt(np.maximum(0.,dot(a,a)-along**2))
 thigh=mul(arc(a,knee),c[use,j])
 shin=mul(arc(b,target-knee),c[use,j+1])
 q[use,ix[j]]=mul(inv(c[use,2]),thigh)
 q[use,ix[j+1]]=mul(inv(thigh),shin)
 q[use,ix[j+2]]=mul(inv(shin),c[use,j+2])

def stabilize_stance(model,q,ix,pos,tr,clearance):
 # Solo FK only, at 60 Hz. A symmetric window removes local drift without
 # delaying the next step or changing a uniform deliberate glide.
 _,_,rest,_,basis=rig[model]
 leg=rest[ix[2],2]-rest[ix[[18,22]],2].mean()
 def average(x,radius):
  kernel=np.hanning(2*radius+1)
  return np.convolve(np.pad(x,radius,mode='edge'),kernel/kernel.sum(),mode='valid')
 standing=smooth_ramp((pos[:,2,2]/leg-.68)/.2)
 room=smooth_ramp((clearance-np.radians(6))/np.radians(6))
 support=[]
 for j in (16,20):
  ankle,toe=pos[:,j+2],pos[:,j+3]
  speed=np.maximum(length(np.diff(ankle,axis=0)),length(np.diff(toe,axis=0)))[:,0]
  speed=np.maximum(np.r_[0.,speed],np.r_[speed,0.])
  contact=1.-smooth_ramp((toe[:,2]/leg-.012)/.035)
  contact*=1.-smooth_ramp((speed/leg-.0035)/.006)
  weight=contact*standing
  mass=average(weight,16)
  planted=weight*smooth_ramp((mass-.45)/.45)
  anchor=np.column_stack([average(weight*x,16) for x in toe[:,:2].T])/np.maximum(mass[:,None],1e-8)
  drift=anchor-toe[:,:2]
  drift*=np.minimum(1.,(.021*leg)/np.maximum(length(drift),1e-8))
  a=pos[:,j+1]-pos[:,j]
  b=pos[:,j+2]-pos[:,j+1]
  bend=length(np.cross(norm(a),norm(b)))[:,0]
  gain=room*smooth_ramp((bend-.10)/.34)*smooth_ramp((length(a+b)[:,0]/leg-.5)/.25)
  support.append((planted,drift,gain))
 # Transfer a little weight toward the loaded leg only when the other
 # foot is clear. Counter the pelvis translation at the planted ankle.
 offset=np.zeros((len(pos),3))
 # A rigid two-foot stance has one shared translation. Blending the
 # two estimates avoids correcting the same root drift twice.
 total=np.maximum(1.,support[0][0]+support[1][0])
 for (weight,drift,gain),foot,other in zip(support,(18,22),(23,19)):
  offset[:,:2]+=(weight*(1.-gain)/total)[:,None]*drift
  loaded=weight*gain*smooth_ramp((pos[:,other,2]/leg-.05)/.12)
  offset[:,:2]+=loaded[:,None]*(pos[:,foot,:2]-pos[:,2,:2])*.045
 offset[:,:2]=np.column_stack([average(x,4) for x in offset[:,:2].T])
 offset*=np.minimum(1.,.012*leg/np.maximum(length(offset),1e-8))
 # Preserve clip boundaries and release both feet in flight.
 frames=np.arange(len(pos))
 fade=smooth_ramp(np.minimum(frames,len(pos)-1-frames)/8.)
 offset*=(fade*standing*np.maximum(support[0][0],support[1][0]))[:,None]
 c=acc(q,ix,basis)
 for j,(weight,drift,gain) in zip((16,20),support):
  a=pos[:,j+1]-pos[:,j]
  b=pos[:,j+2]-pos[:,j+1]
  delta=np.zeros_like(offset)
  delta[:,:2]=drift*(weight*fade)[:,None]
  delta-=offset*(1.-smooth_ramp((pos[:,j+3,2:3]/leg-.02)/.08))
  delta*=gain[:,None]
  # Stay inside the two-link reach and away from the straight-knee pole.
  span=a+b
  slack=(length(a)+length(b))**2-dot(span,span)
  change=2*dot(span,delta)+dot(delta,delta)
  delta*=np.minimum(1.,.32*np.maximum(slack,0.)/np.maximum(abs(change),1e-8))
  use=length(delta)[:,0]>1e-6
  if not use.any():continue
  a,b=a[use],b[use]
  target=a+b+delta[use]
  ray=norm(target)
  original=norm(a+b)
  pole=rot(arc(original,ray),norm(a-original*dot(a,original)))
  solve_stance_leg(q,ix,c,j,use,a,b,target,ray,pole)
 tr+=rot(basis,offset)

def settle(signal):
 # Sample the step response of a damped spring at the 60 Hz bake rate.
 # Only the added movement trails the beat. Leave clip endpoints unchanged.
 t=np.arange(16)/60.
 w=2*np.pi*5
 damping=.68
 wd=w*np.sqrt(1.-damping*damping)
 response=1.-np.exp(-damping*w*t)*(np.cos(wd*t)+damping*w/wd*np.sin(wd*t))
 kernel=np.diff(response)/response[-1]
 padded=np.pad(signal,((len(kernel)-1,0),(0,0)),mode='edge')
 delayed=np.column_stack([np.convolve(channel,kernel,'valid') for channel in padded.T])
 fade=np.clip(np.arange(len(signal)-1,-1,-1)/6.,0.,1.)[:,None]
 return signal+.55*fade*(delayed-signal)

def distribute_spine(q,ix,c,rest,bind):
 # Bind-relative distribution. Neither the pelvis nor the final chest orientation moves.
 hip,lower,upper,chest=mul(c[:,2:6],inv(bind[ix[2:6]])).transpose(1,0,2)
 a,b=np.diff(rest[ix[3:6]],axis=0)
 original=rot(lower,a)+rot(upper,b)
 def blend(current,fraction):
  # Both dot factors make the correction independent of the quaternion hemisphere.
  goal=(1.-fraction)*dot(current,hip)*hip+fraction*dot(current,chest)*chest
  delta=mul(inv(current),norm(current+.65*goal))
  return mul(current,norm(settle(delta)))
 low=blend(lower,1./3.)
 high=blend(upper,2./3.)
 proposed=rot(low,a)+rot(high,b)
 # Taper the bend when it would shorten or lengthen the torso, then restore its direction.
 # Retain the source curvature in deep bows, where flexion is already spread across the back.
 upright=dot(rot(hip,UP),rot(chest,UP))
 weight=smooth_ramp((upright-.42)/.25)/np.sqrt(1.+((length(proposed)-length(original))/.12)**2)
 low=norm(lower+weight*(low-lower))
 high=norm(upper+weight*(high-upper))
 align=arc(rot(low,a)+rot(high,b),original)
 c[:,3]=mul(mul(align,low),bind[ix[3]])
 c[:,4]=mul(mul(align,high),bind[ix[4]])
 local=mul(inv(c[:,2:5]),c[:,3:6])
 q[:,ix[3:6]]=np.where(dot(local,q[:,ix[3:6]])<0,-local,local)

def repair_arm_midpoint(upper):
 # Interpolating arm and roll independently can insert a flip between sound keys.
 # Bridge the composed rotation if BOTH half-steps exceed 120 deg and the keys agree within 50 deg.
 left,mid,right=upper[:-2:2],upper[1:-1:2],upper[2::2]
 ends=dot(left,right)
 broken=(abs(dot(left,mid))<.5)&(abs(dot(mid,right))<.5)&(abs(ends)>np.cos(np.radians(25.)))
 mid[:]=np.where(broken,norm(left+np.sign(ends)*right),mid)

def link_shoulders(q,ix,c,rest,bind):
 chest=mul(c[:,5],inv(bind[ix[5]]))
 for j in (8,12):
  # Drive only the missing part of the clavicle lift and forward reach in chest space.
  clav,arm,fore=np.diff(rest[ix[j:j+4]],axis=0)
  shoulder,upper,lower=mul(c[:,j:j+3],inv(bind[ix[j:j+3]])).transpose(1,0,2)
  collar=rot(shoulder,clav)
  humerus=rot(upper,arm)
  reach=humerus+rot(lower,fore)
  direction=rot(inv(chest),norm(humerus))
  authored=rot(inv(chest),norm(collar))-norm(clav)
  drive=np.maximum(0.,(direction+[0.,0.,.3])*[.18,0.,.245])
  drive=np.maximum(0.,drive-np.maximum(0.,authored))
  # WuWaLiveRoll splits axial rotation at +/-180 degrees. Fade out before a lift
  # could push the upper-arm twist helpers across that discontinuity.
  arm_bind=mul(inv(bind[ix[j]]),bind[ix[j+1]])
  clearance=abs(dot(q[:,ix[j+1]],arm_bind))
  room=smooth_ramp((clearance-.04)/.16)
  drive=settle(drive)*room
  # A rotation about the clavicle-to-wrist line preserves reach without elbow IK.
  axis=norm(collar+reach)
  tangent=np.cross(axis,norm(collar))
  projected=dot(rot(chest,drive),tangent)/(dot(tangent,tangent)+.12)
  theta=.069*np.tanh(projected/.069)
  theta*=np.minimum(1.,length(reach)/(2.*length(clav)))
  turn=np.column_stack((axis*np.sin(theta*.5),np.cos(theta*.5)))
  moved=rot(turn,collar)
  # Add posterior tilt around the clavicle itself. Counter-rotate the upper arm below.
  tilt=-np.sign(clav[1])*.18*drive[:,2:3]
  axial=np.column_stack((norm(moved)*np.sin(tilt*.5),np.cos(tilt*.5)))
  joint=mul(axial,mul(arc(collar,moved),c[:,j]))
  arm_world=mul(arc(reach,reach+collar-moved),c[:,j+1])
  q[:,ix[j]]=np.where(room>0,mul(inv(c[:,5]),joint),q[:,ix[j]])
  q[:,ix[j+1]]=np.where(room>0,mul(inv(joint),arm_world),q[:,ix[j+1]])

def refine_upper_body(model,q,ix,src):
 _,_,rest,bind,basis=rig[model]
 for j in (9,13):
  repair_arm_midpoint(q[:,ix[j]])
 c=acc(q,ix,basis)
 if not np.any(np.abs(src.q('上半身3')[:,:3])>1e-6):
  distribute_spine(q,ix,c,rest,bind)
 link_shoulders(q,ix,c,rest,bind)

def torso_capsules(model,count):
 # Read only the XPA1 collision prefix, in model space. Older imports
 # without a local physics rig still use the original conversion.
 path=Path(__file__).parent/'xpbd'/'assets'/f'model_{model}.xpa'
 if not path.is_file():return []
 with path.open('rb') as stream:
  magic,index,bones,edges,caps,_=np.fromfile(stream,'<i4',6)
  if (magic,index,bones)!=(0x31415058,model,count) or min(edges,caps)<0:
   raise ValueError('Incompatible XPA1 contact rig')
  stream.seek(96*int(bones)+16*int(edges),1)
  data=np.fromfile(stream,'<f4',10*int(caps)).reshape(caps,10)
 return data[(data[:,1]>=2)&(data[:,1]<=5)]

def arm_contact_turns(model,q,ix,pos):
 _,_,rest,bind,basis=rig[model]
 caps=torso_capsules(model,q.shape[1])
 if not len(caps):return
 # Some cloth capsules include wide costume pieces. Do not let a single
 # outsized waist proxy push the arms outward throughout an entire clip.
 width=np.linalg.norm(rest[ix[13]]-rest[ix[9]])
 caps[:,8:]=np.minimum(caps[:,8:],.75*width)
 c=acc(q,ix,basis)
 skin=mul(c,inv(bind[ix[:24]]))
 scale=(rest[ix[2],2]-rest[ix[[18,22]],2].mean())/75.
 # Sample the forearm and palm. The knuckle centroid follows the wrist,
 # independently of the finger pose.
 arms=[]
 for wrist,first in ((11,27),(15,42)):
  hand=rest[ix[first:first+12:3]].mean(axis=0)-rest[ix[wrist]]
  elbow=pos[:,wrist-1]
  tip=pos[:,wrist]
  arms.append(np.stack([elbow,(elbow+tip)*.5,tip,tip+rot(skin[:,wrist],hand*.8)],axis=1))
 radius=scale*np.array([2.75,2.35,1.85,1.9])
 for side,j in enumerate((9,13)):
  points=arms[side]
  lever=points-pos[:,j,None]
  depth=radius-points[:,:,2]
  normal=np.broadcast_to(UP,points.shape).copy()
  def collide(start,end,r0,r1,share):
   axis=end-start
   delta=points-start[:,None]
   t=np.clip(dot(delta,axis[:,None])/np.maximum(dot(axis,axis)[:,None],1e-8),0.,1.)
   gap=delta-axis[:,None]*t
   overlap=(radius+r0+(r1-r0)*t[:,:,0]-length(gap)[:,:,0])*share
   deeper=overlap>depth
   normal[deeper]=norm(gap[deeper])
   depth[deeper]=overlap[deeper]
  for cap in caps:
   k=int(cap[1])
   start,end=[pos[:,k]+rot(skin[:,k],rot(inv(basis),v)-rest[ix[k]]) for v in (cap[2:5],cap[5:8])]
   collide(start,end,cap[8],cap[9],1.)
  other=arms[1-side]
  collide(other[:,0],other[:,2],radius[0],radius[2],.55)
  # Only swing the whole arm about its shoulder. Preserve the exact
  # authored elbow flexion, wrist roll and finger channels.
  grad=np.cross(lever,normal)
  push=np.maximum(0.,depth-.55*scale)
  weight=smooth_ramp(push/scale)
  torque=(grad*(push*weight)[:,:,None]).sum(axis=1)
  denom=(dot(grad,grad)[:,:,0]*weight).sum(axis=1)+(8.*scale)**2
  turn=torque/denom[:,None]
  turn*=np.minimum(1.,.085/np.maximum(length(turn),1e-8))
  kernel=np.hanning(9)
  turn=np.column_stack([np.convolve(np.pad(axis,4,mode='edge'),kernel/kernel.sum(),'valid') for axis in turn.T])
  # Keep the twist helper on its current branch, as in link_shoulders.
  neutral=mul(inv(bind[ix[j-1]]),bind[ix[j]])
  turn*=smooth_ramp((abs(dot(q[:,ix[j]],neutral))-.06)/.16)
  use=length(turn)[:,0]>1e-6
  swing=norm(np.column_stack((turn[use]*.5,np.ones(use.sum()))))
  local=mul(mul(inv(c[use,j-1]),swing),c[use,j])
  q[use,ix[j]]=norm(local)


def fit_hand_contacts(actors):
 # Without a source PMX, estimate intended proximity on a common skeleton.
 # Keep the authored gap, including deliberate near misses and hand crossings.
 skeletons=np.array([rest[ix[:24]] for ix,_,rest,_,_ in rig.values()])
 legs=skeletons[:,2,2]-skeletons[:,[18,22],2].mean(1)
 proportions=np.median((skeletons-skeletons[:,2:3])/legs[:,None,None],axis=0)
 heights=[rig[m][2][ix[2],2]-rig[m][2][ix[[18,22]],2].mean() for m,q,ix,pos in actors]
 scale=np.mean(heights)
 hands=[]
 for index,(model,q,ix,pos) in enumerate(actors):
  _,_,rest,bind,basis=rig[model]
  c=acc(q,ix,basis)
  skin=mul(c,inv(bind[ix[:24]]))
  ref=np.zeros_like(pos)
  ref[:,2]=pos[:,2]
  ref[:,2,2]+=scale-heights[index]
  for j in range(3,16):
   parent=5 if j in (8,12) else j-1
   ref[:,j]=ref[:,parent]+rot(skin[:,parent],(proportions[j]-proportions[parent])*scale)
  for j in (9,13):
   wrist=j+2
   fingers=27 if j==9 else 42
   palm=rest[ix[fingers:fingers+12:3]].mean(0)-rest[ix[wrist]]
   offset=rot(skin[:,wrist],palm*.72)
   point=pos[:,wrist]+offset
   proxy=ref[:,wrist]+offset*(scale/heights[index])
   hands.append((index,j,c,point,proxy,ref))

 for index,j,c,point,proxy,ref in hands:
  model,q,ix,pos=actors[index]
  height=heights[index]
  delta=np.zeros_like(point)
  mass=np.zeros_like(point[:,:1])
  def add_contact(actual,expected,radius,share):
   gap=length(expected)
   weight=smooth_ramp((radius-gap/scale)/.055)
   # Fast passes through a contact zone are not a held gesture.
   speed=length(np.gradient(expected,axis=0))
   weight*=smooth_ramp((.05-speed/scale)/.035)
   delta[:]+=weight*share*(expected-actual)
   mass[:]+=weight
  for other,arm,_,target,reference,_ in hands:
   if (other,arm)==(index,j):continue
   add_contact(point-target,proxy-reference,.16,.5)
  for joint,radius in ((7,.205),(3,.22)):
   add_contact(point-pos[:,joint],proxy-ref[:,joint],radius,1.)
  delta/=np.maximum(mass,1.)
  delta*=np.minimum(1.,.045*height/np.maximum(length(delta),1e-8))
  kernel=np.hanning(13)
  delta=np.column_stack([np.convolve(np.pad(v,6,mode='edge'),kernel/kernel.sum(),'valid') for v in delta.T])
  # Swing about the shoulder only. No elbow extension or wrist twist.
  lever=point-pos[:,j]
  turn=np.cross(lever,delta)/(dot(lever,lever)+(.12*height)**2)
  neutral=mul(inv(rig[model][3][ix[j-1]]),rig[model][3][ix[j]])
  turn*=smooth_ramp((abs(dot(q[:,ix[j]],neutral))-.08)/.16)
  turn*=np.minimum(1.,.09/np.maximum(length(turn),1e-8))
  use=length(turn)[:,0]>1e-6
  swing=norm(np.column_stack((turn[use]*.5,np.ones(use.sum()))))
  q[use,ix[j]]=norm(mul(inv(c[use,j-1]),mul(swing,c[use,j])))


def ground_motion(model,q,ix,pos,tr,src):
 # Resolve vertical translation after pose edits. All measurements are in stage cm.
 _,_,rest,_,basis=rig[model]
 leg=rest[ix[2],2]-rest[ix[[18,22]],2].mean()
 c=acc(q,ix,basis)
 shoe=[]
 path=Path(__file__).with_name('WuWaLiveSoles.inl')
 if path.is_file():
  for row in path.read_text(encoding='utf-8-sig').splitlines():
   if not row.startswith('{%d,'%model):continue
   _,bone,x,y,z=row.translate(str.maketrans('','','{}f')).rstrip(',').split(',')
   j=int(np.flatnonzero(ix==int(bone))[0])
   shoe.append(pos[:,j,2]+rot(c[:,j],np.array([x,y,z],float))[:,2])
 sole=np.minimum.reduce(shoe) if shoe else pos[:,[19,23],2].min(1)
 # A horizontal thigh, knee or shoulder can be lower than either shoe.
 # Use conservative soft-tissue clearances, not clothing collision volumes.
 joints=[2,3,4,5,7,9,10,11,13,14,15,16,17,18,20,21,22]
 radii=[.10,.085,.085,.09,.103,.043,.032,.02,.043,.032,.02,.072,.048,.032,.072,.048,.032]
 body=(pos[:,joints,2]-leg*np.array(radii)).min(1)
 low=np.minimum(sole,body)
 # Lower only near a planted foot. A raised IK target or ballistic FK motion
 # must not be mistaken for a stance just because the shoes are near the floor.
 planted=np.zeros(len(q))
 active=np.zeros(len(q),bool)
 for side,sign in zip('左右',(-1.,1.)):
  name=side+'足IK'
  on=src.enabled[name]
  if not on.any():continue
  base=src.get(name+'親')
  offset=base[:,:3]+rot(base[:,3:],src.get(name)[:,:3])+[0.,sign*.85,0.]
  target=src.root+rot(src.heading,offset)
  planted=np.maximum(planted,on*smooth_ramp((.22-target[:,2])/.18))
  active|=on
 speed=abs(np.gradient(sole))
 # The apex of a jump also has zero speed. Require a stable interval.
 window=np.lib.stride_tricks.sliding_window_view(np.pad(sole,5,mode='edge'),11)
 speed=np.maximum(speed,np.ptp(window,axis=1)/5.)
 fk_weight=smooth_ramp((.6-speed)/.45)*smooth_ramp((.04*leg-sole)/(.022*leg))
 weight=np.where(active,planted,fk_weight)
 # Toe-only rigs can have a smaller ankle clearance than the leg ratio implies.
 gap=.05*leg if shoe else .02*leg
 weight*=smooth_ramp((.135*leg-sole)/(.05*leg))*smooth_ramp((body-sole)/gap)
 correction=np.maximum(-low,0.)-weight*np.maximum(low,0.)
 # Anticipate deep contact and release it gradually. Compute the least
 # upper envelope of the height correction with a leg-relative slope limit.
 ramp=np.arange(len(q))*(.017*leg)
 forward=np.maximum.accumulate(correction+ramp)-ramp
 envelope=np.maximum.accumulate((forward-ramp)[::-1])[::-1]+ramp
 kernel=np.hanning(9)
 def filter_height(signal):
  return np.convolve(np.pad(signal,4,mode='edge'),kernel/kernel.sum(),'valid')
 smooth=filter_height(envelope)
 residual=np.maximum(0.,envelope-smooth-.12)
 tr[:,2]+=smooth+np.maximum(residual,filter_height(residual))
