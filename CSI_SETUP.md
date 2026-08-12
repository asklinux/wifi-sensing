# CSI Setup

Status mesin sekarang:

- Interface: `wlp9s0`
- NIC: Intel Wireless-AC 9260 160MHz 2x2
- Driver: `iwlwifi`
- Firmware: `iwlwifi-9260-th-b0-jf-b0-46.ucode`
- Support sekarang: Wi-Fi scan, RSSI, link quality
- Belum support: CSI mentah daripada driver stok

## Kenapa Intel AC 9260 Ini Belum Cukup

Driver stok `iwlwifi` pada Linux tidak expose CSI mentah untuk AC 9260 kepada user-space. App ini boleh baca RSSI sekarang, tetapi CSI penuh perlukan NIC dan driver/firmware CSI-capable.

## Pilihan Hardware CSI

Pilihan praktikal:

1. Intel 5300 + Linux 802.11n CSI Tool
   - Stabil untuk eksperimen CSI lama.
   - Biasanya perlu kernel lama dan setup khas.

2. Qualcomm/Atheros QCA9300 + tool CSI yang sesuai
   - Banyak digunakan untuk CSI research.
   - Perlu driver/toolchain khas.

3. Broadcom Nexmon CSI
   - Sesuai untuk beberapa device Broadcom/Raspberry Pi.
   - Perlu firmware patch Nexmon.

4. PicoScenes dengan NIC yang disokong
   - Lebih moden dan menyokong beberapa platform/NIC CSI.
   - Pasang ikut senarai hardware rasmi PicoScenes.

## Rujukan Hardware

- Linux 802.11n CSI Tool: https://dhalperi.github.io/linux-80211n-csitool/
- PicoScenes hardware support: https://ps.zpj.io/
- Nexmon CSI: https://github.com/seemoo-lab/nexmon_csi

## Integrasi Dengan App Ini

App sekarang ada mode `CSI UDP :5500`.

Collector CSI luaran perlu hantar datagram UDP teks ke port `5500`. App akan ekstrak semua nombor dalam datagram sebagai amplitude subcarrier.

Format minimum:

```text
12.3, 13.1, 10.8, 15.2, 16.0
```

Atau:

```text
csi_amp=12.3,13.1,10.8,15.2,16.0
```

Run app:

```bash
./build/wifi-sensing
```

Pilih:

```text
Sensor Input -> CSI UDP :5500
```

## Test Tanpa Hardware CSI

Hantar sample CSI palsu:

```bash
python3 tools/csi_udp_test.py
```

Ini hanya test pipeline UDP/GUI, bukan CSI sebenar.
