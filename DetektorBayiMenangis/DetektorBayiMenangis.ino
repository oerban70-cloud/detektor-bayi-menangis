// DetektorBayiMenangis.ino — ESP32 + mikrofon MAX4466 + lampu lembut + buzzer + Telegram
//
// Masalah: bayi menangis tengah malam di kamarnya, tapi orang tua yang
// tidur di kamar sebelah tidak dengar. Alat ini mendengarkan suara di
// kamar bayi: begitu tangisan terdeteksi, lampu hangat di kamar orang tua
// menyala lembut (tidak menyilaukan), buzzer berbunyi pelan, dan pesan
// Telegram masuk ke HP.
//
// Cara kerja:
//   - MAX4466 membaca suara lewat ADC (GPIO34). Setiap jendela 50 ms,
//     dihitung selisih puncak-ke-puncak (peak-to-peak) sinyalnya.
//   - Bila selisih melewati AMBANG_TANGISAN selama 3 jendela berturut-turut,
//     alarm dianggap BENAR (bukan bunyi sesaat seperti pintu tertutup).
//   - Alarm: lampu LED hangat menyala lembut (PWM naik perlahan),
//     buzzer berbunyi putus-putus pelan, pesan Telegram terkirim SEKALI.
//   - Tekan tombol akui untuk mematikan alarm (bayi sudah ditenangkan).
//     Setelah diakui, alat diam 2 menit (cooldown) lalu mendengarkan lagi.
//   - Bila tidak diakui, alarm berhenti sendiri setelah 5 menit, lalu
//     cooldown 2 menit dan mendengarkan lagi.
//
// Kalibrasi ambang: buka Serial Monitor (115200), lihat angka "Amplitudo"
// saat kamar sunyi (biasanya di bawah 100) dan saat bayi menangis
// (biasanya di atas 600). Atur AMBANG_TANGISAN di antara keduanya
// (nilai awal 400). Tangisan bayi itu keras dan berulang — ambang yang
// terlalu rendah membuat alarm berbunyi karena suara AC/kipas.
//
// Pin (ESP32 DevKit):
//   GPIO34 : keluaran analog MAX4466 (ADC1, input-only)
//   GPIO32 : lampu LED hangat (PWM, lewat resistor 220 ohm ke GND)
//   GPIO25 : buzzer aktif (HIGH = bunyi)
//   GPIO14 : tombol akui -> GND (INPUT_PULLUP, aktif LOW)
//
// Library yang dibutuhkan (semua tersedia di Library Manager):
//   - UniversalTelegramBot 1.3.0 (hanya bila USE_TELEGRAM 1)
//   - ArduinoJson 6.21.5 (dependensi UniversalTelegramBot, WAJIB v6 — v7 tidak dipakai)
// Compile: arduino-cli compile --fqbn esp32:esp32:esp32 DetektorBayiMenangis
// (terverifikasi 9 Des 2026: lihat README.md untuk angka compile)

// ---------- KONFIGURASI ----------
#define USE_TELEGRAM 1  // 1 = kirim notifikasi Telegram, 0 = tanpa Telegram

#define PIN_MIC 34      // keluaran analog MAX4466 (ADC1, input-only)
#define PIN_LAMPU 32    // lampu LED hangat, PWM
#define PIN_BUZZER 25   // buzzer aktif, HIGH = bunyi
#define PIN_TOMBOL 14   // tombol akui, INPUT_PULLUP, aktif LOW

// Ambang deteksi tangisan: selisih peak-to-peak ADC (0..4095) dalam
// satu jendela 50 ms. Sunyi < 100, tangisan bayi > 600 (lihat kalibrasi
// di atas). Naikkan bila alarm sering berbunyi sendiri.
#define AMBANG_TANGISAN 400
// Jumlah jendela berturut-turut di atas ambang sebelum alarm dinyatakan.
// 3 jendela x 50 ms = tangisan harus bertahan 150 ms — bunyi sesaat
// (pintu, barang jatuh) tidak memicu alarm.
#define KONFIRMASI_JENDELA 3

#define JENDELA_BACA_MS 50         // satu jendela ukur suara
#define DURASI_ALARM_MAKS_MS 300000UL  // alarm berhenti sendiri setelah 5 menit
#define COOLDOWN_SETELAH_ALARM_MS 120000UL  // diam 2 menit setelah alarm selesai

// Lampu lembut: PWM 5 kHz, resolusi 8 bit. Duty 90 dari 255 (~35%)
// cukup terang untuk membangunkan, tapi tidak menyilaukan di malam hari.
#define FREKUENSI_PWM_HZ 5000
#define RESOLUSI_PWM_BIT 8
#define DUTY_LAMPU_LEMBUT 90
#define LANGKAH_NAIK_LAMPU 3      // naik 3 duty tiap 30 ms = nyala perlahan ~1 detik
#define INTERVAL_NAIK_LAMPU_MS 30

// Pola buzzer saat alarm: bunyi 200 ms, diam 800 ms — pelan dan
// tidak membangunkan satu rumah, cukup membangunkan orang tua.
#define DURASI_BUNYI_BUZZER_MS 200
#define DURASI_DIAM_BUZZER_MS 800

#define TIMEOUT_WIFI_MS 20000     // berhenti mencoba WiFi setelah 20 detik

const char *WIFI_SSID = "NAMA_WIFI";
const char *WIFI_PASS = "PASSWORD_WIFI";
const char *BOT_TOKEN = "TOKEN_BOT_TELEGRAM";
const char *CHAT_ID = "CHAT_ID_TELEGRAM";

// ---------- STATUS ----------
enum StatusAlat { MENDENGARKAN, ALARM, COOLDOWN };

StatusAlat statusSekarang = MENDENGARKAN;
int jendelaDiAtasAmbang = 0;        // hitungan jendela berturut-turut di atas ambang
unsigned long alarmMulaiMs = 0;     // awal alarm menyala
unsigned long cooldownMulaiMs = 0;  // awal masa cooldown
unsigned long waktuBuzzerMs = 0;    // terakhir buzzer ganti kondisi
unsigned long waktuLampuMs = 0;     // terakhir duty lampu dinaikkan
bool buzzerMenyala = false;
int dutyLampuSekarang = 0;
bool telegramTerkirim = false;      // pesan Telegram sudah terkirim untuk alarm ini

#if USE_TELEGRAM
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>

WiFiClientSecure telegramClient;
UniversalTelegramBot bot(BOT_TOKEN, telegramClient);

// Sambungkan WiFi (berhenti sendiri setelah TIMEOUT_WIFI_MS).
void sambungWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long mulai = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - mulai < TIMEOUT_WIFI_MS) {
    delay(250);
  }
}

// Kirim pesan Telegram; diam saja bila WiFi belum tersambung.
void kirimTelegram(const String &pesan) {
  if (WiFi.status() != WL_CONNECTED) return;
  bot.sendMessage(CHAT_ID, pesan, "");
}
#else
void kirimTelegram(const String &) {}
#endif

// Ukur amplitudo suara dalam satu jendela: selisih nilai ADC tertinggi
// dan terendah selama JENDELA_BACA_MS. Sinyal MAX4466 berpusat di sekitar
// setengah catu (~2048), jadi yang diukur selisihnya, bukan nilainya.
int ukurAmplitudoSuara() {
  int tertinggi = 0;
  int terendah = 4095;
  unsigned long mulai = millis();
  while (millis() - mulai < JENDELA_BACA_MS) {
    int nilai = analogRead(PIN_MIC);
    if (nilai > tertinggi) tertinggi = nilai;
    if (nilai < terendah) terendah = nilai;
  }
  return tertinggi - terendah;
}

// Nyalakan lampu lembut secara bertahap (naik perlahan, tidak menyentak).
void naikkanLampuLembut() {
  unsigned long sekarang = millis();
  if (dutyLampuSekarang >= DUTY_LAMPU_LEMBUT) return;
  if (sekarang - waktuLampuMs < INTERVAL_NAIK_LAMPU_MS) return;
  waktuLampuMs = sekarang;
  dutyLampuSekarang += LANGKAH_NAIK_LAMPU;
  if (dutyLampuSekarang > DUTY_LAMPU_LEMBUT) {
    dutyLampuSekarang = DUTY_LAMPU_LEMBUT;
  }
  ledcWrite(PIN_LAMPU, dutyLampuSekarang);
}

// Matikan semua keluaran alarm (lampu + buzzer).
void matikanAlarm() {
  dutyLampuSekarang = 0;
  ledcWrite(PIN_LAMPU, 0);
  digitalWrite(PIN_BUZZER, LOW);
  buzzerMenyala = false;
}

// Kendalikan buzzer putus-putus selama alarm. Dipanggil tiap loop
// (non-blocking: pola bunyi dijadwalkan dengan millis(), bukan delay).
void kendaliBuzzerAlarm() {
  unsigned long sekarang = millis();
  unsigned long durasi = buzzerMenyala ? DURASI_BUNYI_BUZZER_MS : DURASI_DIAM_BUZZER_MS;
  if (sekarang - waktuBuzzerMs >= durasi) {
    buzzerMenyala = !buzzerMenyala;
    waktuBuzzerMs = sekarang;
  }
  digitalWrite(PIN_BUZZER, buzzerMenyala ? HIGH : LOW);
}

// Mulai alarm: catat waktu, kirim Telegram SEKALI.
void mulaiAlarm() {
  statusSekarang = ALARM;
  alarmMulaiMs = millis();
  waktuBuzzerMs = millis();
  waktuLampuMs = millis();
  telegramTerkirim = false;
  kirimTelegram("Bayi menangis! Lampu lembut di kamarmu sudah menyala. Segera cek kamar bayi.");
  telegramTerkirim = true;
}

// Selesai alarm (diakui atau timeout): matikan keluaran, masuk cooldown.
void selesaiAlarm() {
  matikanAlarm();
  statusSekarang = COOLDOWN;
  cooldownMulaiMs = millis();
  jendelaDiAtasAmbang = 0;
}

// Tangani tombol akui (aktif LOW). Mengembalikan true bila baru ditekan.
bool tombolAkuiDitekan() {
  static bool ditekanSebelumnya = false;
  bool ditekan = digitalRead(PIN_TOMBOL) == LOW;
  bool baruDitekan = ditekan && !ditekanSebelumnya;
  ditekanSebelumnya = ditekan;
  return baruDitekan;
}

// Tampilkan status ke Serial Monitor (untuk kalibrasi ambang & debug).
void tampilkanStatus(int amplitudo) {
  Serial.print("Amplitudo: ");
  Serial.print(amplitudo);
  Serial.print(" | Status: ");
  Serial.println(statusSekarang == MENDENGARKAN ? "MENDENGARKAN"
                   : statusSekarang == ALARM ? "ALARM" : "COOLDOWN");
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_MIC, INPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_TOMBOL, INPUT_PULLUP);
  digitalWrite(PIN_BUZZER, LOW);
  analogReadResolution(12);

  // Lampu lewat PWM (API ledc core ESP32 3.x/4.x: ledcAttach lalu ledcWrite).
  ledcAttach(PIN_LAMPU, FREKUENSI_PWM_HZ, RESOLUSI_PWM_BIT);
  ledcWrite(PIN_LAMPU, 0);

#if USE_TELEGRAM
  telegramClient.setInsecure();
  sambungWiFi();
#endif
}

void loop() {
  if (statusSekarang == MENDENGARKAN) {
    int amplitudo = ukurAmplitudoSuara();
    tampilkanStatus(amplitudo);
    if (amplitudo >= AMBANG_TANGISAN) {
      jendelaDiAtasAmbang++;
      if (jendelaDiAtasAmbang >= KONFIRMASI_JENDELA) {
        jendelaDiAtasAmbang = 0;
        mulaiAlarm();
      }
    } else {
      jendelaDiAtasAmbang = 0;
    }
    return;
  }

  if (statusSekarang == ALARM) {
    naikkanLampuLembut();
    kendaliBuzzerAlarm();
    // Tombol akui mematikan alarm, atau alarm berhenti sendiri setelah
    // DURASI_ALARM_MAKS_MS.
    if (tombolAkuiDitekan() ||
        millis() - alarmMulaiMs >= DURASI_ALARM_MAKS_MS) {
      selesaiAlarm();
    }
    return;
  }

  // COOLDOWN: semua keluaran mati, tunggu sebelum mendengarkan lagi.
  if (millis() - cooldownMulaiMs >= COOLDOWN_SETELAH_ALARM_MS) {
    statusSekarang = MENDENGARKAN;
    jendelaDiAtasAmbang = 0;
  }
}
