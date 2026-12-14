\# Hardware-Matched Edge TinyML Fall Detection System (ESP32-WROOM-32 + MPU-6050)



A reproducible, leakage-free machine learning and TinyML pipeline for real-time elderly fall detection, featuring a \*\*4.64 KB pure-C++ `Edge-MLP (18-32-16-1)`\*\* model deployed on an \*\*ESP32-WROOM-32 + MPU-6050\*\* wearable glove node paired with an ESP-NOW room hub and Android companion app.



\## Key Technical Achievements

\- \*\*Forensic Multi-Dataset Audit (`01\_inspect\_datasets.ipynb`):\*\* Audited 4 benchmarks (KFall, FallAllD, SisFall Enhanced, Ursul 2025), uncovering an undocumented `1/2048` gyroscope register-divisor bug in Ursul (2025) and decoding raw binary buffers in SisFall Enhanced (116,988 windows).

\- \*\*Hardware-Matched Signal Harmonization (`02\_preprocess\_unified.ipynb`):\*\* Unified KFall (100 Hz) and FallAllD (238 Hz, Neck/Waist/Wrist) to 50 Hz, 2.0 s windows in SI units (`m/s²`, `rad/s`), clipped to `±8g` / `±2000°/s` with a 20 Hz zero-phase Butterworth filter matching `MPU6050\_BAND\_21\_HZ`, extracting 18 orientation-invariant physics features (71,546 canonical windows across 47 subjects).

\- \*\*11-Model Subject-Disjoint Benchmark (`03` \& `06`):\*\* Across 5 strictly subject-disjoint folds (47 unseen subjects), pure-C++ \*\*`Edge-MLP (18-32-16-1)`\*\* achieved \*\*94.32% F1-Score (99.75% specificity, 98.91% F1 on KFall Waist)\*\* in \*\*4.64 KB Flash\*\* with zero external runtime overhead—cutting false positives by \*\*97.85%\*\* (7,707 to 166) vs. the 2.5g threshold while outperforming 200-tree LightGBM (93.92%) and XGBoost (93.87%).

\- \*\*Bit-Exact Embedded Export (`04\_export\_esp32\_model.ipynb`):\*\* Exported `ESP32\_Export/fall\_model.h` (1,189 float32 constants, <3.6 KB total SRAM, <0.2 ms inference) verified to \*\*100.0000% decision agreement\*\* (`max diff = 1.4e-6`) against scikit-learn.

\- \*\*Multi-Track Generalization (`05\_paper\_experiments.ipynb`):\*\* Validated via 5-config sensor ablation, \*\*SisFall Enhanced\*\* elderly 3-class testing (18,884 windows, 95.43% Fall Recall, 99.74% ROC-AUC), and blind zero-shot testing on \*\*Ursul (2025)\*\* (27,311 windows, reducing Running false alarms from 73.55% to 0.07%–0.26%).



\## Repository Contents

\- `01\_inspect\_datasets.ipynb` – `06\_deep\_learning\_benchmarks.ipynb`: End-to-end ML/DL research notebooks.

\- `ESP32\_Export/`: Deployed pure-C++ model (`fall\_model.h`) and INT8 quantized `.tflite` benchmarks (`ds\_1d\_cnn\_int8.tflite`, `resnet\_1d\_cnn\_int8.tflite`, `conv\_bilstm\_int8.tflite`).

\- `Results/`: Master 11-model benchmark CSVs, ablation/LODO/SisFall/Ursul tables, and 300-DPI paper figures.

\- `Processed\_Data/`: Derived feature table (`unified\_features\_50hz.parquet`) and metadata (`unified\_metadata.csv`).

\- `Firmware/`: Final ESP32 Arduino firmware (`Node1\_Wearable\_Final/`, `Node2\_RoomHub\_Final/`, `Node1\_ML\_SerialTest/`, and `README\_FLASHING.md`).



\## Project Links

\- \*\*Derived Waveform Corpus (`unified\_windows\_50hz.npz`, 138.86 MB) \& Full HD Glove Demo Videos (Google Drive):\*\* https://drive.google.com/drive/folders/1LHJyTuus8EWPTOnFdPkIrAOnrpbJGaai?usp=drive\_link

\- \*\*Android Companion App:\*\* \[GitHub Repository](https://github.com/PriyVerse/carepulse-app) | \[APK \& Drive Mirror](https://drive.google.com/file/d/1fKmo3UK3dkguYkFWH3ehJ4xXC8HdbjsK/view?usp=drive\_link)



See `DATA\_ATTRIBUTION.md` for original open-source dataset DOIs and academic attributions.

