# Human Sensing Rada

Prototype C++ desktop untuk Linux yang menunjukkan pipeline asas Wi-Fi sensing:

- GUI Qt5 yang ringan.
- Rendering 3D masa nyata menggunakan OpenGL.
- Bacaan Wi-Fi RSSI sebenar melalui NetworkManager `nmcli`.
- Wi-Fi client/device detection melalui monitor mode dan `tcpdump` jika card support.
- Input CSI melalui UDP port `5500` untuk collector CSI luaran.
- Input radar pernafasan melalui UDP port `5600`.
- Fallback local Wi-Fi breathing daripada `/proc/net/wireless`.
- Paparan kadar denyut jantung jika radar/collector menghantar `hr=` atau `heart=`.
- Wall/obstacle detection untuk RSSI, CSI, dan mmWave radar.
- Body shape heuristic: `Small`, `Medium`, `Large`, `Standing-tall`, `Standing-large`, `Lying-narrow`, `Lying-wide`.
- Paparan jarak target dari router/origin dalam meter.
- Paparan nama AP/SSID, signal, dan anggaran jarak marker AP pada kotak Wi-Fi biru dalam viewport 3D.
- Floor estimate daripada radar `z/height/elevation`; RSSI anchor SSID hanya fallback manual.
- Simulasi pengesanan orang sebagai fallback.
- Panel status untuk FPS, jumlah movement event, AP sebenar, sensitivity, activity, dan jadual confidence/signal.

Mode real RSSI membaca senarai AP dan perubahan RSSI. Ini cukup untuk prototaip movement/presence sensing, tetapi belum sama dengan CSI penuh. Untuk CSI, pilih `CSI UDP :5500` dan hantar amplitude subcarrier daripada collector CSI luaran.
AP/target distabilkan beberapa scan supaya ikon tidak berkelip apabila `nmcli` sementara tidak melaporkan AP tertentu.
Marker Wi-Fi biru memaparkan nama SSID; AP hidden akan dilabel sebagai `Hidden` bersama hujung BSSID.
Kotak AP juga memaparkan `AP distance`; nilai ini ialah jarak marker paparan yang dianggarkan daripada RSSI, bukan ranging fizikal tepat daripada AP.
Untuk beza tingkat yang sebenar, mode `mmWave Radar` perlu data tinggi relatif seperti `z=2.6`, `height=-2.4`, atau `range=4.0,elevation=35`. RSSI scan biasa tidak ada arah vertikal; anchor SSID `wifianaku`/`rimau_2n@unifi` hanya fallback manual apabila radar belum ada data Z.
Posture dan breathing dalam versi ini ialah heuristic awal. Untuk keputusan duduk/berdiri/tidur yang reliable, guna CSI/radar sebenar dan training data bilik sendiri.
Body shape juga heuristic awal; RSSI hanya anggar kasar, CSI/mmWave lebih sesuai bila data sensor sebenar tersedia.

## Build

```bash
cmake -S . -B build
cmake --build build -j
```

## Run

```bash
./build/wifi-sensing
```

## Controls

- Drag mouse kiri pada viewport 3D untuk rotate camera.
- Scroll mouse untuk zoom.
- Pilih sensor type `RSSI`, `Wi-Fi Devices`, `CSI`, `mmWave Radar`, atau `Simulation` pada panel kanan.
- GUI akan semak support sensor. Jika card/stream tidak support, amaran akan dipaparkan.
- Ubah `Sensitivity` untuk kawal threshold movement RSSI.
- `People` sentiasa aktif dalam `Sensor Input` dan tiada had kecil aplikasi; had sebenar hanya memori/performance sistem.
- `Pause` menghentikan simulasi sementara.
- `Reset` jana semula posisi orang.

## Real Wi-Fi Mode

App menjalankan arahan ini secara async setiap beberapa saat:

```bash
nmcli -t -f IN-USE,BSSID,SSID,SIGNAL,FREQ dev wifi list --rescan yes
```

Pastikan NetworkManager berjalan dan interface Wi-Fi aktif.

## Wi-Fi Devices / Monitor Mode

Mode `Wi-Fi Devices` cuba kesan client Wi-Fi selain AP menggunakan frame udara daripada interface monitor. App baca `tcpdump` dan paparkan marker ungu untuk device/client dengan MAC ringkas, frame type, RSSI dBm, dan anggaran jarak.

Keperluan:

```bash
iw list | grep -A20 "Supported interface modes"
```

Pastikan ada `* monitor`. Kemudian buat monitor interface, contoh:

```bash
sudo iw dev <wifi-iface> interface add wifi-sensing-mon type monitor
sudo ip link set wifi-sensing-mon up
```

Selepas itu pilih `Wi-Fi Devices` dalam GUI. Jika `tcpdump` perlukan permission, jalankan app dengan permission sesuai atau beri capability kepada tcpdump mengikut polisi sistem.

Batasan: banyak phone guna random MAC, device yang sedang senyap tidak akan muncul, dan jarak daripada RSSI hanyalah anggaran.

## CSI Mode

Lihat [CSI_SETUP.md](CSI_SETUP.md).

Test pipeline CSI tanpa hardware:

```bash
python3 tools/csi_udp_test.py
```

## Radar Breathing Mode

App sentiasa listen UDP port `5600` untuk sample radar pernafasan, contohnya displacement dada atau phase radar dalam format teks/CSV. Untuk heart rate, datagram boleh sertakan `hr=72` atau `heart=72`.
Untuk kedudukan atas/bawah daripada radar, hantar target dengan `z`/`height`, contohnya:

```text
x=0.35,y=2.20,z=2.60,conf=0.82,hr=72
range=4.0,elevation=-35,azimuth=10,conf=0.78
```

`z` positif besar dipapar sebagai `Tingkat atas`, `z` negatif besar sebagai `Tingkat bawah`, dan nilai hampir `0` sebagai `Paras sensor`.
Jika tiada radar UDP aktif, app cuba fallback local card breathing daripada RSSI interface Wi-Fi lokal. Ini sangat kasar dan hanya berguna untuk eksperimen awal; radar/CSI sebenar tetap lebih reliable.

Test tanpa radar:

```bash
python3 tools/radar_udp_test.py
```

## Wall Detection

- `RSSI`: anggar dinding/halangan daripada attenuation signal AP.
- `CSI`: anggar dinding/halangan daripada multipath/subcarrier variation, perlukan CSI stream port `5500`.
- `mmWave Radar`: anggar dinding/flat reflector daripada profile radar, perlukan stream UDP port `5600`.

Jika pilih `CSI` atau `mmWave Radar` tanpa hardware/stream yang sesuai, app akan papar makluman sensor tidak disokong.
