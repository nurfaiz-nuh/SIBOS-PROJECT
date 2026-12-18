#include "widgets/ui_language.h"

#include <string.h>

#include "esp_log.h"
#include "esp_attr.h"
#include "nvs.h"
#include "nvs_flash.h"

#define UI_LANGUAGE_NVS_NAMESPACE "ui_prefs"
#define UI_LANGUAGE_NVS_KEY       "language"
#define UI_LANGUAGE_REFRESH_MS    750U

static const char *TAG = "ui_language";

typedef struct {
    const char *english;
    const char *indonesian;
} ui_language_entry_t;

static const ui_language_entry_t s_translations[] = {
    { "Home", "Beranda" },
    { "Charging", "Pengisian" },
    { "Main Battery", "Baterai Utama" },
    { "Discharging", "Pengosongan" },
    { "MCU Battery", "Baterai MCU" },
    { "File Lists", "Daftar Berkas" },
    { "Users", "Pengguna" },
    { "Firmware", "Firmware" },
    { "OTA access verification", "Verifikasi akses OTA" },
    { "OTA FIRMWARE", "FIRMWARE OTA" },
    { "RUNNING VERSION", "VERSI BERJALAN" },
    { "RUNNING PARTITION", "PARTISI BERJALAN" },
    { "UPDATE PARTITION", "PARTISI PEMBARUAN" },
    { "OTA PIN:", "PIN OTA:" },
    { "6-digit OTA PIN", "PIN OTA 6 digit" },
    { "Enter the six-digit OTA PIN.", "Masukkan PIN OTA enam digit." },
    { "Owner account is not configured.", "Akun Owner belum dikonfigurasi." },
    { "OTA PIN is not configured.", "PIN OTA belum dikonfigurasi." },
    { "OTA PIN verification is ready.", "Verifikasi PIN OTA siap." },
    { "Writing firmware image...", "Menulis citra firmware..." },
    { "Validating firmware image...", "Memvalidasi citra firmware..." },
    { "Firmware verified. Restarting...", "Firmware terverifikasi. Memulai ulang..." },
    { "Firmware update failed.", "Pembaruan firmware gagal." },
    { "OTA PIN verification is unavailable.", "Verifikasi PIN OTA tidak tersedia." },
    { "OTA PIN verified. Use the web dashboard to install firmware.", "PIN OTA terverifikasi. Gunakan dasbor web untuk memasang firmware." },
    { "OTA verification cancelled.", "Verifikasi OTA dibatalkan." },
    { "VERIFYING OTA PIN...", "MEMVERIFIKASI PIN OTA..." },
    { "VERIFY", "VERIFIKASI" },
    { "INSTALL", "PASANG" },
    { "6-digit PIN", "PIN 6 digit" },
    { "File Manager", "Pengelola Berkas" },
    { "Browse SD Card and protected NVS Flash", "Jelajahi Kartu SD dan NVS Flash yang terlindungi" },
    { "Browse SD Card, Internal Flash and protected NVS Flash", "Jelajahi Kartu SD, Flash Internal, dan NVS Flash yang terlindungi" },
    { "SD", "SD" },
    { "FLASH", "FLASH" },
    { "NVS", "NVS" },
    { "INTERNAL FLASH", "FLASH INTERNAL" },
    { "LITTLEFS NOT MOUNTED", "LITTLEFS BELUM TERPASANG" },
    { "FLASH UNAVAILABLE", "FLASH TIDAK TERSEDIA" },
    { "Your device at a glance", "Ringkasan perangkat Anda" },
    { "Live electrical input and energy accumulation", "Masukan listrik dan akumulasi energi langsung" },
    { "Output electrical characteristics and load", "Karakteristik keluaran listrik dan beban" },
    { "Voltage, current, power and stored energy", "Tegangan, arus, daya, dan energi tersimpan" },
    { "WELCOME BACK", "SELAMAT DATANG KEMBALI" },
    { "Guest", "Tamu" },
    { "Waiting for data", "Menunggu data" },
    { "Charging power", "Daya pengisian" },
    { "Discharging power", "Daya pengosongan" },
    { "ESP32 solar energy monitor", "Monitor energi surya ESP32" },
    { "WI-FI NETWORK", "JARINGAN WI-FI" },
    { "Not connected", "Tidak terhubung" },
    { "Connected", "Terhubung" },
    { "MAIN BATTERY", "BATERAI UTAMA" },
    { "Waiting for data", "Menunggu data" },
    { "SYSTEM STATUS", "STATUS SISTEM" },
    { "Waiting for telemetry", "Menunggu telemetri" },
    { "SYSTEM MONITOR", "MONITOR SISTEM" },
    { "DEVICE STATUS", "STATUS PERANGKAT" },
    { "INTERNAL SRAM", "SRAM INTERNAL" },
    { "INTERNAL DMA HEAP", "HEAP DMA INTERNAL" },
    { "EXTERNAL PSRAM", "PSRAM EKSTERNAL" },
    { "TEMPERATURE", "SUHU" },
    { "NVS FLASH", "NVS FLASH" },
    { "SD CARD", "KARTU SD" },
    { "MCU BATTERY", "BATERAI MCU" },
    { "LITTLEFS FLASH", "LITTLEFS FLASH" },
    { "UPTIME", "WAKTU AKTIF" },
    { "Waiting", "Menunggu" },
    { "Waiting for telemetry", "Menunggu telemetri" },
    { "Unavailable", "Tidak tersedia" },
    { "Not present", "Tidak terdeteksi" },
    { "Disabled", "Dinonaktifkan" },
    { "Not mounted", "Belum dipasang" },
    { "Mounted", "Terpasang" },
    { "Mounted, no stats", "Terpasang, statistik tidak tersedia" },
    { "Connected", "Terhubung" },
    { "Waiting for time", "Menunggu waktu" },
    { "VOLTAGE", "TEGANGAN" },
    { "CURRENT", "ARUS" },
    { "POWER", "DAYA" },
    { "ENERGY", "ENERGI" },
    { "FREQUENCY", "FREKUENSI" },
    { "POWER FACTOR", "FAKTOR DAYA" },
    { "Charging power", "Daya pengisian" },
    { "Discharging power", "Daya pengosongan" },
    { "Battery prediction", "Prediksi Baterai" },
    { "State of charge (%)", "Kapasitas tersisa (%)" },
    { "Power collected (W)", "Daya yang diterima (W)" },
    { "Power delivered (W)", "Daya yang disalurkan (W)" },
    { "Waiting for telemetry", "Menunggu telemetri" },
    { "This location is empty.", "Lokasi ini kosong." },
    { "Preview", "Pratinjau" },
    { "File Manager", "Pengelola Berkas" },
    { "No saved networks yet.", "Belum ada jaringan tersimpan." },
    { "SAVED NETWORKS", "JARINGAN TERSIMPAN" },
    { "No web clients observed yet.", "Belum ada klien web yang terdeteksi." },
    { "Waiting for HTTP client activity...", "Menunggu aktivitas klien HTTP..." },
    { "OWNER ACCOUNT: CHECKING", "AKUN PEMILIK: MEMERIKSA" },
    { "OWNER ACCOUNT: STATUS UNAVAILABLE", "AKUN PEMILIK: STATUS TIDAK TERSEDIA" },
    { "OWNER ACCOUNT: CONFIGURED", "AKUN PEMILIK: TELAH DIATUR" },
    { "OWNER ACCOUNT: SETUP REQUIRED", "AKUN PEMILIK: PERLU DIATUR" },
    { "Visitors and authenticated sessions", "Pengunjung dan sesi terautentikasi" },
    { "Visitors and authenticated sessions", "Pengunjung dan sesi terautentikasi" },
    { "Web Clients", "Klien Web" },
    { "No web clients observed yet.", "Belum ada klien web yang terdeteksi." },
    { "MANAGE WEB SESSION", "KELOLA SESI WEB" },
    { "CONFIRM USER DELETION", "KONFIRMASI PENGHAPUSAN PENGGUNA" },
    { "USER ACCOUNT DELETED", "AKUN PENGGUNA DIHAPUS" },
    { "SESSION REVOKED", "SESI DICABUT" },
    { "The account and all its sessions were removed.", "Akun dan seluruh sesinya telah dihapus." },
    { "The selected browser session has been revoked.", "Sesi browser yang dipilih telah dicabut." },
    { "The selected account is unavailable.", "Akun yang dipilih tidak tersedia." },
    { "Invalid username.", "Nama pengguna tidak valid." },
    { "PROCESSING...", "SEDANG DIPROSES..." },
    { "This also revokes every session for this user.", "Tindakan ini juga mencabut semua sesi pengguna ini." },
    { "Delete account also revokes every active session.", "Menghapus akun juga mencabut semua sesi aktif." },
    { "Owner/Admin accounts cannot be deleted from this screen.", "Akun Owner/Admin tidak dapat dihapus dari layar ini." },
    { "Session or account was not found. Refresh the list.", "Sesi atau akun tidak ditemukan. Perbarui daftar." },
    { "Privileged accounts cannot be deleted from this screen.", "Akun dengan hak istimewa tidak dapat dihapus dari layar ini." },
    { "Action failed. Check NVS and server status.", "Tindakan gagal. Periksa NVS dan status server." },
    { "CANCEL", "BATAL" },
    { "CLOSE", "TUTUP" },
    { "KEEP USER", "PERTAHANKAN" },
    { "REVOKE SESSION", "CABUT SESI" },
    { "DELETE USER", "HAPUS PENGGUNA" },
    { "CONFIRM DELETE", "KONFIRMASI HAPUS" },
    { "Enter the six-digit NVS PIN.", "Masukkan PIN NVS enam digit." },
    { "Enter all six PIN digits.", "Masukkan keenam digit PIN." },
    { "Incorrect PIN. Try again.", "PIN salah. Coba lagi." },
    { "Too many attempts. Wait 30 seconds.", "Terlalu banyak percobaan. Tunggu 30 detik." },
    { "Searching for a web handshake...", "Mencari handshake dari web..." },
    { "No web handshake detected. Start from the dashboard.", "Handshake web tidak ditemukan. Mulai dari dasbor." },
    { "The web handshake service is unavailable.", "Layanan handshake web tidak tersedia." },
    { "The web handshake expired. Start again from the dashboard.", "Handshake web kedaluwarsa. Mulai lagi dari dasbor." },
    { "OTA handshake cancelled.", "Handshake OTA dibatalkan." },
    { "Too many OTA PIN attempts. Wait 30 seconds.", "Terlalu banyak percobaan PIN OTA. Tunggu 30 detik." },
    { "OTA PIN accepted. Waiting for firmware upload...", "PIN OTA diterima. Menunggu unggahan firmware..." },
    { "Writing firmware. Touch locked until restart.", "Menulis firmware. Sentuhan dikunci hingga perangkat dimulai ulang." },
    { "Validating firmware. Touch locked until restart.", "Memvalidasi firmware. Sentuhan dikunci hingga perangkat dimulai ulang." },
    { "Restarting. Touch locked until reboot.", "Memulai ulang. Sentuhan dikunci hingga perangkat menyala kembali." },
    { "VERIFYING NVS PIN...", "MEMVERIFIKASI PIN NVS..." },
    { "Could not start verification task.", "Tidak dapat memulai proses verifikasi." },
    { "OWNER ACCOUNT NOT SET UP", "AKUN PEMILIK BELUM DIATUR" },
    { "Owner required", "Memerlukan Owner" },
    { "Set up the Owner account through the device web dashboard before configuring the NVS PIN.", "Atur akun Owner melalui dasbor web sebelum mengonfigurasi PIN NVS." },
    { "NVS PIN NOT SET", "PIN NVS BELUM DIATUR" },
    { "NVS PIN required", "PIN NVS diperlukan" },
    { "An Owner or Co-owner must set a six-digit NVS PIN from the web dashboard before local NVS Flash inspection can be unlocked. Admin accounts can still inspect NVS through the web dashboard.", "Owner atau Co-owner harus mengatur PIN NVS enam digit melalui dasbor web sebelum pemeriksaan NVS Flash lokal dapat dibuka. Akun Admin tetap dapat memeriksa NVS melalui dasbor web." },
    { "NVS PIN UNLOCK", "BUKA NVS DENGAN PIN" },
    { "TEMPERATURE SOURCE", "SUMBER SUHU" },
    { "TAP A SOURCE TO USE IT IN THE STATUS BAR.", "PILIH SUMBER UNTUK DITAMPILKAN DI BILAH STATUS." },
    { "WEB SERVER", "SERVER WEB" },
    { "SERVER STATUS", "STATUS SERVER" },
    { "STARTING...", "MEMULAI..." },
    { "AUTO-STARTS WHEN WI-FI RECEIVES AN IP", "MULAI OTOMATIS SAAT WI-FI MENDAPAT IP" },
    { "WI-FI NETWORK", "JARINGAN WI-FI" },
    { "Connect Wi-Fi to obtain an IP", "Hubungkan Wi-Fi untuk memperoleh IP" },
    { "HTTP PORT", "PORT HTTP" },
    { "BOARD OUTPUT", "KELUARAN PAPAN" },
    { "CONNECT WI-FI -- HTTP AUTO-STARTS AFTER DHCP", "HUBUNGKAN WI-FI -- HTTP DIMULAI SETELAH DHCP" },
    { "No saved networks yet.", "Belum ada jaringan tersimpan." },
    { "WAITING FOR TIME", "MENUNGGU WAKTU" },
    { "WAITING FOR SNTP SYNC", "MENUNGGU SINKRONISASI SNTP" },
    { "CONNECT TO WI-FI FIRST", "HUBUNGKAN WI-FI TERLEBIH DAHULU" },
    { "TURN OFF NETWORK TIME?", "NONAKTIFKAN WAKTU JARINGAN?" },
    { "USE NETWORK TIME: FALSE", "PAKAI WAKTU JARINGAN: TIDAK" },
    { "USE NETWORK TIME: N/A", "PAKAI WAKTU JARINGAN: TIDAK TERSEDIA" },
    { "RECOVERY AP: CHECKING...", "AP PEMULIHAN: MEMERIKSA..." },
    { "Connecting...", "Menghubungkan..." },
    { "Recovery AP", "AP Pemulihan" },
    { "Not connected", "Tidak terhubung" },
    { "TAP TO EDIT", "KETUK UNTUK UBAH" },
    { "Unavailable", "Tidak tersedia" },
    { "NVS PIN UNLOCK", "BUKA NVS DENGAN PIN" },
    { "6-digit NVS PIN", "PIN NVS 6 digit" },
    { "BACK", "BALIK" },
    { "UNLOCK", "BUKA" },
    { "CANCEL", "BATAL" },
    { "Language", "Bahasa" },
    { "English", "Bahasa Inggris" },
    { "Bahasa Indonesia", "Bahasa Indonesia" },
    { "Theme", "Tema" },
    { "Dark", "Gelap" },
    { "Light", "Terang" },
    { "ON", "NYALA" },
    { "OFF", "MATI" },
    { "Not connected", "Tidak terhubung" },
    { "Connect Wi-Fi to obtain an IP", "Hubungkan Wi-Fi untuk memperoleh IP" },
    { "Unknown", "Tidak diketahui" },
    { "STARTING...", "MEMULAI..." },
    { "HTTP LISTENING", "HTTP MENDENGARKAN" },
    { "WAITING FOR WI-FI", "MENUNGGU WI-FI" },
    { "SERVER STOPPED", "SERVER BERHENTI" },
    { "SERVER ERROR", "KESALAHAN SERVER" },
    { "SERVER DISABLED", "SERVER DINONAKTIFKAN" },
    { "CONNECT WI-FI -- HTTP AUTO-STARTS AFTER DHCP", "HUBUNGKAN WI-FI -- HTTP DIMULAI OTOMATIS SETELAH DHCP" },
    { "SERVER STOPPED -- RESTART VIA API", "SERVER BERHENTI -- MULAI ULANG MELALUI API" },
    { "HTTP CONTROLS ARE AVAILABLE ON THE LOCAL WI-FI", "KONTROL HTTP TERSEDIA MELALUI WI-FI LOKAL" },
    { "Edit date & time", "Ubah tanggal & waktu" },
    { "RTC unavailable", "RTC tidak tersedia" },
    { "Connect to Wi-Fi", "Hubungkan ke Wi-Fi" },
    { "Not connected", "Tidak terhubung" },
    { "Web server", "Server web" },
    { "Backend pending", "Backend menunggu" },
    { "Temperature sensor", "Sensor suhu" },
    { "Bluetooth", "Bluetooth" },
    { "BT undeveloped yet", "BT belum dikembangkan" },
    { "Edit date", "Ubah tanggal" },
    { "Edit time", "Ubah waktu" },
    { "SETTINGS", "PENGATURAN" },
    { "WEB SERVER", "SERVER WEB" },
    { "SERVER STATUS", "STATUS SERVER" },
    { "WI-FI NETWORK", "JARINGAN WI-FI" },
    { "HTTP PORT", "PORT HTTP" },
    { "BOARD OUTPUT", "KELUARAN PAPAN" },
    { "AUTO-STARTS WHEN WI-FI RECEIVES AN IP", "MULAI OTOMATIS SAAT WI-FI MENDAPAT IP" },
    { "CONNECT WI-FI -- HTTP AUTO-STARTS AFTER DHCP", "HUBUNGKAN WI-FI -- HTTP DIMULAI OTOMATIS SETELAH DHCP" },
    { "BROWSER: ", "PERAMBAN: " },
    { "WAITING FOR IP ADDRESS...", "MENUNGGU ALAMAT IP..." },
    { "CONNECT WI-FI TO OBTAIN AN IP", "HUBUNGKAN WI-FI UNTUK MEMPEROLEH IP" },
    { "WI-FI DISABLED", "WI-FI DINONAKTIFKAN" },
    { "CONNECTING TO WI-FI...", "MENGHUBUNGKAN KE WI-FI..." },
    { "DISPLAY COLOR CHECK", "UJI WARNA LAYAR" },
    { "DISCONNECT", "PUTUSKAN" },
    { "CONNECT", "HUBUNGKAN" },
    { "SETTINGS", "PENGATURAN" },
    { "TEMPERATURE SOURCE", "SUMBER SUHU" },
    { "TAP A SOURCE TO USE IT IN THE STATUS BAR.", "PILIH SUMBER UNTUK BILAH STATUS" },
    { "WEB SERVER", "SERVER WEB" },
    { "SERVER STATUS", "STATUS SERVER" },
    { "STARTING...", "MEMULAI..." },
    { "AUTO-STARTS WHEN WI-FI RECEIVES AN IP", "OTOMATIS SAAT WI-FI MENDAPAT IP" },
    { "HTTP PORT", "PORT HTTP" },
    { "BOARD OUTPUT", "KELUARAN PAPAN" },
    { "HTTP LISTENING", "HTTP AKTIF" },
    { "WAITING FOR WI-FI", "MENUNGGU WI-FI" },
    { "SERVER STOPPED", "SERVER BERHENTI" },
    { "SERVER ERROR", "KESALAHAN SERVER" },
    { "SERVER DISABLED", "SERVER NONAKTIF" },
    { "CONNECT WI-FI -- HTTP AUTO-STARTS AFTER DHCP", "HUBUNGKAN WI-FI -- HTTP OTOMATIS SETELAH DHCP" },
    { "SERVER STOPPED -- RESTART VIA API", "SERVER BERHENTI -- MULAI ULANG VIA API" },
    { "HTTP CONTROLS ARE AVAILABLE ON THE LOCAL WI-FI", "KONTROL HTTP TERSEDIA DI WI-FI LOKAL" },
    { "Wi-Fi status unavailable", "Status Wi-Fi tidak tersedia" },
    { "IP address unavailable", "IP tidak tersedia" },
    { "Connecting to Wi-Fi...", "Menyambung ke Wi-Fi..." },
    { "Wi-Fi disabled", "Wi-Fi dinonaktifkan" },
    { "Waiting for IP address...", "Menunggu alamat IP..." },
    { "WAITING FOR SNTP SYNC", "MENUNGGU SNTP" },
    { "STA NOT CONNECTED", "STA TIDAK TERHUBUNG" },
    { "CONNECT TO WI-FI FIRST", "HUBUNGKAN WI-FI DAHULU" },
    { "TURN OFF NETWORK TIME?", "MATIKAN WAKTU JARINGAN?" },
    { "USE NETWORK TIME: TRUE", "PAKAI WAKTU JARINGAN: YA" },
    { "USE NETWORK TIME: FALSE", "PAKAI WAKTU JARINGAN: TIDAK" },
    { "RECOVERY AP: CHECKING...", "AP PEMULIHAN: MEMERIKSA..." },
    { "RECOVERY AP: OFF", "AP PEMULIHAN: MATI" },
    { "RECOVERY AP: UNAVAILABLE", "AP PEMULIHAN: TIDAK TERSEDIA" },
    { "WAITING FOR TIME", "MENUNGGU WAKTU" },
    { "BACK", "BALIK" },
    { "CANCEL", "BATAL" },
    { "SAVE", "SIMPAN" },
    { "CLOSE", "TUTUP" },
    { "Temperature sensor", "Sensor suhu" },
    { "BT undeveloped yet", "BT belum dikembangkan" },
    { "Connecting...", "Menghubungkan..." },
    { "STA NOT CONNECTED", "STA TIDAK TERHUBUNG" },
    { "DS3231 DATE AND TIME", "TANGGAL DAN WAKTU DS3231" },
    { "TIME UPDATE QUEUED", "PEMBARUAN WAKTU DIANTREKAN" },
    { "SAVE FAILED", "GAGAL MENYIMPAN" },
    { "SELECTED", "DIPILIH" },
    { "YEAR", "TAHUN" },
    { "MONTH", "BULAN" },
    { "DAY", "HARI" },
    { "DATE", "TANGGAL" },
    { "DATE & TIME", "TANGGAL & WAKTU" },
    { "TIME", "WAKTU" },
    { "WI-FI STA CONFIG", "ATUR WI-FI STA" },
    { "Enter Wi-Fi SSID", "Masukkan SSID Wi-Fi" },
    { "Enter Password", "Masukkan kata sandi" },
    { "ENTER Password", "MASUKKAN KATA SANDI" },
    { "Name", "Nama" },
    { "Password", "Kata sandi" },
    { "Selected", "Dipilih" },
    { "Available", "Tersedia" },
    { "HOUR", "JAM" },
    { "MINUTES", "MENIT" },
    { "SECONDS", "DETIK" },
    { "PREV", "SEBLM" },
    { "NEXT", "LANJUT" },
    { "24-HOUR", "24-JAM" },
    { "12-HOUR", "12-JAM" },
    { "24-HOUR TIME", "WAKTU 24 JAM" },
    { "12-HOUR TIME", "WAKTU 12 JAM" },
    { "JANUARY", "JANUARI" },
    { "FEBRUARY", "FEBRUARI" },
    { "MARCH", "MARET" },
    { "APRIL", "APRIL" },
    { "MAY", "MEI" },
    { "JUNE", "JUNI" },
    { "JULY", "JULI" },
    { "AUGUST", "AGUSTUS" },
    { "SEPTEMBER", "SEPTEMBER" },
    { "OCTOBER", "OKTOBER" },
    { "NOVEMBER", "NOVEMBER" },
    { "DECEMBER", "DESEMBER" },
    { "JAN", "JAN" },
    { "FEB", "FEB" },
    { "MAR", "MAR" },
    { "APR", "APR" },
    { "MAY", "MEI" },
    { "JUN", "JUN" },
    { "JUL", "JUL" },
    { "AUG", "AGU" },
    { "SEP", "SEP" },
    { "OCT", "OKT" },
    { "NOV", "NOV" },
    { "DEC", "DES" },
    { "Weather", "Cuaca" },
    { "Open-Meteo | local forecast and solar outlook", "Open-Meteo | prakiraan lokal dan prospek surya" },
    { "Waiting for weather service", "Menunggu layanan cuaca" },
    { "Waiting for weather data", "Menunggu data cuaca" },
    { "Weather is disabled in this build", "Cuaca dinonaktifkan pada versi ini" },
    { "Refresh requested", "Permintaan penyegaran dikirim" },
    { "Set location in Web Dashboard first", "Atur lokasi di Dasbor Web terlebih dahulu" },
    { "Set coordinates and timezone in Web Dashboard", "Atur koordinat dan zona waktu di Dasbor Web" },
    { "Fetching weather forecast", "Mengambil prakiraan cuaca" },
    { "Weather data unavailable", "Data cuaca tidak tersedia" },
    { "Updating conditions", "Memperbarui kondisi cuaca" },
    { "No current conditions", "Kondisi saat ini tidak tersedia" },
    { "Weather not configured", "Cuaca belum dikonfigurasi" },
    { "Location not configured", "Lokasi belum dikonfigurasi" },
    { "Clear sky", "Langit cerah" },
    { "Mainly clear", "Umumnya cerah" },
    { "Partly cloudy", "Berawan sebagian" },
    { "Overcast", "Mendung" },
    { "Fog", "Kabut" },
    { "Drizzle", "Gerimis" },
    { "Freezing drizzle", "Gerimis beku" },
    { "Rain", "Hujan" },
    { "Heavy / freezing rain", "Hujan lebat / hujan beku" },
    { "Snowfall", "Salju" },
    { "Rain showers", "Hujan lokal" },
    { "Snow showers", "Hujan salju lokal" },
    { "Thunderstorm", "Badai petir" },
    { "Thunderstorm with hail", "Badai petir disertai hujan es" },
    { "TODAY", "HARI INI" },
    { "PREVIOUS", "SEBELUMNYA" },
    { "FORECAST", "PRAKIRAAN" },
    { "SOLAR RADIATION", "RADIASI SURYA" },
    { "7-DAY WEATHER TRENDS", "TREN CUACA 7 HARI" },
    { "30-DAY WEATHER", "TREN CUACA 30 HARI" },
    { "Per-metric normalized scale", "Skala ter-normalisasi per metrik" },
    { "No weekly trend data", "Data tren mingguan tidak tersedia" },
    { "No 30-day trend data", "Data tren 30 hari tidak tersedia" },
    { "Select a metric to display", "Pilih metrik untuk ditampilkan" },
    { "Solar forecast will appear here", "Prakiraan surya akan muncul di sini" },
    { "TODAY AT YOUR SITE", "HARI INI DI LOKASI ANDA" },
    { "Swipe for more", "Geser untuk lainnya" },
    { "NEXT 24 HOURS", "24 JAM BERIKUTNYA" },
    { "Swipe horizontally", "Geser secara horizontal" },
    { "15-DAY OUTLOOK", "PRAKIRAAN 15 HARI" },
    { "7 past | today | 7 ahead", "7 lalu | hari ini | 7 depan" },
    { "Past days are archived forecasts, not observed measurements. PV is an estimate, not measured battery energy.", "Hari sebelumnya adalah prakiraan terarsip, bukan terukur. PV merupakan perkiraan, bukan energi baterai terukur." },
    { "HIGH", "TERTINGGI" },
    { "LOW", "TERENDAH" },
    { "RAIN CHANCE", "PELUANG HUJAN" },
    { "WIND MAX", "ANGIN MAKSIMUM" },
    { "HUMIDITY", "KELEMBAPAN" },
    { "SUNRISE", "MATAHARI TERBIT" },
    { "SUNSET", "MATAHARI TERBENAM" },
    { "PV ESTIMATE", "ESTIMASI PV" },
    { "GROSS ENERGY", "ENERGI KOTOR" },
    { "PANEL GTI", "GTI PANEL" },
    { "HORIZONTAL GHI", "GHI HORIZONTAL" },
    { "HIGH / LOW", "TERTINGGI / TERENDAH" },
    { "RAIN TOTAL", "TOTAL HUJAN" },
    { "WIND", "ANGIN" },
    { "LIVE", "LANGSUNG" },
    { "PAUSED", "DIJEDA" },
    { "LINES", "BARIS" },
    { "CLEAR", "HAPUS" },
    { "PAUSE", "JEDA" },
    { "RESUME", "LANJUT" },
};

static ui_language_t s_language = UI_LANGUAGE_ENGLISH;
static lv_timer_t *s_refresh_timer;

#define UI_LANGUAGE_DYNAMIC_LABEL_LIMIT 256U
#define UI_LANGUAGE_WALK_STACK_DEPTH 64U
#define UI_LANGUAGE_REFRESH_BATCH_OBJECTS 12U
#define UI_LANGUAGE_REFRESH_BATCH_MS 2U
#define UI_LANGUAGE_REFRESH_ACTIVE_MS 1U

typedef struct {
    lv_obj_t *object;
    uint32_t next_child;
    bool self_processed;
} ui_language_walk_frame_t;

static ui_language_walk_frame_t s_refresh_stack[UI_LANGUAGE_WALK_STACK_DEPTH];
static uint32_t s_refresh_stack_depth;
static bool s_refresh_pending;
static EXT_RAM_BSS_ATTR lv_obj_t *s_dynamic_labels[UI_LANGUAGE_DYNAMIC_LABEL_LIMIT];

static void dynamic_label_delete_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_DELETE) return;
    lv_obj_t **slot = (lv_obj_t **)lv_event_get_user_data(event);
    if (slot != NULL) *slot = NULL;
}

bool ui_language_is_dynamic_label(const lv_obj_t *label)
{
    if (label == NULL) return false;
    for (size_t index = 0U; index < UI_LANGUAGE_DYNAMIC_LABEL_LIMIT; ++index) {
        if (s_dynamic_labels[index] == label) return true;
    }
    return false;
}

static void language_walk_object_delete_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_DELETE) return;

    ui_language_walk_frame_t *frame =
        (ui_language_walk_frame_t *)lv_event_get_user_data(event);
    if (frame != NULL) frame->object = NULL;
}

static void language_walk_pop(void)
{
    if (s_refresh_stack_depth == 0U) return;

    ui_language_walk_frame_t *frame =
        &s_refresh_stack[s_refresh_stack_depth - 1U];
    if (frame->object != NULL) {
        (void)lv_obj_remove_event_cb_with_user_data(
            frame->object, language_walk_object_delete_cb, frame);
    }
    --s_refresh_stack_depth;
}

static void language_walk_cancel(void)
{
    while (s_refresh_stack_depth > 0U) language_walk_pop();
    s_refresh_pending = false;
}

static void language_walk_push(lv_obj_t *object)
{
    if (object == NULL || lv_obj_is_hidden(object)) return;
    if (s_refresh_stack_depth >= UI_LANGUAGE_WALK_STACK_DEPTH) {
        ESP_LOGW(TAG, "Language refresh nesting exceeded %u levels; deeper objects skipped",
                 (unsigned)UI_LANGUAGE_WALK_STACK_DEPTH);
        return;
    }

    ui_language_walk_frame_t *frame =
        &s_refresh_stack[s_refresh_stack_depth++];
    frame->object = object;
    frame->next_child = 0U;
    frame->self_processed = false;
    lv_obj_add_event_cb(object, language_walk_object_delete_cb,
                        LV_EVENT_DELETE, frame);
}

static void translate_object_text(lv_obj_t *object)
{
    if (lv_obj_check_type(object, &lv_label_class)) {
        if (!ui_language_is_dynamic_label(object)) {
            const char *current = lv_label_get_text(object);
            const char *translated =
                ui_language_translate_label_text(object, current);
            if (current != NULL && translated != NULL &&
                strcmp(current, translated) != 0) {
                lv_label_set_text(object, translated);
            }
        }
    } else if (lv_obj_check_type(object, &lv_textarea_class)) {
        const char *current = lv_textarea_get_placeholder_text(object);
        const char *translated = ui_language_translate_text(current);
        if (current != NULL && translated != NULL &&
            strcmp(current, translated) != 0) {
            lv_textarea_set_placeholder_text(object, translated);
        }
    }
}

static void language_walk_schedule(bool make_ready)
{
    language_walk_cancel();

    lv_display_t *display = lv_display_get_default();
    /* Push in reverse order so the active screen is translated first. */
    if (display != NULL) {
        language_walk_push(lv_display_get_layer_sys(display));
        language_walk_push(lv_display_get_layer_top(display));
    }
    language_walk_push(lv_screen_active());
    s_refresh_pending = s_refresh_stack_depth > 0U;

    if (s_refresh_pending && s_refresh_timer != NULL) {
        lv_timer_set_period(s_refresh_timer, UI_LANGUAGE_REFRESH_ACTIVE_MS);
        if (make_ready) lv_timer_ready(s_refresh_timer);
    }
}

static void language_walk_process_batch(void)
{
    const uint32_t started_at = lv_tick_get();
    uint32_t processed = 0U;

    while (s_refresh_stack_depth > 0U) {
        ui_language_walk_frame_t *frame =
            &s_refresh_stack[s_refresh_stack_depth - 1U];
        lv_obj_t *object = frame->object;

        if (object == NULL || lv_obj_is_hidden(object)) {
            language_walk_pop();
            continue;
        }

        if (!frame->self_processed) {
            frame->self_processed = true;
            translate_object_text(object);
            ++processed;
        } else {
            const uint32_t child_count = lv_obj_get_child_count(object);
            if (frame->next_child < child_count) {
                lv_obj_t *child = lv_obj_get_child(
                    object, (int32_t)frame->next_child++);
                language_walk_push(child);
            } else {
                language_walk_pop();
            }
        }

        if (processed >= UI_LANGUAGE_REFRESH_BATCH_OBJECTS ||
            (uint32_t)(lv_tick_get() - started_at) >=
                UI_LANGUAGE_REFRESH_BATCH_MS) {
            break;
        }
    }

    s_refresh_pending = s_refresh_stack_depth > 0U;
}

static const char *ui_language_to_english(const char *text)
{
    if (text == NULL || text[0] == '\0') return text;
    /* Recover mixed-language weather headings left by older partial
     * label refreshes, then translate the complete phrase consistently. */
    if (strcmp(text, "TANGGAL & TIME") == 0) return "DATE & TIME";
    if (strcmp(text, "TREN CUACA 7 DAY") == 0)
        return "7-DAY WEATHER TRENDS";
    if (strcmp(text, "PRAKIRAAN 15 DAY") == 0)
        return "15-DAY OUTLOOK";

    /* Prefer exact English entries first. Some technical words are shared
     * between both languages and should remain canonical English. */
    for (size_t index = 0U;
         index < sizeof(s_translations) / sizeof(s_translations[0]);
         ++index) {
        if (strcmp(text, s_translations[index].english) == 0) {
            return s_translations[index].english;
        }
    }

    for (size_t index = 0U;
         index < sizeof(s_translations) / sizeof(s_translations[0]);
         ++index) {
        if (strcmp(text, s_translations[index].indonesian) == 0) {
            return s_translations[index].english;
        }
    }
    return text;
}

const char *ui_language_translate_text(const char *text)
{
    const char *english = ui_language_to_english(text);
    if (english == NULL || english[0] == '\0' ||
        s_language == UI_LANGUAGE_ENGLISH) {
        return english;
    }

    for (size_t index = 0U;
         index < sizeof(s_translations) / sizeof(s_translations[0]);
         ++index) {
        if (strcmp(english, s_translations[index].english) == 0) {
            return s_translations[index].indonesian;
        }
    }
    return english;
}

const char *ui_language_translate_label_text(lv_obj_t *label, const char *text)
{
    static char composite_buffer[160];
    static char english_buffer[160];

    const char *english = ui_language_to_english(text);
    const char *translated = ui_language_translate_text(english);
    const char *english_fallback = english;

    if (text != NULL && translated != NULL &&
        strcmp(translated, english != NULL ? english : "") == 0) {
        /* Whole-label lookup did not match. First try a translated prefix
         * (e.g. "YEAR: 2026" or "SAVE FAILED: ..."). */
        const char *colon = strchr(text, ':');
        if (colon != NULL && colon > text && colon[1] != '\0') {
            char prefix[48];
            size_t prefix_length = (size_t)(colon - text);
            if (prefix_length < sizeof(prefix)) {
                memcpy(prefix, text, prefix_length);
                prefix[prefix_length] = '\0';
                const char *prefix_english =
                    strcmp(prefix, "TANGGAL") == 0
                        ? "DAY" : ui_language_to_english(prefix);
                const char *prefix_translated =
                    ui_language_translate_text(prefix_english);
                /*
                 * The complete date tab intentionally uses "TANGGAL" rather
                 * than the generic standalone translation "HARI". The
                 * composite reverse lookup above maps it back to canonical
                 * "DAY" when English is selected.
                 */
                if (strcmp(prefix_english, "DAY") == 0 &&
                    s_language == UI_LANGUAGE_INDONESIAN) {
                    prefix_translated = "TANGGAL";
                }
                if (prefix_translated != NULL &&
                    (strcmp(prefix_translated, prefix) != 0 ||
                     strcmp(prefix_english, prefix) != 0)) {
                    (void)snprintf(composite_buffer, sizeof(composite_buffer),
                                   "%s:%s", prefix_translated, colon + 1);
                    (void)snprintf(english_buffer, sizeof(english_buffer),
                                   "%s:%s", prefix_english, colon + 1);
                    translated = composite_buffer;
                    english_fallback = english_buffer;
                }
            }
        }

        /* Otherwise translate a known final token. This covers button labels
         * with LVGL symbol prefixes ("<icon> BACK") and status suffixes. */
        if (translated == english || strcmp(translated, english) == 0) {
            const char *last_space = strrchr(text, ' ');
            if (last_space != NULL && last_space[1] != '\0') {
                const char *suffix = last_space + 1;
                const char *suffix_english = ui_language_to_english(suffix);
                const char *suffix_translated =
                    ui_language_translate_text(suffix_english);
                if (suffix_translated != NULL &&
                    (strcmp(suffix_translated, suffix) != 0 ||
                     strcmp(suffix_english, suffix) != 0)) {
                    size_t prefix_length = (size_t)(last_space - text + 1);
                    if (prefix_length + strlen(suffix_translated) <
                        sizeof(composite_buffer)) {
                        memcpy(composite_buffer, text, prefix_length);
                        strcpy(composite_buffer + prefix_length,
                               suffix_translated);
                        memcpy(english_buffer, text, prefix_length);
                        strcpy(english_buffer + prefix_length,
                               suffix_english);
                        translated = composite_buffer;
                        english_fallback = english_buffer;
                    }
                }
            }
        }
    }

    if (label == NULL || english_fallback == NULL || translated == NULL ||
        strcmp(translated, english_fallback) == 0) {
        return translated;
    }

    const lv_font_t *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    const lv_coord_t available_width = lv_obj_get_content_width(label);
    if (font == NULL || available_width <= 0) return translated;

    lv_point_t translated_size = {0};
    const bool wrap_label =
        lv_label_get_long_mode(label) == LV_LABEL_LONG_WRAP;
    lv_text_get_size(&translated_size, translated, font,
                     lv_obj_get_style_text_letter_space(label, LV_PART_MAIN),
                     lv_obj_get_style_text_line_space(label, LV_PART_MAIN),
                     wrap_label ? available_width : LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    /*
     * Wrapped labels are allowed to use multiple lines, but must still fit
     * vertically. Other labels retain the original single-line width guard.
     */
    if (wrap_label) {
        /*
         * A wrapped label can grow vertically over multiple lines. Do not
         * silently revert a valid translation to English based on a height
         * estimate made before LVGL has completed the label layout.
         */
        return translated;
    }
    return translated_size.x <= available_width ? translated : english_fallback;
}

void ui_language_init(void)
{
    s_language = UI_LANGUAGE_ENGLISH;

    nvs_handle_t handle = 0U;
    esp_err_t error = nvs_open(UI_LANGUAGE_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (error != ESP_OK) return;

    uint8_t stored_language = (uint8_t)UI_LANGUAGE_ENGLISH;
    error = nvs_get_u8(handle, UI_LANGUAGE_NVS_KEY, &stored_language);
    nvs_close(handle);

    if (error == ESP_OK &&
        stored_language <= (uint8_t)UI_LANGUAGE_INDONESIAN) {
        s_language = (ui_language_t)stored_language;
    }
}

ui_language_t ui_language_get(void)
{
    return s_language;
}

bool ui_language_set(ui_language_t language)
{
    if (language != UI_LANGUAGE_ENGLISH &&
        language != UI_LANGUAGE_INDONESIAN) {
        return false;
    }

    if (s_language == language) return true;
    s_language = language;

    nvs_handle_t handle = 0U;
    esp_err_t error = nvs_open(UI_LANGUAGE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        error = nvs_set_u8(handle, UI_LANGUAGE_NVS_KEY, (uint8_t)language);
        if (error == ESP_OK) error = nvs_commit(handle);
        nvs_close(handle);
    }

    if (error != ESP_OK) {
        ESP_LOGW(TAG, "Could not persist the display language: %s",
                 esp_err_to_name(error));
    }
    ui_language_refresh();
    return error == ESP_OK;
}

void ui_language_mark_dynamic_label(lv_obj_t *label)
{
    if (label == NULL || ui_language_is_dynamic_label(label)) return;

    for (size_t index = 0U; index < UI_LANGUAGE_DYNAMIC_LABEL_LIMIT; ++index) {
        if (s_dynamic_labels[index] == NULL) {
            s_dynamic_labels[index] = label;
            lv_obj_add_event_cb(label, dynamic_label_delete_event_cb,
                                LV_EVENT_DELETE, &s_dynamic_labels[index]);
            return;
        }
    }

    ESP_LOGW(TAG, "Dynamic label registry is full; label will not be translated safely");
}

void ui_language_refresh(void)
{
    language_walk_schedule(true);
}

static void language_refresh_timer_cb(lv_timer_t *timer)
{
    if (!s_refresh_pending) language_walk_schedule(false);
    language_walk_process_batch();
    lv_timer_set_period(timer, s_refresh_pending
        ? UI_LANGUAGE_REFRESH_ACTIVE_MS : UI_LANGUAGE_REFRESH_MS);
}

void ui_language_start_refresh(void)
{
    if (s_refresh_timer == NULL) {
        s_refresh_timer = lv_timer_create(language_refresh_timer_cb,
            s_refresh_pending ? UI_LANGUAGE_REFRESH_ACTIVE_MS
                              : UI_LANGUAGE_REFRESH_MS, NULL);
        if (s_refresh_pending) lv_timer_ready(s_refresh_timer);
    }
}
