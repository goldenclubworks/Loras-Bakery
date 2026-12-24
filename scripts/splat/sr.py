"""2x network upscaling of the picked frames, only where the cake is. usage: sr.py model.onnx. Strips with overlap; resumable."""
import sys,json,time,os,numpy as np,cv2,onnxruntime as ort
s=ort.InferenceSession(sys.argv[1],providers=['CPUExecutionProvider']); nm=s.get_inputs()[0].name; P=12; B=120; t0=time.time()
for i in json.load(open('sr/sel.json')):
    o=f'sr/u{i:03d}.png'
    if os.path.exists(o): continue
    c=cv2.imread(f'sr/f{i:03d}.png'); m=cv2.imread(f'sr/m{i:03d}.png',0); h,w=m.shape; out=cv2.resize(c,None,fx=2,fy=2,interpolation=cv2.INTER_CUBIC)
    for y in range(0,h,B):
        y1=min(h,y+B); xs=np.where(m[y:y1].any(0))[0]
        if not len(xs): continue
        x,x1=max(0,xs[0]-2),min(w,xs[-1]+3); a,b,l,r=max(0,y-P),min(h,y1+P),max(0,x-P),min(w,x1+P)
        q=s.run(None,{nm:c[a:b,l:r,::-1].astype('f4').transpose(2,0,1)[None].copy()/255})[0][0].transpose(1,2,0)[:,:,::-1]; out[2*y:2*y1,2*x:2*x1]=(np.clip(q[2*(y-a):2*(y1-a),2*(x-l):2*(x1-l)],0,1)*255+.5).astype('u1')
    cv2.imwrite(o+'.tmp.png',out); os.rename(o+'.tmp.png',o); print(i,round(time.time()-t0),'s',flush=True)
