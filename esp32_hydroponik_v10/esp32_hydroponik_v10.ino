// =========================================================================
// SISTEM HIDROPONIK OTOMATIS ESP32 (V10 - FULL HARDWARE + IOT MQTT)
// Disesuaikan dengan Frontend HydroCare-IoT (hydrocare_klp4)
// - Tetap memakai pinout & hardware fisik (2 Relay P1/P2, 2 Sensor Air, DS18B20)
// - Terhubung ke WiFi "Alphared" & server MQTT "broker.hivemq.com"
// - Kirim JSON telemetry tiap 5 detik ke: hydrocare/hydrocare_klp4/telemetry
// - Terima perintah jarak jauh di: hydrocare/hydrocare_klp4/cmd
//   Format command: "R1:ON", "R1:OFF", "R1:AUTO", "R2:ON", "R2:OFF", "R2:AUTO"
// - Info WiFi, MQTT & RSSI muncul di LCD (halaman ke-3 tekan NEXT/PREV)
// - Menu setting 16 item (termasuk ON/OFF WiFi & MQTT tersimpan di NVS)
// - Filter Anti-Goyang: Median 9 sampel + EMA + Deadband (+/-25)
// - Retry otomatis 3x DS18B20, Animasi LED startup, Pola LED Alarm/Mute
// =========================================================================

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Preferences.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <WiFi.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include <time.h>

// -------------------- KONFIGURASI WIFI & MQTT ---------------------------
const char* DEFAULT_WIFI_SSID = "Alphared";
const char* DEFAULT_WIFI_PASS = "gavin123";
const char* AP_SETUP_SSID     = "HydroCare-Setup";
const char* MQTT_HOST         = "broker.hivemq.com";
const uint16_t MQTT_PORT      = 1883;
const char* DEVICE_ID         = "hydrocare_klp4"; // Sesuai sharedDevice di HydroCare-IoT

// -------------------- KONFIGURASI PIN (SESUAI SKEMA FISIK) --------------
const int PIN_S_MEDIA   = 34; // Sensor level air di UJUNG TALANG MEDIA
const int PIN_S_TANDON  = 35; // Sensor level air di TANDON UTAMA
const int PIN_DS18B20   = 4;  // Sensor suhu air waterproof di TANDON UTAMA (+4.7k pull-up)
const int PIN_RELAY1    = 33; // Pompa 1: Sirkulasi Tandon Utama -> Media Tanam
const int PIN_RELAY2    = 13; // Pompa 2: Buang/Transfer Air Panas Tandon Utama -> Tandon Cadangan
const int PIN_BUZZER    = 25; // Buzzer pasif
const int PIN_LED_M     = 26; // LED Merah (+220 ohm): Indikator Bahaya / Alarm / Mute
const int PIN_LED_H     = 27; // LED Hijau (+220 ohm): Indikator Normal / Konfirmasi Save
const int PIN_TOMBOL[3] = {19, 18, 17}; // 0: PREV, 1: NEXT, 2: OK (2-pin ke GND)

// -------------------- KONFIGURASI LOGIKA RELAY & WAKTU -----------------
const int RELAY_ON  = LOW;   // Tukar ke HIGH jika modul relay aktif-HIGH
const int RELAY_OFF = HIGH;
const unsigned long LAMA_TAHAN_MS = 3000; // Lama tahan tombol OK (3 detik)
const int DEADBAND_AIR = 25;              // Perubahan di bawah +/-25 diabaikan (angka terkunci)

// -------------------- OBJEK & VARIABEL SISTEM ---------------------------
LiquidCrystal_I2C* lcd = nullptr;
Preferences pref;
OneWire ow(PIN_DS18B20);
DallasTemperature suhuSensor(&ow);
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
WebServer webPortal(80);

String wifiSsid, wifiPass;
bool portalAktif = false;
char topicTele[64], topicCmd[64];

// Status bit alarm
enum {
  ALM_KERING   = 1,
  ALM_MAMPET   = 2,
  ALM_KOSONG   = 4,
  ALM_SUHU_ERR = 8,
  ALM_PANAS    = 16
};
const int ALM_KRUSIAL = ALM_KOSONG | ALM_MAMPET | ALM_KERING;

// Daftar menu setting (20 Item Lengkap)
enum {
  SET_P1,
  SET_P2,
  SET_BATAS,
  SET_D_PANAS,
  SET_D_DINGIN,
  SET_M_KERING,
  SET_M_PENUH,
  SET_T_KOSONG,
  SET_D_KERING,
  SET_D_MAMPET,
  SET_ALARM,
  SET_START,
  SET_WIFI,
  SET_WIFI_AP,
  SET_MQTT,
  SET_IDLE_DTK,
  SET_IDLE_MODE,
  SET_MUTE_DTK,
  SET_RESET,
  SET_KELUAR,
  JML_SET
};

const char* NAMA_MODE[]  = {"AUTO", "ON", "OFF"};
const char  HURUF_MODE[] = {'A', '1', '0'};
const char* NAMA_ONOFF[] = {"OFF", "ON"};
const char* NADA_ALARM[] = {"Beep", "Cepat", "Sirene", "Dobel"};
const char* NADA_START[] = {"Naik", "Turun", "Ceria", "Senyap"};
const char* MODE_IDLE[]  = {"Gelap+Jam", "Nyala+Jam", "Gelap+Ring"};

// -------------------- STRUKTUR PENGATURAN (TERSIMPAN DI NVS) ------------
struct Config {
  int   modeP1;          // 0=AUTO, 1=ON, 2=OFF
  int   modeP2;          // 0=AUTO, 1=ON, 2=OFF
  float batasSuhu;       // 20.0 - 45.0 C
  int   tundaPanasDtk;   // 0 - 60 detik
  int   tundaDinginDtk;  // 0 - 60 detik
  int   mediaKering;     // 0 - 4050
  int   mediaPenuh;      // 0 - 4050
  int   tandonKosong;    // 0 - 4050
  int   tundaKeringDtk;  // 5 - 120 detik
  int   tundaMampetDtk;  // 5 - 120 detik
  int   nadaAlarm;       // 0 - 3
  int   nadaStart;       // 0 - 3
  int   wifiAktif;       // 0=OFF, 1=ON
  int   mqttAktif;       // 0=OFF, 1=ON
  int   idleDtk;         // 0=Mati, 15 - 300 detik
  int   idleMode;        // 0=Gelap+Jam, 1=Nyala+Jam, 2=Gelap+Ringkas
  int   muteDtk;         // 15 - 600 detik durasi silent sementara
} cfg;

bool lcdBacklightOn = true;
bool ntpSudahInit   = false;
bool buzzerSnooze   = false;
unsigned long tSilentMulai = 0;

// Status diagnostik koneksi saat startup
bool lcdTerhubung  = false;
bool dsTerhubung   = false;
bool bypassAktif   = false;
bool sedangCekAwal = true;

// Variabel navigasi (3 halaman di layar utama: 0=Utama, 1=Sensor, 2=IoT)
bool diSetting = false, editSetting = false;
int halUtama = 0;
int menuItem = SET_P1;
int alarmAktif = 0, alarmDiam = 0, ledDiam = 0;

// Variabel pembacaan sensor & aktuator
float suhuAir = 25.0;
int nilaiMedia = 0, nilaiTandon = 0;
float halusMedia = -1.0f, halusTandon = -1.0f;
int kunciMedia = -1, kunciTandon = -1;
bool statusKosong = false, statusMampet = false, statusPanas = false;
bool p1Hidup = false, p2Hidup = false;
int frekLama = 0;

// Timer non-blocking
unsigned long tAksi = 0, tSensor = 0, tLcd = 0;
unsigned long tPompa1Mulai = 0, tMampet = 0, tOkTekan = 0;
unsigned long tMulaiPanas = 0, tMulaiDingin = 0;
unsigned long tLedSave = 0;
unsigned long tLogSerial = 0;
unsigned long tWifiCoba = 0, tMqttCoba = 0, tPubMqtt = 0;
unsigned long tKlikOkPertama = 0;
int jmlKlikOk = 0;
bool okDitahan = false, okPanjangDieksekusi = false;
unsigned long tPrevTekan = 0, tNextTekan = 0;
bool prevDitahan = false, nextDitahan = false;
bool prevPanjangDone = false, nextPanjangDone = false;

volatile bool btnTekanIsr[2] = {false, false};
volatile unsigned long tIsrBtn[2] = {0, 0};
void IRAM_ATTR isrPrev() {
  unsigned long now = millis();
  if (now - tIsrBtn[0] > 180) { tIsrBtn[0] = now; btnTekanIsr[0] = true; }
}
void IRAM_ATTR isrNext() {
  unsigned long now = millis();
  if (now - tIsrBtn[1] > 180) { tIsrBtn[1] = now; btnTekanIsr[1] = true; }
}

// -------------------- FUNGSI BANTU LCD, LED & SUARA ---------------------
void cetakBaris(int y, const char* teks, bool izinkanScroll = false) {
  if (!lcdTerhubung || !lcd || y < 0 || y > 1) return;
  static String teksLama[2] = {"", ""};
  static int pos[2] = {0, 0};
  static unsigned long tMulai[2] = {0, 0};
  static unsigned long tGeser[2] = {0, 0};

  int len = strlen(teks);
  if (!izinkanScroll || len <= 16) {
    teksLama[y] = "";
    pos[y] = 0;
    char buf[17];
    snprintf(buf, 17, "%-16s", teks);
    lcd->setCursor(0, y);
    lcd->print(buf);
    return;
  }

  unsigned long now = millis();

  if (teksLama[y] != teks) {
    teksLama[y] = teks;
    pos[y] = 0;
    tMulai[y] = now;
    tGeser[y] = now;
  } else if (now - tMulai[y] > 900 && now - tGeser[y] >= 320) {
    tGeser[y] = now;
    pos[y]++;
    if (pos[y] >= len + 3) pos[y] = 0;
  }

  String padded = String(teks) + "   " + String(teks).substring(0, 16);
  char buf[17];
  for (int i = 0; i < 16; i++) {
    int idx = pos[y] + i;
    buf[i] = (idx < (int)padded.length()) ? padded[idx] : ' ';
  }
  buf[16] = 0;
  lcd->setCursor(0, y);
  lcd->print(buf);
}

void bunyiKlik() {
  if (!frekLama) tone(PIN_BUZZER, 1500, 30);
}

void triggerLedSave() {
  tLedSave = millis();
  digitalWrite(PIN_LED_H, HIGH);
  digitalWrite(PIN_LED_M, LOW);
}

void animasiDanSuaraStartup() {
  const int nada[3][4] = {
    {523, 659, 784, 1047}, // Naik
    {1047, 784, 659, 523}, // Turun
    {784, 784, 1047, 1319} // Ceria
  };
  for (int i = 0; i < 4; i++) {
    bool nyalaMerah = (i % 2 == 0);
    digitalWrite(PIN_LED_M, nyalaMerah ? HIGH : LOW);
    digitalWrite(PIN_LED_H, nyalaMerah ? LOW : HIGH);
    if (cfg.nadaStart != 3) tone(PIN_BUZZER, nada[cfg.nadaStart][i]);
    delay(160);
    noTone(PIN_BUZZER);
    digitalWrite(PIN_LED_M, LOW);
    digitalWrite(PIN_LED_H, LOW);
    delay(40);
  }
}

int hitungFrekAlarm(int jenis) {
  unsigned long ms = millis();
  switch (jenis) {
    case 0:  return (ms / 300) % 2 ? 2000 : 0;
    case 1:  return (ms / 100) % 2 ? 2500 : 0;
    case 2:  return 800 + ((ms % 1000) / 50) * 60;
    default: { int p = ms % 1000; return (p < 100 || (p >= 200 && p < 300)) ? 2200 : 0; }
  }
}

void kelolaSuara() {
  if (buzzerSnooze) {
    if ((alarmAktif & ALM_KRUSIAL) == 0 || (millis() - tSilentMulai >= (unsigned long)cfg.muteDtk * 1000UL)) {
      buzzerSnooze = false;
    }
  }
  bool preview = diSetting && editSetting && menuItem == SET_ALARM;
  bool krusialBunyi = ((alarmAktif & ALM_KRUSIAL & ~alarmDiam) != 0) && !buzzerSnooze;
  bool perluBunyi = preview || krusialBunyi;
  int f = perluBunyi ? hitungFrekAlarm(cfg.nadaAlarm) : 0;
  if (f != frekLama) {
    frekLama = f;
    if (f) tone(PIN_BUZZER, f);
    else noTone(PIN_BUZZER);
  }
}

// -------------------- PENYIMPANAN MEMORI (NVS) --------------------------
void setDefaultConfig() {
  cfg.modeP1         = 0;     // AUTO
  cfg.modeP2         = 0;     // AUTO
  cfg.batasSuhu      = 30.0f; // 30.0 C
  cfg.tundaPanasDtk  = 7;     // 7 detik
  cfg.tundaDinginDtk = 5;     // 5 detik
  cfg.mediaKering    = 500;
  cfg.mediaPenuh     = 2500;
  cfg.tandonKosong   = 700;
  cfg.tundaKeringDtk = 20;    // 20 detik
  cfg.tundaMampetDtk = 30;    // 30 detik
  cfg.nadaAlarm      = 0;     // Beep
  cfg.nadaStart      = 0;     // Naik
  cfg.wifiAktif      = 1;     // ON
  cfg.mqttAktif      = 1;     // ON
  cfg.idleDtk        = 60;    // 60 detik (1 menit)
  cfg.idleMode       = 0;     // Gelap+Jam
  cfg.muteDtk        = 60;    // 60 detik silent sementara
}

void muatSetting() {
  cfg.modeP1         = pref.getInt("mP1", 0) % 3;
  cfg.modeP2         = pref.getInt("mP2", 0) % 3;
  cfg.batasSuhu      = pref.getFloat("batas", 28.0f);
  cfg.tundaPanasDtk  = pref.getInt("dPan", 7);
  cfg.tundaDinginDtk = pref.getInt("dDin", 5);
  cfg.mediaKering    = pref.getInt("mKer", 500);
  cfg.mediaPenuh     = pref.getInt("mPen", 2500);
  cfg.tandonKosong   = pref.getInt("tKos", 700);
  cfg.tundaKeringDtk = pref.getInt("dKer", 20);
  cfg.tundaMampetDtk = pref.getInt("dMam", 30);
  cfg.nadaAlarm      = pref.getInt("alarm", 0) % 4;
  cfg.nadaStart      = pref.getInt("start", 0) % 4;
  cfg.wifiAktif      = pref.getInt("wOn", 1) % 2;
  cfg.mqttAktif      = pref.getInt("qOn", 1) % 2;
  cfg.idleDtk        = constrain(pref.getInt("iDtk", 60), 0, 300);
  cfg.idleMode       = pref.getInt("iMod", 0) % 3;
  cfg.muteDtk        = constrain(pref.getInt("mDtk", 60), 15, 600);
  wifiSsid           = pref.getString("wSsid", DEFAULT_WIFI_SSID);
  wifiPass           = pref.getString("wPass", DEFAULT_WIFI_PASS);
}

void simpanSetting() {
  pref.putInt("mP1", cfg.modeP1);
  pref.putInt("mP2", cfg.modeP2);
  pref.putFloat("batas", cfg.batasSuhu);
  pref.putInt("dPan", cfg.tundaPanasDtk);
  pref.putInt("dDin", cfg.tundaDinginDtk);
  pref.putInt("mKer", cfg.mediaKering);
  pref.putInt("mPen", cfg.mediaPenuh);
  pref.putInt("tKos", cfg.tandonKosong);
  pref.putInt("dKer", cfg.tundaKeringDtk);
  pref.putInt("dMam", cfg.tundaMampetDtk);
  pref.putInt("alarm", cfg.nadaAlarm);
  pref.putInt("start", cfg.nadaStart);
  pref.putInt("wOn", cfg.wifiAktif);
  pref.putInt("qOn", cfg.mqttAktif);
  pref.putInt("iDtk", cfg.idleDtk);
  pref.putInt("iMod", cfg.idleMode);
  pref.putInt("mDtk", cfg.muteDtk);
  triggerLedSave();
  Serial.println("[MENU] Pengaturan disimpan ke NVS");
}

// -------------------- TOMBOL & NAVIGASI ---------------------------------
int bacaTombol(int i) {
  static bool stabil[3] = {HIGH, HIGH, HIGH};
  static bool akhir[3]  = {HIGH, HIGH, HIGH};
  static unsigned long tDebounce[3] = {0, 0, 0};
  bool r = digitalRead(PIN_TOMBOL[i]);
  if (r != akhir[i]) { akhir[i] = r; tDebounce[i] = millis(); }
  if (millis() - tDebounce[i] > 30 && r != stabil[i]) {
    stabil[i] = r;
    return (r == LOW) ? 1 : -1;
  }
  return 0;
}

void ubahNilaiSetting(int arah) {
  switch (menuItem) {
    case SET_P1:       cfg.modeP1 = (cfg.modeP1 + 3 + arah) % 3; break;
    case SET_P2:       cfg.modeP2 = (cfg.modeP2 + 3 + arah) % 3; break;
    case SET_BATAS:    cfg.batasSuhu = constrain(cfg.batasSuhu + 0.5f * arah, 20.0f, 45.0f); break;
    case SET_D_PANAS:  cfg.tundaPanasDtk = constrain(cfg.tundaPanasDtk + arah, 0, 60); break;
    case SET_D_DINGIN: cfg.tundaDinginDtk = constrain(cfg.tundaDinginDtk + arah, 0, 60); break;
    case SET_M_KERING: cfg.mediaKering = constrain(cfg.mediaKering + 50 * arah, 0, 4050); break;
    case SET_M_PENUH:  cfg.mediaPenuh  = constrain(cfg.mediaPenuh  + 50 * arah, 0, 4050); break;
    case SET_T_KOSONG: cfg.tandonKosong = constrain(cfg.tandonKosong + 50 * arah, 0, 4050); break;
    case SET_D_KERING: cfg.tundaKeringDtk = constrain(cfg.tundaKeringDtk + 5 * arah, 5, 120); break;
    case SET_D_MAMPET: cfg.tundaMampetDtk = constrain(cfg.tundaMampetDtk + 5 * arah, 5, 120); break;
    case SET_ALARM:    cfg.nadaAlarm = (cfg.nadaAlarm + 4 + arah) % 4; break;
    case SET_START:
      cfg.nadaStart = (cfg.nadaStart + 4 + arah) % 4;
      animasiDanSuaraStartup();
      break;
    case SET_WIFI:
      cfg.wifiAktif = !cfg.wifiAktif;
      if (!cfg.wifiAktif) { mqtt.disconnect(); WiFi.disconnect(true); }
      break;
    case SET_MQTT:
      cfg.mqttAktif = !cfg.mqttAktif;
      if (!cfg.mqttAktif) mqtt.disconnect();
      break;
    case SET_IDLE_DTK:
      cfg.idleDtk = constrain(cfg.idleDtk + 15 * arah, 0, 300);
      break;
    case SET_IDLE_MODE:
      cfg.idleMode = (cfg.idleMode + 3 + arah) % 3;
      break;
    case SET_MUTE_DTK:
      cfg.muteDtk = constrain(cfg.muteDtk + 15 * arah, 15, 600);
      break;
  }
}

void mulaiPortalWifi();
void tutupPortalWifi();

void aksiOkPendek() {
  if (sedangCekAwal) return;
  if (portalAktif) {
    tutupPortalWifi();
    return;
  }
  if (!diSetting) {
    unsigned long now = millis();
    if (now - tKlikOkPertama > 1200) jmlKlikOk = 0;
    if (jmlKlikOk == 0) tKlikOkPertama = now;
    jmlKlikOk++;
    if (jmlKlikOk >= 3) {
      jmlKlikOk = 0;
      tone(PIN_BUZZER, 1600, 150);
      mulaiPortalWifi();
      return;
    }
    if ((alarmAktif & ALM_KRUSIAL & ~alarmDiam) != 0 && !buzzerSnooze) {
      buzzerSnooze = true;
      tSilentMulai = millis();
      Serial.print("[ALARM] Buzzer silent sementara "); Serial.print(cfg.muteDtk); Serial.println(" dtk");
    }
    return;
  }
  if (editSetting) {
    editSetting = false;
    simpanSetting();
    bunyiKlik();
    return;
  }
  if (menuItem == SET_WIFI_AP) {
    mulaiPortalWifi();
    return;
  }
  if (menuItem == SET_RESET) {
    setDefaultConfig();
    simpanSetting();
    tone(PIN_BUZZER, 1000, 200);
    cetakBaris(0, "RESET SELESAI");
    cetakBaris(1, "Kembali default");
    Serial.println("[MENU] Semua pengaturan di-reset ke default");
    delay(800);
    return;
  }
  if (menuItem == SET_KELUAR) {
    diSetting = false;
    return;
  }
  editSetting = true;
}

void aksiOkTahan3Detik() {
  if (sedangCekAwal) {
    bypassAktif = true;
    sedangCekAwal = false;
    tone(PIN_BUZZER, 1200, 250);
    cetakBaris(0, "BYPASS AKTIF");
    cetakBaris(1, "Masuk layar utama");
    Serial.println("[CEK] Mode BYPASS diaktifkan");
    delay(800);
    return;
  }
  if (editSetting) simpanSetting();
  diSetting = !diSetting;
  editSetting = false;
  menuItem = SET_P1;
  tone(PIN_BUZZER, diSetting ? 1800 : 900, 200);
  Serial.println(diSetting ? "[MENU] Masuk menu setting" : "[MENU] Keluar menu setting");
  frekLama = 0;
}

void kelolaTombol() {
  int prev = 0, next = 0;
  if (btnTekanIsr[0]) { btnTekanIsr[0] = false; prev = 1; }
  if (btnTekanIsr[1]) { btnTekanIsr[1] = false; next = 1; }
  int ok   = bacaTombol(2);

  if (prev || next || ok) {
    bool baruBangun = (cfg.idleDtk > 0 && !diSetting && !portalAktif && !sedangCekAwal && (millis() - tAksi >= (unsigned long)cfg.idleDtk * 1000UL));
    tAksi = millis();
    if (!lcdBacklightOn && lcdTerhubung && lcd) {
      lcd->backlight();
      lcdBacklightOn = true;
    }
    if (baruBangun) {
      bunyiKlik();
      return;
    }
  }

  if (ok == 1) { okDitahan = true; okPanjangDieksekusi = false; tOkTekan = millis(); bunyiKlik(); }
  if (okDitahan && !okPanjangDieksekusi && (millis() - tOkTekan >= LAMA_TAHAN_MS)) {
    okPanjangDieksekusi = true;
    aksiOkTahan3Detik();
  }
  if (ok == -1) {
    okDitahan = false;
    if (!okPanjangDieksekusi) aksiOkPendek();
  }
  if (okDitahan) { tAksi = millis(); return; }

  // Tahan PREV 2 detik = matikan buzzer permanen; Tahan NEXT 2 detik = matikan buzzer & LED
  if (!diSetting && !portalAktif && !sedangCekAwal && alarmAktif != 0) {
    if (digitalRead(PIN_TOMBOL[0]) == LOW) {
      if (!prevDitahan) { prevDitahan = true; prevPanjangDone = false; tPrevTekan = millis(); }
      else if (!prevPanjangDone && (millis() - tPrevTekan >= 2000)) {
        prevPanjangDone = true;
        alarmDiam |= (alarmAktif & ALM_KRUSIAL);
        buzzerSnooze = false;
        noTone(PIN_BUZZER); frekLama = 0;
        tone(PIN_BUZZER, 900, 120);
        Serial.println("[ALARM] Buzzer dimatikan permanen (PREV 2 dtk), LED tetap aktif");
      }
    } else { prevDitahan = false; }

    if (digitalRead(PIN_TOMBOL[1]) == LOW) {
      if (!nextDitahan) { nextDitahan = true; nextPanjangDone = false; tNextTekan = millis(); }
      else if (!nextPanjangDone && (millis() - tNextTekan >= 2000)) {
        nextPanjangDone = true;
        alarmDiam |= (alarmAktif & ALM_KRUSIAL);
        ledDiam |= alarmAktif;
        buzzerSnooze = false;
        noTone(PIN_BUZZER); frekLama = 0;
        tone(PIN_BUZZER, 700, 120);
        Serial.println("[ALARM] Buzzer & LED dimatikan (NEXT 2 dtk)");
      }
    } else { nextDitahan = false; }
  } else {
    prevDitahan = false; nextDitahan = false;
  }

  if (sedangCekAwal) return;

  int arah = (next == 1) ? 1 : ((prev == 1) ? -1 : 0);
  if (arah) {
    bunyiKlik();
    if (portalAktif) { tutupPortalWifi(); return; }
    if (!diSetting) halUtama = (halUtama + 4 + arah) % 4;
    else if (editSetting) ubahNilaiSetting(arah);
    else menuItem = (menuItem + JML_SET + arah) % JML_SET;
  }

  if (millis() - tAksi > 30000 && (diSetting || halUtama != 0)) {
    if (editSetting) muatSetting();
    diSetting = false; editSetting = false; halUtama = 0;
  }
}

// -------------------- KONEKSI WIFI & MQTT (NON-BLOCKING) ----------------
const char* teksStatusUtama() {
  static char multiBuf[64];
  int cnt = 0;
  if (alarmAktif & ALM_KOSONG)   cnt++;
  if (alarmAktif & ALM_MAMPET)   cnt++;
  if (alarmAktif & ALM_KERING)   cnt++;
  if (alarmAktif & ALM_SUHU_ERR) cnt++;
  if (statusPanas)               cnt++;

  if (cnt > 1) {
    snprintf(multiBuf, sizeof(multiBuf), "BAHAYA(%d):", cnt);
    if (alarmAktif & ALM_KOSONG)   strncat(multiBuf, " TandonKosong", sizeof(multiBuf) - strlen(multiBuf) - 1);
    if (alarmAktif & ALM_MAMPET)   strncat(multiBuf, " MediaMampet", sizeof(multiBuf) - strlen(multiBuf) - 1);
    if (alarmAktif & ALM_KERING)   strncat(multiBuf, " MediaKering", sizeof(multiBuf) - strlen(multiBuf) - 1);
    if (alarmAktif & ALM_SUHU_ERR) strncat(multiBuf, " SuhuErr", sizeof(multiBuf) - strlen(multiBuf) - 1);
    if (statusPanas)               strncat(multiBuf, " AirPanas", sizeof(multiBuf) - strlen(multiBuf) - 1);
    return multiBuf;
  }

  if (alarmAktif & ALM_KOSONG)   return "TANDON KOS";
  if (alarmAktif & ALM_MAMPET)   return "MAMPET!";
  if (alarmAktif & ALM_KERING)   return "KERING!";
  if (alarmAktif & ALM_SUHU_ERR) return "SUHU ERR";
  if (statusPanas)               return "AIR PANAS!";
  if (bypassAktif)               return "BYPASS OK";
  return "NORMAL";
}

const char* kodeAlarmMqtt() {
  if (alarmAktif & ALM_KOSONG)   return "DRY_RUN";
  if (alarmAktif & ALM_MAMPET)   return "NO_FLOW";
  if (alarmAktif & ALM_KERING)   return "MEDIA_DRY";
  if (alarmAktif & ALM_SUHU_ERR) return "TEMP_ERR";
  if (statusPanas)               return "TEMP_HIGH";
  return "OK";
}

void onMqttMessage(char* topic, byte* payload, unsigned int len) {
  char msg[160];
  len = (len > 159) ? 159 : len;
  memcpy(msg, payload, len);
  msg[len] = 0;
  Serial.print("[MQTT CMD] "); Serial.println(msg);

  if (strncmp(msg, "CFG:", 4) == 0) {
    char* p = strtok(msg + 4, ",");
    while (p != nullptr) {
      char k[12]; float v;
      if (sscanf(p, "%11[^=]=%f", k, &v) == 2) {
        if (!strcmp(k, "suhu")) cfg.batasSuhu      = constrain(v, 20.0f, 45.0f);
        else if (!strcmp(k, "dPan")) cfg.tundaPanasDtk  = constrain((int)v, 0, 60);
        else if (!strcmp(k, "dDin")) cfg.tundaDinginDtk = constrain((int)v, 0, 60);
        else if (!strcmp(k, "mKer")) cfg.mediaKering    = constrain((int)v, 0, 4050);
        else if (!strcmp(k, "mPen")) cfg.mediaPenuh     = constrain((int)v, 0, 4050);
        else if (!strcmp(k, "tKos")) cfg.tandonKosong   = constrain((int)v, 0, 4050);
        else if (!strcmp(k, "dKer")) cfg.tundaKeringDtk = constrain((int)v, 5, 120);
        else if (!strcmp(k, "dMam")) cfg.tundaMampetDtk = constrain((int)v, 5, 120);
        else if (!strcmp(k, "alm"))  cfg.nadaAlarm      = constrain((int)v, 0, 3);
        else if (!strcmp(k, "str"))  cfg.nadaStart      = constrain((int)v, 0, 3);
        else if (!strcmp(k, "iDtk")) cfg.idleDtk        = constrain((int)v, 0, 300);
        else if (!strcmp(k, "iMod")) cfg.idleMode       = constrain((int)v, 0, 2);
        else if (!strcmp(k, "mDtk")) cfg.muteDtk        = constrain((int)v, 15, 600);
      }
      p = strtok(nullptr, ",");
    }
    simpanSetting();
    tPubMqtt = millis() - 5000;
    return;
  }

  if (strcmp(msg, "CMD:RESET") == 0) {
    setDefaultConfig();
    simpanSetting();
    tPubMqtt = millis() - 5000;
    return;
  }

  if (strcmp(msg, "CMD:MUTE") == 0) {
    if (alarmAktif & ALM_KRUSIAL) {
      alarmDiam |= (alarmAktif & ALM_KRUSIAL);
      buzzerSnooze = false;
    }
    tPubMqtt = millis() - 5000;
    return;
  }

  int ch; char mode[8];
  if (sscanf(msg, "R%d:%7s", &ch, mode) == 2 && (ch == 1 || ch == 2)) {
    int val = 0; // AUTO
    if (!strcmp(mode, "ON")) val = 1;
    else if (!strcmp(mode, "OFF")) val = 2;

    if (ch == 1) cfg.modeP1 = val;
    if (ch == 2) cfg.modeP2 = val;
    simpanSetting();
    tPubMqtt = millis() - 5000; // Langsung kirim telemetry agar dashboard segera konfirmasi
  }
}

void mulaiPortalWifi() {
  portalAktif = true;
  diSetting = false;
  editSetting = false;
  mqtt.disconnect();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SETUP_SSID);

  webPortal.on("/", HTTP_GET, []() {
    int n = WiFi.scanNetworks();
    String html = "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>Setup WiFi HydroCare</title>";
    html += "<style>body{font-family:system-ui,sans-serif;max-width:420px;margin:20px auto;padding:0 16px}button,input{width:100%;padding:10px;margin:6px 0;box-sizing:border-box}ul{padding:0;list-style:none}li{margin:4px 0}</style></head><body>";
    html += "<h2>Setup WiFi ESP32</h2><p>Pilih WiFi atau ketik manual:</p><ul>";
    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      html += "<li><button type='button' onclick=\"document.getElementById('s').value='" + s + "'\">" + s + " (" + String(WiFi.RSSI(i)) + " dBm)</button></li>";
    }
    html += "</ul><form method='POST' action='/save'><input id='s' name='ssid' placeholder='Nama WiFi (SSID)' value='" + wifiSsid + "' required>";
    html += "<input name='pass' type='password' placeholder='Sandi WiFi (kosongkan jika open)' value='" + wifiPass + "'>";
    html += "<button type='submit'>Simpan &amp; Sambungkan</button></form></body></html>";
    webPortal.send(200, "text/html", html);
  });

  webPortal.on("/save", HTTP_POST, []() {
    String s = webPortal.arg("ssid");
    String p = webPortal.arg("pass");
    if (s.length() > 0) {
      wifiSsid = s;
      wifiPass = p;
      pref.putString("wSsid", wifiSsid);
      pref.putString("wPass", wifiPass);
      cfg.wifiAktif = 1;
      pref.putInt("wOn", 1);
      webPortal.send(200, "text/html", "<h3>WiFi tersimpan!</h3><p>Menyambungkan ke " + wifiSsid + "...</p>");
      delay(800);
      tutupPortalWifi();
    } else {
      webPortal.send(400, "text/plain", "SSID wajib diisi");
    }
  });

  webPortal.begin();
  Serial.print("[AP] Portal WiFi aktif di "); Serial.println(WiFi.softAPIP());
}

void tutupPortalWifi() {
  if (!portalAktif) return;
  webPortal.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  portalAktif = false;
  tWifiCoba = 0;
  Serial.println("[AP] Portal WiFi ditutup");
}

void kelolaJaringan() {
  if (portalAktif) {
    webPortal.handleClient();
    return;
  }
  if (!cfg.wifiAktif) return;

  if (WiFi.status() != WL_CONNECTED) {
    if (tWifiCoba == 0 || millis() - tWifiCoba > 15000) {
      tWifiCoba = millis();
      Serial.print("[WIFI] Menyambung ke "); Serial.print(wifiSsid);
      Serial.print(" (status="); Serial.print((int)WiFi.status()); Serial.println(")");
      WiFi.persistent(false);
      WiFi.mode(WIFI_STA);
      WiFi.setSleep(false);
      WiFi.setAutoReconnect(true);
      WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    }
    return;
  }

  if (!ntpSudahInit) {
    configTime(7 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    ntpSudahInit = true;
    Serial.println("[NTP] Sinkronisasi jam WIB dimulai");
  }

  if (!cfg.mqttAktif) return;

  if (!mqtt.connected() && (tMqttCoba == 0 || millis() - tMqttCoba > 10000)) {
    tMqttCoba = millis();
    String cid = String("hydrocare-") + DEVICE_ID + "-" + String(random(0xffff), HEX);
    Serial.print("[MQTT] Menyambung ke "); Serial.println(MQTT_HOST);
    if (mqtt.connect(cid.c_str())) {
      mqtt.subscribe(topicCmd);
      Serial.println("[MQTT] Terhubung & subscribe topic cmd OK");
    } else {
      Serial.print("[MQTT] Gagal, rc="); Serial.println(mqtt.state());
    }
  }
  mqtt.loop();
}

void kirimTelemetryMqtt() {
  if (!cfg.wifiAktif || !cfg.mqttAktif || !mqtt.connected()) return;

  static int lastP1 = -1, lastP2 = -1, lastAlm = -1, lastMed = -1, lastTan = -1;
  static float lastTemp = -999.0f;
  bool berubah = (p1Hidup != lastP1) || (p2Hidup != lastP2) || (alarmAktif != lastAlm) ||
                 (nilaiMedia != lastMed) || (nilaiTandon != lastTan) || (fabs(suhuAir - lastTemp) >= 0.2f);

  unsigned long elapsed = millis() - tPubMqtt;
  if (berubah ? (elapsed < 250) : (elapsed < 1000)) return;
  tPubMqtt = millis();
  lastP1 = p1Hidup; lastP2 = p2Hidup; lastAlm = alarmAktif;
  lastMed = nilaiMedia; lastTan = nilaiTandon; lastTemp = suhuAir;

  int levelPct = constrain((int)((nilaiTandon * 100L) / 4095L), 0, 100);

  char buf[440];
  snprintf(buf, sizeof(buf),
    "{\"device\":\"%s\",\"temp\":%.1f,\"level\":%d,\"media\":%d,\"tandon\":%d,"
    "\"relay\":[%d,%d,0,0],\"override\":[%d,%d,0,0],\"alarm\":\"%s\",\"rssi\":%d,"
    "\"cfg\":{\"suhu\":%.1f,\"dPan\":%d,\"dDin\":%d,\"mKer\":%d,\"mPen\":%d,\"tKos\":%d,\"dKer\":%d,\"dMam\":%d,\"alm\":%d,\"str\":%d,\"iDtk\":%d,\"iMod\":%d,\"mDtk\":%d}}",
    DEVICE_ID, suhuAir, levelPct, nilaiMedia, nilaiTandon,
    p1Hidup, p2Hidup, cfg.modeP1, cfg.modeP2,
    kodeAlarmMqtt(), WiFi.RSSI(),
    cfg.batasSuhu, cfg.tundaPanasDtk, cfg.tundaDinginDtk,
    cfg.mediaKering, cfg.mediaPenuh, cfg.tandonKosong,
    cfg.tundaKeringDtk, cfg.tundaMampetDtk, cfg.nadaAlarm, cfg.nadaStart,
    cfg.idleDtk, cfg.idleMode, cfg.muteDtk
  );
  mqtt.publish(topicTele, buf);
  Serial.print("[MQTT PUB] "); Serial.println(buf);
}

// -------------------- PEMBACAAN SENSOR & LOGIKA KONTROL -----------------
int bacaAnalogTerkunci(int pin, float &nilaiHalus, int &nilaiKunci) {
  int sampel[9];
  for (int i = 0; i < 9; i++) {
    sampel[i] = analogRead(pin);
    delayMicroseconds(200);
  }
  for (int i = 0; i < 8; i++) {
    for (int j = i + 1; j < 9; j++) {
      if (sampel[j] < sampel[i]) {
        int tmp = sampel[i]; sampel[i] = sampel[j]; sampel[j] = tmp;
      }
    }
  }
  int median = sampel[4];
  if (nilaiHalus < 0.0f) nilaiHalus = median;
  else nilaiHalus = (nilaiHalus * 0.85f) + (median * 0.15f);

  int hasilHalus = (int)nilaiHalus;
  if (nilaiKunci < 0 || abs(hasilHalus - nilaiKunci) >= DEADBAND_AIR) {
    nilaiKunci = hasilHalus;
  }
  if (nilaiKunci < 30) return 0;
  return nilaiKunci;
}

void cekKoneksiAwal() {
  lcdTerhubung = false;
  uint8_t alamatLcd = 0x27;
  for (uint8_t a : {0x27, 0x3F}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      alamatLcd = a; lcdTerhubung = true; break;
    }
  }
  if (!lcdTerhubung) {
    Serial.println("[CEK] LCD 16x2 I2C: TIDAK TERDETEKSI");
  } else {
    lcd = new LiquidCrystal_I2C(alamatLcd, 16, 2);
    lcd->init(); lcd->backlight();
    Serial.print("[CEK] LCD 16x2 I2C: OK di 0x"); Serial.println(alamatLcd, HEX);
  }

  dsTerhubung = false;
  suhuSensor.begin();
  suhuSensor.setResolution(10);
  suhuSensor.setWaitForConversion(true);
  for (int coba = 1; coba <= 3; coba++) {
    suhuSensor.requestTemperatures();
    float t = suhuSensor.getTempCByIndex(0);
    if (t > -50.0 && t < 80.0 && t != 85.0) {
      suhuAir = t; dsTerhubung = true;
      Serial.print("[CEK] DS18B20 OK di coba ke-"); Serial.println(coba);
      break;
    }
    Serial.print("[CEK] DS18B20 coba "); Serial.print(coba); Serial.print(": "); Serial.println(t);
    delay(250);
    suhuSensor.begin();
  }
  suhuSensor.setWaitForConversion(false);

  nilaiMedia  = bacaAnalogTerkunci(PIN_S_MEDIA, halusMedia, kunciMedia);
  nilaiTandon = bacaAnalogTerkunci(PIN_S_TANDON, halusTandon, kunciTandon);
  sedangCekAwal = !(lcdTerhubung && dsTerhubung);
}

void bacaSensor() {
  if (sedangCekAwal) return;
  if (millis() - tSensor < 300) return;
  tSensor = millis();

  nilaiMedia  = bacaAnalogTerkunci(PIN_S_MEDIA, halusMedia, kunciMedia);
  nilaiTandon = bacaAnalogTerkunci(PIN_S_TANDON, halusTandon, kunciTandon);

  float t = suhuSensor.getTempCByIndex(0);
  suhuSensor.requestTemperatures();
  bool errSuhu = (t < -50.0 || t > 80.0);
  if (!errSuhu) { suhuAir = t; dsTerhubung = true; }
  else { dsTerhubung = false; }

  if (nilaiTandon < cfg.tandonKosong) statusKosong = true;
  else if (nilaiTandon > cfg.tandonKosong + 150) statusKosong = false;

  if (nilaiMedia > cfg.mediaPenuh) {
    statusMampet = true; tMampet = millis();
  } else if (millis() - tMampet > (unsigned long)cfg.tundaMampetDtk * 1000UL) {
    statusMampet = false;
  }

  if (errSuhu) {
    statusPanas = false; tMulaiPanas = 0; tMulaiDingin = 0;
  } else if (!statusPanas) {
    tMulaiDingin = 0;
    if (suhuAir > cfg.batasSuhu) {
      if (tMulaiPanas == 0) tMulaiPanas = millis();
      if (millis() - tMulaiPanas >= (unsigned long)cfg.tundaPanasDtk * 1000UL) {
        statusPanas = true; tMulaiPanas = 0;
      }
    } else tMulaiPanas = 0;
  } else {
    tMulaiPanas = 0;
    if (suhuAir < cfg.batasSuhu) {
      if (tMulaiDingin == 0) tMulaiDingin = millis();
      if (millis() - tMulaiDingin >= (unsigned long)cfg.tundaDinginDtk * 1000UL) {
        statusPanas = false; tMulaiDingin = 0;
      }
    } else tMulaiDingin = 0;
  }

  alarmAktif = 0;
  if (!bypassAktif) {
    if (statusKosong) alarmAktif |= ALM_KOSONG;
    if (statusMampet) alarmAktif |= ALM_MAMPET;
    if (p1Hidup && (millis() - tPompa1Mulai > (unsigned long)cfg.tundaKeringDtk * 1000UL) && (nilaiMedia < cfg.mediaKering)) {
      alarmAktif |= ALM_KERING;
    }
    if (errSuhu) alarmAktif |= ALM_SUHU_ERR;
    if (statusPanas) alarmAktif |= ALM_PANAS;
  } else if (statusPanas) alarmAktif |= ALM_PANAS;

  static int lastKrusial = 0;
  int curKrusial = alarmAktif & ALM_KRUSIAL;
  if ((curKrusial & ~lastKrusial) != 0) {
    buzzerSnooze = false; // Alarm krusial baru muncul: batalkan snooze lama
  }
  lastKrusial = curKrusial;

  alarmDiam &= alarmAktif;
  ledDiam &= alarmAktif;
}

void kendaliAktuator() {
  if (sedangCekAwal) {
    digitalWrite(PIN_RELAY1, RELAY_OFF);
    digitalWrite(PIN_RELAY2, RELAY_OFF);
    digitalWrite(PIN_LED_M, LOW);
    digitalWrite(PIN_LED_H, LOW);
    return;
  }

  bool mau1 = (cfg.modeP1 != 2) && (bypassAktif || (!statusKosong && !statusMampet));
  bool mau2 = (bypassAktif || !statusKosong) && (cfg.modeP2 == 1 || (cfg.modeP2 == 0 && statusPanas));

  if (mau1 && !p1Hidup) tPompa1Mulai = millis();
  p1Hidup = mau1;
  p2Hidup = mau2;

  digitalWrite(PIN_RELAY1, p1Hidup ? RELAY_ON : RELAY_OFF);
  digitalWrite(PIN_RELAY2, p2Hidup ? RELAY_ON : RELAY_OFF);

  if (tLedSave > 0 && (millis() - tLedSave < 600)) {
    bool kedipSave = ((millis() / 120) % 2) == 0;
    digitalWrite(PIN_LED_H, kedipSave ? HIGH : LOW); digitalWrite(PIN_LED_M, LOW); return;
  } else tLedSave = 0;

  unsigned long ms = millis();
  bool wifiPutus = cfg.wifiAktif && (WiFi.status() != WL_CONNECTED);
  bool sedangIdle = (cfg.idleDtk > 0 && !diSetting && !portalAktif && !okDitahan &&
                    (ms - tAksi >= (unsigned long)cfg.idleDtk * 1000UL));

  int almLed = alarmAktif & ~ledDiam;
  int jmlKrusialLed = ((almLed & ALM_KOSONG) ? 1 : 0) + ((almLed & ALM_MAMPET) ? 1 : 0) + ((almLed & ALM_KERING) ? 1 : 0);
  if (portalAktif) {
    bool alt = (ms / 400) % 2;
    digitalWrite(PIN_LED_M, alt ? HIGH : LOW);
    digitalWrite(PIN_LED_H, alt ? LOW : HIGH);
  } else if (jmlKrusialLed >= 2) {
    digitalWrite(PIN_LED_M, ((ms / 80) % 2) ? HIGH : LOW);
    digitalWrite(PIN_LED_H, LOW);
  } else if (almLed & ALM_KOSONG) {
    digitalWrite(PIN_LED_M, ((ms / 150) % 2) ? HIGH : LOW);
    digitalWrite(PIN_LED_H, LOW);
  } else if (almLed & ALM_MAMPET) {
    unsigned long p = ms % 1000;
    bool on = (p < 120) || (p >= 240 && p < 360);
    digitalWrite(PIN_LED_M, on ? HIGH : LOW);
    digitalWrite(PIN_LED_H, LOW);
  } else if (almLed & ALM_KERING) {
    unsigned long p = ms % 1200;
    bool on = (p < 120) || (p >= 240 && p < 360) || (p >= 480 && p < 600);
    digitalWrite(PIN_LED_M, on ? HIGH : LOW);
    digitalWrite(PIN_LED_H, LOW);
  } else if ((almLed & (ALM_PANAS | ALM_SUHU_ERR)) || wifiPutus) {
    digitalWrite(PIN_LED_M, ((ms / 500) % 2) ? HIGH : LOW);
    digitalWrite(PIN_LED_H, LOW);
  } else if (sedangIdle) {
    digitalWrite(PIN_LED_M, LOW);
    digitalWrite(PIN_LED_H, ((ms % 3000) < 150) ? HIGH : LOW);
  } else {
    digitalWrite(PIN_LED_M, LOW);
    digitalWrite(PIN_LED_H, HIGH);
  }
}

void tampilLCD() {
  if (millis() - tLcd < 150) return;
  tLcd = millis();

  char baris0[48] = "", baris1[48] = "";

  bool sedangIdle = (cfg.idleDtk > 0 && !diSetting && !portalAktif && !sedangCekAwal && !okDitahan &&
                    (millis() - tAksi >= (unsigned long)cfg.idleDtk * 1000UL));
  bool mauBacklight = !(sedangIdle && (cfg.idleMode == 0 || cfg.idleMode == 2));
  if (lcdTerhubung && lcd && mauBacklight != lcdBacklightOn) {
    lcdBacklightOn = mauBacklight;
    if (lcdBacklightOn) lcd->backlight();
    else lcd->noBacklight();
  }

  if (okDitahan && !okPanjangDieksekusi && (millis() - tOkTekan > 400)) {
    snprintf(baris0, 24, sedangCekAwal ? "Bypass sensor..." : "Tahan OK...");
    int n = (millis() - tOkTekan) * 16 / LAMA_TAHAN_MS;
    for (int i = 0; i < 16; i++) baris1[i] = (i < n) ? '#' : '.';
    baris1[16] = 0;
  } else if (portalAktif) {
    snprintf(baris0, 24, "AP:%s", AP_SETUP_SSID);
    snprintf(baris1, 24, "IP:192.168.4.1");
  } else if (sedangIdle) {
    struct tm ti;
    bool adaJam = getLocalTime(&ti, 5);
    if (cfg.idleMode == 2) {
      if (adaJam) snprintf(baris0, 24, "%02d:%02d  P1:%d P2:%d", ti.tm_hour, ti.tm_min, p1Hidup, p2Hidup);
      else snprintf(baris0, 24, "P1:%d P2:%d  %s", p1Hidup, p2Hidup, teksStatusUtama());
      snprintf(baris1, 24, "Suhu:%4.1fC  %-4s", suhuAir, alarmAktif ? "ALM!" : "OK");
    } else {
      if (adaJam) {
        static const char* HARI[] = {"Min","Sen","Sel","Rab","Kam","Jum","Sab"};
        snprintf(baris0, 24, "%s %02d/%02d/%04d", HARI[ti.tm_wday % 7], ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900);
        snprintf(baris1, 24, "%02d:%02d:%02d  %4.1fC", ti.tm_hour, ti.tm_min, ti.tm_sec, suhuAir);
      } else {
        unsigned long s = millis() / 1000UL;
        snprintf(baris0, 24, "Tunggu Jam NTP..");
        snprintf(baris1, 24, "Up:%02lu:%02lu:%02lu %4.1fC", s/3600, (s%3600)/60, s%60, suhuAir);
      }
    }
  } else if (sedangCekAwal) {
    snprintf(baris0, 24, !dsTerhubung ? "DS18B20 BELUM ON" : "CEK KONEKSI...");
    snprintf(baris1, 24, "Tahan OK=BYPASS");
  } else if (!diSetting) {
    if (halUtama == 0) {
      bool wifiPutus = cfg.wifiAktif && (WiFi.status() != WL_CONNECTED);
      if (wifiPutus && ((millis() / 3000) % 2 == 1)) {
        snprintf(baris0, 24, "WIFI TDK KONEK!");
        snprintf(baris1, 24, "OK 3x = SetupAP");
      } else {
        char wCh = (cfg.wifiAktif && WiFi.status() == WL_CONNECTED) ? 'W' : '-';
        char qCh = (cfg.mqttAktif && mqtt.connected()) ? 'Q' : '-';
        char mCh = ((alarmAktif & ALM_KRUSIAL) && ((alarmAktif & ALM_KRUSIAL & ~alarmDiam) == 0)) ? 'M' : (buzzerSnooze ? 'S' : ' ');
        const char* st = teksStatusUtama();
        if (strlen(st) > 11) snprintf(baris0, 48, "%s [%c%c%c]", st, wCh, qCh, mCh);
        else snprintf(baris0, 48, "%-11s %c%c%c", st, wCh, qCh, mCh);
        snprintf(baris1, 48, "%.1fC P1:%d%c P2:%d%c", suhuAir, p1Hidup, HURUF_MODE[cfg.modeP1], p2Hidup, HURUF_MODE[cfg.modeP2]);
      }
    } else if (halUtama == 1) {
      const char* stMed = (nilaiMedia > cfg.mediaPenuh) ? "PEN" : (nilaiMedia < cfg.mediaKering ? "KER" : "OK ");
      int pct = constrain((int)((nilaiTandon * 100L) / 4095L), 0, 100);
      snprintf(baris0, 24, "Med:%4d (%s)", nilaiMedia, stMed);
      snprintf(baris1, 24, "Tan:%4d (%3d%%)", nilaiTandon, pct);
    } else if (halUtama == 2) {
      bool wOk = cfg.wifiAktif && (WiFi.status() == WL_CONNECTED);
      bool mOk = cfg.mqttAktif && mqtt.connected();
      if (wOk) {
        snprintf(baris0, 48, "W:OK Q:%s %ddB", mOk ? "OK" : "--", WiFi.RSSI());
        snprintf(baris1, 48, "SSID:%s", wifiSsid.c_str());
      } else if (cfg.wifiAktif) {
        wl_status_t ws = WiFi.status();
        if (ws == WL_NO_SSID_AVAIL) snprintf(baris0, 48, "SSID TDK DITEMUKAN!");
        else if (ws == WL_CONNECT_FAILED) snprintf(baris0, 48, "SANDI WIFI SALAH!");
        else snprintf(baris0, 48, "WIFI TDK KONEK!");
        snprintf(baris1, 48, "Tekan OK 3x = Setup WiFi AP");
      } else {
        snprintf(baris0, 48, "WiFi:OFF MQTT:%s", mOk ? "OK" : "OFF");
        snprintf(baris1, 48, "SSID:%s", wifiSsid.c_str());
      }
    } else {
      unsigned long s = millis() / 1000UL;
      unsigned long j = s / 3600UL, m = (s % 3600UL) / 60UL, d = s % 60UL;
      snprintf(baris0, 24, "T:%.1fC Tn:%4d", cfg.batasSuhu, cfg.tandonKosong);
      snprintf(baris1, 24, "Up:%02luj%02lum%02lud", j, m, d);
    }
  } else {
    switch (menuItem) {
      case SET_P1:       snprintf(baris0, 48, "1.Mode Pompa 1");   snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=ubah", NAMA_MODE[cfg.modeP1]); break;
      case SET_P2:       snprintf(baris0, 48, "2.Mode Pompa 2");   snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=ubah", NAMA_MODE[cfg.modeP2]); break;
      case SET_BATAS:    snprintf(baris0, 48, "3.Batas Suhu Air"); snprintf(baris1, 48, editSetting ? "< %.1f C > OK" : "%.1f C  OK=atur", cfg.batasSuhu); break;
      case SET_D_PANAS:  snprintf(baris0, 48, "4.Tunda Air Panas");snprintf(baris1, 48, editSetting ? "< %2d dtk > OK" : "%2d dtk  OK=atur", cfg.tundaPanasDtk); break;
      case SET_D_DINGIN: snprintf(baris0, 48, "5.Tunda Air Dingin");snprintf(baris1, 48, editSetting ? "< %2d dtk > OK" : "%2d dtk  OK=atur", cfg.tundaDinginDtk); break;
      case SET_M_KERING: snprintf(baris0, 48, "6.Ambang Media Kering"); snprintf(baris1, 48, editSetting ? "<%4d> S:%4d" : "%4d  OK=atur", cfg.mediaKering, nilaiMedia); break;
      case SET_M_PENUH:  snprintf(baris0, 48, "7.Ambang Media Penuh");  snprintf(baris1, 48, editSetting ? "<%4d> S:%4d" : "%4d  OK=atur", cfg.mediaPenuh, nilaiMedia); break;
      case SET_T_KOSONG: snprintf(baris0, 48, "8.Ambang Tandon Kosong");snprintf(baris1, 48, editSetting ? "<%4d> S:%4d" : "%4d  OK=atur", cfg.tandonKosong, nilaiTandon); break;
      case SET_D_KERING: snprintf(baris0, 48, "9.Tunda Alarm Kering"); snprintf(baris1, 48, editSetting ? "< %3d dtk > OK" : "%3d dtk OK=atur", cfg.tundaKeringDtk); break;
      case SET_D_MAMPET: snprintf(baris0, 48, "10.Tunda Alarm Mampet");snprintf(baris1, 48, editSetting ? "< %3d dtk > OK" : "%3d dtk OK=atur", cfg.tundaMampetDtk); break;
      case SET_ALARM:    snprintf(baris0, 48, "11.Nada Alarm");    snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NADA_ALARM[cfg.nadaAlarm]); break;
      case SET_START:    snprintf(baris0, 48, "12.Nada Startup");  snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NADA_START[cfg.nadaStart]); break;
      case SET_WIFI:     snprintf(baris0, 48, "13.Koneksi WiFi");  snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NAMA_ONOFF[cfg.wifiAktif]); break;
      case SET_WIFI_AP:  snprintf(baris0, 48, "14.Setup WiFi AP"); snprintf(baris1, 48, "OK=scan WiFi"); break;
      case SET_MQTT:     snprintf(baris0, 48, "15.Server MQTT");   snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NAMA_ONOFF[cfg.mqttAktif]); break;
      case SET_IDLE_DTK: snprintf(baris0, 48, "16.Waktu Idle LCD");snprintf(baris1, 48, editSetting ? (cfg.idleDtk ? "< %3d dtk > OK" : "< OFF > OK") : (cfg.idleDtk ? "%3d dtk OK=atur" : "OFF     OK=atur"), cfg.idleDtk); break;
      case SET_IDLE_MODE:snprintf(baris0, 48, "17.Mode Layar Idle");snprintf(baris1, 48, editSetting ? "< %s >" : "%s OK", MODE_IDLE[cfg.idleMode]); break;
      case SET_MUTE_DTK: snprintf(baris0, 48, "18.Durasi Silent Buzzer"); snprintf(baris1, 48, editSetting ? "< %3d dtk > OK" : "%3d dtk OK=atur", cfg.muteDtk); break;
      case SET_RESET:    snprintf(baris0, 48, "19.Reset Default"); snprintf(baris1, 48, "OK=reset semua"); break;
      case SET_KELUAR:   snprintf(baris0, 48, "20.Keluar Menu");   snprintf(baris1, 48, "OK=keluar"); break;
    }
  }
  bool scroll0 = (!sedangIdle && !okDitahan && !portalAktif && !sedangCekAwal);
  bool scroll1 = (!sedangIdle && !okDitahan && !portalAktif && !sedangCekAwal && !diSetting && halUtama == 2);
  cetakBaris(0, baris0, scroll0);
  cetakBaris(1, baris1, scroll1);
}

void cetakLogSerial() {
  if (millis() - tLogSerial < 1000) return;
  tLogSerial = millis();

  unsigned long dtk = millis() / 1000;
  char buf[180];
  snprintf(
    buf, sizeof(buf),
    "[%04lus] %-16s | T:%4.1fC | M:%4d | Tn:%4d | P1:%d P2:%d | W:%d Q:%d | Alm:%d%s",
    dtk,
    sedangCekAwal ? "CEK_AWAL" : teksStatusUtama(),
    suhuAir, nilaiMedia, nilaiTandon, p1Hidup, p2Hidup,
    (WiFi.status() == WL_CONNECTED) ? 1 : 0,
    mqtt.connected() ? 1 : 0,
    alarmAktif,
    bypassAktif ? " [BYPASS]" : ""
  );
  Serial.println(buf);
}

// -------------------- SETUP & LOOP --------------------------------------
void setup() {
  Serial.begin(9600);
  for (int p : {PIN_RELAY1, PIN_RELAY2}) { digitalWrite(p, RELAY_OFF); pinMode(p, OUTPUT); }
  for (int p : {PIN_BUZZER, PIN_LED_M, PIN_LED_H}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  for (int p : PIN_TOMBOL) pinMode(p, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_TOMBOL[0]), isrPrev, FALLING);
  attachInterrupt(digitalPinToInterrupt(PIN_TOMBOL[1]), isrNext, FALLING);

  Wire.begin(21, 22);
  pref.begin("hidro");
  muatSetting();

  snprintf(topicTele, sizeof(topicTele), "hydrocare/%s/telemetry", DEVICE_ID);
  snprintf(topicCmd, sizeof(topicCmd), "hydrocare/%s/cmd", DEVICE_ID);
  wifiClient.setTimeout(1);
  mqtt.setSocketTimeout(1);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  mqtt.setBufferSize(512);

  if (cfg.wifiAktif) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    tWifiCoba = millis();
  }

  cekKoneksiAwal();
  if (lcdTerhubung) {
    cetakBaris(0, "HYDROCARE IOT");
    cetakBaris(1, sedangCekAwal ? "Cek sensor gagal" : "Siap + IoT MQTT");
  }
  animasiDanSuaraStartup();
  delay(800);
}

void loop() {
  kelolaTombol();
  kelolaJaringan();
  bacaSensor();
  kendaliAktuator();
  kelolaSuara();
  tampilLCD();
  kirimTelemetryMqtt();
  cetakLogSerial();
}
