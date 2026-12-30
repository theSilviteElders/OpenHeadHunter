#!/usr/bin/env python3
"""Every surface of every .ASW: the texture the file names against the one the
port loaded (todo (2033)).  Needs ./scene_preview and install/.

    python3 tools/asw_surface_audit.py [tmpdir]

A TEXA surface may carry any frame of its animation.  Found (2025)'s kind of
fault: a texture that lands on the wrong surface.  Expected: "abweichend" 0.
"""
import tempfile
import glob,re,struct,subprocess,os,collections,sys
S=sys.argv[1] if len(sys.argv)>1 else tempfile.mkdtemp()
env=dict(os.environ,SDL_VIDEODRIVER='offscreen',ALSOFT_DRIVERS='null',HH_OBJ_NEAR='0:0:9e9')
# ASW -> Archiv
arch={}
for d in('cd1','cd2'):
    for l in glob.glob('install/archives/%s/*.lst'%d):
        for ln in open(l,errors='replace'):
            m=re.search(r'([^\\/\s]+\.ASW)',ln,re.I)
            if m: arch.setdefault(m[1].upper(),[]).append((d,os.path.basename(l)[:-4]))
ATTR=[]
def gleich(w,v): return w is None or w[0]=='?' or (w[0]==v[0] and w[1] in(None,v[1]) and w[2:]==v[2:])
def marken(c):
    # walk the marks behind the strips exactly; (additive, -, reflection, no fog)
    n=struct.unpack_from('<H',c,0)[0]; k=c.find(b'SIND',2)
    if k<0: return None
    if k-2==n: tot=sum(c[2:k])
    elif k-2==2*n: tot=sum(struct.unpack_from('<%dH'%n,c,2))
    else: return None
    for h,w in((2,6),(0,8),(0,6),(2,8)):
        q=k+4+h+tot*w
        if c[q:q+4] in(b'FILT',b'NFOG',b'COLO',b'ADDI',b'ENVM',b'ENVS',b'TEXT',b'TEXA',b'SURE'): break
    else: return None
    a=e=f=0; col=None
    while q+4<=len(c):
        t=c[q:q+4]; q+=4
        if t==b'FILT': q+=4
        elif t==b'NFOG': f=1
        elif t==b'ADDI': a=1
        elif t in(b'ENVM',b'ENVS'): e=1; q+=1
        elif t==b'COLO': pass                        # the nested word of ADDI, no payload
        elif t in(b'TEXT',b'TEXA'):
            q+=2+struct.unpack_from('<H',c,q)[0]
            if t==b'TEXA':
                m=struct.unpack_from('<H',c,q)[0]; q+=2
                for _ in range(m): q+=2+struct.unpack_from('<H',c,q)[0]
                q+=3+2*struct.unpack_from('<H',c,q)[0]+2
        elif t==b'SURE': return (a,col,e,f)
        else: return ('?',t)
    return ('?','Ende')
def datei(p):
    d=open(p,'rb').read(); out=[]; ATTR.clear()
    for seg in d.split(b'OBJS')[1:]:
        e=seg.find(b'OBJE'); seg=seg[:e] if e>0 else seg
        i=seg.find(b'NAME')
        nm=''
        if i>=0:
            L=struct.unpack_from('<H',seg,i+4)[0]; nm=seg[i+6:i+5+L].decode('latin1')
        k=seg.find(b'SURF')
        if k<0: continue
        fl=[]; at=[]
        ch=seg[k:].split(b'SURSSLEN')[1:]
        for c in ch:
            tex=''; env=0
            for m in re.finditer(rb'(ENV[MS]|TEXT|TEXA)',c):
                t=m[1]
                if t.startswith(b'ENV'): env=1; continue
                if m.end()+2>len(c): continue
                L=struct.unpack_from('<H',c,m.end())[0]
                if not 1<L<64: continue
                n=c[m.end()+2:m.end()+1+L]
                if not re.fullmatch(rb'[\x20-\xff]+',n): continue
                nn=n.decode('latin1')
                if t==b'TEXA':
                    q=m.end()+2+L; cnt=struct.unpack_from('<H',c,q)[0]; q+=2; nn={nn.lower()}
                    for _ in range(min(cnt,72)):
                        LL=struct.unpack_from('<H',c,q)[0]; nn.add(c[q+2:q+1+LL].decode('latin1').lower()); q+=2+LL
                else: nn={nn.lower()}
                if not env and not tex: tex=nn
            fl.append(tex); at.append(marken(c))
        out.append((nm,fl)); ATTR.append((nm,at))
    return out
ges=collections.Counter()
for p in sorted(glob.glob('install/data/**/*.ASW',recursive=True)):
    b=os.path.basename(p).upper(); a=arch.get(b)
    if not a: print('kein Archiv',b); continue
    r=subprocess.run(['./scene_preview',a[0][1]+'.AHF',S+'/x.ppm','--size','64','64','--entry',re.sub(r'^install/data/','',p).replace('/','\\')],env=env,capture_output=True,timeout=40)
    t=r.stderr.decode('latin1')
    port=collections.defaultdict(list); attr=collections.defaultdict(list)
    for m in re.finditer(r"\[near\] \d+ '(.*?)' pos .*? Flaechen (\d+) Ecken \d+:(.*)",t):
        attr[m[1]].append([(int(a),c,int(e>'0'),int(n)) for a,c,e,n in re.findall(r' a(\d+) t\d+ alp-?\d+ c([0-9a-f]{8}) e(\d+) n(\d+)\]',m[3])])
        port[m[1]].append([x for x in re.findall(r"\[(.*?) a\d+ t\d+ alp-?\d+ c[0-9a-f]{8} e\d+ n\d+\]",m[3])])
    F=datei(p); bad=[]
    for nm,at in ATTR:
        for x in at:
            if x is None or x[0]=='?': ges['Marken unklar',x and x[1]]+=1
            else: ges['Marken gelesen']+=1
        if nm in attr and not any(len(y)==len(at) and all(w is None or w[0]=='?' or gleich(w,v) for w,v in zip(at,y)) for y in attr[nm]):
            ges['Merkmal abweichend']+=1
            if ges['Merkmal abweichend']<15: print('MERKMAL',b,nm,[(w,v) for w,v in zip(at,attr[nm][0]) if not gleich(w,v)][:3])
    miss=[]
    for nm,fl in F:
        c=port.get(nm)
        if c is None: ges['fehlt']+=1; miss.append((nm,len(fl),fl and sorted(fl[0])[:1] if fl and fl[0] else '')); continue
        ges['Objekte']+=1; ges['Flaechen']+=len(fl)
        if fl in c: continue
        if any(len(x)==len(fl) and all((y.lower() in f) if f else y=='' for y,f in zip(x,fl)) for x in c): continue
        bad.append((nm,fl,c[0]))
    if miss: print('FEHLT',b,len(miss),'von',len(F),'Port',sum(len(v) for v in port.values()),miss[:5])
    if not port: print('NICHTS geladen',b,a[0]); continue
    if bad:
        ges['abweichend']+=len(bad); print('==',b,len(bad))
        for x in bad[:4]: print('   ',x[0],[(i,sorted(f)[:3] if f else '',x[2][i] if i<len(x[2]) else None) for i,f in enumerate(x[1]) if i>=len(x[2]) or not ((x[2][i].lower() in f) if f else x[2][i]=='')][:4],len(x[1]),len(x[2]))
print(dict(ges))
