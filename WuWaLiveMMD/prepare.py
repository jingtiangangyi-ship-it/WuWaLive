import numpy as np,struct,math,bisect,vmd
def camera(path,n,origin,scale):
    data=path.read_bytes()
    assert data.startswith(b'Vocaloid Motion Data 0002') and not any(data[50:58])
    count=struct.unpack_from('<I',data,58)[0]
    keys={}
    for k in range(count):
        t,d,x,y,z,pitch,yaw,roll,curves,fov,ortho=struct.unpack_from('<If3f3f24sIB',data,62+k*61)
        if not 1<fov<179 or ortho:raise ValueError('Unsupported camera projection')
        keys[t]=(np.array([x,y,z,pitch,yaw,roll,d,fov]),curves)
    times=sorted(keys)
    out=[]
    for frame in range(n):
        t=frame/2
        i=bisect.bisect_right(times,t)
        a=times[max(0,i-1)]
        q=keys[a][0]
        if i and i<len(times):
            b=times[i]
            end,curve=keys[b]
            if b-a>1:
                weights=[vmd.curve([curve[j+k] for k in (0,2,1,3) for _ in range(4)],0,(t-a)/(b-a)) for j in range(0,24,4)]
                # Camera blocks use x1,x2,y1,y2, unlike the bone channel layout.
                q=q+(end-q)*np.array([weights[j] for j in (0,1,2,3,3,3,4,5)])
        p,y=q[3:5]
        ray=stage(np.array([-math.sin(y)*math.cos(p),-math.sin(p),math.cos(y)*math.cos(p)]))
        # VMD stores a signed translation along the view axis. A zero/positive
        # distance still has a direction. Re-anchor in front without moving the eye.
        d=q[6]*scale
        pivot=(stage(q[:3])-origin)*scale
        distance=max(-d,80.)
        out.append([*(pivot+ray*(d+distance)),*ray,-distance,q[7],math.degrees(q[5])])
    return np.asarray(out,'<f')

from adapter import stage
