import struct, mmap, pickle
CACHE='/tmp/n31w/dyldcache_armv7k'
f=open(CACHE,'rb'); mm=mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ)
FSZ=len(mm)
mo,mc,io,ic = struct.unpack_from('<4I', mm, 16)
maps=[struct.unpack_from('<QQQII', mm, mo+32*i) for i in range(mc)]
def off_of(a):
    for s,sz,fo,_m,_i in maps:
        if s <= a < s+sz: return fo+(a-s)
    return None
ents=[]
for i in range(ic):
    a,_mt,_ino,po,_fl = struct.unpack_from('<QQQII', mm, io+32*i)
    p=mm[po:po+400].split(b'\x00',1)[0].decode(errors='replace')
    ents.append((a,p))
ents.sort()
syms={}
imgs=0
for base,path in ents:
    off=off_of(base)
    if off is None: continue
    mh=struct.unpack_from('<I', mm, off)[0]
    if mh not in (0xfeedface,0xfeedfacf): continue
    is64 = mh==0xfeedfacf
    ncmds=struct.unpack_from('<I', mm, off+16)[0]
    o=off+(32 if is64 else 28)
    symtab=None
    for i in range(ncmds):
        cmd,cmdsize=struct.unpack_from('<II', mm, o)
        if cmd==0x2: symtab=struct.unpack_from('<IIII', mm, o+8)
        o+=cmdsize
    if not symtab: continue
    symoff,nsyms,stroff,strsize=symtab
    if not nsyms or nsyms>500000 or stroff+strsize>FSZ or symoff+nsyms*16>FSZ: continue
    imgs+=1
    strs=mm[stroff:stroff+strsize]
    esz=16 if is64 else 12
    for i in range(nsyms):
        if is64:
            strx,ntype,nsect,ndesc,nvalue=struct.unpack_from('<IBBHQ', mm, symoff+i*16)
        else:
            strx,ntype,nsect,ndesc,nvalue=struct.unpack_from('<IBBHI', mm, symoff+i*12)
        if strx>=strsize or not nvalue: continue
        z=strs.find(b'\x00', strx)
        if z<0: continue
        nm=strs[strx:z].decode('utf-8','replace')
        if not nm: continue
        if nm not in syms: syms[nm]=nvalue
print('images parsed:', imgs, 'symbols:', len(syms))
pickle.dump(sorted((v,k) for k,v in syms.items()), open('/tmp/n31w/cache_syms_real.pkl','wb'))
