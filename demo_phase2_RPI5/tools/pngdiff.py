#!/usr/bin/env python3
"""pngdiff.py A.png B.png -> differing pixel count, max channel delta, bounding box (stdlib only)."""
import struct, sys, zlib
def load(p):
    d=open(p,'rb').read(); i=8; idat=b''; w=h=ct=0
    while i<len(d):
        n,t=struct.unpack('>I4s',d[i:i+8]); c=d[i+8:i+8+n]; i+=12+n
        if t==b'IHDR': w,h,bd,ct=struct.unpack('>IIBB',c[:10])
        elif t==b'IDAT': idat+=c
    raw=zlib.decompress(idat); bpp={2:3,6:4}[ct]; stride=w*bpp; rows=[]; prev=bytearray(stride)
    for y in range(h):
        f=raw[y*(stride+1)]; line=bytearray(raw[y*(stride+1)+1:(y+1)*(stride+1)])
        if f==1:
            for x in range(bpp,stride): line[x]=(line[x]+line[x-bpp])&255
        elif f==2:
            for x in range(stride): line[x]=(line[x]+prev[x])&255
        elif f==3:
            for x in range(stride): line[x]=(line[x]+(((line[x-bpp] if x>=bpp else 0)+prev[x])>>1))&255
        elif f==4:
            for x in range(stride):
                a=line[x-bpp] if x>=bpp else 0; b=prev[x]; c=prev[x-bpp] if x>=bpp else 0
                pa=abs(b-c); pb=abs(a-c); pc=abs(a+b-2*c)
                line[x]=(line[x]+(a if pa<=pb and pa<=pc else b if pb<=pc else c))&255
        rows.append(bytes(line)); prev=line
    return w,h,bpp,rows
a=load(sys.argv[1]); b=load(sys.argv[2])
if a[:3]!=b[:3]: print('size/format differ',a[:3],b[:3]); sys.exit(1)
w,h,bpp,_=a; n=0; mx=0; x0=y0=10**9; x1=y1=-1
for y in range(h):
    ra,rb=a[3][y],b[3][y]
    if ra==rb: continue
    for x in range(w):
        pa=ra[x*bpp:x*bpp+bpp]; pb=rb[x*bpp:x*bpp+bpp]
        if pa!=pb:
            n+=1; mx=max(mx,max(abs(i-j) for i,j in zip(pa,pb))); x0=min(x0,x); x1=max(x1,x); y0=min(y0,y); y1=max(y1,y)
print('pixels differing %d of %d (%.4f%%), max channel delta %d, bbox x %s..%s y %s..%s'%(n,w*h,100.0*n/(w*h),mx,x0 if n else '-',x1 if n else '-',y0 if n else '-',y1 if n else '-'))
