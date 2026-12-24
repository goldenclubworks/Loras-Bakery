import cv2,glob,sys,os,shutil,numpy as np
from concurrent.futures import ThreadPoolExecutor
src,dst,win=sys.argv[1],sys.argv[2],int(sys.argv[3])
fs=sorted(glob.glob(src+'/*.jpg'))
def f(p):
    g=cv2.imread(p,0).astype(np.float32)
    gx=cv2.Sobel(g,cv2.CV_32F,1,0);gy=cv2.Sobel(g,cv2.CV_32F,0,1)
    small=cv2.resize(g,(320,180),interpolation=cv2.INTER_AREA)
    return float(np.mean(gx*gx+gy*gy)), float(cv2.Laplacian(g,cv2.CV_32F).var()), small
with ThreadPoolExecutor(4) as ex: r=list(ex.map(f,fs))
ten=np.array([a[0] for a in r]);lap=np.array([a[1] for a in r])
flow=[0]
for a,b in zip(r[:-1],r[1:]):
    fl=cv2.calcOpticalFlowFarneback(a[2],b[2],None,.5,3,21,2,5,1.1,0); flow.append(float(np.median(np.linalg.norm(fl,axis=2))*4))
flow=np.array(flow)
np.savez(dst+'_stats.npz',ten=ten,lap=lap,flow=flow)
os.makedirs(dst,exist_ok=True)
for x in glob.glob(dst+'/*'): os.remove(x)
sel=[]
for i in range(0,len(fs),win):
    j=i+int(np.argmax(lap[i:i+win])); 
    if sel and j-sel[-1]<win//3: continue
    sel.append(j)
for j in sel: shutil.copy(fs[j],dst)
print(len(sel),'frames; total flow px',flow.sum())
k=59
for i in range(0,len(fs),k): print(f"{i/59.94:5.1f}s lap {np.median(lap[i:i+k]):7.1f} max {lap[i:i+k].max():7.1f} flow/frame {flow[i:i+k].mean():5.1f}")
