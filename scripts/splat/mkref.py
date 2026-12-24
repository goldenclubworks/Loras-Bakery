"""Bundle views for refine: kind 2 = super-resolved 2x, 1 = plain video 1x, 0 = holdout. usage: mkref.py ref.bin 48. All cropped to the cake with a 16px tile mask."""
import sys; import numpy as np,cv2,struct,json,os; from splatio import load
f=open('data.bin','rb'); NI,W,H,N0=struct.unpack('<4i',f.read(16)); ext=struct.unpack('<f',f.read(4))[0]; rec=64+36+12+16+4+W*H*3; n1=int(sys.argv[2]) if len(sys.argv)>2 else 60; cams=sys.argv[3] if len(sys.argv)>3 else 'm.cams'
def img(i): f.seek(20+i*rec+132); return np.frombuffer(f.read(W*H*3),'u1').reshape(H,W,3)
C=[l.split() for l in open(cams)]; a=load('crop.bin'); X=a[(a[:,10]>-1)&(a[:,2]>.0)][:,:3]
def mask(c):
    fx,fy,cx,cy=map(float,c[4:8]); p=X@np.array(c[8:17],float).reshape(3,3).T+np.array(c[17:20],float); p=p[p[:,2]>.1]; u,v=(p[:,0]/p[:,2]*fx+cx).astype(int),(p[:,1]/p[:,2]*fy+cy).astype(int); ok=(u>=0)&(v>=0)&(u<W)&(v<H); m=np.zeros((H,W),'u1'); m[v[ok],u[ok]]=255; return cv2.erode(cv2.dilate(m,np.ones((21,21))),np.ones((13,13)))
sel=[i for i in json.load(open('sr/sel.json')) if os.path.exists(f'sr/u{i:03d}.png')]; te=[i for i,c in enumerate(C) if c[1]=='1']; sg=np.array([float(c[-1]) for c in C]); rest=[i for i in range(NI) if i not in te and i not in sel]
lo=[min(b,key=lambda i:sg[i]) for b in np.array_split(rest,n1)] if n1 else []
# --- which picture sees which patch best: resolution x sharpness x frontal view, visibility from a coarse depth buffer
from scipy.spatial import cKDTree
A=a[(a[:,10]>0)&(a[:,2]>.0)]; X0=A[:,:3]; qn=A[:,6:10]/np.linalg.norm(A[:,6:10],axis=1,keepdims=True); w_,x_,y_,z_=qn.T
Rm=np.stack([1-2*(y_*y_+z_*z_),2*(x_*y_-w_*z_),2*(x_*z_+w_*y_),2*(x_*y_+w_*z_),1-2*(x_*x_+z_*z_),2*(y_*z_-w_*x_),2*(x_*z_-w_*y_),2*(y_*z_+w_*x_),1-2*(x_*x_+y_*y_)],1).reshape(-1,3,3); nrm=Rm[np.arange(len(A)),:,A[:,3:6].argmin(1)]
nb=cKDTree(X0).query(X0,k=24,workers=4)[1]; SC=np.zeros((len(sel),len(X0)),'f4'); UV=[]
for n_,i in enumerate(sel):
    c=C[i]; fx,fy,cx,cy=map(float,c[4:8]); Rc=np.array(c[8:17],float).reshape(3,3); tc=np.array(c[17:20],float); p=X0@Rc.T+tc; z=np.maximum(p[:,2],.1); u,v=p[:,0]/z*fx+cx,p[:,1]/z*fy+cy; ok=(p[:,2]>.1)&(u>3)&(v>3)&(u<W-3)&(v<H-3); g=np.full((H//6+1,W//6+1),1e9,'f4'); qi=(v[ok]//6).astype(int),(u[ok]//6).astype(int); np.minimum.at(g,qi,z[ok].astype('f4')); g=cv2.erode(g,np.ones((3,3))); vis=ok.copy(); vis[ok]=z[ok]<g[qi]+.06
    e=-Rc.T@tc; d=e-X0; d/=np.linalg.norm(d,axis=1,keepdims=True); im=cv2.imread(f'sr/f{i:03d}.png',0).astype('f4'); lp=cv2.GaussianBlur(np.abs(im-cv2.GaussianBlur(im,(0,0),1.2)),(0,0),12)
    sh=np.zeros(len(X0)); sh[ok]=lp[v[ok].astype(int),u[ok].astype(int)]; SC[n_]=vis*(fx/z/360)**2*sh*(.15+np.abs((nrm*d).sum(1))); UV.append((u,v,ok&vis))
SC=SC[:,nb].mean(2); REL=(SC/np.maximum(SC.max(0),1e-6))**10; print('wirksame Bilder je Stelle',round(float((REL.sum(0)**2/np.maximum((REL**2).sum(0),1e-9)).mean()),2))
def wmap(n_):
    u,v,ok=UV[n_]; s=np.zeros((H//8,W//8),'f4'); c=s.copy(); qi=(np.minimum(v[ok]//8,H//8-1).astype(int),np.minimum(u[ok]//8,W//8-1).astype(int)); np.add.at(s,qi,REL[n_][ok]); np.add.at(c,qi,1); b=lambda x:cv2.GaussianBlur(x,(0,0),1.1); return b(s)/np.maximum(b(c),1e-3)
out=open(sys.argv[1],'wb'); L=[(i,2) for i in sel]+[(int(i),1) for i in lo]+[(i,0) for i in te]; out.write(struct.pack('<if',len(L),ext))
def crisp(x,a=.9,b=.35,lim=.35):
    """two-scale local contrast, limited to the local min/max so that no halos appear"""
    x=x.astype('f4'); y=x+a*(x-cv2.GaussianBlur(x,(0,0),1.1))+b*(x-cv2.GaussianBlur(x,(0,0),3)); kn=np.ones((5,5)); lo_,hi_=cv2.erode(x,kn),cv2.dilate(x,kn); m_=lim*(hi_-lo_); return np.clip(np.clip(y,lo_-m_,hi_+m_),0,255).round().astype('u1')
for i,k in L:
    c=C[i]; s=2 if k==2 else 1; m=mask(c); ys,xs=np.where(m); x0,y0,x1,y1=xs.min(),ys.min(),xs.max()+1,ys.max()+1; I=(crisp(cv2.imread(f'sr/u{i:03d}.png'))[:,:,::-1] if k==2 else img(i))[y0*s:y1*s,x0*s:x1*s]; h,w=I.shape[:2]; fx,fy,cx,cy=[float(v)*s for v in c[4:8]]; 
    q=cv2.resize(m[y0:y1,x0:x1],(w,h),interpolation=cv2.INTER_NEAREST); q=np.pad(q,((0,-h%16),(0,-w%16))); t=(q.reshape(q.shape[0]//16,16,-1,16).max((1,3))>0).astype('u1')*255;
    if k==2: x0t,y0t=x0/8,y0/8; M_=np.float32([[1,0,x0t],[0,1,y0t]]); wm=cv2.warpAffine(wmap(sel.index(i)),M_,(t.shape[1],t.shape[0]),flags=cv2.INTER_LINEAR|cv2.WARP_INVERSE_MAP); t=np.where(t>0,np.clip(wm*255,6,255),0).astype('u1'); cv2.imwrite(f'sr/w{i:03d}.png',cv2.resize(t,None,fx=6,fy=6,interpolation=cv2.INTER_NEAREST))
    g=np.array(c[20:26],'f4')
    out.write(struct.pack('<3i',w,h,k)+np.array(c[8:20],'<f4').tobytes()+struct.pack('<4f',fx,fy,cx-x0*s,cy-y0*s)+g[0::2].astype('<f4').tobytes()+g[1::2].astype('<f4').tobytes()+struct.pack('<f',sg[i] if k<2 else 0)+t.tobytes()+b''.join(I[:,:,j].tobytes() for j in range(3)))
print(len(sel),'x 2K,',len(lo),'x 1x,',len(te),'Test')
