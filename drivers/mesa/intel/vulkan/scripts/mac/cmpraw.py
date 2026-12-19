# cmpraw.py W H hw.nv12 sw.nv12 : per frame, first bad MB (interior pixels) and mean |dY|.
import sys
W,H=int(sys.argv[1]),int(sys.argv[2]); fs=W*H*3//2
hw=open(sys.argv[3],"rb").read(); sw=open(sys.argv[4],"rb").read()
n=min(len(hw),len(sw))//fs
out=[]
for i in range(n):
    h=hw[i*fs:(i+1)*fs]; s=sw[i*fs:(i+1)*fs]
    first=None; bad=0
    for my in range(H//16):
        for mx in range(W//16):
            m=0
            for y in range(my*16+4,my*16+12,2):
                o=y*W+mx*16
                for x in range(4,12,2):
                    d=abs(h[o+x]-s[o+x]); m=d if d>m else m
            if m: bad+=1; first=first or (my,mx)
    cd=sum(abs(h[k]-s[k]) for k in range(W*H,fs,7))
    out.append(f"f{i}:bad={bad}/{(W//16)*(H//16)} first={first} cdiff={cd}")
print(" ".join(out))
