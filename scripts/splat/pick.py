"""usage: pick.py 24 (needs data.bin, m.cams, crop.bin; writes sr/). Pick few sharp frames that together see every part of the cake as close and frontal as possible; write picks + cake masks."""
import sys; import numpy as np,cv2,struct,json,os; os.makedirs('sr',exist_ok=True); from splatio import load
f=open('data.bin','rb'); NI,W,H,N0=struct.unpack('<4i',f.read(16)); rec=64+36+12+16+4+W*H*3
def img(i): f.seek(20+i*rec+132); return np.frombuffer(f.read(W*H*3),'u1').reshape(H,W,3)[:,:,::-1]
C=[l.split() for l in open('m.cams')]; a=load('crop.bin'); a=a[(a[:,10]>0)&(a[:,2]>.05)]; X=a[np.random.default_rng(0).choice(len(a),min(len(a),40000),replace=False),:3]
S=np.zeros((NI,len(X)),'f4'); info=[]
for i,c in enumerate(C):
    fx,fy,cx,cy=map(float,c[4:8]); R=np.array(c[8:17],float).reshape(3,3); t=np.array(c[17:20],float); p=X@R.T+t; u,v=p[:,0]/p[:,2]*fx+cx,p[:,1]/p[:,2]*fy+cy; ok=(p[:,2]>.1)&(u>4)&(v>4)&(u<W-4)&(v<H-4)
    g=np.full((H//8+1,W//8+1),1e9); q=(v[ok]//8).astype(int),(u[ok]//8).astype(int); np.minimum.at(g,q,p[ok,2]); g=cv2.erode(g.astype('f4'),np.ones((3,3))); vis=ok.copy(); vis[ok]=p[ok,2]<g[q]+.10   # coarse depth buffer
    m=np.zeros((H,W),'u1'); m[v[ok].astype(int),u[ok].astype(int)]=255; m=cv2.dilate(cv2.morphologyEx(m,cv2.MORPH_CLOSE,np.ones((25,25))),np.ones((13,13))); im=img(i); L=cv2.Laplacian(cv2.cvtColor(im,cv2.COLOR_BGR2GRAY),cv2.CV_64F); sh=L[m>0].std(); info.append((m,sh)); S[i]=vis*(fx/np.maximum(p[:,2],.1))/360
sh=np.array([x[1] for x in info]); med=np.array([np.median(sh[max(0,i-20):i+21]) for i in range(NI)]); q=np.clip(sh/med,.4,1.5)**2*np.exp(-np.array([float(c[-1]) for c in C])*.8); S*=q[:,None]; S[[i for i,c in enumerate(C) if c[1]=='1']]=0   # never touch holdout frames
K=int(sys.argv[1]); best=np.zeros((2,len(X)),'f4'); sel=[]
for _ in range(K):  # greedy: every point should be seen well by two frames
    gain=[(np.sort(np.concatenate([best,s[None]]),0)[1:].sum(0)*[1]).sum() if i not in sel else 0 for i,s in enumerate(S)]; i=int(np.argmax(gain)); sel.append(i); best=np.sort(np.concatenate([best,S[i][None]]),0)[1:]
print('Punkte ohne Abdeckung %',(best[1]==0).mean()*100,'| nur 1x',(best[0]==0).mean()*100); mp=0
for i in sel: cv2.imwrite(f'sr/m{i:03d}.png',info[i][0]); cv2.imwrite(f'sr/f{i:03d}.png',img(i)); x,y,w,h=cv2.boundingRect(info[i][0]); mp+=w*h
json.dump([int(i) for i in sel],open('sr/sel.json','w')); print(sel,'MPix',mp/1e6,'geschaetzt min',mp/119e3*7.7/60)
cv2.imwrite('sr/sheet.png',np.vstack([np.hstack([cv2.resize(cv2.addWeighted(img(i),1,cv2.cvtColor(info[i][0],cv2.COLOR_GRAY2BGR),.25,0),(256,144)) for i in sel[r:r+6]]) for r in range(0,K//6*6,6)]))
