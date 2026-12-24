# mkcicon.py - makes CICON.RSC for cicon.c.  The last icon of each list says
# that more follow, as in some existing files (Atari's AES goes by the count)
import struct
W=H=32
def planes(px,n):   # px[y][x] -> standard format
    out=b''
    for p in range(n):
        for y in range(H):
            v=0
            for x in range(W): v=(v<<1)|((px[y][x]>>p)&1)
            out+=struct.pack('>I',v)
    return out
inside=lambda x,y:(x-15.5)**2+(y-15.5)**2<15.8**2
mask=planes([[1 if inside(x,y) else 0 for x in range(W)] for y in range(H)],1)
mono=planes([[1 if inside(x,y) and not (x-15.5)**2+(y-15.5)**2<14**2 else 0 for x in range(W)] for y in range(H)],1)
def pic4(): return [[((y//8)*4+x//8) if inside(x,y) else 0 for x in range(W)] for y in range(H)]
def pic8(): return [[((y//2)*16+x//2) if inside(x,y) else 0 for x in range(W)] for y in range(H)]
def picsel(): return [[(2 if (x//4+y//4)&1 else 6) if inside(x,y) else 0 for x in range(W)] for y in range(H)]
def cic(name,ics,ch=0x1000):
    b=struct.pack('>IIIHHHHHHHHHHH',0,0,0,ch,0,0,20,0,W,H,0,34,72,8)+struct.pack('>I',len(ics))
    b+=mono+mask+name.encode().ljust(12,b'\0')
    for n,px,sel in ics:
        b+=struct.pack('>HIIIII',n,0,0,1 if sel else 0,0,1)
        b+=planes(px,n)+mask
        if sel: b+=planes(sel,n)+mask
    return b
ic=[cic('FOUR',[(4,pic4(),None)]),cic('EIGHT',[(4,pic4(),None),(8,pic8(),None)]),cic('SELDATA',[(4,pic4(),picsel())]),cic('YELLOW',[(4,pic4(),None)],0x1600)]
objs=[]
def ob(nx,hd,tl,ty,fl,st,sp,x,y,w,h): objs.append(struct.pack('>hhhHHHIhhhh',nx,hd,tl,ty,fl,st,sp,x,y,w,h))
N=4
total=3+4*N
ob(-1,1,2,20,0,0,0x00011100,0,0,320,200)
ob(2,3,2+2*N,20,0,0,0x00001100,0,0,320,100)
ob(0,3+2*N,2+4*N,20,0,0,0x00001173,0,100,320,100)
for half in range(2):
    base=3+half*2*N
    for r in range(2):
        for k in range(N):
            i=base+r*N+k; last=(i==base+2*N-1)
            ob(1+half if last else i+1,-1,-1,33,0x20 if (half and last) else 0,r,k,4+k*78,2+r*48,72,44)
O=b''.join(objs); hdrlen=36
objoff=hdrlen; tree=objoff+len(O); rssize=tree+4
ext=rssize; table=ext+12
body=b''.join(ic)
flen=table+4*(len(ic)+1)+len(body)
hdr=struct.pack('>18H',4,objoff,tree,tree,tree,tree,tree,tree,tree,tree,len(objs),1,0,0,0,0,0,rssize)
f=hdr+O+struct.pack('>I',objoff)+struct.pack('>III',flen,table,0)+b'\0\0\0\0'*len(ic)+b'\xff'*4+body
open('CICON.RSC','wb').write(f); print(len(f),flen,len(objs))
