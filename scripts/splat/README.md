# Beerentorte als Gaussian Splat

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

- `--occ` ist ein undurchsichtiger Quader in der Torte plus Platte unter dem Tablett, in Zufallsfarbe je Schritt. Er zwingt die glatten
  Cremewände, wirklich deckend zu werden. Die Maße gelten nur für dieses Video (Mitte, Drehung, Quader, Platte, Eckenradius).
- `export.py` schneidet entlang des gemessenen Tablettprofils. Die Tablett-Unterseite war nie im Bild und ist ergänzt.
- Prüfen: `gradcheck.cpp` (mit `-DCUTV=30.f` bauen) vergleicht die Gradienten numerisch, `render.cpp` rendert `m.bin` aus Kameralisten.
- Die ausgelieferte Datei entstand in drei aufeinander aufbauenden Läufen (`--init`, `--start`), Holdout: 31,5 dB PSNR, 0,942 SSIM.
- `.splat`: 32 Byte je Splat, oben = -y, lange Tablettseite = 2 Einheiten, Mittelpunkt im Ursprung.
