# HydroCare-IoT (Melon Hidroponik ESP32)

Sistem pemantauan dan kendali hidroponik otomatis berbasis ESP32 dan MQTT dengan dashboard web Next.js.

## Fitur Utama

### Firmware ESP32 (`esp32_hydroponik_v10/esp32_hydroponik_v10.ino`)
- Sensor suhu air **DS18B20** (retry otomatis 3x) dan 2 sensor level air analog (**Media** & **Tandon**) dengan filter Median 9 sampel + EMA + Deadband (`+/-25`).
- Kendali otomatis & manual 2 relay pompa:
  - **Pompa 1 (GPIO 33):** Sirkulasi tandon utama ke media tanam (proteksi anti dry-run & media mampet).
  - **Pompa 2 (GPIO 13):** Buang/transfer air panas tandon saat suhu melebihi batas (default `28.0°C`).
- **LCD 16x2 I2C** (5 halaman utama + ikon custom + bar level + 26 menu pengaturan tersimpan di NVS):
  - **Hal 0 (Utama):** Status + indikator `W` (WiFi), `Q` (MQTT), `S`/`M` (Silent/Mute) + suhu & status/mode pompa (`1A P2:0A`: angka pertama `1/0` = kondisi pompa Nyala/Mati, huruf kedua `A/1/0` = mode `AUTO`/`ON`/`OFF`). Saat alarm aktif, bergantian tampilkan tindakan (misal `Segera isi air!`).
  - **Hal 1 (Tandon Bar):** Persentase tandon (`%`) lengkap dengan grafik bar level (`████████`).
  - **Hal 2 (Media Bar):** Nilai ADC media (`OK`/`KER`/`PEN`) lengkap dengan grafik bar level.
  - **Hal 3 (IoT):** Status WiFi, MQTT, RSSI, nama SSID aktif, atau detail error WiFi (`SSID TDK ADA!` / `SANDI WIFI SALAH`).
  - **Hal 4 (Statistik):** Total durasi Pompa 1 & Pompa 2 menyala (menit), jumlah alarm (`Alm`), dan suhu air tertinggi (`Max`).
- **Fitur Tambahan & Keamanan ESP32:**
  - **Buffered Editing & Batal:** Perubahan di menu setting (termasuk mode pompa) baru diterapkan setelah menekan `OK`; tahan `PREV` 1,5 detik untuk batal keluar tanpa menyimpan.
  - **Auto-Repeat Cepat:** Menahan tombol `PREV`/`NEXT` saat edit nilai mempercepat perubahan angka secara bertahap.
  - **Kalibrasi Sekali Tekan (`22.Kalib. Cepat`):** Celupkan sensor, tekan `OK` untuk langsung menyimpan nilai ADC sebagai ambang `Tandon Kosong`, `Media Kering`, atau `Media Penuh`.
  - **Menu Tes Alat (`23.Tes Alat`):** Uji Relay 1, Relay 2, Buzzer, LED Merah, LED Hijau, dan tombol satu per satu saat perakitan.
  - **Mode Debug Test (`24.Debug Test`):** Uji otomatis + interaktif 12 komponen individual (`LCD`, `DS18B20`, `Sensor Media`, `Sensor Tandon`, `WiFi`, `MQTT`, `Relay 1`, `Relay 2`, `LED Merah`, `LED Hijau`, `Buzzer`, `5 Tombol`) dan tampilkan ringkasan `PASS`/`FAIL` di LCD & Serial Monitor.
  - **Mode Demo (`25.Mode Demo`):** Simulasi kondisi `TandonKosong`, `MediaMampet`, `MediaKering`, atau `AirPanas` tanpa air sungguhan.
  - **Pompa Interval & Batas Durasi:** `11.P1 Nyala` / `12.P1 Jeda` untuk mode siklus Pompa 1, dan `13.P2 Max Nyala` (otomatis cooldown 2 menit) agar tandon tidak terkuras habis.
  - **Hardware Watchdog (`10 detik`):** ESP32 otomatis restart jika sistem hang.
- **Mode Idle / Hemat Layar LCD:** Setelah tidak disentuh (default `60 detik`), layar masuk mode idle menampilkan jam & tanggal WIB (sinkron NTP otomatis) dengan opsi lampu latar mati/nyala. Bisa diatur di LCD atau Web.
- **Running Text Otomatis:** Baris LCD yang lebih dari 16 karakter otomatis berjalan (marquee) tanpa mengganggu baris lain yang `<= 16` karakter.
- **Portal Setup WiFi AP (`HydroCare-Setup`):** Scan WiFi sekitar & simpan SSID/sandi permanen ke NVS lewat browser di `192.168.4.1`.
- **Telemetry Real-Time:** Pembacaan sensor tiap `300 ms` (DS18B20 10-bit) dan kirim MQTT instan (`250 ms` min gap) saat ada perubahan pompa/alarm/sensor, dengan heartbeat tiap `1 detik`.

### Failsafe Multi-Alarm (Kondisi Simultan)
- **Proteksi Pompa:** Jika `Tandon Kosong`, Pompa 1 & Pompa 2 dipaksa **MATI** (walau `Air Panas` aktif atau mode manual `ON`). Jika `Media Mampet`, Pompa 1 dipaksa **MATI**.
- **Tampilan LCD:** Jika lebih dari 1 error terjadi bersamaan, baris 0 otomatis menampilkan running text seluruh error aktif (`BAHAYA(n): ...`).
- **LED & Buzzer:** Jika >= 2 alarm krusial aktif bersamaan, LED Merah berkedip ultra-cepat (`80 ms`). Jika muncul alarm krusial baru saat mode Silent (`snooze`), snooze otomatis dibatalkan agar buzzer berbunyi kembali.

### Fungsi 5 Tombol Navigasi (D-Pad, Bebas Tabrakan)

| Tombol | GPIO | Aksi | Fungsi |
|---|---|---|---|
| `KIRI` / `KANAN` | 19 / 18 | Tekan 1x | Geser halaman LCD / kurang-tambah nilai setting (`KANAN` di menu = masuk edit) |
| `ATAS` / `BAWAH` | 16 / 23 | Tekan 1x (di menu) | Naik / turun daftar menu setting |
| `ATAS` | 16 | Tekan 1x (layar utama) | Nyala / matikan backlight LCD manual |
| `ATAS` | 16 | Tahan 2 detik (layar utama) | Buka **Portal Setup WiFi AP** (`HydroCare-Setup` / `192.168.4.1`) |
| `BAWAH` | 23 | Tekan 1x (layar utama) | Shortcut langsung ke **Halaman Statistik** |
| `BAWAH` | 23 | Tahan 2 detik (layar utama) | Shortcut langsung ke **Kalibrasi Cepat** |
| `KIRI` / `KANAN` / `ATAS` / `BAWAH` | - | Tahan (saat di menu/edit) | Auto-repeat cepat untuk geser menu & ubah angka |
| `KIRI` | 19 | Tahan 1,5 detik (di menu/tes/kalib) | **Batal / keluar** tanpa menyimpan perubahan |
| `OK` (Tengah) | 17 | Tahan 3 detik | Masuk atau keluar **Menu Pengaturan** (selalu aktif walau ada alarm) |
| `OK` (Tengah) | 17 | Tekan 1x (saat alarm krusial) | **Silent buzzer sementara** (snooze sesuai `Durasi Silent`, LED tetap kedip) |
| `KIRI` | 19 | Tahan 2 detik (saat alarm) | **Matikan buzzer permanen** sampai error selesai (LED tetap kedip) |
| `KANAN` | 18 | Tahan 2 detik (saat alarm) | **Matikan buzzer & LED** sampai error selesai (LCD tetap tampilkan error) |
| `OK` (Tengah) | 17 | Tekan 3x cepat (< 1,2 dtk) | Buka **Portal Setup WiFi AP** (`HydroCare-Setup` / `192.168.4.1`) |

### Kode Pola LED & Buzzer

| Kondisi | LED Hijau (GPIO 27) | LED Merah (GPIO 26) | Buzzer (GPIO 25) |
|---|---|---|---|
| **Aman (Layar Aktif)** | Nyala terus | Mati | Mati |
| **Aman (Mode Idle)** | Kedip pelan (150 ms / 3 dtk) | Mati | Mati |
| **Simpan Pengaturan NVS** | Kedip cepat 2x | Mati | Beep klik |
| **Portal Setup WiFi AP** | Bergantian dengan Merah (400 ms) | Bergantian dengan Hijau (400 ms) | Mati |
| **Non-Krusial** (Air Panas / Suhu Error / WiFi Putus) | Mati | Kedip sedang (500 ms ON/OFF) | **Mati** |
| **Krusial: Tandon Kosong (`DRY_RUN`)** | Mati | Kedip cepat terus (150 ms) | **Bunyi** |
| **Krusial: Media Mampet (`NO_FLOW`)** | Mati | Kedip 2x cepat + jeda | **Bunyi** |
| **Krusial: Media Kering (`MEDIA_DRY`)** | Mati | Kedip 3x cepat + jeda | **Bunyi** |
| **Multi-Krusial (>= 2 error krusial)** | Mati | Kedip ultra-cepat (80 ms) | **Bunyi** |

### Web Dashboard (`app/`)
- **Monitoring:** Suhu air (`°C`), sensor tandon (`ADC`), sensor media (`ADC`), sinyal WiFi (`dBm`), grafik tren real-time, status pompa, alarm aktif, dan JSON Serial Monitor.
- **Kontrol:** Ubah mode Pompa 1 & Pompa 2 (`AUTO`, `ON`, `OFF`) serta tombol `Mute` buzzer jarak jauh.
- **Logbook:** Papan kegiatan greenhouse dan catatan penyemprotan (tersimpan di `localStorage` browser).
- **Pengaturan:** Baca dan ubah 12 parameter NVS ESP32 langsung dari web (`batasSuhu`, `tundaPanas`, `tundaDingin`, `mediaKering`, `mediaPenuh`, `tandonKosong`, `tundaKering`, `tundaMampet`, `nadaAlarm`, `nadaStartup`, `waktuIdle`, `modeIdle`, `durasiSilent`) serta `Reset Default`.

## Pinout ESP32

| Komponen | Pin ESP32 |
|---|---|
| Sensor Air Media | GPIO 34 |
| Sensor Air Tandon | GPIO 35 |
| Suhu Air DS18B20 (+4.7k pull-up ke 3V3) | GPIO 4 |
| Relay 1 (Pompa 1) | GPIO 33 |
| Relay 2 (Pompa 2) | GPIO 13 |
| Buzzer Pasif | GPIO 25 |
| LED Merah (+220 ohm) | GPIO 26 |
| LED Hijau (+220 ohm) | GPIO 27 |
| Tombol KIRI / KANAN / OK / ATAS / BAWAH (active LOW ke GND) | GPIO 19 / 18 / 17 / 16 / 23 |
| LCD 16x2 I2C (SDA / SCL) | GPIO 21 / 22 |

Skema wiring lengkap (5 tombol + 2 step-down LM2596 terpisah untuk pompa & ESP32) tersedia di `wiring-hidroponik-5tombol.png`.

## Topik & Format MQTT

- **Broker:** `broker.hivemq.com` (ESP32 TCP port `1883`, Web WSS port `8884/mqtt`)
- **Telemetry:** `hydrocare/hydrocare_klp4/telemetry`
- **Command:** `hydrocare/hydrocare_klp4/cmd`
  - Mode pompa: `R1:AUTO`, `R1:ON`, `R1:OFF`, `R2:AUTO`, `R2:ON`, `R2:OFF`
  - Pengaturan NVS: `CFG:suhu=28,dPan=7,...,mDtk=60`
  - Perintah cepat: `CMD:MUTE`, `CMD:RESET`

## Menjalankan Dashboard Secara Lokal

```bash
npm install
npm run build
npm start
```

Buka di browser: `http://localhost:5901/monitor/`
