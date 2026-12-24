"""Cut the cake + tray out of the trained scene, orient it, write .splat. usage: export.py model.bin out.splat"""
import sys  # noqa
import numpy as np,cv2,colorsys
from scipy.optimize import minimize
from scipy.spatial import cKDTree
from splatio import *
a=load(sys.argv[1]); a=a[np.isfinite(a).all(1)]; op=1/(1+np.exp(-a[:,10])); s=np.exp(a[:,3:6]); smax=s.max(1)
near=(abs(a[:,0]+.12)<1.7)&(abs(a[:,1]+.14)<1.4)
# --- tray outline: strongly coloured, opaque, small splats just above the table
sat=np.ptp(a[:,11:14],axis=1); rim=near&(a[:,2]>.06)&(a[:,2]<.3)&(sat>.35)&(op>.5)&(smax<.08); X=a[rim,:2]; X=X[(np.abs(X[:,0]+.12)<1.5)&(np.abs(X[:,1]+.0)<1.25)]
d=cKDTree(X).query(X,k=12)[0][:,-1]; X=X[d<np.percentile(d,97)]
def sdf(P,p):  # rounded rectangle signed distance; p=cx,cy,hx,hy,theta,r
    c,sn=np.cos(p[4]),np.sin(p[4]); Q=(P-p[:2])@np.array([[c,-sn],[sn,c]]); q=np.abs(Q)-np.array(p[2:4])+p[5]; return np.linalg.norm(np.maximum(q,0),axis=1)+np.minimum(q.max(1),0)-p[5]
(c0,wh,ang)=cv2.minAreaRect(X.astype('f4')); 
if wh[0]<wh[1]: wh=wh[::-1]; ang-=90
ang=(ang+90)%180-90
def cost(p): v=sdf(X,p); return np.mean(np.where(v>0,np.minimum(v,.05)*60,0))+3*(p[2]+p[3])-1*p[5]*0.3
r=minimize(cost,[c0[0],c0[1],wh[0]/2,wh[1]/2,np.radians(ang),.25],method='Nelder-Mead',options=dict(maxiter=6000,xatol=1e-5,fatol=1e-7)); p=r.x; print('tray rect cx,cy,hx,hy,deg,r',np.round([*p[:4],np.degrees(p[4]),p[5]],3))
# --- crop
v=sdf(a[:,:2],p); z=a[:,2]; zmin=float(sys.argv[3]) if len(sys.argv)>3 else .035; marg=float(sys.argv[4]) if len(sys.argv)>4 else .012
top=z>.42  # leaves may overhang the cake, never the tray outline
zlow=np.interp(v,[-.14,-.12,-.09,-.06,-.03,0,.015],[-.045,-.03,.03,.075,.10,.112,.12])  # measured tray profile
k=(v<marg)&(z>zlow)&(z<1.05)&(op>1/255*3)
# splats that poke through the outline / table: test their 2-sigma extent
w,x,y,q=(a[:,6:10]/np.linalg.norm(a[:,6:10],axis=1,keepdims=True)).T
R=np.stack([1-2*(y*y+q*q),2*(x*y-w*q),2*(x*q+w*y),2*(x*y+w*q),1-2*(x*x+q*q),2*(y*q-w*x),2*(x*q-w*y),2*(y*q+w*x),1-2*(x*x+y*y)],1).reshape(-1,3,3)
ax=R*s[:,None,:]; ext=np.sqrt((ax**2).sum(2)); 
i=np.argmax(s,1); tip=ax[np.arange(len(a)),:,i]*1.8
over=np.maximum(sdf(a[:,:2]+tip[:,:2],p),sdf(a[:,:2]-tip[:,:2],p)); 
c_,s_=np.cos(p[4]),np.sin(p[4]); Q=(a[:,:2]-p[:2])@np.array([[c_,-s_],[s_,c_]]); body=(np.abs(Q[:,0])<1.22)&(np.abs(Q[:,1])<.84)&(z>.06)  # cake body: walls are built from larger splats, keep them
f1=over<marg+.03; f2=(z-np.abs(tip[:,2]))>zlow-np.where(v<-.14,.05,.03); f3=smax<.25
low=(z<.06)&(v<marg)  # tray floor must not stick out below the rim
tips=[a[:,:3]+sg*ax[:,:,j]*2.2 for j in range(3) for sg in (1,-1)]; under=np.zeros(len(a),bool)
for tp in tips: tv=sdf(tp[:,:2],p); under|=tp[:,2]<np.interp(tv,[-.14,-.12,-.09,-.06,-.03,0,.015],[-.045,-.03,.03,.075,.10,.112,.12])-np.where(tv<-.14,.06,.03)
print('fringe',(k&under&(z<.3)).sum()); k&=~(under&(z<.3)&~((np.abs(Q[:,0])<1.1)&(np.abs(Q[:,1])<.70)&False))
wall=k&body&(z<.5); print('wall mass',(op*smax**2)[wall].sum().round(2),'lost: outline',(op*smax**2)[wall&~f1].sum().round(2),'table',(op*smax**2)[wall&~f2].sum().round(2),'size',(op*smax**2)[wall&~f3].sum().round(2))
k&=(f1&f2&f3)|(body&(over<.10)&((z-np.abs(tip[:,2]))>-.10)&(smax<.4))
# grey table remnants hugging the outside of the rim
g=(sat<.13)&(v>-.02)&(z<.35)&(a[:,11:14].max(1)<.55); print('grey rim remnants',(k&g).sum()); k&=~g
top=(z>.5)&((smax>.10)|((smax>.05)&(op<.25)))|((z>.62)&(smax>.05)); print('wisps',(k&top).sum()); k&=~top
b=a[k]
# isolated floaters
t=cKDTree(b[:,:3]); d=t.query(b[:,:3],k=9,workers=2)[0][:,-1]; ok=d<.03+np.where(b[:,2]<.5,1.5,.3)*np.exp(b[:,3:6]).max(1)  # scale aware: smooth walls are few, large splats; print('floaters',(~ok).sum()); b=b[ok]
print('kept',len(b),'of',len(a))
# --- synthetic underside: never visible in the footage, closes the tray from below (colour = darkened rim colour)
from scipy.spatial.transform import Rotation as Ro
bs=sdf(b[:,:2],p); src=b[(bs>-.11)&(b[:,2]<.2)&(1/(1+np.exp(-b[:,10]))>.5)&(np.exp(b[:,3:6]).max(1)<.06)]; src=src[(np.ptp(src[:,11:14],axis=1)>.22)&(src[:,11:14].max(1)>.6)]; rt=cKDTree(src[:,:2])  # clean, lit rim colours only
def ring(v,step):
    hx,hy,rr=p[2]+v,p[3]+v,max(p[5]+v,.02); sx,sy=hx-rr,hy-rr; P=[];N=[]
    for (cx,cy,a0),ln,dr in (((sx,sy,0),2*sx,(-1,0)),((-sx,sy,90),2*sy,(0,-1)),((-sx,-sy,180),2*sx,(1,0)),((sx,-sy,270),2*sy,(0,1))):
        for th in np.radians(a0+np.linspace(0,90,int(rr*np.pi/2/step)+1)): n=np.array([np.cos(th),np.sin(th)]); P.append(np.array([cx,cy])+rr*n); N.append(n)
        e=P[-1]; n=N[-1]
        for q_ in np.arange(step,ln,step): P.append(e+np.array(dr)*q_); N.append(n)
    return np.array(P),np.array(N)
prof=np.array([[.002,.116],[-.03,.092],[-.06,.066],[-.09,.018],[-.12,-.036],[-.145,-.052]]); al=np.r_[0,np.cumsum(np.linalg.norm(np.diff(prof,axis=0),axis=1))]; step=.013; rot=np.array([[np.cos(p[4]),-np.sin(p[4])],[np.sin(p[4]),np.cos(p[4])]]); new=[]
def add(P,F,sc,col): g=np.zeros((len(P),14),'f4'); g[:,:3]=P; g[:,3:6]=np.log(sc); g[:,6:10]=Ro.from_matrix(F).as_quat()[:,[3,0,1,2]]; g[:,10]=6; g[:,11:14]=col; new.append(g)
for t_ in np.arange(0,al[-1],step):
    v_,z_=np.interp(t_,al,prof[:,0]),np.interp(t_,al,prof[:,1]); j=min(np.searchsorted(al,t_,side='right'),len(al)-1); d_=prof[j]-prof[j-1]; d_/=np.linalg.norm(d_)
    P,Nn=ring(v_,step); P=P@rot.T+p[:2]; Nn=Nn@rot.T; T_=np.stack([-Nn[:,1],Nn[:,0],0*Nn[:,0]],1); D_=np.stack([Nn[:,0]*d_[0],Nn[:,1]*d_[0],np.full(len(Nn),d_[1])],1); F=np.stack([T_,D_,np.cross(T_,D_)],2)
    col=np.median(src[rt.query(P,k=15)[1]][:,:,11:14],axis=1)*.62; add(np.c_[P,np.full(len(P),z_)],F,[.0095,.0095,.0015],col)
gx,gy=np.meshgrid(np.arange(-p[2],p[2],.03),np.arange(-p[3],p[3],.03)); P=np.c_[gx.ravel(),gy.ravel()]@rot.T+p[:2]; P=P[sdf(P,p)<-.14]; add(np.c_[P,np.full(len(P),-.054)],np.tile(np.eye(3),(len(P),1,1)),[.022,.022,.0015],np.median(src[:,11:14],0)*.5)
u_=np.concatenate(new); print('underside splats',len(u_)); b=np.concatenate([b,u_]); save('crop.bin',b)  # model coordinates, for pick.py / mkref.py
# --- orient: long side = x, up = -y (3DGS/.splat convention), centred, tray length = 2
c,sn=np.cos(p[4]),np.sin(p[4]); A=np.array([[c,sn,0],[-sn,c,0],[0,0,1.]]); B=np.array([[1,0,0],[0,0,-1],[0,1,0.]])@A  # z up -> -y up
ctr=np.array([p[0],p[1],(b[:,2].max()+0)/2]); sc=1/p[2]; assert abs(np.linalg.det(B)-1)<1e-9
qB=Ro.from_matrix(B).as_quat()[[3,0,1,2]]; o=b.copy(); o[:,:3]=(b[:,:3]-ctr)@B.T*sc; o[:,3:6]+=np.log(sc); o[:,6:10]=qmul(qB,b[:,6:10]/np.linalg.norm(b[:,6:10],axis=1,keepdims=True))
n=write_splat(sys.argv[2],o); print(sys.argv[2],n,'splats',round(n*32/1e6,2),'MB; bbox',o[:,:3].min(0).round(2),o[:,:3].max(0).round(2))
