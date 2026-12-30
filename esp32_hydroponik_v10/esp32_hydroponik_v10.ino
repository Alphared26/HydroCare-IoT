// =========================================================================
// SISTEM HIDROPONIK OTOMATIS ESP32 (V12 - FULL HARDWARE + IOT MQTT)
// Disesuaikan dengan Frontend HydroCare-IoT (hydrocare_klp4)
// - Buffered editing (cfgEdit), Batal via tahan PREV, Auto-repeat cepat
// - LCD 5 Halaman + Ikon Custom + Bar Level + Kalibrasi 1-Tekan
// - Menu Tes Alat, Mode Demo, Statistik, Pompa Interval, P2 Max, Watchdog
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
#include <esp_task_wdt.h>

// -------------------- KONFIGURASI WIFI & MQTT ---------------------------
const char* DEFAULT_WIFI_SSID = "Alphared";
const char* DEFAULT_WIFI_PASS = "gavin123";
const char* AP_SETUP_SSID     = "HydroCare-Setup";
const char* MQTT_HOST         = "broker.hivemq.com";
const uint16_t MQTT_PORT      = 1883;
const char* DEVICE_ID         = "hydrocare_klp4";

// -------------------- KONFIGURASI PIN (SESUAI SKEMA FISIK) --------------
const int PIN_S_MEDIA   = 34;
const int PIN_S_TANDON  = 35;
const int PIN_DS18B20   = 4;
const int PIN_RELAY1    = 33;
const int PIN_RELAY2    = 13;
const int PIN_BUZZER    = 25;
const int PIN_LED_M     = 26;
const int PIN_LED_H     = 27;
const int PIN_TOMBOL[5] = {19, 18, 17, 16, 23}; // 0:KIRI, 1:KANAN, 2:OK, 3:ATAS, 4:BAWAH

// -------------------- KONFIGURASI LOGIKA RELAY & WAKTU -----------------
const int RELAY_ON  = LOW;
const int RELAY_OFF = HIGH;
const unsigned long LAMA_TAHAN_MS  = 3000;
const int DEADBAND_AIR             = 25;
const unsigned long P2_COOLDOWN_MS = 120000UL;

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

// Custom LCD chars: 0=WiFi, 1=Suhu, 2=Pompa, 3=FullBlock, 4=HalfBlock
byte CHR_WIFI[8]  = {0x00,0x0E,0x11,0x04,0x0A,0x00,0x04,0x00};
byte CHR_SUHU[8]  = {0x04,0x0A,0x0A,0x0A,0x0E,0x1F,0x1F,0x0E};
byte CHR_POMPA[8] = {0x04,0x04,0x0E,0x0E,0x1F,0x1F,0x1F,0x0E};
byte CHR_FULL[8]  = {0x1F,0x1F,0x1F,0x1F,0x1F,0x1F,0x1F,0x1F};
byte CHR_HALF[8]  = {0x1C,0x1C,0x1C,0x1C,0x1C,0x1C,0x1C,0x1C};

enum {
  ALM_KERING   = 1,
  ALM_MAMPET   = 2,
  ALM_KOSONG   = 4,
  ALM_SUHU_ERR = 8,
  ALM_PANAS    = 16
};
const int ALM_KRUSIAL = ALM_KOSONG | ALM_MAMPET | ALM_KERING;

enum {
  SET_P1, SET_P2, SET_BATAS, SET_D_PANAS, SET_D_DINGIN,
  SET_M_KERING, SET_M_PENUH, SET_T_KOSONG, SET_D_KERING, SET_D_MAMPET,
  SET_P1_NYALA, SET_P1_JEDA, SET_P2_MAX,
  SET_ALARM, SET_START, SET_WIFI, SET_WIFI_AP, SET_MQTT,
  SET_IDLE_DTK, SET_IDLE_MODE, SET_MUTE_DTK,
  SET_KALIB, SET_TES, SET_DEBUG, SET_DEMO, SET_RESET, SET_KELUAR,
  JML_SET
};

const char* NAMA_MODE[]  = {"AUTO", "ON", "OFF"};
const char  HURUF_MODE[] = {'A', '1', '0'};
const char* NAMA_ONOFF[] = {"OFF", "ON"};
const char* NADA_ALARM[] = {"Beep", "Cepat", "Sirene", "Dobel"};
const char* NADA_START[] = {"Naik", "Turun", "Ceria", "Senyap"};
const char* MODE_IDLE[]  = {"Gelap+Jam", "Nyala+Jam", "Gelap+Ring"};
const char* NAMA_DEMO[]  = {"OFF", "TandonKosong", "MediaMampet", "MediaKering", "AirPanas"};

struct Config {
  int   modeP1, modeP2;
  float batasSuhu;
  int   tundaPanasDtk, tundaDinginDtk;
  int   mediaKering, mediaPenuh, tandonKosong;
  int   tundaKeringDtk, tundaMampetDtk;
  int   p1NyalaMnt, p1JedaMnt, p2MaxMnt;
  int   nadaAlarm, nadaStart;
  int   wifiAktif, mqttAktif;
  int   idleDtk, idleMode, muteDtk;
} cfg, cfgEdit;

bool lcdBacklightOn = true, ntpSudahInit = false, buzzerSnooze = false;
unsigned long tSilentMulai = 0;

bool lcdTerhubung = false, dsTerhubung = false, bypassAktif = false, sedangCekAwal = true;
bool diSetting = false, editSetting = false;
int halUtama = 0, menuItem = SET_P1;
int alarmAktif = 0, alarmDiam = 0, ledDiam = 0;

// Sub-mode: Kalibrasi (0=Kosong,1=Kering,2=Penuh,3=Keluar), Tes Alat, Debug PASS/FAIL, Demo
bool diKalib = false, diTes = false, diDebug = false;
int kalibStep = 0, tesStep = 0, debugStep = 0, demoMode = 0;
bool tesR1 = false, tesR2 = false, tesLedM = false, tesLedH = false;
// 0:LCD, 1:DS18, 2:Med, 3:Tan, 4:WiFi, 5:MQTT, 6:R1, 7:R2, 8:LedM, 9:LedH, 10:Buz, 11:5Btn
int8_t dbgRes[12] = {0}; // 0=Belum, 1=PASS, -1=FAIL
uint8_t dbgBtnMask = 0;
const char* NAMA_DBG[12] = {
  "1.LCD I2C", "2.DS18B20", "3.Sens Media", "4.Sens Tandon",
  "5.WiFi", "6.Server MQTT", "7.Relay 1", "8.Relay 2",
  "9.LED Merah", "10.LED Hijau", "11.Buzzer", "12.5 Tombol"
};

// Statistik
unsigned long statP1Sec = 0, statP2Sec = 0, tStatSec = 0;
unsigned int statAlarmCnt = 0;
float statMaxTemp = -99.0f;

float suhuAir = 25.0;
int nilaiMedia = 0, nilaiTandon = 0;
float halusMedia = -1.0f, halusTandon = -1.0f;
int kunciMedia = -1, kunciTandon = -1;
bool statusKosong = false, statusMampet = false, statusPanas = false;
bool p1Hidup = false, p2Hidup = false, p2Cooldown = false;
int frekLama = 0;

unsigned long tAksi = 0, tSensor = 0, tLcd = 0;
unsigned long tPompa1Mulai = 0, tPompa2Mulai = 0, tP2Cooldown = 0;
unsigned long tMampet = 0, tOkTekan = 0;
unsigned long tMulaiPanas = 0, tMulaiDingin = 0;
unsigned long tLedSave = 0, tLogSerial = 0;
unsigned long tWifiCoba = 0, tMqttCoba = 0, tPubMqtt = 0;
unsigned long tKlikOkPertama = 0;
int jmlKlikOk = 0;
bool okDitahan = false, okPanjangDieksekusi = false;
unsigned long tPrevTekan = 0, tNextTekan = 0, tUpTekan = 0, tDownTekan = 0, tRepeat = 0;
bool prevDitahan = false, nextDitahan = false, upDitahan = false, downDitahan = false;
bool prevPanjangDone = false, nextPanjangDone = false, upPanjangDone = false, downPanjangDone = false;
bool lcdManualOff = false;

// -------------------- FUNGSI BANTU LCD, LED & SUARA ---------------------
void cetakBaris(int y, const char* teks, bool izinkanScroll = false) {
  if (!lcdTerhubung || !lcd || y < 0 || y > 1) return;
  static String teksLama[2] = {"", ""};
  static int pos[2] = {0, 0};
  static unsigned long tMulai[2] = {0, 0}, tGeser[2] = {0, 0};

  int len = strlen(teks);
  if (!izinkanScroll || len <= 16) {
    teksLama[y] = ""; pos[y] = 0;
    char buf[17];
    snprintf(buf, 17, "%-16s", teks);
    lcd->setCursor(0, y); lcd->print(buf);
    return;
  }
  unsigned long now = millis();
  if (teksLama[y] != teks) {
    teksLama[y] = teks; pos[y] = 0; tMulai[y] = now; tGeser[y] = now;
  } else if (now - tMulai[y] > 900 && now - tGeser[y] >= 320) {
    tGeser[y] = now;
    if (++pos[y] >= len + 3) pos[y] = 0;
  }
  String padded = String(teks) + "   " + String(teks).substring(0, 16);
  char buf[17];
  for (int i = 0; i < 16; i++) {
    int idx = pos[y] + i;
    buf[i] = (idx < (int)padded.length()) ? padded[idx] : ' ';
  }
  buf[16] = 0;
  lcd->setCursor(0, y); lcd->print(buf);
}

void buatBar(char* out, int pct) {
  int units = constrain(pct * 32 / 100, 0, 32); // 16 chars * 2 half-units
  for (int i = 0; i < 16; i++) {
    if (units >= 2) { out[i] = 3; units -= 2; }
    else if (units == 1) { out[i] = 4; units = 0; }
    else out[i] = ' ';
  }
  out[16] = 0;
}

void bunyiKlik() { if (!frekLama) tone(PIN_BUZZER, 1500, 30); }
void triggerLedSave() { tLedSave = millis(); digitalWrite(PIN_LED_H, HIGH); digitalWrite(PIN_LED_M, LOW); }

void animasiDanSuaraStartup() {
  const int nada[3][4] = {{523,659,784,1047},{1047,784,659,523},{784,784,1047,1319}};
  for (int i = 0; i < 4; i++) {
    bool m = (i % 2 == 0);
    digitalWrite(PIN_LED_M, m ? HIGH : LOW); digitalWrite(PIN_LED_H, m ? LOW : HIGH);
    if (cfg.nadaStart != 3) tone(PIN_BUZZER, nada[cfg.nadaStart][i]);
    delay(160); noTone(PIN_BUZZER);
    digitalWrite(PIN_LED_M, LOW); digitalWrite(PIN_LED_H, LOW); delay(40);
  }
}

int hitungFrekAlarm(int jenis) {
  unsigned long ms = millis();
  switch (jenis) {
    case 0: return (ms / 300) % 2 ? 2000 : 0;
    case 1: return (ms / 100) % 2 ? 2500 : 0;
    case 2: return 800 + ((ms % 1000) / 50) * 60;
    default: { int p = ms % 1000; return (p < 100 || (p >= 200 && p < 300)) ? 2200 : 0; }
  }
}

void kelolaSuara() {
  if (buzzerSnooze && ((alarmAktif & ALM_KRUSIAL) == 0 || (millis() - tSilentMulai >= (unsigned long)cfg.muteDtk * 1000UL))) {
    buzzerSnooze = false;
  }
  bool preview = diSetting && editSetting && menuItem == SET_ALARM;
  bool dbgBuz  = diDebug && debugStep == 10 && ((millis() / 400) % 2 == 0);
  bool krusialBunyi = ((alarmAktif & ALM_KRUSIAL & ~alarmDiam) != 0) && !buzzerSnooze;
  int f = dbgBuz ? 2000 : ((preview || krusialBunyi) ? hitungFrekAlarm(preview ? cfgEdit.nadaAlarm : cfg.nadaAlarm) : 0);
  if (f != frekLama) {
    frekLama = f;
    if (f) tone(PIN_BUZZER, f); else noTone(PIN_BUZZER);
  }
}

// -------------------- PENYIMPANAN MEMORI (NVS) --------------------------
void setDefaultConfig() {
  cfg.modeP1 = 0; cfg.modeP2 = 0; cfg.batasSuhu = 28.0f;
  cfg.tundaPanasDtk = 7; cfg.tundaDinginDtk = 5;
  cfg.mediaKering = 500; cfg.mediaPenuh = 2500; cfg.tandonKosong = 700;
  cfg.tundaKeringDtk = 20; cfg.tundaMampetDtk = 30;
  cfg.p1NyalaMnt = 0; cfg.p1JedaMnt = 5; cfg.p2MaxMnt = 5;
  cfg.nadaAlarm = 0; cfg.nadaStart = 0;
  cfg.wifiAktif = 1; cfg.mqttAktif = 1;
  cfg.idleDtk = 60; cfg.idleMode = 0; cfg.muteDtk = 60;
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
  cfg.p1NyalaMnt     = constrain(pref.getInt("p1On", 0), 0, 60);
  cfg.p1JedaMnt      = constrain(pref.getInt("p1Off", 5), 1, 60);
  cfg.p2MaxMnt       = constrain(pref.getInt("p2Max", 5), 0, 30);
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
  pref.putInt("mP1", cfg.modeP1); pref.putInt("mP2", cfg.modeP2);
  pref.putFloat("batas", cfg.batasSuhu);
  pref.putInt("dPan", cfg.tundaPanasDtk); pref.putInt("dDin", cfg.tundaDinginDtk);
  pref.putInt("mKer", cfg.mediaKering); pref.putInt("mPen", cfg.mediaPenuh); pref.putInt("tKos", cfg.tandonKosong);
  pref.putInt("dKer", cfg.tundaKeringDtk); pref.putInt("dMam", cfg.tundaMampetDtk);
  pref.putInt("p1On", cfg.p1NyalaMnt); pref.putInt("p1Off", cfg.p1JedaMnt); pref.putInt("p2Max", cfg.p2MaxMnt);
  pref.putInt("alarm", cfg.nadaAlarm); pref.putInt("start", cfg.nadaStart);
  pref.putInt("wOn", cfg.wifiAktif); pref.putInt("qOn", cfg.mqttAktif);
  pref.putInt("iDtk", cfg.idleDtk); pref.putInt("iMod", cfg.idleMode); pref.putInt("mDtk", cfg.muteDtk);
  triggerLedSave();
  Serial.println("[MENU] Pengaturan disimpan ke NVS");
}

// -------------------- TOMBOL & NAVIGASI ---------------------------------
int bacaTombol(int i) {
  static bool stabil[5] = {HIGH, HIGH, HIGH, HIGH, HIGH};
  static bool akhir[5]  = {HIGH, HIGH, HIGH, HIGH, HIGH};
  static unsigned long tDebounce[5] = {0, 0, 0, 0, 0};
  bool r = digitalRead(PIN_TOMBOL[i]);
  if (r != akhir[i]) { akhir[i] = r; tDebounce[i] = millis(); }
  if (millis() - tDebounce[i] > 30 && r != stabil[i]) {
    stabil[i] = r;
    return (r == LOW) ? 1 : -1;
  }
  return 0;
}

void ubahNilaiSetting(int arah, int mult = 1) {
  switch (menuItem) {
    case SET_P1:       cfgEdit.modeP1 = (cfgEdit.modeP1 + 3 + arah) % 3; break;
    case SET_P2:       cfgEdit.modeP2 = (cfgEdit.modeP2 + 3 + arah) % 3; break;
    case SET_BATAS:    cfgEdit.batasSuhu = constrain(cfgEdit.batasSuhu + 0.5f * arah * mult, 20.0f, 45.0f); break;
    case SET_D_PANAS:  cfgEdit.tundaPanasDtk = constrain(cfgEdit.tundaPanasDtk + arah * mult, 0, 60); break;
    case SET_D_DINGIN: cfgEdit.tundaDinginDtk = constrain(cfgEdit.tundaDinginDtk + arah * mult, 0, 60); break;
    case SET_M_KERING: cfgEdit.mediaKering = constrain(cfgEdit.mediaKering + 50 * arah * mult, 0, 4050); break;
    case SET_M_PENUH:  cfgEdit.mediaPenuh  = constrain(cfgEdit.mediaPenuh  + 50 * arah * mult, 0, 4050); break;
    case SET_T_KOSONG: cfgEdit.tandonKosong = constrain(cfgEdit.tandonKosong + 50 * arah * mult, 0, 4050); break;
    case SET_D_KERING: cfgEdit.tundaKeringDtk = constrain(cfgEdit.tundaKeringDtk + 5 * arah, 5, 120); break;
    case SET_D_MAMPET: cfgEdit.tundaMampetDtk = constrain(cfgEdit.tundaMampetDtk + 5 * arah, 5, 120); break;
    case SET_P1_NYALA: cfgEdit.p1NyalaMnt = constrain(cfgEdit.p1NyalaMnt + arah, 0, 60); break;
    case SET_P1_JEDA:  cfgEdit.p1JedaMnt  = constrain(cfgEdit.p1JedaMnt + arah, 1, 60); break;
    case SET_P2_MAX:   cfgEdit.p2MaxMnt   = constrain(cfgEdit.p2MaxMnt + arah, 0, 30); break;
    case SET_ALARM:    cfgEdit.nadaAlarm = (cfgEdit.nadaAlarm + 4 + arah) % 4; break;
    case SET_START:    cfgEdit.nadaStart = (cfgEdit.nadaStart + 4 + arah) % 4; break;
    case SET_WIFI:     cfgEdit.wifiAktif = !cfgEdit.wifiAktif; break;
    case SET_MQTT:     cfgEdit.mqttAktif = !cfgEdit.mqttAktif; break;
    case SET_IDLE_DTK: cfgEdit.idleDtk = constrain(cfgEdit.idleDtk + 15 * arah, 0, 300); break;
    case SET_IDLE_MODE:cfgEdit.idleMode = (cfgEdit.idleMode + 3 + arah) % 3; break;
    case SET_MUTE_DTK: cfgEdit.muteDtk = constrain(cfgEdit.muteDtk + 15 * arah, 15, 600); break;
    case SET_DEMO:     demoMode = (demoMode + 5 + arah) % 5; break;
  }
}

void mulaiModeDebug() {
  diSetting = false; editSetting = false; diKalib = false; diTes = false;
  diDebug = true; debugStep = 0; dbgBtnMask = 0;
  for (int i = 0; i < 12; i++) dbgRes[i] = 0;

  // Auto-test 0..5
  dbgRes[0] = lcdTerhubung ? 1 : -1;
  suhuSensor.requestTemperatures();
  float t = suhuSensor.getTempCByIndex(0);
  dbgRes[1] = (t > -50.0 && t < 80.0 && t != 85.0) ? 1 : -1;
  int m = analogRead(PIN_S_MEDIA);
  int tn = analogRead(PIN_S_TANDON);
  dbgRes[2] = (m >= 0 && m <= 4095) ? 1 : -1;
  dbgRes[3] = (tn >= 0 && tn <= 4095) ? 1 : -1;
  dbgRes[4] = (WiFi.status() == WL_CONNECTED) ? 1 : -1;
  dbgRes[5] = mqtt.connected() ? 1 : -1;
  debugStep = 6; // Mulai interaktif dari Relay 1
  Serial.println("[DEBUG] Mode Debug Individu dimulai (0-5 auto, 6-11 interaktif)");
}

void cetakLaporanDebugSerial() {
  int passCnt = 0, failCnt = 0;
  Serial.println("=== LAPORAN DEBUG KOMPONEN ===");
  for (int i = 0; i < 12; i++) {
    if (dbgRes[i] == 1) passCnt++;
    else if (dbgRes[i] == -1) failCnt++;
    Serial.print(NAMA_DBG[i]); Serial.print(": ");
    Serial.println(dbgRes[i] == 1 ? "PASS" : (dbgRes[i] == -1 ? "FAIL" : "SKIP"));
  }
  Serial.print("TOTAL: "); Serial.print(passCnt); Serial.print(" PASS, ");
  Serial.print(failCnt); Serial.println(" FAIL");
}

void mulaiPortalWifi();
void tutupPortalWifi();

void aksiOkPendek() {
  if (sedangCekAwal) return;
  if (portalAktif) { tutupPortalWifi(); return; }
  if (diDebug) {
    if (debugStep >= 6 && debugStep <= 10) {
      dbgRes[debugStep] = 1; // PASS
      debugStep++;
      if (debugStep == 11) dbgBtnMask = 0;
    } else if (debugStep >= 12) {
      diDebug = false;
    }
    return;
  }
  if (diKalib) {
    if (kalibStep == 0) cfg.tandonKosong = constrain(nilaiTandon, 0, 4050);
    else if (kalibStep == 1) cfg.mediaKering = constrain(nilaiMedia, 0, 4050);
    else if (kalibStep == 2) cfg.mediaPenuh = constrain(nilaiMedia, 0, 4050);
    else { diKalib = false; return; }
    simpanSetting();
    tone(PIN_BUZZER, 1800, 120);
    kalibStep = (kalibStep + 1) % 4;
    return;
  }
  if (diTes) {
    if (tesStep == 0) tesR1 = !tesR1;
    else if (tesStep == 1) tesR2 = !tesR2;
    else if (tesStep == 2) tone(PIN_BUZZER, 2000, 200);
    else if (tesStep == 3) tesLedM = !tesLedM;
    else if (tesStep == 4) tesLedH = !tesLedH;
    else if (tesStep == 6) { diTes = false; tesR1 = tesR2 = tesLedM = tesLedH = false; }
    return;
  }
  if (!diSetting) {
    unsigned long now = millis();
    if (now - tKlikOkPertama > 1200) jmlKlikOk = 0;
    if (jmlKlikOk == 0) tKlikOkPertama = now;
    if (++jmlKlikOk >= 3) { jmlKlikOk = 0; tone(PIN_BUZZER, 1600, 150); mulaiPortalWifi(); return; }
    if ((alarmAktif & ALM_KRUSIAL & ~alarmDiam) != 0 && !buzzerSnooze) {
      buzzerSnooze = true; tSilentMulai = millis();
    }
    return;
  }
  if (editSetting) {
    cfg = cfgEdit;
    if (!cfg.wifiAktif) { mqtt.disconnect(); WiFi.disconnect(true); }
    if (!cfg.mqttAktif) mqtt.disconnect();
    if (menuItem == SET_START) animasiDanSuaraStartup();
    editSetting = false;
    simpanSetting();
    bunyiKlik();
    return;
  }
  if (menuItem == SET_WIFI_AP) { mulaiPortalWifi(); return; }
  if (menuItem == SET_KALIB)   { diKalib = true; kalibStep = 0; return; }
  if (menuItem == SET_TES)     { diTes = true; tesStep = 0; tesR1 = tesR2 = tesLedM = tesLedH = false; return; }
  if (menuItem == SET_DEBUG)   { mulaiModeDebug(); return; }
  if (menuItem == SET_RESET)   { setDefaultConfig(); simpanSetting(); tone(PIN_BUZZER, 1000, 200); return; }
  if (menuItem == SET_KELUAR)  { diSetting = false; return; }
  cfgEdit = cfg;
  editSetting = true;
}

void aksiOkTahan3Detik() {
  if (sedangCekAwal) {
    bypassAktif = true; sedangCekAwal = false;
    tone(PIN_BUZZER, 1200, 250);
    cetakBaris(0, "BYPASS AKTIF"); cetakBaris(1, "Masuk layar");
    delay(800); return;
  }
  diKalib = false; diTes = false; diDebug = false;
  editSetting = false;
  diSetting = !diSetting;
  menuItem = SET_P1;
  tone(PIN_BUZZER, diSetting ? 1800 : 900, 200);
  frekLama = 0;
}

void kelolaTombol() {
  int prev = bacaTombol(0); // KIRI
  int next = bacaTombol(1); // KANAN
  int ok   = bacaTombol(2); // TENGAH (OK)
  int atas = bacaTombol(3); // ATAS
  int bwh  = bacaTombol(4); // BAWAH

  if (prev == 1 || next == 1 || ok == 1 || atas == 1 || bwh == 1) {
    bool baruBangun = (cfg.idleDtk > 0 && !diSetting && !diKalib && !diTes && !diDebug && !portalAktif && !sedangCekAwal &&
                       (millis() - tAksi >= (unsigned long)cfg.idleDtk * 1000UL));
    tAksi = millis();
    if (!lcdBacklightOn && !lcdManualOff && lcdTerhubung && lcd) { lcd->backlight(); lcdBacklightOn = true; }
    if (baruBangun) { bunyiKlik(); return; }
  }

  if (diDebug) {
    if (debugStep == 11) {
      if (prev == 1) { dbgBtnMask |= 1; bunyiKlik(); }
      if (next == 1) { dbgBtnMask |= 2; bunyiKlik(); }
      if (ok == 1)   { dbgBtnMask |= 4; bunyiKlik(); }
      if (atas == 1) { dbgBtnMask |= 8; bunyiKlik(); }
      if (bwh == 1)  { dbgBtnMask |= 16; bunyiKlik(); }
      if (dbgBtnMask == 0x1F) {
        dbgRes[11] = 1; debugStep = 12; cetakLaporanDebugSerial(); tone(PIN_BUZZER, 1800, 150);
      }
      if (prev == 1) { prevDitahan = true; prevPanjangDone = false; tPrevTekan = millis(); }
      if (prev == -1) prevDitahan = false;
      if (prevDitahan && !prevPanjangDone && (millis() - tPrevTekan >= 1500)) {
        prevPanjangDone = true; dbgRes[11] = -1; debugStep = 12; cetakLaporanDebugSerial();
      }
      return;
    }
    if (debugStep >= 6 && debugStep <= 10) {
      if (ok == 1) { dbgRes[debugStep] = 1; debugStep++; bunyiKlik(); if (debugStep == 11) dbgBtnMask = 0; }
      if (prev == 1) { dbgRes[debugStep] = -1; debugStep++; bunyiKlik(); if (debugStep == 11) dbgBtnMask = 0; }
      return;
    }
    if (debugStep >= 12) {
      if (atas == 1 || prev == 1) { debugStep = (debugStep == 12) ? 24 : debugStep - 1; bunyiKlik(); }
      if (bwh == 1 || next == 1)  { debugStep = (debugStep == 24) ? 12 : debugStep + 1; bunyiKlik(); }
      if (ok == 1) { diDebug = false; bunyiKlik(); }
      return;
    }
  }

  if (ok == 1) { okDitahan = true; okPanjangDieksekusi = false; tOkTekan = millis(); bunyiKlik(); }
  if (okDitahan && !okPanjangDieksekusi && (millis() - tOkTekan >= LAMA_TAHAN_MS)) {
    okPanjangDieksekusi = true; aksiOkTahan3Detik();
  }
  if (ok == -1) { okDitahan = false; if (!okPanjangDieksekusi) aksiOkPendek(); }
  if (okDitahan) { tAksi = millis(); return; }

  // Tracking KIRI (0) & KANAN (1)
  if (prev == 1) { prevDitahan = true; prevPanjangDone = false; tPrevTekan = millis(); tRepeat = millis(); }
  if (prev == -1) {
    if (!prevPanjangDone && !sedangCekAwal) {
      bunyiKlik();
      if (portalAktif) tutupPortalWifi();
      else if (diKalib) kalibStep = (kalibStep + 3) % 4;
      else if (diTes) tesStep = (tesStep + 6) % 7;
      else if (!diSetting) halUtama = (halUtama + 4) % 5;
      else if (editSetting) ubahNilaiSetting(-1, 1);
      else menuItem = (menuItem + JML_SET - 1) % JML_SET;
    }
    prevDitahan = false;
  }

  if (next == 1) { nextDitahan = true; nextPanjangDone = false; tNextTekan = millis(); tRepeat = millis(); }
  if (next == -1) {
    if (!nextPanjangDone && !sedangCekAwal) {
      bunyiKlik();
      if (portalAktif) tutupPortalWifi();
      else if (diKalib) kalibStep = (kalibStep + 1) % 4;
      else if (diTes) tesStep = (tesStep + 1) % 7;
      else if (!diSetting) halUtama = (halUtama + 1) % 5;
      else if (editSetting) ubahNilaiSetting(1, 1);
      else { cfgEdit = cfg; editSetting = true; } // KANAN juga bisa masuk edit
    }
    nextDitahan = false;
  }

  // Tracking ATAS (3) & BAWAH (4)
  if (atas == 1) { upDitahan = true; upPanjangDone = false; tUpTekan = millis(); tRepeat = millis(); }
  if (atas == -1) {
    if (!upPanjangDone && !sedangCekAwal) {
      bunyiKlik();
      if (portalAktif) tutupPortalWifi();
      else if (diKalib) kalibStep = (kalibStep + 3) % 4;
      else if (diTes) tesStep = (tesStep + 6) % 7;
      else if (diSetting && !editSetting) menuItem = (menuItem + JML_SET - 1) % JML_SET;
      else if (diSetting && editSetting) ubahNilaiSetting(1, 1);
      else {
        lcdManualOff = !lcdManualOff;
        if (lcdTerhubung && lcd) {
          lcdBacklightOn = !lcdManualOff;
          if (lcdBacklightOn) lcd->backlight(); else lcd->noBacklight();
        }
      }
    }
    upDitahan = false;
  }

  if (bwh == 1) { downDitahan = true; downPanjangDone = false; tDownTekan = millis(); tRepeat = millis(); }
  if (bwh == -1) {
    if (!downPanjangDone && !sedangCekAwal) {
      bunyiKlik();
      if (portalAktif) tutupPortalWifi();
      else if (diKalib) kalibStep = (kalibStep + 1) % 4;
      else if (diTes) tesStep = (tesStep + 1) % 7;
      else if (diSetting && !editSetting) menuItem = (menuItem + 1) % JML_SET;
      else if (diSetting && editSetting) ubahNilaiSetting(-1, 1);
      else halUtama = (halUtama == 4) ? 0 : 4; // Shortcut Statistik / Utama
    }
    downDitahan = false;
  }

  // Accelerated repeat (KIRI/KANAN/ATAS/BAWAH di Setting)
  if (diSetting && (prevDitahan || nextDitahan || upDitahan || downDitahan)) {
    unsigned long tStart = prevDitahan ? tPrevTekan : (nextDitahan ? tNextTekan : (upDitahan ? tUpTekan : tDownTekan));
    unsigned long held = millis() - tStart;
    unsigned long interval = (held > 1500) ? 50 : 140;
    int mult = (held > 1500) ? 4 : 1;
    if (held > 400 && millis() - tRepeat >= interval) {
      tRepeat = millis();
      if (editSetting) {
        int dir = (nextDitahan || upDitahan) ? 1 : -1;
        ubahNilaiSetting(dir, mult);
      } else if (upDitahan || downDitahan) {
        menuItem = (menuItem + JML_SET + (downDitahan ? 1 : -1)) % JML_SET;
      }
    }
  }

  // Tahan KIRI 1.5s di Setting/Kalib/Tes = Batal tanpa simpan
  if ((diSetting || diKalib || diTes) && prevDitahan && !prevPanjangDone && (millis() - tPrevTekan >= 1500)) {
    prevPanjangDone = true;
    editSetting = false; diSetting = false; diKalib = false; diTes = false;
    tesR1 = tesR2 = tesLedM = tesLedH = false;
    tone(PIN_BUZZER, 700, 150);
    return;
  }

  // Shortcut layar utama: Tahan ATAS 2s = Setup WiFi AP; Tahan BAWAH 2s = Kalibrasi Cepat
  if (!diSetting && !diKalib && !diTes && !portalAktif && !sedangCekAwal) {
    if (upDitahan && !upPanjangDone && (millis() - tUpTekan >= 2000)) {
      upPanjangDone = true; lcdManualOff = false;
      tone(PIN_BUZZER, 1600, 150); mulaiPortalWifi(); return;
    }
    if (downDitahan && !downPanjangDone && (millis() - tDownTekan >= 2000)) {
      downPanjangDone = true; diKalib = true; kalibStep = 0;
      tone(PIN_BUZZER, 1400, 150); return;
    }
    if (alarmAktif != 0) {
      if (prevDitahan && !prevPanjangDone && (millis() - tPrevTekan >= 2000)) {
        prevPanjangDone = true;
        alarmDiam |= (alarmAktif & ALM_KRUSIAL); buzzerSnooze = false;
        noTone(PIN_BUZZER); frekLama = 0; tone(PIN_BUZZER, 900, 120);
      }
      if (nextDitahan && !nextPanjangDone && (millis() - tNextTekan >= 2000)) {
        nextPanjangDone = true;
        alarmDiam |= (alarmAktif & ALM_KRUSIAL); ledDiam |= alarmAktif; buzzerSnooze = false;
        noTone(PIN_BUZZER); frekLama = 0; tone(PIN_BUZZER, 700, 120);
      }
    }
  }

  if (millis() - tAksi > 30000 && (diSetting || diKalib || diTes || halUtama != 0)) {
    diSetting = false; editSetting = false; diKalib = false; diTes = false;
    tesR1 = tesR2 = tesLedM = tesLedH = false; halUtama = 0;
  }
}

// -------------------- KONEKSI WIFI & MQTT (NON-BLOCKING) ----------------
const char* teksStatusUtama() {
  static char multiBuf[64];
  int cnt = ((alarmAktif & ALM_KOSONG)?1:0) + ((alarmAktif & ALM_MAMPET)?1:0) +
            ((alarmAktif & ALM_KERING)?1:0) + ((alarmAktif & ALM_SUHU_ERR)?1:0) + (statusPanas?1:0);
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
  if (demoMode > 0)              return "MODE DEMO";
  if (bypassAktif)               return "BYPASS OK";
  return "NORMAL";
}

const char* teksTindakanAlarm() {
  if (alarmAktif & ALM_KOSONG)   return "Segera isi air!";
  if (alarmAktif & ALM_MAMPET)   return "Cek saluran air";
  if (alarmAktif & ALM_KERING)   return "Cek pompa/selang";
  if (alarmAktif & ALM_SUHU_ERR) return "Cek kabel DS18";
  if (statusPanas)               return "P2 buang panas";
  return "";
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
  char msg[220]; len = (len > 219) ? 219 : len;
  memcpy(msg, payload, len); msg[len] = 0;

  if (strncmp(msg, "CFG:", 4) == 0) {
    char* p = strtok(msg + 4, ",");
    while (p != nullptr) {
      char k[12]; float v;
      if (sscanf(p, "%11[^=]=%f", k, &v) == 2) {
        if (!strcmp(k, "suhu"))       cfg.batasSuhu      = constrain(v, 20.0f, 45.0f);
        else if (!strcmp(k, "dPan"))  cfg.tundaPanasDtk  = constrain((int)v, 0, 60);
        else if (!strcmp(k, "dDin"))  cfg.tundaDinginDtk = constrain((int)v, 0, 60);
        else if (!strcmp(k, "mKer"))  cfg.mediaKering    = constrain((int)v, 0, 4050);
        else if (!strcmp(k, "mPen"))  cfg.mediaPenuh     = constrain((int)v, 0, 4050);
        else if (!strcmp(k, "tKos"))  cfg.tandonKosong   = constrain((int)v, 0, 4050);
        else if (!strcmp(k, "dKer"))  cfg.tundaKeringDtk = constrain((int)v, 5, 120);
        else if (!strcmp(k, "dMam"))  cfg.tundaMampetDtk = constrain((int)v, 5, 120);
        else if (!strcmp(k, "p1On"))  cfg.p1NyalaMnt     = constrain((int)v, 0, 60);
        else if (!strcmp(k, "p1Off")) cfg.p1JedaMnt      = constrain((int)v, 1, 60);
        else if (!strcmp(k, "p2Max")) cfg.p2MaxMnt       = constrain((int)v, 0, 30);
        else if (!strcmp(k, "alm"))   cfg.nadaAlarm      = constrain((int)v, 0, 3);
        else if (!strcmp(k, "str"))   cfg.nadaStart      = constrain((int)v, 0, 3);
        else if (!strcmp(k, "iDtk"))  cfg.idleDtk        = constrain((int)v, 0, 300);
        else if (!strcmp(k, "iMod"))  cfg.idleMode       = constrain((int)v, 0, 2);
        else if (!strcmp(k, "mDtk"))  cfg.muteDtk        = constrain((int)v, 15, 600);
      }
      p = strtok(nullptr, ",");
    }
    simpanSetting(); tPubMqtt = millis() - 5000; return;
  }
  if (!strcmp(msg, "CMD:RESET")) { setDefaultConfig(); simpanSetting(); tPubMqtt = millis() - 5000; return; }
  if (!strcmp(msg, "CMD:MUTE")) {
    if (alarmAktif & ALM_KRUSIAL) { alarmDiam |= (alarmAktif & ALM_KRUSIAL); buzzerSnooze = false; }
    tPubMqtt = millis() - 5000; return;
  }
  int ch; char mode[8];
  if (sscanf(msg, "R%d:%7s", &ch, mode) == 2 && (ch == 1 || ch == 2)) {
    int val = (!strcmp(mode, "ON")) ? 1 : (!strcmp(mode, "OFF") ? 2 : 0);
    if (ch == 1) cfg.modeP1 = val;
    if (ch == 2) { cfg.modeP2 = val; p2Cooldown = false; }
    simpanSetting(); tPubMqtt = millis() - 5000;
  }
}

void mulaiPortalWifi() {
  portalAktif = true; diSetting = false; editSetting = false; diKalib = false; diTes = false;
  mqtt.disconnect(); WiFi.disconnect(true);
  WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_SETUP_SSID);
  webPortal.on("/", HTTP_GET, []() {
    int n = WiFi.scanNetworks();
    String html = "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>Setup WiFi</title>";
    html += "<style>body{font-family:system-ui,sans-serif;max-width:420px;margin:20px auto;padding:0 16px}button,input{width:100%;padding:10px;margin:6px 0;box-sizing:border-box}ul{padding:0;list-style:none}li{margin:4px 0}</style></head><body>";
    html += "<h2>Setup WiFi ESP32</h2><ul>";
    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      html += "<li><button type='button' onclick=\"document.getElementById('s').value='" + s + "'\">" + s + " (" + String(WiFi.RSSI(i)) + " dBm)</button></li>";
    }
    html += "</ul><form method='POST' action='/save'><input id='s' name='ssid' value='" + wifiSsid + "' required>";
    html += "<input name='pass' type='password' value='" + wifiPass + "' placeholder='Sandi WiFi'>";
    html += "<button type='submit'>Simpan &amp; Sambungkan</button></form></body></html>";
    webPortal.send(200, "text/html", html);
  });
  webPortal.on("/save", HTTP_POST, []() {
    String s = webPortal.arg("ssid"), p = webPortal.arg("pass");
    if (s.length() > 0) {
      wifiSsid = s; wifiPass = p;
      pref.putString("wSsid", wifiSsid); pref.putString("wPass", wifiPass);
      cfg.wifiAktif = 1; pref.putInt("wOn", 1);
      webPortal.send(200, "text/html", "<h3>Tersimpan!</h3><p>Menyambung ke " + wifiSsid + "...</p>");
      delay(800); tutupPortalWifi();
    } else webPortal.send(400, "text/plain", "SSID wajib");
  });
  webPortal.begin();
}

void tutupPortalWifi() {
  if (!portalAktif) return;
  webPortal.stop(); WiFi.softAPdisconnect(true); WiFi.mode(WIFI_STA);
  portalAktif = false; tWifiCoba = 0;
}

void kelolaJaringan() {
  if (portalAktif) { webPortal.handleClient(); return; }
  if (!cfg.wifiAktif) return;
  if (WiFi.status() != WL_CONNECTED) {
    if (tWifiCoba == 0 || millis() - tWifiCoba > 15000) {
      tWifiCoba = millis();
      WiFi.persistent(false); WiFi.mode(WIFI_STA); WiFi.setSleep(false);
      WiFi.setAutoReconnect(true); WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    }
    return;
  }
  if (!ntpSudahInit) { configTime(7 * 3600, 0, "pool.ntp.org", "time.nist.gov"); ntpSudahInit = true; }
  if (!cfg.mqttAktif) return;
  if (!mqtt.connected() && (tMqttCoba == 0 || millis() - tMqttCoba > 10000)) {
    tMqttCoba = millis();
    String cid = String("hydrocare-") + DEVICE_ID + "-" + String(random(0xffff), HEX);
    if (mqtt.connect(cid.c_str())) mqtt.subscribe(topicCmd);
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
  char buf[460];
  snprintf(buf, sizeof(buf),
    "{\"device\":\"%s\",\"temp\":%.1f,\"level\":%d,\"media\":%d,\"tandon\":%d,"
    "\"relay\":[%d,%d,0,0],\"override\":[%d,%d,0,0],\"alarm\":\"%s\",\"rssi\":%d,"
    "\"cfg\":{\"suhu\":%.1f,\"dPan\":%d,\"dDin\":%d,\"mKer\":%d,\"mPen\":%d,\"tKos\":%d,"
    "\"dKer\":%d,\"dMam\":%d,\"p1On\":%d,\"p1Off\":%d,\"p2Max\":%d,\"alm\":%d,\"str\":%d,\"iDtk\":%d,\"iMod\":%d,\"mDtk\":%d}}",
    DEVICE_ID, suhuAir, levelPct, nilaiMedia, nilaiTandon,
    p1Hidup, p2Hidup, cfg.modeP1, cfg.modeP2, kodeAlarmMqtt(), WiFi.RSSI(),
    cfg.batasSuhu, cfg.tundaPanasDtk, cfg.tundaDinginDtk, cfg.mediaKering, cfg.mediaPenuh, cfg.tandonKosong,
    cfg.tundaKeringDtk, cfg.tundaMampetDtk, cfg.p1NyalaMnt, cfg.p1JedaMnt, cfg.p2MaxMnt,
    cfg.nadaAlarm, cfg.nadaStart, cfg.idleDtk, cfg.idleMode, cfg.muteDtk
  );
  mqtt.publish(topicTele, buf);
}

// -------------------- PEMBACAAN SENSOR & LOGIKA KONTROL -----------------
int bacaAnalogTerkunci(int pin, float &nilaiHalus, int &nilaiKunci) {
  int sampel[9];
  for (int i = 0; i < 9; i++) { sampel[i] = analogRead(pin); delayMicroseconds(200); }
  for (int i = 0; i < 8; i++) for (int j = i + 1; j < 9; j++) if (sampel[j] < sampel[i]) { int t = sampel[i]; sampel[i] = sampel[j]; sampel[j] = t; }
  int median = sampel[4];
  nilaiHalus = (nilaiHalus < 0.0f) ? median : (nilaiHalus * 0.85f) + (median * 0.15f);
  int h = (int)nilaiHalus;
  if (nilaiKunci < 0 || abs(h - nilaiKunci) >= DEADBAND_AIR) nilaiKunci = h;
  return (nilaiKunci < 30) ? 0 : nilaiKunci;
}

void cekKoneksiAwal() {
  lcdTerhubung = false;
  uint8_t alamatLcd = 0x27;
  for (uint8_t a : {0x27, 0x3F}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { alamatLcd = a; lcdTerhubung = true; break; }
  }
  if (lcdTerhubung) {
    lcd = new LiquidCrystal_I2C(alamatLcd, 16, 2);
    lcd->init(); lcd->backlight();
    lcd->createChar(0, CHR_WIFI); lcd->createChar(1, CHR_SUHU);
    lcd->createChar(2, CHR_POMPA); lcd->createChar(3, CHR_FULL); lcd->createChar(4, CHR_HALF);
  }
  dsTerhubung = false;
  suhuSensor.begin(); suhuSensor.setResolution(10); suhuSensor.setWaitForConversion(true);
  for (int coba = 1; coba <= 3; coba++) {
    suhuSensor.requestTemperatures();
    float t = suhuSensor.getTempCByIndex(0);
    if (t > -50.0 && t < 80.0 && t != 85.0) { suhuAir = t; dsTerhubung = true; break; }
    delay(250); suhuSensor.begin();
  }
  suhuSensor.setWaitForConversion(false);
  nilaiMedia  = bacaAnalogTerkunci(PIN_S_MEDIA, halusMedia, kunciMedia);
  nilaiTandon = bacaAnalogTerkunci(PIN_S_TANDON, halusTandon, kunciTandon);
  sedangCekAwal = !(lcdTerhubung && dsTerhubung);
}

void bacaSensor() {
  if (sedangCekAwal || millis() - tSensor < 300) return;
  tSensor = millis();

  nilaiMedia  = bacaAnalogTerkunci(PIN_S_MEDIA, halusMedia, kunciMedia);
  nilaiTandon = bacaAnalogTerkunci(PIN_S_TANDON, halusTandon, kunciTandon);

  float t = suhuSensor.getTempCByIndex(0);
  suhuSensor.requestTemperatures();
  bool errSuhu = (t < -50.0 || t > 80.0);
  if (!errSuhu) {
    suhuAir = t; dsTerhubung = true;
    if (suhuAir > statMaxTemp) statMaxTemp = suhuAir;
  } else dsTerhubung = false;

  if (nilaiTandon < cfg.tandonKosong) statusKosong = true;
  else if (nilaiTandon > cfg.tandonKosong + 150) statusKosong = false;

  if (nilaiMedia > cfg.mediaPenuh) { statusMampet = true; tMampet = millis(); }
  else if (millis() - tMampet > (unsigned long)cfg.tundaMampetDtk * 1000UL) statusMampet = false;

  if (errSuhu) { statusPanas = false; tMulaiPanas = 0; tMulaiDingin = 0; }
  else if (!statusPanas) {
    tMulaiDingin = 0;
    if (suhuAir > cfg.batasSuhu) {
      if (tMulaiPanas == 0) tMulaiPanas = millis();
      if (millis() - tMulaiPanas >= (unsigned long)cfg.tundaPanasDtk * 1000UL) { statusPanas = true; tMulaiPanas = 0; }
    } else tMulaiPanas = 0;
  } else {
    tMulaiPanas = 0;
    if (suhuAir < cfg.batasSuhu) {
      if (tMulaiDingin == 0) tMulaiDingin = millis();
      if (millis() - tMulaiDingin >= (unsigned long)cfg.tundaDinginDtk * 1000UL) { statusPanas = false; tMulaiDingin = 0; }
    } else tMulaiDingin = 0;
  }

  alarmAktif = 0;
  if (!bypassAktif) {
    if (statusKosong) alarmAktif |= ALM_KOSONG;
    if (statusMampet) alarmAktif |= ALM_MAMPET;
    if (p1Hidup && (millis() - tPompa1Mulai > (unsigned long)cfg.tundaKeringDtk * 1000UL) && (nilaiMedia < cfg.mediaKering)) alarmAktif |= ALM_KERING;
    if (errSuhu) alarmAktif |= ALM_SUHU_ERR;
    if (statusPanas) alarmAktif |= ALM_PANAS;
  } else if (statusPanas) alarmAktif |= ALM_PANAS;

  // Mode Demo override
  if (demoMode == 1) alarmAktif = ALM_KOSONG;
  else if (demoMode == 2) alarmAktif = ALM_MAMPET;
  else if (demoMode == 3) alarmAktif = ALM_KERING;
  else if (demoMode == 4) { statusPanas = true; alarmAktif = ALM_PANAS; }

  static int lastKrusial = 0, lastAlmAny = 0;
  int curKrusial = alarmAktif & ALM_KRUSIAL;
  if ((curKrusial & ~lastKrusial) != 0) buzzerSnooze = false;
  if (alarmAktif != 0 && lastAlmAny == 0) statAlarmCnt++;
  lastKrusial = curKrusial; lastAlmAny = alarmAktif;

  alarmDiam &= alarmAktif;
  ledDiam &= alarmAktif;
}

void kendaliAktuator() {
  if (diDebug) {
    digitalWrite(PIN_RELAY1, (debugStep == 6) ? RELAY_ON : RELAY_OFF);
    digitalWrite(PIN_RELAY2, (debugStep == 7) ? RELAY_ON : RELAY_OFF);
    digitalWrite(PIN_LED_M,  (debugStep == 8) ? HIGH : LOW);
    digitalWrite(PIN_LED_H,  (debugStep == 9) ? HIGH : LOW);
    return;
  }
  if (diTes) {
    digitalWrite(PIN_RELAY1, tesR1 ? RELAY_ON : RELAY_OFF);
    digitalWrite(PIN_RELAY2, tesR2 ? RELAY_ON : RELAY_OFF);
    digitalWrite(PIN_LED_M, tesLedM ? HIGH : LOW);
    digitalWrite(PIN_LED_H, tesLedH ? HIGH : LOW);
    return;
  }
  if (sedangCekAwal) {
    digitalWrite(PIN_RELAY1, RELAY_OFF); digitalWrite(PIN_RELAY2, RELAY_OFF);
    digitalWrite(PIN_LED_M, LOW); digitalWrite(PIN_LED_H, LOW);
    return;
  }

  bool p1SiklusOk = true;
  if (cfg.modeP1 == 0 && cfg.p1NyalaMnt > 0) {
    unsigned long totalMs = (unsigned long)(cfg.p1NyalaMnt + cfg.p1JedaMnt) * 60000UL;
    p1SiklusOk = ((millis() % totalMs) < (unsigned long)cfg.p1NyalaMnt * 60000UL);
  }
  bool mau1 = (cfg.modeP1 != 2) && (cfg.modeP1 == 1 || p1SiklusOk) && (bypassAktif || (!statusKosong && !statusMampet && demoMode != 1 && demoMode != 2));

  if (p2Cooldown && (millis() - tP2Cooldown >= P2_COOLDOWN_MS)) p2Cooldown = false;
  bool mau2 = (bypassAktif || (!statusKosong && demoMode != 1)) && (cfg.modeP2 == 1 || (cfg.modeP2 == 0 && statusPanas && !p2Cooldown));
  if (mau2 && p2Hidup && cfg.modeP2 == 0 && cfg.p2MaxMnt > 0 && (millis() - tPompa2Mulai >= (unsigned long)cfg.p2MaxMnt * 60000UL)) {
    p2Cooldown = true; tP2Cooldown = millis(); mau2 = false;
  }

  if (mau1 && !p1Hidup) tPompa1Mulai = millis();
  if (mau2 && !p2Hidup) tPompa2Mulai = millis();
  p1Hidup = mau1; p2Hidup = mau2;

  if (millis() - tStatSec >= 1000) {
    tStatSec += 1000;
    if (p1Hidup) statP1Sec++;
    if (p2Hidup) statP2Sec++;
  }

  digitalWrite(PIN_RELAY1, p1Hidup ? RELAY_ON : RELAY_OFF);
  digitalWrite(PIN_RELAY2, p2Hidup ? RELAY_ON : RELAY_OFF);

  if (tLedSave > 0 && (millis() - tLedSave < 600)) {
    digitalWrite(PIN_LED_H, ((millis() / 120) % 2) == 0 ? HIGH : LOW); digitalWrite(PIN_LED_M, LOW); return;
  } else tLedSave = 0;

  unsigned long ms = millis();
  bool wifiPutus = cfg.wifiAktif && (WiFi.status() != WL_CONNECTED);
  bool sedangIdle = (cfg.idleDtk > 0 && !diSetting && !diKalib && !diTes && !portalAktif && !okDitahan &&
                    (ms - tAksi >= (unsigned long)cfg.idleDtk * 1000UL));
  int almLed = alarmAktif & ~ledDiam;
  int jmlKrusialLed = ((almLed & ALM_KOSONG)?1:0) + ((almLed & ALM_MAMPET)?1:0) + ((almLed & ALM_KERING)?1:0);

  if (portalAktif) {
    bool alt = (ms / 400) % 2;
    digitalWrite(PIN_LED_M, alt ? HIGH : LOW); digitalWrite(PIN_LED_H, alt ? LOW : HIGH);
  } else if (jmlKrusialLed >= 2) {
    digitalWrite(PIN_LED_M, ((ms / 80) % 2) ? HIGH : LOW); digitalWrite(PIN_LED_H, LOW);
  } else if (almLed & ALM_KOSONG) {
    digitalWrite(PIN_LED_M, ((ms / 150) % 2) ? HIGH : LOW); digitalWrite(PIN_LED_H, LOW);
  } else if (almLed & ALM_MAMPET) {
    unsigned long p = ms % 1000;
    digitalWrite(PIN_LED_M, ((p < 120) || (p >= 240 && p < 360)) ? HIGH : LOW); digitalWrite(PIN_LED_H, LOW);
  } else if (almLed & ALM_KERING) {
    unsigned long p = ms % 1200;
    digitalWrite(PIN_LED_M, ((p < 120) || (p >= 240 && p < 360) || (p >= 480 && p < 600)) ? HIGH : LOW); digitalWrite(PIN_LED_H, LOW);
  } else if ((almLed & (ALM_PANAS | ALM_SUHU_ERR)) || wifiPutus) {
    digitalWrite(PIN_LED_M, ((ms / 500) % 2) ? HIGH : LOW); digitalWrite(PIN_LED_H, LOW);
  } else if (sedangIdle) {
    digitalWrite(PIN_LED_M, LOW); digitalWrite(PIN_LED_H, ((ms % 3000) < 150) ? HIGH : LOW);
  } else {
    digitalWrite(PIN_LED_M, LOW); digitalWrite(PIN_LED_H, HIGH);
  }
}

void tampilLCD() {
  if (millis() - tLcd < 150) return;
  tLcd = millis();

  char baris0[48] = "", baris1[48] = "";
  bool sedangIdle = (cfg.idleDtk > 0 && !diSetting && !diKalib && !diTes && !diDebug && !portalAktif && !sedangCekAwal && !okDitahan &&
                    (millis() - tAksi >= (unsigned long)cfg.idleDtk * 1000UL));
  bool mauBacklight = !lcdManualOff && !(sedangIdle && (cfg.idleMode == 0 || cfg.idleMode == 2));
  if (lcdTerhubung && lcd && mauBacklight != lcdBacklightOn) {
    lcdBacklightOn = mauBacklight;
    if (lcdBacklightOn) lcd->backlight(); else lcd->noBacklight();
  }

  if (okDitahan && !okPanjangDieksekusi && (millis() - tOkTekan > 400)) {
    snprintf(baris0, 48, sedangCekAwal ? "Bypass sensor..." : "Tahan OK...");
    int n = (millis() - tOkTekan) * 16 / LAMA_TAHAN_MS;
    for (int i = 0; i < 16; i++) baris1[i] = (i < n) ? '#' : '.';
    baris1[16] = 0;
  } else if (portalAktif) {
    snprintf(baris0, 48, "AP:%s", AP_SETUP_SSID);
    snprintf(baris1, 48, "IP:192.168.4.1");
  } else if (diDebug) {
    if (debugStep >= 6 && debugStep <= 10) {
      snprintf(baris0, 48, "%s Nyala?", NAMA_DBG[debugStep]);
      snprintf(baris1, 48, "OK=PASS KIR=FAIL");
    } else if (debugStep == 11) {
      snprintf(baris0, 48, "Tekan semua 5Btn");
      snprintf(baris1, 48, "U%dD%dL%dR%dO%d L2s=NO",
        (dbgBtnMask&8)?1:0, (dbgBtnMask&16)?1:0, (dbgBtnMask&1)?1:0, (dbgBtnMask&2)?1:0, (dbgBtnMask&4)?1:0);
    } else if (debugStep == 12) {
      int p = 0, f = 0;
      for (int i = 0; i < 12; i++) { if (dbgRes[i] == 1) p++; else if (dbgRes[i] == -1) f++; }
      snprintf(baris0, 48, "HASIL:%2d/12 PASS", p);
      if (f == 0) snprintf(baris1, 48, "SEMUA PASS! OK");
      else snprintf(baris1, 48, "%d FAIL  ATAS/BWH", f);
    } else {
      int idx = debugStep - 13;
      snprintf(baris0, 48, "%s", NAMA_DBG[idx]);
      snprintf(baris1, 48, "%s  OK=tutup", dbgRes[idx]==1 ? "[PASS]" : (dbgRes[idx]==-1 ? "[FAIL]" : "[SKIP]"));
    }
  } else if (diKalib) {
    if (kalibStep == 0) { snprintf(baris0, 48, "Kalib. Kosong"); snprintf(baris1, 48, "%4d  OK=simpan", nilaiTandon); }
    else if (kalibStep == 1) { snprintf(baris0, 48, "Kalib. Kering"); snprintf(baris1, 48, "%4d  OK=simpan", nilaiMedia); }
    else if (kalibStep == 2) { snprintf(baris0, 48, "Kalib. Penuh");  snprintf(baris1, 48, "%4d  OK=simpan", nilaiMedia); }
    else { snprintf(baris0, 48, "Kalib. Selesai"); snprintf(baris1, 48, "OK=keluar"); }
  } else if (diTes) {
    if (tesStep == 0) { snprintf(baris0, 48, "Tes Relay 1 (P1)"); snprintf(baris1, 48, "%s  OK=ubah", tesR1?"ON ":"OFF"); }
    else if (tesStep == 1) { snprintf(baris0, 48, "Tes Relay 2 (P2)"); snprintf(baris1, 48, "%s  OK=ubah", tesR2?"ON ":"OFF"); }
    else if (tesStep == 2) { snprintf(baris0, 48, "Tes Buzzer"); snprintf(baris1, 48, "OK=bunyi beep"); }
    else if (tesStep == 3) { snprintf(baris0, 48, "Tes LED Merah"); snprintf(baris1, 48, "%s  OK=ubah", tesLedM?"ON ":"OFF"); }
    else if (tesStep == 4) { snprintf(baris0, 48, "Tes LED Hijau"); snprintf(baris1, 48, "%s  OK=ubah", tesLedH?"ON ":"OFF"); }
    else if (tesStep == 5) { snprintf(baris0, 48, "Tes 5 Tombol"); snprintf(baris1, 48, "U%dD%dL%dR%dO%d", !digitalRead(PIN_TOMBOL[3]), !digitalRead(PIN_TOMBOL[4]), !digitalRead(PIN_TOMBOL[0]), !digitalRead(PIN_TOMBOL[1]), !digitalRead(PIN_TOMBOL[2])); }
    else { snprintf(baris0, 48, "Keluar Tes Alat"); snprintf(baris1, 48, "OK=keluar"); }
  } else if (sedangIdle) {
    struct tm ti; bool adaJam = getLocalTime(&ti, 5);
    if (cfg.idleMode == 2) {
      if (adaJam) snprintf(baris0, 48, "%02d:%02d  P1:%d P2:%d", ti.tm_hour, ti.tm_min, p1Hidup, p2Hidup);
      else snprintf(baris0, 48, "P1:%d P2:%d", p1Hidup, p2Hidup);
      snprintf(baris1, 48, "Suhu:%4.1fC  %-4s", suhuAir, alarmAktif ? "ALM!" : "OK");
    } else if (adaJam) {
      static const char* HARI[] = {"Min","Sen","Sel","Rab","Kam","Jum","Sab"};
      snprintf(baris0, 48, "%s %02d/%02d/%04d", HARI[ti.tm_wday % 7], ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900);
      snprintf(baris1, 48, "%02d:%02d:%02d  %4.1fC", ti.tm_hour, ti.tm_min, ti.tm_sec, suhuAir);
    } else {
      unsigned long s = millis() / 1000UL;
      snprintf(baris0, 48, "Tunggu Jam NTP..");
      snprintf(baris1, 48, "Up:%02lu:%02lu:%02lu %4.1fC", s/3600, (s%3600)/60, s%60, suhuAir);
    }
  } else if (sedangCekAwal) {
    snprintf(baris0, 48, !dsTerhubung ? "DS18B20 BELUM ON" : "CEK KONEKSI...");
    snprintf(baris1, 48, "Tahan OK=BYPASS");
  } else if (!diSetting) {
    if (halUtama == 0) {
      bool wifiPutus = cfg.wifiAktif && (WiFi.status() != WL_CONNECTED);
      if (alarmAktif != 0 && ((millis() / 2500) % 2 == 1) && strlen(teksTindakanAlarm()) > 0) {
        snprintf(baris0, 48, "%s", teksStatusUtama());
        snprintf(baris1, 48, "%s", teksTindakanAlarm());
      } else if (wifiPutus && ((millis() / 3000) % 2 == 1)) {
        snprintf(baris0, 48, "WIFI TDK KONEK!");
        snprintf(baris1, 48, "OK 3x = SetupAP");
      } else {
        char wCh = (cfg.wifiAktif && WiFi.status() == WL_CONNECTED) ? 0 : '-';
        char qCh = (cfg.mqttAktif && mqtt.connected()) ? 'Q' : '-';
        char mCh = ((alarmAktif & ALM_KRUSIAL) && ((alarmAktif & ALM_KRUSIAL & ~alarmDiam) == 0)) ? 'M' : (buzzerSnooze ? 'S' : ' ');
        const char* st = teksStatusUtama();
        if (strlen(st) > 11) snprintf(baris0, 48, "%s [%c%c%c]", st, wCh ? wCh : 'W', qCh, mCh);
        else snprintf(baris0, 48, "%-11s %c%c%c", st, wCh ? wCh : 'W', qCh, mCh);
        snprintf(baris1, 48, "\x01%.1fC \x02%d%c P2:%d%c", suhuAir, p1Hidup, HURUF_MODE[cfg.modeP1], p2Hidup, HURUF_MODE[cfg.modeP2]);
      }
    } else if (halUtama == 1) {
      int pct = constrain((int)((nilaiTandon * 100L) / 4095L), 0, 100);
      snprintf(baris0, 48, "Tandon     %3d%%", pct);
      buatBar(baris1, pct);
    } else if (halUtama == 2) {
      int pct = constrain((int)((nilaiMedia * 100L) / 4095L), 0, 100);
      const char* stMed = (nilaiMedia > cfg.mediaPenuh) ? "PEN" : (nilaiMedia < cfg.mediaKering ? "KER" : "OK ");
      snprintf(baris0, 48, "Media %4d (%s)", nilaiMedia, stMed);
      buatBar(baris1, pct);
    } else if (halUtama == 3) {
      bool wOk = cfg.wifiAktif && (WiFi.status() == WL_CONNECTED);
      bool mOk = cfg.mqttAktif && mqtt.connected();
      if (wOk) { snprintf(baris0, 48, "W:OK Q:%s %ddB", mOk ? "OK" : "--", WiFi.RSSI()); snprintf(baris1, 48, "SSID:%s", wifiSsid.c_str()); }
      else if (cfg.wifiAktif) { snprintf(baris0, 48, "WIFI TDK KONEK!"); snprintf(baris1, 48, "Tekan OK 3x = Setup WiFi AP"); }
      else { snprintf(baris0, 48, "WiFi:OFF MQTT:%s", mOk ? "OK" : "OFF"); snprintf(baris1, 48, "SSID:%s", wifiSsid.c_str()); }
    } else {
      snprintf(baris0, 48, "P1:%lum P2:%lum", statP1Sec / 60, statP2Sec / 60);
      snprintf(baris1, 48, "Alm:%u Max:%.1fC", statAlarmCnt, statMaxTemp > -50 ? statMaxTemp : suhuAir);
    }
  } else {
    Config &c = editSetting ? cfgEdit : cfg;
    switch (menuItem) {
      case SET_P1:       snprintf(baris0, 48, "1.Mode Pompa 1");  snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=ubah", NAMA_MODE[c.modeP1]); break;
      case SET_P2:       snprintf(baris0, 48, "2.Mode Pompa 2");  snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=ubah", NAMA_MODE[c.modeP2]); break;
      case SET_BATAS:    snprintf(baris0, 48, "3.Batas Suhu");    snprintf(baris1, 48, editSetting ? "< %.1f C > OK" : "%.1f C  OK=atur", c.batasSuhu); break;
      case SET_D_PANAS:  snprintf(baris0, 48, "4.Tunda Panas");   snprintf(baris1, 48, editSetting ? "< %2d dtk > OK" : "%2d dtk  OK=atur", c.tundaPanasDtk); break;
      case SET_D_DINGIN: snprintf(baris0, 48, "5.Tunda Dingin");  snprintf(baris1, 48, editSetting ? "< %2d dtk > OK" : "%2d dtk  OK=atur", c.tundaDinginDtk); break;
      case SET_M_KERING: snprintf(baris0, 48, "6.Media Kering");  snprintf(baris1, 48, editSetting ? "<%4d> S:%4d" : "%4d  OK=atur", c.mediaKering, nilaiMedia); break;
      case SET_M_PENUH:  snprintf(baris0, 48, "7.Media Penuh");   snprintf(baris1, 48, editSetting ? "<%4d> S:%4d" : "%4d  OK=atur", c.mediaPenuh, nilaiMedia); break;
      case SET_T_KOSONG: snprintf(baris0, 48, "8.Tandon Kosong"); snprintf(baris1, 48, editSetting ? "<%4d> S:%4d" : "%4d  OK=atur", c.tandonKosong, nilaiTandon); break;
      case SET_D_KERING: snprintf(baris0, 48, "9.Tunda Kering");  snprintf(baris1, 48, editSetting ? "< %3d dtk > OK" : "%3d dtk OK=atur", c.tundaKeringDtk); break;
      case SET_D_MAMPET: snprintf(baris0, 48, "10.Tunda Mampet"); snprintf(baris1, 48, editSetting ? "< %3d dtk > OK" : "%3d dtk OK=atur", c.tundaMampetDtk); break;
      case SET_P1_NYALA: snprintf(baris0, 48, "11.P1 Nyala");     snprintf(baris1, 48, editSetting ? (c.p1NyalaMnt?"< %2d mnt >":"< Terus >") : (c.p1NyalaMnt?"%2d mnt OK":"Terus   OK"), c.p1NyalaMnt); break;
      case SET_P1_JEDA:  snprintf(baris0, 48, "12.P1 Jeda");      snprintf(baris1, 48, editSetting ? "< %2d mnt > OK" : "%2d mnt  OK=atur", c.p1JedaMnt); break;
      case SET_P2_MAX:   snprintf(baris0, 48, "13.P2 Max Nyala"); snprintf(baris1, 48, editSetting ? (c.p2MaxMnt?"< %2d mnt >":"< Bebas >") : (c.p2MaxMnt?"%2d mnt OK":"Bebas   OK"), c.p2MaxMnt); break;
      case SET_ALARM:    snprintf(baris0, 48, "14.Nada Alarm");   snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NADA_ALARM[c.nadaAlarm]); break;
      case SET_START:    snprintf(baris0, 48, "15.Nada Startup"); snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NADA_START[c.nadaStart]); break;
      case SET_WIFI:     snprintf(baris0, 48, "16.Koneksi WiFi"); snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NAMA_ONOFF[c.wifiAktif]); break;
      case SET_WIFI_AP:  snprintf(baris0, 48, "17.Setup WiFi AP");snprintf(baris1, 48, "OK=scan WiFi"); break;
      case SET_MQTT:     snprintf(baris0, 48, "18.Server MQTT");  snprintf(baris1, 48, editSetting ? "< %s > OK" : "%s  OK=atur", NAMA_ONOFF[c.mqttAktif]); break;
      case SET_IDLE_DTK: snprintf(baris0, 48, "19.Waktu Idle");   snprintf(baris1, 48, editSetting ? (c.idleDtk?"< %3d dtk >":"< OFF >") : (c.idleDtk?"%3d dtk OK":"OFF     OK"), c.idleDtk); break;
      case SET_IDLE_MODE:snprintf(baris0, 48, "20.Mode Idle");    snprintf(baris1, 48, editSetting ? "< %s >" : "%s OK", MODE_IDLE[c.idleMode]); break;
      case SET_MUTE_DTK: snprintf(baris0, 48, "21.Durasi Silent");snprintf(baris1, 48, editSetting ? "< %3d dtk >" : "%3d dtk OK", c.muteDtk); break;
      case SET_KALIB:    snprintf(baris0, 48, "22.Kalib. Cepat"); snprintf(baris1, 48, "OK=mulai kalib"); break;
      case SET_TES:      snprintf(baris0, 48, "23.Tes Alat");     snprintf(baris1, 48, "OK=mulai tes"); break;
      case SET_DEBUG:    snprintf(baris0, 48, "24.Debug Test");   snprintf(baris1, 48, "OK=uji PASS/FAIL"); break;
      case SET_DEMO:     snprintf(baris0, 48, "25.Mode Demo");    snprintf(baris1, 48, editSetting ? "< %s >" : "%s OK", NAMA_DEMO[demoMode]); break;
      case SET_RESET:    snprintf(baris0, 48, "26.Reset Default");snprintf(baris1, 48, "OK=reset semua"); break;
      case SET_KELUAR:   snprintf(baris0, 48, "27.Keluar Menu");  snprintf(baris1, 48, "OK=keluar"); break;
    }
  }
  bool scroll0 = (!sedangIdle && !okDitahan && !portalAktif && !sedangCekAwal && !diKalib && !diTes && !diDebug);
  bool scroll1 = (!sedangIdle && !okDitahan && !portalAktif && !sedangCekAwal && !diSetting && halUtama == 3);
  cetakBaris(0, baris0, scroll0);
  cetakBaris(1, baris1, scroll1);
}

void cetakLogSerial() {
  if (millis() - tLogSerial < 1000) return;
  tLogSerial = millis();
  char buf[180];
  snprintf(buf, sizeof(buf), "[%04lus] %-11s | T:%4.1fC | M:%4d | Tn:%4d | P1:%d P2:%d | W:%d Q:%d | Alm:%d",
    millis()/1000, sedangCekAwal?"CEK_AWAL":teksStatusUtama(), suhuAir, nilaiMedia, nilaiTandon, p1Hidup, p2Hidup,
    (WiFi.status()==WL_CONNECTED)?1:0, mqtt.connected()?1:0, alarmAktif);
  Serial.println(buf);
}

void setup() {
  Serial.begin(9600);
  for (int p : {PIN_RELAY1, PIN_RELAY2}) { digitalWrite(p, RELAY_OFF); pinMode(p, OUTPUT); }
  for (int p : {PIN_BUZZER, PIN_LED_M, PIN_LED_H}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  for (int p : PIN_TOMBOL) pinMode(p, INPUT_PULLUP);

  Wire.begin(21, 22);
  pref.begin("hidro");
  muatSetting();

  snprintf(topicTele, sizeof(topicTele), "hydrocare/%s/telemetry", DEVICE_ID);
  snprintf(topicCmd, sizeof(topicCmd), "hydrocare/%s/cmd", DEVICE_ID);
  wifiClient.setTimeout(1); mqtt.setSocketTimeout(1);
  mqtt.setServer(MQTT_HOST, MQTT_PORT); mqtt.setCallback(onMqttMessage); mqtt.setBufferSize(512);

  if (cfg.wifiAktif) {
    WiFi.persistent(false); WiFi.mode(WIFI_STA); WiFi.setSleep(false);
    WiFi.setAutoReconnect(true); WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    tWifiCoba = millis();
  }

  cekKoneksiAwal();
  if (lcdTerhubung) { cetakBaris(0, "HYDROCARE V12"); cetakBaris(1, sedangCekAwal ? "Cek sensor gagal" : "Siap + IoT MQTT"); }
  animasiDanSuaraStartup();
  delay(800);

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
  esp_task_wdt_config_t wdt_cfg = {10000, (1 << CONFIG_FREERTOS_NUMBER_OF_CORES) - 1, true};
  esp_task_wdt_init(&wdt_cfg);
#else
  esp_task_wdt_init(10, true);
#endif
  esp_task_wdt_add(NULL);
}

void loop() {
  esp_task_wdt_reset();
  kelolaTombol();
  kelolaJaringan();
  bacaSensor();
  kendaliAktuator();
  kelolaSuara();
  tampilLCD();
  kirimTelemetryMqtt();
  cetakLogSerial();
}
