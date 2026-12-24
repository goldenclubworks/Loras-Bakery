import numpy as np
N=['x','y','z','s0','s1','s2','qw','qx','qy','qz','op','r','g','b']
def load(fn):
    with open(fn,'rb') as f: n=int(np.fromfile(f,'<u8',1)[0]); a=np.fromfile(f,'<f4',n*14).reshape(14,n)
    return a.T.copy()
def save(fn,a):
    with open(fn,'wb') as f: np.array([len(a)],'<u8').tofile(f); a.T.astype('<f4').tofile(f)
def look(eye,target,up,w,h,fov):
    z=target-eye; z=z/np.linalg.norm(z); x=np.cross(z,up); x/=np.linalg.norm(x); y=np.cross(z,x); R=np.stack([x,y,z]); t=-R@eye; f=.5*w/np.tan(np.radians(fov)/2)
    return ' '.join(map(str,[w,h,f,f,w/2,h/2,*R.ravel(),*t]))
def qmul(a,b):
    w1,x1,y1,z1=a.T if a.ndim>1 else a; w2,x2,y2,z2=b.T
    return np.stack([w1*w2-x1*x2-y1*y2-z1*z2,w1*x2+x1*w2+y1*z2-z1*y2,w1*y2-x1*z2+y1*w2+z1*x2,w1*z2+x1*y2-y1*x2+z1*w2],1)
def write_splat(fn,a):
    """antimatter15 .splat: 32 bytes = 3f pos, 3f scale (linear), 4u8 rgba, 4u8 quat (wxyz*128+128)"""
    op=1/(1+np.exp(-a[:,10])); s=np.exp(a[:,3:6]); o=np.argsort(-(op*s.prod(1)),kind='stable'); a,op,s=a[o],op[o],s[o]
    q=a[:,6:10]/np.linalg.norm(a[:,6:10],axis=1,keepdims=True); q=np.where(q[:,:1]<0,-q,q)
    d=np.dtype([('p','<f4',3),('s','<f4',3),('c','u1',4),('q','u1',4)]); b=np.zeros(len(a),d); assert d.itemsize==32
    b['p']=a[:,:3]; b['s']=s; b['c'][:,:3]=np.clip(np.round(a[:,11:14]*255),0,255); b['c'][:,3]=np.clip(np.round(op*255),0,255); b['q']=np.clip(np.round(q*128+128),0,255); b.tofile(fn); return len(b)
def read_splat(fn):
    d=np.dtype([('p','<f4',3),('s','<f4',3),('c','u1',4),('q','u1',4)]); b=np.fromfile(fn,d); a=np.zeros((len(b),14),'f4'); a[:,:3]=b['p']; a[:,3:6]=np.log(np.maximum(b['s'],1e-9)); a[:,6:10]=(b['q'].astype('f4')-128)/128
    o=np.clip(b['c'][:,3]/255.,1/512,1-1/512); a[:,10]=np.log(o/(1-o)); a[:,11:14]=b['c'][:,:3]/255.; return a
