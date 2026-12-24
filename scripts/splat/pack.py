"""Compact web format: Morton order, 16 bit positions, sorted axes, byte planes with delta, gzip. usage: pack.py in.splat out.bin"""
import sys,gzip,struct,numpy as np; from pathlib import Path; from scipy.spatial.transform import Rotation as Ro
sys.path.insert(0,str(Path(__file__).parent)); from splatio import read_splat
def pack(a):
    n=len(a); lo,hi=a[:,:3].min(0),a[:,:3].max(0); p=np.round((a[:,:3]-lo)/(hi-lo)*65535).astype('u8')
    def sp(v): v=v&0xffff; v=(v|v<<32)&0x1f00000000ffff; v=(v|v<<16)&0x1f0000ff0000ff; v=(v|v<<8)&0x100f00f00f00f00f; v=(v|v<<4)&0x10c30c30c30c30c3; return (v|v<<2)&0x1249249249249249
    o=np.argsort(sp(p[:,0])|sp(p[:,1])<<1|sp(p[:,2])<<2,kind='stable'); a,p=a[o],p[o]
    s=a[:,3:6]; q=a[:,6:10]/np.linalg.norm(a[:,6:10],axis=1,keepdims=True); R=Ro.from_quat(q[:,[1,2,3,0]]).as_matrix(); k=np.argsort(-s,1); s=np.take_along_axis(s,k,1); R=np.take_along_axis(R,k[:,None,:],2); R[:,:,2]*=np.sign(np.linalg.det(R))[:,None]   # longest axis first
    q=Ro.from_matrix(R).as_quat(); m=np.abs(q).argmax(1); q*=np.sign(q[np.arange(n),m])[:,None]; r=q[np.arange(4)[None].repeat(n,0)!=m[:,None]].reshape(n,3); r=np.clip(np.round((r*np.sqrt(.5)+.5)*255),0,255).astype('u1')
    sl,sh=np.percentile(s,.05),s.max(); s8=np.clip(np.round((s-sl)/(sh-sl)*255),0,255).astype('u1'); op=np.clip(np.round(255/(1+np.exp(-a[:,10]))),0,255).astype('u1'); c=np.clip(np.round(a[:,11:14]*255),0,255).astype('u1')
    P=[]; d=lambda v:np.diff(v,prepend=v[:1]*0)
    for j in range(3): z=d(p[:,j].astype('i4')); z=((z<<1)^(z>>31)).astype('u4'); z=np.minimum(z,131071); P+=[(z&255).astype('u1'),(z>>8&255).astype('u1'),(z>>16).astype('u1')]
    g=c[:,1]; P+=[d(g).astype('u1'),(d((c[:,0]-g).astype('u1'))).astype('u1'),(d((c[:,2]-g).astype('u1'))).astype('u1'),op,*s8.T,m.astype('u1'),*r.T]
    return b'BT02'+struct.pack('<I8f',n,*lo,*hi,sl,sh)+b''.join(x.tobytes() for x in P)
def unpack(b):
    n,*v=struct.unpack('<I8f',b[4:40]); lo,hi,sl,sh=np.array(v[:3]),np.array(v[3:6]),v[6],v[7]; X=np.frombuffer(b,'u1',offset=40).reshape(-1,n).astype('i4'); a=np.zeros((n,14),'f4')
    for j in range(3): z=X[3*j]|X[3*j+1]<<8|X[3*j+2]<<16; a[:,j]=lo[j]+np.cumsum((z>>1)^-(z&1))/65535*(hi[j]-lo[j])
    g=np.cumsum(X[9])&255; a[:,11],a[:,12],a[:,13]=((np.cumsum(X[10])+g)&255)/255,g/255,((np.cumsum(X[11])+g)&255)/255; o=np.clip(X[12]/255,1/512,1-1/512); a[:,10]=np.log(o/(1-o)); a[:,3:6]=X[13:16].T/255*(sh-sl)+sl
    m=X[16]; r=(X[17:20].T/255-.5)*np.sqrt(2); q=np.zeros((n,4)); q[np.arange(4)[None].repeat(n,0)!=m[:,None]]=r.ravel(); q[np.arange(n),m]=np.sqrt(np.maximum(0,1-(r*r).sum(1))); a[:,6:10]=q[:,[3,0,1,2]]; return a
if __name__=='__main__':
    a=read_splat(sys.argv[1]); b=pack(a); z=gzip.compress(b,9,mtime=0); Path(sys.argv[2]).write_bytes(z); u=unpack(b); print(len(a),'Splats',Path(sys.argv[1]).stat().st_size/1e6,'MB ->',len(z)/1e6,'MB; Byte je Splat',round(len(z)/len(a),1))
    if len(sys.argv)>3: from splatio import save; save(sys.argv[3],u); save(sys.argv[3]+'.ref',a)
