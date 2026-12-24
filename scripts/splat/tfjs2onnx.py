"""tfjs layers model (only the ops used by the ISR/ESRGAN family) -> ONNX, NCHW. usage: tfjs2onnx.py model_dir out.onnx"""
import json,sys,numpy as np,onnx; from onnx import helper as h,numpy_helper as nh,TensorProto as T; from pathlib import Path
d=Path(sys.argv[1]); m=json.loads((d/'model.json').read_text()); L=m['modelTopology']['model_config']['config']['layers']; W={}
for g in m['weightsManifest']:
    b=b''.join((d/p).read_bytes() for p in g['paths']); o=0
    for w in g['weights']: n=int(np.prod(w['shape'])); W[w['name']]=np.frombuffer(b,'<f4',n,o).reshape(w['shape']); o+=4*n
I=[];N=[]; c=lambda k,a:(I.append(nh.from_array(np.asarray(a),k)),k)[1]
for l in L:
    n,t,cf=l['name'],l['class_name'],l['config']; i=[x[0] for x in l['inbound_nodes'][0]] if l['inbound_nodes'] else []
    if t=='InputLayer': inp=n
    elif t=='Conv2D':
        k=next(v for q,v in W.items() if q.endswith(n+'/kernel') or q==n+'/kernel'); b=next(v for q,v in W.items() if q.endswith(n+'/bias')); assert cf['strides']==[1,1] and cf['padding']=='same'; a=cf['activation']; assert a in('linear','relu','sigmoid'),a
        N.append(h.make_node('Conv',[i[0],c(n+'_k',k.transpose(3,2,0,1).copy()),c(n+'_b',b.copy())],[n if a=='linear' else n+'_l'],pads=[k.shape[0]//2]*4))
        if a!='linear': N.append(h.make_node(a.capitalize(),[n+'_l'],[n]))
    elif t=='Activation': assert cf['activation']=='relu'; N.append(h.make_node('Relu',i,[n]))
    elif t=='Concatenate': N.append(h.make_node('Concat',i,[n],axis=1))
    elif t=='Add': N.append(h.make_node('Add',i,[n])) if len(i)==2 else N.append(h.make_node('Sum',i,[n]))
    elif t=='MultiplyBeta': N.append(h.make_node('Mul',[i[0],c(n+'_c',np.float32(cf['beta']))],[n]))
    elif t.startswith('PixelShuffle'): N.append(h.make_node('DepthToSpace',i,[n],blocksize=cf['scale'],mode='DCR'))
    elif t=='UpSampling2D': N.append(h.make_node('Resize',[i[0],'',c(n+'_s',np.array([1,1,*cf['size']],'f4'))],[n],mode='nearest' if cf['interpolation']=='nearest' else 'linear'))
    else: raise SystemExit(t)
g=h.make_graph(N,'sr',[h.make_tensor_value_info(inp,T.FLOAT,[1,3,None,None])],[h.make_tensor_value_info(L[-1]['name'],T.FLOAT,None)],I); mo=h.make_model(g,opset_imports=[h.make_opsetid('',17)]); mo.ir_version=9; onnx.save(mo,sys.argv[2])
