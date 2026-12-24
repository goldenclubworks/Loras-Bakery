"""COLMAP model -> undistorted, normalised training set (flat binary)."""
import pycolmap,sys,struct,cv2,numpy as np
from pathlib import Path
from scipy.spatial import cKDTree
img,model,out=Path(sys.argv[1]),sys.argv[2],Path(sys.argv[3])
r=pycolmap.Reconstruction(model); cam=next(iter(r.cameras.values())); print(cam, r.summary())
fx,fy,cx,cy,k1,k2,p1,p2=cam.params; W,H=cam.width,cam.height
K=np.array([[fx,0,cx-.5],[0,fy,cy-.5],[0,0,1]]); D=np.array([k1,k2,p1,p2])
nK,roi=cv2.getOptimalNewCameraMatrix(K,D,(W,H),0); print('newK',nK.ravel(),roi)
m1,m2=cv2.initUndistortRectifyMap(K,D,None,nK,(W,H),cv2.CV_32FC1)
ims=sorted([i for i in r.images.values() if i.has_pose],key=lambda i:i.name)
P=[(i.cam_from_world() if callable(i.cam_from_world) else i.cam_from_world) for i in ims]
Rs=np.array([p.rotation.matrix() for p in P]); ts=np.array([p.translation for p in P]); C=-np.einsum('nji,nj->ni',Rs,ts)
pts=[p for p in r.points3D.values() if p.track.length()>=3 and p.error<2.0]
X=np.array([p.xyz for p in pts]); col=np.array([p.color for p in pts])/255.
# --- normalise: table plane -> z=0 with +z up (towards cameras), median camera distance = 3
rng=np.random.default_rng(0); best=0; scale0=np.median(np.linalg.norm(X-np.median(X,0),axis=1)); gray=np.ptp(col,axis=1)<0.12
Xg=X[gray]; print('points',len(X),'gray',len(Xg))
for _ in range(4000):
    a=Xg[rng.choice(len(Xg),3,replace=False)]; n=np.cross(a[1]-a[0],a[2]-a[0]); l=np.linalg.norm(n)
    if l<1e-9: continue
    n/=l; d=np.abs((Xg-a[0])@n); c=(d<0.01*scale0).sum()
    if c>best: best=c; bn,bp=n,a[0]
q=Xg[np.abs((Xg-bp)@bn)<0.01*scale0]; bp=q.mean(0); bn=np.linalg.svd(q-bp,full_matrices=False)[2][2]
if ((C-bp)@bn).mean()<0: bn=-bn
h=(X-bp)@bn; hc=(C-bp)@bn; print('plane inliers',best,'cam height',hc.min(),hc.max(),'pts height pct',np.percentile(h,[1,25,50,75,99])/scale0)
sel=X[(h>0.12*scale0)&(np.linalg.norm(X-np.median(X,0),axis=1)<4*scale0)]; ctr=np.median(sel,0); ctr=ctr-((ctr-bp)@bn)*bn
f=(sel-ctr)-((sel-ctr)@bn)[:,None]*bn; u=np.linalg.svd(f,full_matrices=False)[2][0]; u-=u@bn*bn; u/=np.linalg.norm(u)
A=np.stack([u,np.cross(bn,u),bn]); s=3/np.median(np.linalg.norm(C-ctr,axis=1))
X2=s*(X-ctr)@A.T; R2=Rs@A.T; t2=s*(ts+np.einsum('nij,j->ni',Rs,ctr)); C2=s*(C-ctr)@A.T
print('cake points extent',np.percentile(X2[(h>0.12*scale0)],[2,98],axis=0)); print('cams',C2.min(0),C2.max(0))
ext=1.1*np.linalg.norm(C2-C2.mean(0),axis=1).max()
keep=np.linalg.norm(X2,axis=1)<30; X2,col=X2[keep],col[keep]
d=cKDTree(X2).query(X2,k=4)[0][:,1:]; dist=np.sqrt((d**2).mean(1)); ok=dist<np.percentile(dist,99.5); X2,col,dist=X2[ok],col[ok],dist[ok]
laps=[]; data=[]
for i in ims:
    b=cv2.imread(str(img/i.name)); laps.append(cv2.Laplacian(cv2.cvtColor(b,cv2.COLOR_BGR2GRAY),cv2.CV_64F).var())
    data.append(cv2.cvtColor(cv2.remap(b,m1,m2,cv2.INTER_LANCZOS4,borderMode=cv2.BORDER_REPLICATE),cv2.COLOR_BGR2RGB))
sig=np.clip(np.sqrt(np.maximum(0,np.percentile(laps,85)/np.array(laps)-1))*0.35,0,2.5)
with open(out,'wb') as f:
    f.write(struct.pack('<4if',len(ims),W,H,len(X2),ext))
    for k,i in enumerate(ims):
        f.write(i.name.encode().ljust(64,b'\0')+R2[k].astype('<f4').tobytes()+t2[k].astype('<f4').tobytes()+struct.pack('<4f',nK[0,0],nK[1,1],nK[0,2]+.5,nK[1,2]+.5)+struct.pack('<f',sig[k])+data[k].tobytes())
    f.write(np.concatenate([X2,col,dist[:,None]],1).astype('<f4').tobytes())
print('wrote',len(ims),'images',len(X2),'points; extent',ext,'init sigma',np.percentile(sig,[0,50,90,100]))
