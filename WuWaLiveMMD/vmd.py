"""Sample paired VMD control tracks in shared source units. No target bind offsets."""
from functools import lru_cache
import bisect, collections, math, struct, zipfile
from pathlib import Path

CENTER, GROOVE = 'センター', 'グルーブ'
def canonical(name):
    return name.translate(str.maketrans('０１２３４５６７８９ＩＫ','0123456789IK'))

def curve(raw, channel, u):
    return bezier_weight(raw[channel],raw[channel+4],raw[channel+8],raw[channel+12],u)

# Authored tracks frequently share the same control points and key spacing.
@lru_cache(maxsize=32768)
def bezier_weight(x,y,z,w,u):
    x,y,z,w=x/127,y/127,z/127,w/127
    if x == y and z == w:
        return u
    def cubic(a,b,t):
        return 3*(1-t)*t*((1-t)*a+t*b)+t**3
    lo,hi=0.,1.
    for _ in range(24):
        mid=(lo+hi)/2
        if cubic(x,z,mid)<u:
            lo=mid
        else:
            hi=mid
    return cubic(y,w,(lo+hi)/2)

def sample(track,t):
    times,keys=track
    j=bisect.bisect_left(times,t)
    if j==len(times) or j==0 or times[j]==t:
        return keys[times[min(j,len(times)-1)]][0]
    a,b=times[j-1:j+1]
    p=keys[a][0]
    q,raw=keys[b]
    u=(t-a)/(b-a)
    if raw is None:
        return (p[0]+u*(q[0]-p[0]),)
    pos=tuple(p[i] if p[i]==q[i] else p[i]+curve(raw,i,u)*(q[i]-p[i]) for i in range(3))
    r,s=p[3:],q[3:]
    dot=sum(x*y for x,y in zip(r,s))
    if dot<0:
        s=tuple(-v for v in s)
    angle=math.acos(min(1.,abs(dot)))
    v=curve(raw,3,u)
    l,h=(1-v,v) if angle<1e-5 else (math.sin((1-v)*angle),math.sin(v*angle))
    rot=tuple(l*x+h*y for x,y in zip(r,s))
    return pos+tuple(x/math.hypot(*rot) for x in rot)

def read(data):
    if data[:30].rstrip(b'\0')!=b'Vocaloid Motion Data 0002':
        raise ValueError('Expected VMD2')
    offset=50
    result=[]
    for fmt in ('<15sI7f64s','<15sIf'):
        tracks=collections.defaultdict(dict)
        count,=struct.unpack_from('<I',data,offset)
        offset+=4
        for _ in range(count):
            name,t,*values=struct.unpack_from(fmt,data,offset)
            offset+=struct.calcsize(fmt)
            name=name.split(b'\0')[0].decode('cp932','surrogateescape')
            raw=values.pop() if len(values)>1 else None
            if not all(map(math.isfinite,values)):
                raise ValueError('nonfinite VMD key')
            tracks[canonical(name)][t]=(tuple(values),raw)
        result.append({k:(sorted(v),v) for k,v in tracks.items()})
    switches=collections.defaultdict(dict)
    for size in (61,28,9):
        if offset==len(data):break
        count,=struct.unpack_from('<I',data,offset)
        offset+=4+count*size
        if offset>len(data):raise ValueError('Truncated VMD')
    if offset<len(data):
        count,=struct.unpack_from('<I',data,offset)
        offset+=4
        for _ in range(count):
            t,visible,n=struct.unpack_from('<IBI',data,offset)
            offset+=9
            for _ in range(n):
                name,enabled=struct.unpack_from('<20sB',data,offset)
                offset+=21
                switches[canonical(name.split(b'\0')[0].decode('cp932','surrogateescape'))][t]=bool(enabled)
    if offset!=len(data):raise ValueError('Unexpected trailing VMD data')
    return (*result,switches)

def load(source,roles):
    if source:
        with zipfile.ZipFile(source) as archive:
            def entry(role):
                matches=[p for p in archive.namelist() if p.split('/')[-1]==role]
                if len(matches)!=1:
                    raise ValueError('Expected one archive entry for '+role)
                return read(archive.read(matches[0]))
            return [entry(r) for r in roles]
    return [read(Path(r).read_bytes()) for r in roles]


