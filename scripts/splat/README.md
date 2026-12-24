# Beerentorte als Gaussian Splat

Ergebnis: `beerentorte.splat` (8 MB, 249.068 Splats) und dieselbe Torte als `beerentorte.sog` (3 MB, für PlayCanvas/SuperSplat).

Aus einem Handyvideo (31 s, 720p60) zu `assets/splat/beerentorte.splat`. Läuft ohne GPU: eigener Rasterizer und Trainer in C++
(AVX-512, 3DGS-MCMC, gelernte Belichtung, Unschärfe und Pose je Bild).

    python3 -m venv venv && venv/bin/pip install pycolmap opencv-python-headless scipy
    mkdir all && ffmpeg -i video.mp4 -vsync 0 -qscale:v 1 -qmin 1 all/%05d.jpg
    venv/bin/python select_frames.py all sfm 6            # schärfstes von je 6 Bildern
    venv/bin/python sfm.py sfm colmap                     # Kameraposen
    venv/bin/python prep.py sfm colmap/sparse data.bin    # entzerren, Tisch = z 0
    g++ -O3 -march=native -ffast-math -fno-finite-math-only -fopenmp -o train train.cpp
    ./train --data data.bin --out m --iters 20000 --cap 400000 --minutes 60 --roiw 5 \
      --occ "-0.109,-0.046,0.14238,-1.03,1.01,-0.655,0.645,0.0,0.50,1.18,0.865,-0.03,0.28"
    venv/bin/python export.py m.bin beerentorte.splat     # freistellen, ausrichten

## Verfeinerung auf 2K (rund 25 Minuten, davon 17 für das Hochrechnen)

    npm pack @upscalerjs/esrgan-thick && tar xzf upscalerjs-esrgan-thick-*.tgz      # Gewichte, MIT-Lizenz
    venv/bin/pip install onnx onnxruntime
    venv/bin/python tfjs2onnx.py package/models/x2 x2.onnx
    venv/bin/python pick.py 24 && venv/bin/python sr.py x2.onnx                     # schärfste Bilder wählen, 2x hochrechnen
    venv/bin/python mkref.py ref.bin 48                                             # Vorlagen, je Stelle zählt das beste Bild
    F="-O3 -march=native -ffast-math -fopenmp -DLP=0.12f"
    g++ $F -o refine refine.cpp && g++ $F -o clean clean.cpp
    ./refine m.bin ref.bin r.bin 380 "<Werte von --occ>" 390000
    venv/bin/python export.py r.bin r.splat
    venv/bin/python -c "from splatio import *; save('rs.bin', read_splat('r.splat'))"
    ./clean rs.bin rc.bin .3 .3                                                     # Unsichtbares und Schleier entfernen
    venv/bin/python minsize.py rc.bin beerentorte.splat .0009                       # Mindestdicke gegen Kratzer beim Zoomen
    venv/bin/python pack.py beerentorte.splat torte.pk && venv/bin/python build_preview.py torte.pk vorschau.html

- Feindetail auf ungesehenen Videobildern (Laplace-Energie, 1 = wie im Video): vorher 0,78, nach `refine` 1,05. Der PSNR sinkt dabei
  von 30,7 auf 29,4 dB, weil die Vorlagen absichtlich schärfer sind als das Video. Details jenseits von 720p sind ergänzt, nicht gefilmt.
- Aus einer Richtung (vordere linke Ecke) gibt es kein Videobild und nirgends flacher als 30 Grad. Dort bleibt die Torte weich.

## Hinweise

- `--occ` ist ein undurchsichtiger Quader in der Torte plus Platte unter dem Tablett, in Zufallsfarbe je Schritt. Er zwingt die glatten
  Cremewände, wirklich deckend zu werden. Die Maße gelten nur für dieses Video (Mitte, Drehung, Quader, Platte, Eckenradius).
- `export.py` schneidet entlang des gemessenen Tablettprofils. Die Tablett-Unterseite war nie im Bild und ist ergänzt.
- Prüfen: `gradcheck.cpp` (mit `-DCUTV=30.f` bauen) vergleicht die Gradienten numerisch, `render.cpp` rendert `m.bin` aus Kameralisten.
- Das Ausgangsmodell entstand in drei aufeinander aufbauenden Läufen (`--init`, `--start`), Holdout: 31,5 dB PSNR, 0,942 SSIM.
- `.splat`: 32 Byte je Splat, oben = -y, lange Tablettseite = 2 Einheiten, Mittelpunkt im Ursprung.
