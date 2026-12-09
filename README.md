# Detektor Bayi Menangis — ESP32 + MAX4466 + Lampu Lembut + Telegram

Bayi menangis tengah malam di kamarnya, tapi orang tua yang tidur di kamar
sebelah tidak dengar. Alat kecil ini mendengarkan suara di kamar bayi:
begitu tangisan terdeteksi, lampu hangat di kamar orang tua menyala lembut
(tidak menyilaukan), buzzer berbunyi pelan, dan pesan Telegram masuk ke HP —
jadi orang tua bangun sebelum tangisan makin keras.

Video penjelasan (60 detik):
https://www.youtube.com/shorts/7WPjJ_3PQJg

## Komponen

| Bagian | Keterangan |
|---|---|
| ESP32 DevKit | Otak alat |
| MAX4466 | Modul mikrofon elektret + penguat (keluaran analog) |
| LED hangat 5 mm | Lampu lembut di kamar orang tua (PWM) |
| Resistor 220 Ω | Seri LED ke GND |
| Buzzer aktif | Bunyi pelan saat alarm (HIGH = bunyi) |
| Tombol | Akui alarm — matikan lampu + buzzer (INPUT_PULLUP) |
| Adaptor USB 5V 2A | Catu ESP32 |

## Wiring

| Dari | Ke |
|---|---|
| MAX4466 OUT | ESP32 GPIO34 (ADC1, input-only) |
| MAX4466 VCC | ESP32 3V3 |
| MAX4466 GND | GND |
| LED hangat (anoda) | ESP32 GPIO32 (PWM, seri 220 Ω ke GND) |
| Buzzer + | ESP32 GPIO25 |
| Buzzer - | GND |
| Tombol | ESP32 GPIO14 → GND (aktif LOW) |
| Adaptor 5V | ESP32 VIN 5V |
| Semua GND | Digabung |

Skema lengkap: [schematic.png](schematic.png)

## Cara kerja

1. MAX4466 membaca suara lewat ADC (GPIO34). Setiap jendela 50 ms,
   dihitung selisih puncak-ke-puncak (peak-to-peak) sinyalnya.
2. Bila selisih melewati ambang (`AMBANG_TANGISAN`, awal 400) selama 3
   jendela berturut-turut (150 ms), alarm dinyatakan benar — bunyi sesaat
   seperti pintu tertutup tidak memicu alarm.
3. Alarm menyala: lampu LED hangat naik perlahan (PWM, duty 90 dari 255),
   buzzer berbunyi putus-putus pelan (200 ms bunyi, 800 ms diam), dan
   pesan Telegram "Bayi menangis!" terkirim sekali ke HP.
4. Tekan tombol akui → lampu + buzzer mati. Setelah itu alat diam 2 menit
   (cooldown) lalu mendengarkan lagi.
5. Bila tidak diakui, alarm berhenti sendiri setelah 5 menit, lalu
   cooldown 2 menit dan mendengarkan lagi.

## Kalibrasi ambang

Buka Serial Monitor (115200) dan lihat angka "Amplitudo": saat kamar
sunyi biasanya di bawah 100, saat bayi menangis biasanya di atas 600.
Atur `AMBANG_TANGISAN` di antara keduanya (nilai awal 400). Kalau alarm
sering berbunyi sendiri karena suara AC atau kipas, naikkan ambangnya.

## Konfigurasi (di awal sketch)

- `USE_TELEGRAM` (1) — kirim notifikasi Telegram. Set 0 untuk tanpa Telegram.
- `WIFI_SSID` / `WIFI_PASS` — WiFi rumahmu.
- `BOT_TOKEN` / `CHAT_ID` — token bot dan chat ID Telegram.
- `AMBANG_TANGISAN` (400) — ambang peak-to-peak ADC (0–4095), lihat kalibrasi di atas.
- `KONFIRMASI_JENDELA` (3) — jendela 50 ms berturut-turut di atas ambang sebelum alarm.
- `DUTY_LAMPU_LEMBUT` (90) — kecerahan lampu, 0–255.
- `DURASI_ALARM_MAKS_MS` (300000) — alarm berhenti sendiri setelah 5 menit.
- `COOLDOWN_SETELAH_ALARM_MS` (120000) — diam 2 menit setelah alarm selesai.

## Library yang dibutuhkan

| Library | Versi | Keterangan |
|---|---|---|
| UniversalTelegramBot | 1.3.0 | Notifikasi Telegram (hanya bila `USE_TELEGRAM` 1) |
| ArduinoJson | 6.21.5 | Dependensi UniversalTelegramBot (WAJIB v6 — v7 tidak dipakai) |

File ZIP library ada di folder [`libraries/`](libraries/).

## Compile terverifikasi

- Sketch: `DetektorBayiMenangis/DetektorBayiMenangis.ino` (9.453 byte)
- `arduino-cli compile --fqbn esp32:esp32:esp32` — ESP32 core 4.0.0,
  arduino-cli 1.6.0, terverifikasi 9 Des 2026:
  **1.081.803 byte (82%) flash, 50.812 byte (15%) RAM, COMPILE_RC=0.**
