"""3D low-pass (as in Mip-Splatting): no splat axis thinner than what a 2K pixel can resolve -> no needles when zooming in. usage: minsize.py in.bin out.splat sigma"""
import sys,numpy as np; from pathlib import Path; sys.path.insert(0,str(Path(__file__).parent)); from splatio import *
a=load(sys.argv[1]); k=float(sys.argv[3]); s=np.exp(a[:,3:6]); print('duenner als Grenze %',(s.min(1)<k).mean().round(3)*100,'mittlere Achse %',(np.sort(s,1)[:,1]<k).mean().round(3)*100,'Median Achsen',np.median(np.sort(s,1),0)); a[:,3:6]=.5*np.log(s*s+k*k); print(write_splat(sys.argv[2],a))
