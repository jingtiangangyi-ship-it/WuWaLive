import numpy as np
from fix import mul,inv,norm,dot
from framing import fk

def check_legs(m,q,ix,r,tr):
 ids=ix[[17,18,21,22]]
 local=mul(q[:,ids],inv(r[ids,1:5]))
 axis=norm(r[ids,5:8])
 twist=(2*np.degrees(np.arctan2(dot(local[:,:,:3],axis)[:,:,0],local[:,:,3]))+180)%360-180
 angle=2*np.degrees(np.arccos(np.clip(abs(np.sum(q[1:,ids]*q[:-1,ids],axis=2)),0,1)))
 low=fk(m,q,ix,r,tr)[:,[19,23],2].min()
 print('model',m,'twist',np.max(abs(twist),0).round(1),'step',angle.max(0).round(1),'min toe',round(float(low),3),flush=True)
 if abs(twist).max()>90 or angle.max()>90 or low<-.1:
  print(f'warning: model {m} has extreme authored leg motion (twist={abs(twist).max():.1f}, step={angle.max():.1f}, low={low:.3f}); continuing',flush=True)
