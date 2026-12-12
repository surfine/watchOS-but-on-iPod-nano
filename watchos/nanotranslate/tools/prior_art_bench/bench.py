import random, struct, subprocess, sys, math
from unicorn import *
from unicorn import arm_const as U
B=sys.argv[1]
syms={l.split()[2]:int(l.split()[0],16) for l in subprocess.run(["arm-none-eabi-nm",B+"/all.elf"],capture_output=True,text=True).stdout.splitlines() if len(l.split())==3}
code=open(B+"/all.bin","rb").read()
uc=Uc(UC_ARCH_ARM,UC_MODE_ARM); uc.ctl_set_cpu_model(U.UC_CPU_ARM_1176)
uc.mem_map(0x10000,0x10000); uc.mem_write(0x10000,code)
uc.mem_map(0x100000,0x100000)          # stack
uc.mem_map(0x200000,0x40000)           # buffers
uc.reg_write(U.UC_ARM_REG_C1_C0_2, uc.reg_read(U.UC_ARM_REG_C1_C0_2)|(0xf<<20))
uc.reg_write(U.UC_ARM_REG_FPEXC,0x40000000)
n=[0]
uc.hook_add(UC_HOOK_CODE,lambda *a: n.__setitem__(0,n[0]+1))
RET=0x1fff0
def call(f,args,stack=b""):
    sp=0x1ff000-len(stack); uc.mem_write(sp,stack)
    for i,a in enumerate(args): uc.reg_write(U.UC_ARM_REG_R0+i,a&0xffffffff)
    uc.reg_write(U.UC_ARM_REG_SP,sp); uc.reg_write(U.UC_ARM_REG_LR,RET)
    n[0]=0; uc.emu_start(f,RET,count=10_000_000)
    return uc.reg_read(U.UC_ARM_REG_R0), n[0], sp
rnd=random.Random(1)
# ---- unsigned divide: ours (__nt_udiv) vs darwin-on-arm __udivsi3
def divcases():
    for _ in range(4000):
        a=rnd.getrandbits(32); b=rnd.getrandbits(rnd.choice([1,4,8,12,16,24,32])) or 1
        if rnd.random()<0.2: a=rnd.getrandbits(rnd.choice([4,8,16]))
        yield a,b
for name in ("__nt_udiv","darwin__udivsi3"):
    tot=bad=0
    for a,b in divcases():
        r,c,_=call(syms[name],(a,b)); tot+=c; bad+= r!=a//b
    print(f"udiv    {name:18s} wrong {bad}  avg insns {tot/4000:.1f}")
SIZES=[0,1,3,4,7,16,31,64,100,256,1000,4096]
def mm(name):
    tot=bad=k=0; by={None:[0,0],"fwd":[0,0],"back":[0,0]}
    for n_ in SIZES:
        for so in range(4):
            for do in range(4):
                for ov in (None,"fwd","back"):
                    init=bytes(rnd.getrandbits(8) for _ in range(9000)); uc.mem_write(0x200000,init)
                    src=0x200040+so; dst={None:0x201100+do,"fwd":src+1+do,"back":src-1-do}[ov]
                    r,c,_=call(syms[name],(dst,src,n_)); tot+=c; k+=1; by[ov][0]+=c; by[ov][1]+=1
                    exp=bytearray(init); s=src-0x200000; d=dst-0x200000; exp[d:d+n_]=init[s:s+n_]
                    bad+= bytes(uc.mem_read(0x200000,9000))!=bytes(exp)
    print(f"memmove {name:18s} wrong {bad}  avg insns {tot/k:.1f}  disjoint {by[None][0]/by[None][1]:.1f}  overlap-fwd {by['fwd'][0]/by['fwd'][1]:.1f}  overlap-back {by['back'][0]/by['back'][1]:.1f}")
for nm in ("nt_memmove","edk2_memmove","musl_memmove"): mm(nm)
def ms(name):
    bad=0; per={}
    for n_ in SIZES:
        sub=0
        for do in range(8):
            init=bytes(rnd.getrandbits(8) for _ in range(5000)); uc.mem_write(0x200000,init)
            dst=0x200040+do; v=rnd.choice([0,0x41,0x1ff])
            r,c,_=call(syms[name],(dst,v,n_)); sub+=c
            exp=bytearray(init); exp[0x40+do:0x40+do+n_]=bytes([v&0xff])*n_
            bad+= bytes(uc.mem_read(0x200000,5000))!=bytes(exp) or r!=dst
        per[n_]=sub//8
    print(f"memset  {name:18s} wrong {bad}  insns by size {per}")
for nm in ("nt_memset","n72_memset"): ms(nm)
# ---- fma64 vs Python math.fma (round-to-nearest, FZ=DN=0)
bad=0;tot=0
def rf():
    c=rnd.random()
    if c<0.1: return rnd.choice([0.0,-0.0,math.inf,-math.inf,5e-324,-2.2250738585072014e-308,1.0,-1.0])
    return struct.unpack("<d",struct.pack("<Q",rnd.getrandbits(64)))[0] if c<0.3 else rnd.uniform(-1e3,1e3)*2.0**rnd.randint(-60,60)
for _ in range(3000):
    a,x,y=rf(),rf(),rf()
    if any(map(math.isnan,(a,x,y))): continue
    st=struct.pack("<ddd",a,x,y)
    _,c,sp=call(syms["__nt_fma64"],(0,),st); tot+=c
    got=struct.unpack("<d",bytes(uc.mem_read(sp,8)))[0]
    try: exp=math.fma(x,y,a)
    except (OverflowError,ValueError): continue
    if not (got==exp and math.copysign(1,got)==math.copysign(1,exp)) and not (math.isnan(got) and math.isnan(exp)): bad+=1
print("fma64 vs math.fma: bad",bad,"avg insns",round(tot/3000))
