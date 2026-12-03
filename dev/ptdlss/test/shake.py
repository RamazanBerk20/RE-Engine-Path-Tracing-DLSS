#!/usr/bin/env python3
"""shake.py <frames.raw> [first] [x0 y0 x1 y1]: whether a still-camera recording (PathTracingDLSS_RecordFrames) shakes.

Shift between consecutive frames by phase correlation, in 512x288 pixels. A negative lag-1 correlation means the
picture moves back and forth around one spot (left-over jitter); the step std says by how much. The region keeps
moving characters out of the measurement."""
import sys, numpy as np
W,H=512,288
raw=np.memmap(sys.argv[1],dtype=np.uint8,mode='r'); n=len(raw)//(W*H*4)
f=raw[:n*W*H*4].reshape(n,H,W,4)[...,:3].astype(np.float32).mean(axis=3)
first=int(sys.argv[2]) if len(sys.argv)>2 else 0
f=f[first:]
if len(sys.argv)>6:
    x0,y0,x1,y1=map(int,sys.argv[3:7]); f=f[:,y0:y1,x0:x1]
h,w=f.shape[1:]
win=np.outer(np.hanning(h),np.hanning(w))
def shift(a,b):
    A=np.fft.fft2((a-a.mean())*win); B=np.fft.fft2((b-b.mean())*win)
    R=A*np.conj(B); R/=np.abs(R)+1e-9; r=np.fft.ifft2(R).real
    y,x=np.unravel_index(r.argmax(),r.shape)
    def sub(m,c,p): d=m-2*c+p; return 0 if d==0 else 0.5*(m-p)/d
    dy=sub(r[(y-1)%h,x],r[y,x],r[(y+1)%h,x]); dx=sub(r[y,(x-1)%w],r[y,x],r[y,(x+1)%w])
    y=y if y<h/2 else y-h; x=x if x<w/2 else x-w
    return x+dx,y+dy
s=np.array([shift(f[i+1],f[i]) for i in range(len(f)-1)])
pos=np.cumsum(s,axis=0)
for k,name in ((0,'x'),(1,'y')):
    v=s[:,k]-s[:,k].mean()
    lag1=(v[1:]*v[:-1]).mean()/max(v.var(),1e-12)
    spec=np.abs(np.fft.rfft(pos[:,k]-pos[:,k].mean()))
    per=len(pos)/max(1,spec[1:].argmax()+1)
    print(f"{name}: step std {v.std():.3f} lag1 corr {lag1:+.2f} position range {np.ptp(pos[:,k]):.2f} strongest period {per:.1f} frames; first steps {np.round(s[:12,k],3).tolist()}")
