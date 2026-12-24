"""Kameraposen: SIFT -> Paare -> globales Mapping (COLMAP/GLOMAP). Aufruf: sfm.py <bilder> <ausgabe>"""
import sys
from pathlib import Path
import pycolmap
img, out = Path(sys.argv[1]), Path(sys.argv[2]); (out / 'sparse').mkdir(exist_ok=True, parents=True)
db = out / 'db.db'; db.unlink(missing_ok=True)
eo = pycolmap.FeatureExtractionOptions(); eo.sift.max_num_features = 6000; eo.sift.peak_threshold = 0.004
ro = pycolmap.ImageReaderOptions(); ro.camera_model = 'OPENCV'; ro.camera_params = '1000,1000,640,360,0,0,0,0'
pycolmap.extract_features(db, img, camera_mode=pycolmap.CameraMode.SINGLE, reader_options=ro, extraction_options=eo)
names = sorted(p.name for p in img.glob('*.jpg')); n = len(names)
pairs = {(i, i + d) for i in range(n) for d in (1, 2, 3, 4, 6, 8, 12, 16, 24, 32) if i + d < n}
k = list(range(0, n, 5)); pairs |= {(a, b) for i, a in enumerate(k) for b in k[i + 1:]}
(out / 'pairs.txt').write_text('\n'.join(f'{names[a]} {names[b]}' for a, b in sorted(pairs)))
po = pycolmap.ImportedPairingOptions(); po.match_list_path = str(out / 'pairs.txt')
pycolmap.match_image_pairs(db, matching_options=pycolmap.FeatureMatchingOptions(), pairing_options=po)
o = pycolmap.GlobalPipelineOptions(); o.random_seed = 1
for r in pycolmap.global_mapping(db, img, out / 'sparse', options=o).values(): print(r.summary()); r.write(str(out / 'sparse'))
