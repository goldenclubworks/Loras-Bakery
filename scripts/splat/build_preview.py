"""usage: build_preview.py packed.bin out.html"""
import sys,base64; from pathlib import Path
s=Path(__file__).with_name('preview.html').read_text(); d=base64.b64encode(open(sys.argv[1],'rb').read()).decode(); s=s.replace('__TOTAL__',str(len(d))).replace('__DATA__',d); open(sys.argv[2],'w').write(s); print('Seite',round(len(s)/1e6,2),'MB')
