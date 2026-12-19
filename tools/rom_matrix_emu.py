"""rom_matrix_emu.py -- (884) emuliert den geradlinigen FPU-Code eines
DC-Matrixbauers (hier FUN_8c09a1a0, der Objektbauer, den FUN_8c09934a mit
dem Drehvektor 0x8c23feb8 ruft) mit konkreten Winkeln und vergleicht das
Ergebnis mit dem Port-Bauer (0x8c011434-Terme) und allen sechs
Achsenreihenfolgen.

    python3 tools/sh4_disasm.py ../dump_v2/cd1/1ST_READ.BIN 8c09a1a0 --until-rts --max 400 \
        | grep -vE "^\s+;" > /tmp/bld.s
    python3 tools/rom_matrix_emu.py /tmp/bld.s

Unterstuetzt nur die Befehle, die dieser Bauer benutzt (mov/mov.l/fmov/
fmul/fadd/fsub/fmac/fneg/jsr/bra/rts). FUN_8c1246f8 = sin und
FUN_8c1243b8 = cos -- die Nullprobe (Winkel 0 -> Einheitsmatrix) entscheidet
das, die Orthonormalitaet allein nicht.
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import re,sys,math,struct
DBG=[]
lines=[l for l in open(sys.argv[1]) if re.match(r'^0x[0-9a-f]+:',l)]
code={}; order=[]
for l in lines:
    a,rest=l.split(':',1); a=int(a,16); rest=rest.strip()
    code[a]=rest; order.append(a)
rom=open(hh_data.rom_path(),'rb').read()
def rd32(addr): o=addr-0x8c010000; return struct.unpack('<I',rom[o:o+4])[0]
def run(ang, F, G):
    R=[0]*16; FR={}; mem={}
    R[15]=0x10000; R[4]=0x20000; R[5]=0x30000
    mem[0x30000]=ang[0]; mem[0x30004]=ang[1]; mem[0x30008]=ang[2]; mem[0x3000c]=100.0; mem[0x30010]=200.0; mem[0x30014]=300.0
    pc=0x8c09a1a0; steps=0; delayed=None
    while True:
        steps+=1
        if steps>2000: raise Exception('loop')
        ins=code.get(pc)
        DBG.append((pc,ins))
        if ins is None: raise Exception('no code %x'%pc)
        op=ins.split()[0]; args=ins[len(op):].split(';')[0].strip()
        nxt=pc+2
        def reg(s): return int(s[1:])
        if op=='mov.l' and re.match(r'r\d+,@-r15',args):
            R[15]-=4; mem[R[15]]=R[reg(args.split(',')[0])]
        elif op=='sts.l': R[15]-=4
        elif op=='lds.l' or (op=='mov.l' and args.startswith('@r15+')): R[15]+=4
        elif op=='add':
            m=re.match(r'#(-?\d+),r(\d+)',args)
            if m: R[int(m.group(2))]=R[int(m.group(2))]+int(m.group(1))
            else:
                a,b=args.split(','); R[reg(b)]+=R[reg(a)]
        elif op=='mov':
            m=re.match(r'#(-?\d+),r(\d+)',args)
            if m: R[int(m.group(2))]=int(m.group(1))
            else: a,b=args.split(','); R[reg(b)]=R[reg(a)]
        elif op=='mov.l':
            m=re.match(r'r(\d+),@\((\d+),r(\d+)\)',args)
            if m: mem[R[int(m.group(3))]+int(m.group(2))]=R[int(m.group(1))]
            else:
                m=re.match(r'@\((\d+),r(\d+)\),r(\d+)',args)
                if m: R[int(m.group(3))]=mem.get(R[int(m.group(2))]+int(m.group(1)),0)
                else:
                    m=re.match(r'0x([0-9a-f]+),r(\d+)',args)
                    if m: R[int(m.group(2))]=rd32(int(m.group(1),16))
                    else:
                        m=re.match(r'r(\d+),@r(\d+)',args)
                        if m: mem[R[int(m.group(2))]]=R[int(m.group(1))]
                        else:
                            m=re.match(r'@r(\d+),r(\d+)',args)
                            if m: R[int(m.group(2))]=mem.get(R[int(m.group(1))],0)
                            else: raise Exception('mov.l? '+ins)
        elif op=='fmov':
            m=re.match(r'@\(r0,r(\d+)\),fr(\d+)',args)
            if m: FR[int(m.group(2))]=mem[R[0]+R[int(m.group(1))]]
            else:
                m=re.match(r'fr(\d+),@\(r0,r(\d+)\)',args)
                if m: mem[R[0]+R[int(m.group(2))]]=FR[int(m.group(1))]
                else:
                    m=re.match(r'@r(\d+),fr(\d+)',args)
                    if m: FR[int(m.group(2))]=mem[R[int(m.group(1))]]
                    else:
                        m=re.match(r'fr(\d+),@r(\d+)',args)
                        if m: mem[R[int(m.group(2))]]=FR[int(m.group(1))]
                        else:
                            m=re.match(r'fr(\d+),fr(\d+)',args)
                            if m: FR[int(m.group(2))]=FR[int(m.group(1))]
                            else: raise Exception('fmov? '+ins)
        elif op in('fmul','fadd','fsub'):
            a,b=[int(x[2:]) for x in args.split(',')]
            if op=='fmul': FR[b]=FR[b]*FR[a]
            elif op=='fadd': FR[b]=FR[b]+FR[a]
            else: FR[b]=FR[b]-FR[a]
        elif op=='fmac':
            a,b,c=[int(x[2:]) for x in args.split(',')]
            FR[c]=FR[a]*FR[b]+FR[c]
        elif op=='fneg': FR[int(args[2:])]=-FR[int(args[2:])]
        elif op=='jsr':
            t=R[reg(args[1:])]
            if t==0x8c1246f8: FR[0]=F(FR[4])
            elif t==0x8c1243b8: FR[0]=G(FR[4])
            # other (8c06f842): ignore
            nxt=pc+4  # skip delay slot nop
        elif op=='bra':
            nxt=int(args,16); 
        elif op=='rts': break
        elif op in('nop',): pass
        else: raise Exception('op? '+ins)
        pc=nxt
    return [mem.get(0x20000+4*i) for i in range(12)]
import random
for name,F,G in (('8c1246f8=sin',math.sin,math.cos),('8c1246f8=cos',math.cos,math.sin)):
    a=[0.3,-0.7,1.1]
    m=run(a,F,G)
    rows=[[m[0],m[1],m[2]],[m[4],m[5],m[6]],[m[8],m[9],m[10]]]
    err=max(abs(sum(rows[i][k]*rows[j][k] for k in range(3))-(1 if i==j else 0)) for i in range(3) for j in range(3))
    print(name,'orthonormal err',err)
    print('  m=',[None if x is None else round(x,4) for x in m])

print('Nullprobe sin:', [round(x,3) for x in run([0,0,0],math.sin,math.cos)][:11])
def port(a):
    sa,ca=math.sin(a[0]),math.cos(a[0]); sb,cb=math.sin(a[1]),math.cos(a[1]); sc,cc=math.sin(a[2]),math.cos(a[2])
    return [[cb*cc,cb*sc,-sb],[sa*sb*cc-ca*sc,sa*sb*sc+ca*cc,sa*cb],[ca*sb*cc+sa*sc,ca*sb*sc-sa*cc,ca*cb]]
def T(M): return [[M[j][i] for j in range(3)] for i in range(3)]
def diff(A,B): return max(abs(A[i][j]-B[i][j]) for i in range(3) for j in range(3))
random.seed(1)
res={}
for k in range(200):
    a=[random.uniform(-3,3) for _ in range(3)]
    m=run(a,math.sin,math.cos); D=[[m[0],m[1],m[2]],[m[4],m[5],m[6]],[m[8],m[9],m[10]]]
    na=[-x for x in a]
    for nm,P in (('P(a)',port(a)),('P(a)^T',T(port(a))),('P(-a)',port(na)),('P(-a)^T',T(port(na)))):
        res[nm]=max(res.get(nm,0),diff(D,P))
print(res)
# single-axis checks
for ax in range(3):
    a=[0,0,0]; a[ax]=0.8
    m=run(a,math.sin,math.cos); D=[[m[0],m[1],m[2]],[m[4],m[5],m[6]],[m[8],m[9],m[10]]]
    print('Achse',ax,{nm:round(diff(D,P),6) for nm,P in (('P(a)',port(a)),('P(a)^T',T(port(a))))})
import itertools
def mm(A,B): return [[sum(A[i][k]*B[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
def E(ax,v): a=[0,0,0]; a[ax]=v; return port(a)
names='XYZ'
best={}
random.seed(2)
for k in range(100):
    a=[random.uniform(-3,3) for _ in range(3)]
    m=run(a,math.sin,math.cos); D=[[m[0],m[1],m[2]],[m[4],m[5],m[6]],[m[8],m[9],m[10]]]
    for perm in itertools.permutations(range(3)):
        M=mm(mm(E(perm[0],a[perm[0]]),E(perm[1],a[perm[1]])),E(perm[2],a[perm[2]]))
        nm=''.join(names[p] for p in perm)
        best[nm]=max(best.get(nm,0),diff(D,M))
        Pm=port(a)
print('DC FUN_8c09a1a0 = E(.)E(.)E(.):',{k:round(v,6) for k,v in best.items()})
best2={}
for k in range(100):
    a=[random.uniform(-3,3) for _ in range(3)]
    P=port(a)
    for perm in itertools.permutations(range(3)):
        M=mm(mm(E(perm[0],a[perm[0]]),E(perm[1],a[perm[1]])),E(perm[2],a[perm[2]]))
        nm=''.join(names[p] for p in perm)
        best2[nm]=max(best2.get(nm,0),diff(P,M))
print('Port 0x8c011434     = E(.)E(.)E(.):',{k:round(v,6) for k,v in best2.items()})
