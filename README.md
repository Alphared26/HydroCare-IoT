# HydroCare-IoT (Melon Hidroponik ESP32)

Sistem pemantauan dan kendali hidroponik otomatis berbasis ESP32 dan MQTT dengan dashboard web Next.js.

## Fitur Utama

### Firmware ESP32 (`esp32_hydroponik_v10/esp32_hydroponik_v10.ino`)
- Pembacaan sensor suhu air **DS18B20** (dengan retry otomatis 3x) dan 2 sensor level air analog (**Media** & **Tandon**) dengan filter Median 9 sampel + EMA + Deadband (`+/-25`).
- Kendali otomatis & manual 2 relay pompa:
  - **Pompa 1 (GPIO 33):** Sirkulasi tandon utama ke media tanam (proteksi anti dry-run & media mampet).
  - **Pompa 2 (GPIO 13):** Buang/transfer air panas tandon saat suhu melebihi batas.
- **LCD 16x2 I2C** (3 halaman utama: Status/Suhu/Pompa, Nilai Sensor, Info WiFi/MQTT/RSSI) + menu pengaturan 16 item tersimpan di NVS.
- Indikator **LED Merah/Hijau**, **Buzzer pasif** dengan 4 nada alarm, serta tombol fisik `PREV` (19), `NEXT` (18), `OK` (17).
- Komunikasi **MQTT** non-blocking ke `broker.hivemq.com:1883` (`DEVICE_ID = "hydrocare_klp4"`).

### Web Dashboard (`app/`)
- **Monitoring:** Menampilkan suhu air (`°C`), sensor tandon (`ADC`), sensor media (`ADC`), kekuatan sinyal WiFi (`dBm`), grafik tren real-time, status pompa, alarm aktif, dan log JSON Serial Monitor.
- **Kontrol:** Ubah mode Pompa 1 & Pompa 2 (`AUTO`, `ON`, `OFF`) serta tombol `Mute` buzzer jarak jauh.
- **Logbook:** Papan kegiatan greenhouse dan catatan penyemprotan (tersimpan di `localStorage` browser).
- **Pengaturan:** Baca dan ubah 10 parameter NVS ESP32 langsung dari web (`batasSuhu`, `tundaPanas`, `tundaDingin`, `mediaKering`, `mediaPenuh`, `tandonKosong`, `tundaKering`, `tundaMampet`, `nadaAlarm`, `nadaStartup`) serta `Reset Default`.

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
| Tombol PREV / NEXT / OK (active LOW) | GPIO 19 / 18 / 17 |
| LCD 16x2 I2C (SDA / SCL) | GPIO 21 / 22 |

## Topik & Format MQTT

- **Broker:** `broker.hivemq.com` (ESP32 TCP port `1883`, Web WSS port `8884/mqtt`)
- **Telemetry:** `hydrocare/hydrocare_klp4/telemetry`
- **Command:** `hydrocare/hydrocare_klp4/cmd`
  - Mode pompa: `R1:AUTO`, `R1:ON`, `R1:OFF`, `R2:AUTO`, `R2:ON`, `R2:OFF`
  - Pengaturan NVS: `CFG:suhu=30,dPan=7,...`
  - Perintah cepat: `CMD:MUTE`, `CMD:RESET`

## Menjalankan Dashboard Secara Lokal

```bash
npm install
npm run build
npm start
```

Buka di browser: `http://localhost:5901/monitor/`
