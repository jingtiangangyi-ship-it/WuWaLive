from fix import *
def fk(model,q,ix,ref,travel):
 _,par,rest,bind,basis=rig[model]
 c=acc(q,ix,basis)
 pos=np.zeros((len(q),24,3))
 pos[:,0]=rest[ix[0]]+rot(inv(basis),travel)
 for k in range(1,24):
  j=5 if k in [8,12] else 2 if k in [16,20] else k-1
  pos[:,k]=pos[:,j]+rot(mul(c[:,j],inv(bind[ix[j]])),rest[ix[k]]-rest[ix[j]])
 return pos
