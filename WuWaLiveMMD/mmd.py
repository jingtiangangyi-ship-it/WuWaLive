"""F11 import helper. Use only the files selected in the dialog and the track list."""
import ctypes as ct
from ctypes import wintypes as wt
from contextlib import contextmanager
from pathlib import Path
import shutil
import hashlib, os, re, struct, subprocess, sys, tempfile, traceback, zipfile

root=Path(__file__).resolve().parent
sys.path.insert(0,str(root))
os.chdir(root)
import faces
os.environ['OPENBLAS_NUM_THREADS']='1'
library=root.parent/'WuWaLiveDances'
formats={'.wav':'wav','.mp3':'mp3','.flac':'flac','.ogg':'ogg','.m4a':'mov'}
limit=256*1024*1024
extras=('face-a.vmd','face-b.vmd','lip-a.vmd','lip-b.vmd','gaze-a.vmd','gaze-b.vmd')
body_bones={k.encode('cp932') for k in ('センター','下半身','上半身','左足','右足')}

class ImportFailure(Exception):
    pass

def choose(kind=None):
    class OpenFile(ct.Structure):
        _fields_=[('size',wt.DWORD),('owner',wt.HWND),('instance',wt.HINSTANCE),
            ('filter',wt.LPCWSTR),('custom',wt.LPWSTR),('customSize',wt.DWORD),
            ('index',wt.DWORD),('file',wt.LPWSTR),('maxFile',wt.DWORD),
            ('filename',wt.LPWSTR),('filenameSize',wt.DWORD),('initial',wt.LPCWSTR),
            ('title',wt.LPCWSTR),('flags',wt.DWORD),('offset',wt.WORD),('extension',wt.WORD),
            ('default',wt.LPCWSTR),('data',wt.LPARAM),('hook',ct.c_void_p),('template',wt.LPCWSTR),
            ('reserved',ct.c_void_p),('reservedValue',wt.DWORD),('flagsEx',wt.DWORD)]
    dialog=OpenFile()
    name=ct.create_unicode_buffer(32768)
    dialog.size=ct.sizeof(dialog)
    dialog.filter='MMD  ·  ZIP / VMD\0*.zip;*.vmd\0ZIP\0*.zip\0VMD\0*.vmd\0\0'
    if kind:
        dialog.filter='Audio\0*.wav;*.mp3;*.ogg;*.flac;*.m4a\0\0' if kind=='A' else 'VMD\0*.vmd\0\0'
    dialog.file=ct.cast(name,wt.LPWSTR)
    dialog.maxFile=len(name)
    dialog.title='WuWaLive  ·  MMD'
    dialog.flags=0x80000|0x1000|0x800|0x8|0x4
    api=ct.WinDLL('comdlg32')
    if not api.GetOpenFileNameW(ct.byref(dialog)):
        if api.CommDlgExtendedError():raise ImportFailure('dialog')
        raise ImportFailure('cancel')
    return Path(name.value)

@contextmanager
def package(path):
    if path.suffix.lower()=='.zip':
        with zipfile.ZipFile(path) as z:
            files={item.filename:item for item in z.infolist() if not item.is_dir()}
            if len(files)!=sum(not item.is_dir() for item in z.infolist()):
                raise ImportFailure('duplicate')
            def read(name):
                if files[name].file_size>limit:raise ImportFailure('limit')
                return z.open(files[name])
            yield files,read
    elif path.suffix.lower() in ('.vmd',*formats):
        files={f.name:f for f in path.parent.iterdir() if f.is_file() and not f.is_symlink()
               and f.suffix.lower() in ('.vmd',*formats)}
        def read(name):
            if files[name].stat().st_size>limit:raise ImportFailure('limit')
            return files[name].open('rb')
        yield files,read
    else:
        raise ImportFailure('format')

def inspect(path,only=None):
    names=[]
    with package(path) as (files,read):
        for name in sorted(files,key=lambda s:(s!=path.name,s.casefold())):
            if only and name!=path.name:continue
            if any(ord(c)<32 for c in name) or '__MACOSX/' in name:continue
            ext=Path(name).suffix.lower()
            if ext in formats:
                names.append(('A',name))
            elif ext=='.vmd':
                with read(name) as f:
                    head=f.read(62)
                    if len(head)<58 or not head.startswith(b'Vocaloid Motion Data 0002'):continue
                    count=struct.unpack_from('<I',head,50)[0]
                    if not count and not any(head[54:58]):
                        if len(head)==62 and any(head[58:62]):names.append(('C',name))
                        continue
                    # Some expression files contain eye bones. Look for the
                    # same body landmarks as the retargeter.
                    if 58+111*count>limit:continue
                    data=head+f.read(max(0,58+111*count-len(head)))
                    if len(data)<58+111*count:continue
                    if any(data[i:i+15].split(b'\0')[0] in body_bones for i in range(54,54+111*count,111)):
                        names.append(('B',name))
                        continue
                    morph_count=struct.unpack_from('<I',data,54+111*count)[0]
                    end=58+111*count+23*morph_count
                    if end>limit:continue
                    data+=f.read(end-len(data))
                    if len(data)!=end:continue
                    track=faces.kind(data)
                    if track:names.append((track,name))
    if only:
        if (only,path.name) not in names:raise ImportFailure('tracks')
        return
    if not any(kind=='B' for kind,_ in names):raise ImportFailure('body')
    if path.suffix.lower()=='.vmd' and not any(k in 'BFLG' and v==path.name for k,v in names):raise ImportFailure('body')
    title=re.sub(r'(?i)(?:_by_.*|_[0-9a-f]{24,})$','',path.stem).strip() or 'MMD'
    return title,names

def audio(raw,ext):
    args=[root/'runtime/ffmpeg.exe','-nostdin','-v','error','-protocol_whitelist','file',
          '-f',formats[ext],'-i',raw,'-t','1399','-vn','-ac','2','-ar','48000','-f','s16le','pipe:1']
    data=subprocess.check_output(args,creationflags=subprocess.CREATE_NO_WINDOW)
    if not data:raise ImportFailure('music')
    if len(data)>limit:raise ImportFailure('limit')
    return data

def phase(name):
    (task/'phase.txt').write_text(name,encoding='ascii')

def import_album(request):
    mode,path,first,second,*tracks=request
    path=Path(path)
    ids=[int(first)] if second=='-1' else [int(first),int(second)]
    library.mkdir(exist_ok=True)
    # Stage outside the library so F11 can only discover complete albums.
    with tempfile.TemporaryDirectory(dir=task) as tmp:
        bundle=Path(tmp)/'album'
        bundle.mkdir()
        source=bundle/'source'
        if mode=='import':
            source.mkdir()
            title,choices=inspect(path)
            if len(tracks)!=10 or (len(ids)==2 and tracks[0]==tracks[1]):raise ImportFailure('tracks')
            if len(ids)==1 and any(tracks[i] for i in (1,5,7,9)):raise ImportFailure('tracks')
            key=hashlib.sha256(b"WLM1:22")
            phase('extract')
            pcm=None
            with package(path) as (_,read):
                for i,(kind,name) in enumerate(zip('BBCAFFLLGG',tracks)):
                    if not name:
                        if i<len(ids):raise ImportFailure('tracks')
                        continue
                    if (kind,name) not in choices:raise ImportFailure('tracks')
                    ext=Path(name).suffix.lower()
                    target=source/('lead.vmd','partner.vmd','camera.vmd','music'+ext,*extras)[i]
                    # Facial changes do not invalidate motion, camera or physics.
                    if i<4:key.update(target.name.encode('ascii'))
                    with read(name) as src,target.open('wb') as dst:
                        while block:=src.read(1024*1024):
                            if dst.tell()+len(block)>limit:raise ImportFailure('limit')
                            if i<4:key.update(block)
                            dst.write(block)
                    if kind=='A':
                        phase('music')
                        pcm=audio(target,ext)
                        target.unlink()
            safe=re.sub(r'[<>:"/\\|?*]','_',title)[:42].strip(' .')
            suffix='-'+key.hexdigest()[:16]
            folder=library/('MMD-'+safe+suffix)
            # Same selected media can arrive through either a ZIP or a loose VMD.
            existing=[]
            for candidate in library.glob('MMD-*'+suffix):
                if candidate.is_symlink() or not (candidate/'album.txt').is_file():continue
                meta=(candidate/'album.txt').read_text(encoding='utf8').splitlines()
                if len(meta) in (7,11,13) and meta[:2]==['WLM1',str(len(ids))]:
                    existing.append((sum(bool(x) for x in meta[7:]),candidate,meta))
            if existing:
                _,folder,meta=max(existing,key=lambda x:(x[0],-len(x[1].name),x[1].name))
                title=meta[2]
                # A loose reimport may lack the ZIP's optional files.
                for i,name in enumerate(meta[7:]):
                    if name and not any(k=='FFLLGG'[i] for k,_ in choices):
                        tracks[4+i]=name
                        import shutil
                        shutil.copyfile(folder/'source'/extras[i],source/extras[i])
            info=['WLM1',str(len(ids)),title,*tracks]
            (bundle/'album.txt').write_text('\n'.join(info)+'\n',encoding='utf8')
        else:
            folder=path.resolve()
            if folder.parent!=library.resolve():raise ImportFailure('album')
            source=folder/'source'
            info=(folder/'album.txt').read_text(encoding='utf8').splitlines()
            if len(info) not in (7,11,13) or info[:2]!=['WLM1',str(len(ids))]:raise ImportFailure('album')
            pcm=(folder/'music.pcm').read_bytes() if info[6] else None
        target=f'{first}.wls' if len(ids)==1 else f'{first}-{second}.wld'
        actors=[source/name for name in ('lead.vmd','partner.vmd')[:len(ids)]]
        overrides=[source/name if len(info)>7+i and info[7+i] else None for i,name in enumerate(extras)]
        upgrade=mode=='recast' and len(info)<13
        if not (folder/target).is_file():
            phase('motion')
            from convert import convert,rig
            if not all(i in rig for i in ids):raise ImportFailure('model')
            camera=source/'camera.vmd'
            clip=convert(actors,camera if camera.exists() else None,pcm,ids,bundle,overrides)
            # Publish a validated motion first. The native service can then offer
            # that same immutable take while its background worker computes cloth.
            result=subprocess.run([root/'worker.exe',clip,first,second,'-1','--check'],
                                  creationflags=subprocess.CREATE_NO_WINDOW)
            if result.returncode:raise ImportFailure('validation')
            if folder.exists():
                for name in (('music.pcm','face.bin') if mode=='recast' and not upgrade else ('music.pcm',)):
                    if (folder/name).read_bytes()!=(bundle/name).read_bytes():raise ImportFailure('album')
                if clip.with_suffix('.wlc').is_file():
                    clip.with_suffix('.wlc').replace((folder/target).with_suffix('.wlc'))
                clip.rename(folder/target)
            else:
                bundle.rename(folder)
                return folder.name
        elif mode=='import' or upgrade:
            # A new face for an already prepared cast needs only the frame count.
            with (folder/target).open('rb') as file:
                magic,n=struct.unpack('<4sI',file.read(8))
            if magic!=(b'WLS1' if len(ids)==1 else b'WLD1') or not 2<=n<=108000:raise ImportFailure('album')
            faces.export(root,actors,bundle,n,overrides)
        if upgrade:
            (bundle/'face.bin').replace(folder/'face.bin')
            (bundle/'album.txt').write_text('\n'.join(info+['']*(13-len(info)))+'\n',encoding='utf8')
            (bundle/'album.txt').replace(folder/'album.txt')
        if mode=='import':
            for track in overrides:
                if track:track.replace(folder/'source'/track.name)
            (bundle/'album.txt').replace(folder/'album.txt')
            (bundle/'face.bin').replace(folder/'face.bin')
        return folder.name

def mix(request):
    # The source album is immutable. Save the selected tracks and both
    # actors' alternate media together before exposing a new library entry.
    _,base,first,second,cam,music,*fields=request
    path=Path(base)
    ids=[int(first)] if second=='-1' else [int(first),int(second)]
    names=fields[:10]+['','']
    changes=fields[10:]
    if len(changes)!=12:raise ImportFailure('tracks')
    saved=path.is_dir()
    sources=['lead.vmd','partner.vmd','cam-a.vmd','audio-a.pcm',*extras,'cam-b.vmd','audio-b.pcm']
    if saved:
        if path.resolve().parent!=library.resolve():raise ImportFailure('album')
        album=path/'album.txt'
        if (path/'source/legacy.txt').is_file():
            info=['WLM1','2',path.name]+(path/'source/legacy.txt').read_text(encoding='utf8').splitlines()
        else:
            info=album.read_text(encoding='utf8').splitlines()
        if not info or info[0]!='WLM1':raise ImportFailure('album')
        title=info[2].split(' · Mix ')[0]
        record=path/'tracks.txt'
        if record.is_file():
            names=record.read_text(encoding='utf8').splitlines()[:12]
        else:
            names=info[3:]+['']*(15-len(info))
    else:
        title,choices=inspect(path)
    if len(names)!=12:raise ImportFailure('album')
    library.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=task) as temp:
        bundle=Path(temp)/'album'
        source=bundle/'source'
        source.mkdir(parents=True)
        key=hashlib.sha256(('mix1/'+cam+'/'+music+'/'+str(len(ids))).encode())
        phase('extract')
        for i,kind in enumerate('BBCAFFLLGGCA'):
            file=source/sources[i]
            change=changes[i]
            if change=='-' or (len(ids)==1 and i in (1,5,7,9,10,11)):
                names[i]=''
                continue
            if change:
                external=Path(change)
                inspect(external,kind)
                names[i]=external.name
                if kind=='A':
                    if external.stat().st_size>limit:raise ImportFailure('limit')
                    file.write_bytes(audio(external,external.suffix.lower()))
                else:shutil.copyfile(external,file)
            elif not names[i]:
                continue
            elif saved:
                original=path/'source'/sources[i]
                if not record.is_file():
                    if i==2:original=path/'source/camera.vmd'
                    if i==3 and not original.exists():original=path/'music.pcm'
                shutil.copyfile(original,file)
            else:
                if (kind,names[i]) not in choices:raise ImportFailure('tracks')
                with package(path) as (_,read),read(names[i]) as src,file.open('wb') as dst:
                    shutil.copyfileobj(src,dst)
                if kind=='A':file.write_bytes(audio(file,Path(names[i]).suffix.lower()))
            with file.open('rb') as data:
                key.update(bytes([i])+hashlib.file_digest(data,'sha256').digest())
        if not all(names[:len(ids)]):raise ImportFailure('tracks')
        token=key.hexdigest()[:16]
        safe=re.sub(r'[<>:"/\\|?*]','_',title)[:38].strip(' .')
        folder=library/('MMD-'+safe+'-Mix-'+token)
        if folder.exists():return import_album(['recast',str(folder),first,second])
        c=10 if cam=='1' else 2
        a=11 if music=='1' else 3
        if names[c]:shutil.copyfile(source/sources[c],source/'camera.vmd')
        pcm=(source/sources[a]).read_bytes() if names[a] else None
        active=names[:10]
        active[2:4]=[names[c],names[a]]
        (bundle/'tracks.txt').write_text('\n'.join(names+[cam,music])+'\n',encoding='utf8')
        info=['WLM1',str(len(ids)),title+' · Mix '+token[:4],*active]
        (bundle/'album.txt').write_text('\n'.join(info)+'\n',encoding='utf8')
        actors=[source/name for name in sources[:len(ids)]]
        overrides=[source/name if names[4+i] else None for i,name in enumerate(extras)]
        phase('motion')
        from convert import convert
        clip=convert(actors,source/'camera.vmd' if names[c] else None,pcm,ids,bundle,overrides)
        if saved and not any(changes[:2]):
            for version in (31,):
                old=path/f'.fabric{version}'
                for cache in old.glob(f'{first}-{second}-*.wfc'):
                    if cache.is_symlink():continue
                    dest=bundle/old.name
                    dest.mkdir(exist_ok=True)
                    shutil.copyfile(cache,dest/cache.name)
        subprocess.run([root/'worker.exe',clip,first,second,'-1','--check'],
                       check=True,creationflags=subprocess.CREATE_NO_WINDOW)
        bundle.rename(folder)
        return folder.name

def run():
    request=(task/'request.txt').read_text(encoding='utf8').split('\n')
    mode=request[0]
    if mode in ('pick','inspect'):
        path=choose() if mode=='pick' else Path(request[1])
        phase('scan')
        title,items=inspect(path)
        response='\n'.join([str(path),title]+[kind+'\t'+name for kind,name in items])
    elif mode=='track':
        picked=choose(request[1])
        inspect(picked,request[1])
        response=str(picked)
    elif mode=='mix':
        response=mix(request)
    elif mode in ('import','recast'):
        response=import_album(request)
    else:
        raise ImportFailure('request')
    (task/'result.txt').write_text(response,encoding='utf8')

if __name__=='__main__':
    task=root/'jobs'/str(int(sys.argv[1]))
    with (task/'import.log').open('w',encoding='utf8') as log:
        sys.stdout=sys.stderr=log
        try:
            run()
        except (OSError,ValueError,RuntimeError,ImportFailure,AssertionError,KeyError,IndexError,
                zipfile.BadZipFile,struct.error,subprocess.CalledProcessError,ArithmeticError) as error:
            traceback.print_exc()
            code=str(error) if isinstance(error,ImportFailure) else 'motion'
            if isinstance(error,zipfile.BadZipFile):code='zip'
            if isinstance(error,OSError):code='file'
            if isinstance(error,subprocess.CalledProcessError) and 'ffmpeg' in str(error):code='music'
            if 'shoulder heights' in str(error):code='height'
            if 'WLD1 limits' in str(error):code='limit'
            if '反拧' in str(error):code='legs'
            if 'camera' in str(error).lower():code='camera'
            (task/'error.txt').write_text(code,encoding='ascii')
            sys.exit(1)
