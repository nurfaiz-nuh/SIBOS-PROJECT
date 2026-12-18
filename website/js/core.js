  "use strict";
  /* Local-only demo switch for website/preview. The embedded board's web
   * test switch is supplied by /api/ui/icon-test from project_config.h. */
  const WEBSITE_ICON_GLYPH_DEMO_MODE = false;
  let WEBSITE_ICON_GLYPH_TEST_MODE = WEBSITE_ICON_GLYPH_DEMO_MODE;
  /* Only the generated static preview carries this marker and bypasses login. */
  const WEBSITE_STATIC_DEMO_MODE =
    WEBSITE_ICON_GLYPH_DEMO_MODE &&
    document.documentElement.dataset.staticDemo === "true";
  let websiteIconGlyphTestStep = 0;

  const state = {
    status: null, apiAvailable: false, pending: false,
    telemetry: null, telemetryPending: false,
    weather: null, weatherPending: false, weatherConfigPending: false, weatherLocationSent: false,
    historyPending: false, historyAvailable: false, historyMissingPolicy: "unavailable",
    filesPending: false, filesRefreshQueued: false, files: null, filesPath: "/", filesSource: "sd",
    filesNamespace: "", filePreviewPending: false, filesUploadPending: false,
    filesManagePending: false, filesSelectedPaths: new Set(),
    clientsPending: false, accountsPending: false, rememberedSessionsPending: false, accountCreatePending: false,
    visitorNudgePending: false, visitorNudgeId: 0, visitorNudgeSequence: 0,
    visitorNudgeSoundPending: false, visitorNudgeTimer: null,
    terminalLogPending: false, terminalLogSequence: 0, terminalLogBootId: 0, terminalLogEntries: [],
    terminalLogFilter: "all", terminalLogPaused: false,
    terminalCommandPending: false, terminalCommandId: 0,
    clientAction: null, clientActionPending: false,
    adminCredentialsPending: false, nvsPinPending: false, memberPasswordPending: false,
    memberPasswordUsername: "", accountDeletePendingUsername: "",
    accountDeleteTargetUsername: "", roleChangeUsername: "",
    roleChangeTargetRole: "", roleChangeCurrentRole: "", roleChangePending: false,
    activePage: "home", toastTimer: null, language: "en", statusPending: false,
    auth: { configured: false, authenticated: false, username: "", role: "member", setupMode: false, busy: false, remembered: false, restorePending: false, restorePendingMessage: false, adminExitGuardAttached: false },
    lastHistorySequence: null,
    outputAudioContext: null,
    history: {
      "pzem017.voltage_v": [],
      "pzem004t.active_power_w": [],
      "ina226.power_w": []
    }
  };
  const pageMeta = {
    home:{title:"Device overview",breadcrumb:"HOME"},
    charging:{title:"Charging input",breadcrumb:"CHARGING"},
    "main-battery":{title:"Main battery",breadcrumb:"MAIN BATTERY"},
    discharging:{title:"Power output",breadcrumb:"DISCHARGING"},
    "mcu-battery":{title:"Controller supply",breadcrumb:"MCU BATTERY"},
    weather:{title:"Weather forecast",breadcrumb:"WEATHER"},
    files:{title:"Storage browser",breadcrumb:"FILE LISTS"},
    users:{title:"Access sessions",breadcrumb:"USERS"},
    terminal:{title:"Terminal & logs",breadcrumb:"TERMINAL"},
    firmware:{title:"Firmware",breadcrumb:"FIRMWARE"},
    settings:{title:"Device settings",breadcrumb:"SETTINGS"}
  };
  const $ = (selector, root=document) => root.querySelector(selector);
  const $$ = (selector, root=document) => Array.from(root.querySelectorAll(selector));
  const isAdminRole = () => ["owner", "co-owner", "admin"].includes(state.auth.role);
  const isOwnerRole = () => state.auth.role === "owner";
  const isCoOwnerRole = () => state.auth.role === "co-owner";

  const languagePairs = Object.freeze({
    "Weather":"Cuaca","WEATHER / FORECAST":"CUACA / PRAKIRAAN",
    "Firmware":"Firmware",
    "DEVICE / FIRMWARE":"PERANGKAT / FIRMWARE",
    "Install a firmware image built for this SIBOS controller over the local network.":"Pasang citra firmware yang dibuat untuk pengendali SIBOS ini melalui jaringan lokal.",
    "Firmware information":"Informasi firmware",
    "INSTALLED APPLICATION":"APLIKASI TERPASANG",
    "Running image and the inactive slot available for the next update.":"Citra yang sedang berjalan dan slot tidak aktif untuk pembaruan berikutnya.",
    "RUNNING VERSION":"VERSI BERJALAN","PROJECT":"PROYEK",
    "RUNNING PARTITION":"PARTISI BERJALAN","UPDATE PARTITION":"PARTISI PEMBARUAN",
    "MAXIMUM IMAGE SIZE":"UKURAN CITRA MAKSIMUM","ROLLBACK PROTECTION":"PERLINDUNGAN ROLLBACK",
    "FIRMWARE PACKAGE":"PAKET FIRMWARE",
    "Choose an application image":"Pilih citra aplikasi",
    "Select the .bin file produced by the matching ESP-IDF project build. The image is uploaded directly to the inactive OTA slot.":"Pilih berkas .bin hasil build proyek ESP-IDF yang sesuai. Citra akan diunggah langsung ke slot OTA yang tidak aktif.",
    "CHOOSE .BIN FILE":"PILIH BERKAS .BIN",
    "VERIFY & INSTALL":"VERIFIKASI & PASANG",
    "WAITING FOR DEVICE…":"MENUNGGU PERANGKAT…",
    "UPLOADING…":"MENGUNGGAH…",
    "VERIFIED":"TERVERIFIKASI",
    "No firmware image selected.":"Belum ada citra firmware yang dipilih.",
    "Keep the board powered during the update.":"Pastikan papan tetap mendapat daya selama pembaruan.",
    "Do not disconnect power or reset the ESP32-S3 while the image is being written. The device restarts after verification. The new firmware is accepted only after storage, network/HTTP services and the display UI pass their first-boot checks; otherwise the bootloader attempts to restore the previous application.":"Jangan putuskan daya atau reset ESP32-S3 saat citra sedang ditulis. Perangkat akan dimulai ulang setelah verifikasi. Firmware baru diterima hanya setelah penyimpanan, layanan jaringan/HTTP, dan UI layar lolos pemeriksaan boot pertama; jika gagal, bootloader mencoba memulihkan aplikasi sebelumnya.",
    "HTTP is not encrypted. Perform updates only while connected to a trusted local network.":"HTTP tidak dienkripsi. Lakukan pembaruan hanya saat terhubung ke jaringan lokal tepercaya.",
    "CHECKING UPDATE SLOT":"MEMERIKSA SLOT PEMBARUAN",
    "VALIDATING PREVIOUS UPDATE":"MEMVALIDASI PEMBARUAN SEBELUMNYA",
    "OTA SLOT UNAVAILABLE":"SLOT OTA TIDAK TERSEDIA",
    "UPDATE INFORMATION UNAVAILABLE":"INFORMASI PEMBARUAN TIDAK TERSEDIA",
    "OTA SLOT READY":"SLOT OTA SIAP",
    "Sending a handshake request. Open the Firmware screen and tap VERIFY on the ESP32-S3.":"Mengirim permintaan handshake. Buka layar Firmware dan ketuk VERIFY pada ESP32-S3.",
    "Waiting for the Firmware screen. Tap VERIFY on the ESP32-S3 within 15 seconds.":"Menunggu layar Firmware. Ketuk VERIFY pada ESP32-S3 dalam 15 detik.",
    "The ESP32-S3 is ready. Enter the six-digit OTA PIN on its display.":"ESP32-S3 siap. Masukkan PIN OTA enam digit pada layarnya.",
    "The display approved the handshake. Uploading firmware now.":"Layar menyetujui handshake. Firmware sedang diunggah.",
    "Too many incorrect OTA PIN attempts. The device is locked for 30 seconds.":"Terlalu banyak PIN OTA yang salah. Perangkat dikunci selama 30 detik.",
    "The 15-second handshake window or the PIN-entry window expired. Start again.":"Batas handshake 15 detik atau waktu pemasukan PIN telah habis. Mulai lagi.",
    "The local PIN dialog was cancelled. Start the verification again.":"Dialog PIN lokal dibatalkan. Mulai verifikasi lagi.",
    "The device rejected the firmware transfer. Refresh and try again.":"Perangkat menolak transfer firmware. Muat ulang dan coba lagi.",
    "The device handshake could not be read. Start the verification again.":"Handshake perangkat tidak dapat dibaca. Mulai verifikasi lagi.",
    "Could not start OTA verification:":"Tidak dapat memulai verifikasi OTA:",
    "Your administrator session expired. Sign in again.":"Sesi administrator berakhir. Masuk kembali.",
    "The OTA PIN was accepted. Starting firmware upload.":"PIN OTA diterima. Memulai unggahan firmware.",
    "Waiting for local verification on the ESP32-S3...":"Menunggu verifikasi lokal pada ESP32-S3...",
    "The device returned an unexpected handshake state. Start again.":"Perangkat mengembalikan status handshake yang tidak dikenal. Mulai lagi.",
    "Hourly rain, solar radiation and daily weather outlook from Open-Meteo for your selected site.":"Prakiraan hujan, radiasi surya per jam, dan cuaca harian Open-Meteo untuk lokasi yang dipilih.",
    "FORECAST LOCATION":"LOKASI PRAKIRAAN","Site coordinates":"Koordinat lokasi",
    "Enter the latitude, longitude and local IANA time zone for your installation.":"Masukkan lintang, bujur, dan zona waktu IANA lokal untuk instalasi Anda.",
    "LATITUDE":"LINTANG","LONGITUDE":"BUJUR","TIME ZONE":"ZONA WAKTU",
    "APPLY LOCATION":"TERAPKAN LOKASI","REFRESH FORECAST":"MUAT ULANG PRAKIRAAN",
    "Coordinates are stored in this browser and sent to the board after sign-in. They are not inferred from your device location.":"Koordinat disimpan di browser ini dan dikirim ke papan setelah masuk. Lokasi tidak ditentukan otomatis.",
    "TODAY AT YOUR SITE":"HARI INI DI LOKASI","TEMPERATURE HIGH":"SUHU MAKSIMUM",
    "TEMPERATURE LOW":"SUHU MINIMUM","RAIN PROBABILITY":"PROBABILITAS HUJAN",
    "PRECIPITATION":"CURAH HUJAN","MAXIMUM WIND":"ANGIN MAKSIMUM",
    "SUNRISE":"MATAHARI TERBIT","SUNSET":"MATAHARI TERBENAM","WEATHER CODE":"KODE CUACA",
    "SOLAR PANEL CONFIGURATION":"KONFIGURASI PANEL SURYA",
    "PANEL-PLANE EXPOSURE":"PAPARAN BIDANG PANEL",
    "GROSS ENERGY REFERENCE":"ACUAN ENERGI BRUTO",
    "HOURLY SOLAR RESOURCE":"SUMBER DAYA SURYA PER JAM",
    "30-DAY WEATHER":"TREN CUACA 30 HARI",
    "Hourly weather trends":"Tren cuaca per jam",
    "Solar irradiance, temperature, wind, humidity and precipitation · normalized per metric":"Iradiasi surya, suhu, angin, kelembapan, dan presipitasi · dinormalisasi per metrik",
    "31-DAY HOURLY DATA":"DATA PER JAM 31 HARI",
    "Toggle weather chart series":"Tampilkan atau sembunyikan seri grafik cuaca",
    "Select 15-day chart span":"Pilih rentang grafik 15 hari",
    "Previous 15-day span":"Rentang 15 hari sebelumnya",
    "Next 15-day span":"Rentang 15 hari berikutnya",
    "Interactive 30-day hourly weather trend chart. Swipe horizontally to change the 15-day span.":"Grafik tren cuaca per jam 30 hari. Geser horizontal untuk mengganti rentang 15 hari.",
    "Swipe the chart or use the arrows to move between fixed 15-day spans. Toggle each metric to show or hide its colored line.":"Geser grafik atau gunakan tombol panah untuk berpindah antar rentang tetap 15 hari. Pilih setiap metrik untuk menampilkan atau menyembunyikan garis berwarnanya.",
    "15 DAYS BEFORE · TODAY":"15 HARI SEBELUM · HARI INI",
    "7 PAST · TODAY · 7 AHEAD":"7 HARI LALU · HARI INI · 7 HARI KE DEPAN",
    "TODAY · 15 DAYS AHEAD":"HARI INI · 15 HARI KE DEPAN",
    "Select a metric to display":"Pilih metrik untuk ditampilkan",
    "Waiting for hourly weather data":"Menunggu data cuaca per jam",
    "NEXT 24 HOURS":"24 JAM KE DEPAN",
    "24 HOURS":"24 JAM", "0 HOURS":"0 JAM", "HOURS":"JAM",
    "Hourly rain and precipitation forecast":"Prakiraan hujan dan presipitasi per jam",
    "Precipitation chance, expected amounts, conditions, cloud cover and humidity.":"Peluang presipitasi, perkiraan jumlah, kondisi, tutupan awan, dan kelembapan.",
    "HOUR ENDING":"AKHIR JAM", "PRECIPITATION CHANCE":"PELUANG PRESIPITASI",
    "RAIN":"HUJAN", "SHOWERS":"HUJAN LOKAL", "WEATHER CONDITION":"KONDISI CUACA",
    "CLOUD COVER":"TUTUPAN AWAN", "RELATIVE HUMIDITY":"KELEMBAPAN RELATIF",
    "Waiting for hourly forecast data":"Menunggu data prakiraan per jam",
    "Precipitation probability, precipitation, rain and showers describe the hour ending at the listed time. Precipitation is the total (rain + showers + snow); Rain and Showers are its components. Weather code reflects clouds and fog at the listed time, and precipitation during the preceding hour. Cloud cover and relative humidity are measured at the listed time.":"Probabilitas presipitasi, presipitasi, hujan, dan hujan lokal menggambarkan jam yang berakhir pada waktu tersebut. Presipitasi adalah total (hujan + hujan lokal + salju); Rain dan Showers adalah komponennya. Kode cuaca menunjukkan awan dan kabut pada waktu tersebut serta presipitasi selama satu jam sebelumnya. Tutupan awan dan kelembapan relatif diukur pada waktu yang tercantum.",
    "Solar radiation profile":"Profil radiasi surya",
    "Global horizontal and panel-plane irradiance · W/m²":"Iradiasi horizontal dan bidang panel · W/m²",
    "GHI · horizontal":"GHI · horizontal",
    "GTI · 10° south-facing panel":"GTI · panel menghadap selatan 10°",
    "Waiting for hourly solar data":"Menunggu data surya per jam",
    "Daily maximum":"Maksimum harian","Daily minimum":"Minimum harian",
    "Maximum daily chance":"Peluang maksimum harian","Daily total":"Total harian",
    "At 10 m height":"Pada ketinggian 10 m","Local time":"Waktu lokal",
    "WMO condition code":"Kode kondisi WMO","15-DAY DAILY SERIES":"DATA HARIAN 15 HARI",
    "Previous 7 days and next 7 days":"7 hari sebelumnya dan 7 hari berikutnya",
    "Seven archived forecast days, today, and seven forecast days ahead.":"Tujuh hari prakiraan arsip, hari ini, dan tujuh hari prakiraan mendatang.",
    "Archived forecast":"Prakiraan arsip","Today":"Hari ini","Forecast":"Prakiraan",
    "Waiting for a weather location":"Menunggu lokasi cuaca",
    "Apply your coordinates to request the 15-day daily series.":"Terapkan koordinat untuk meminta data harian 15 hari.",
    "The previous seven dates use Open-Meteo's archived forecast data. They are not guaranteed to be measured observations from a local weather station. Forecast availability and accuracy depend on the selected coordinates and model coverage.":"Tujuh tanggal sebelumnya menggunakan data prakiraan arsip Open-Meteo. Data ini bukan pengukuran pasti dari stasiun cuaca lokal. Ketersediaan dan akurasi prakiraan bergantung pada koordinat dan cakupan model.",
    "LOCATION NOT SET":"LOKASI BELUM DIATUR","NOT UPDATED":"BELUM DIPERBARUI",
    "LAST REQUEST FAILED":"PERMINTAAN TERAKHIR GAGAL","RESTORED FROM SD CARD":"DIPULIHKAN DARI KARTU SD",
    "UPDATED":"DIPERBARUI","Set a forecast location":"Atur lokasi prakiraan",
    "Fixed mounting":"Pemasangan tetap","Wp · Fixed mounting":"Wp · Pemasangan tetap",
    "° tilt ·":"° kemiringan ·","-facing · Open-Meteo azimuth":"-menghadap · azimut Open-Meteo","South":"Selatan",
    "Waiting for forecast":"Menunggu prakiraan","PV ENERGY ESTIMATE":"ESTIMASI ENERGI PV",
    "Hourly global horizontal and tilted solar irradiance":"Iradiasi surya horizontal dan bidang miring per jam",
    "WEATHER · OPEN-METEO API":"CUACA · API OPEN-METEO",
    "CONFIGURED IN FIRMWARE":"DIKONFIGURASI DI FIRMWARE","Daily GTI · tilted panel":"GTI harian · panel miring",
    "TODAY · HOURLY":"HARI INI · PER JAM","15 DAYS":"15 HARI",
    "Next 24 hours of hourly rain and weather forecast":"Prakiraan hujan dan cuaca per jam untuk 24 jam ke depan",
    "Each card shows the local hour, weather condition, precipitation probability and expected amounts. Cloud cover and relative humidity are measured at the listed time.":"Setiap kartu menampilkan jam lokal, kondisi cuaca, probabilitas presipitasi, dan perkiraan jumlahnya. Tutupan awan dan kelembapan relatif diukur pada waktu yang tercantum.",
    "The previous seven dates are archived forecasts, not measured weather observations. Daily panel-plane exposure is summed from hourly GTI; the 580 Wp PV energy estimate uses the configured performance ratio (default 100%, an ideal upper reference before system losses). It is not measured battery charging energy.":"Tujuh tanggal sebelumnya merupakan arsip prakiraan, bukan hasil pengukuran cuaca. Paparan pada bidang panel harian dijumlahkan dari GTI per jam; estimasi energi PV 580 Wp menggunakan rasio kinerja yang dikonfigurasi (default 100%, acuan ideal sebelum rugi-rugi sistem). Nilai ini bukan energi pengisian baterai yang diukur.",
    "PREVIOUS":"SEBELUMNYA","TODAY":"HARI INI","FORECAST":"PRAKIRAAN",
    "LOCAL":"LOKAL","rain chance":"peluang hujan","Rain":"Hujan",
    "Estimated gross energy":"Perkiraan energi bruto","unavailable":"tidak tersedia",
    "Unknown condition":"Kondisi tidak diketahui",
    "Clear sky":"Cerah","Mainly clear":"Umumnya cerah","Partly cloudy":"Cerah berawan",
    "Overcast":"Berawan tebal","Fog":"Kabut","Depositing rime fog":"Kabut es",
    "Light drizzle":"Gerimis ringan","Moderate drizzle":"Gerimis sedang","Dense drizzle":"Gerimis lebat",
    "Freezing drizzle":"Gerimis membeku","Dense freezing drizzle":"Gerimis membeku lebat",
    "Slight rain":"Hujan ringan","Moderate rain":"Hujan sedang","Heavy rain":"Hujan lebat",
    "Light freezing rain":"Hujan beku ringan","Heavy freezing rain":"Hujan beku lebat",
    "Slight snow fall":"Salju ringan","Moderate snow fall":"Salju sedang","Heavy snow fall":"Salju lebat",
    "Snow grains":"Butiran salju","Slight rain showers":"Hujan lokal ringan",
    "Moderate rain showers":"Hujan lokal sedang","Violent rain showers":"Hujan lokal sangat lebat",
    "Slight snow showers":"Hujan salju ringan","Heavy snow showers":"Hujan salju lebat",
    "Thunderstorm":"Badai petir","Thunderstorm with slight hail":"Badai petir dengan hujan es ringan",
    "Thunderstorm with heavy hail":"Badai petir dengan hujan es lebat",
    "Sunrise":"Matahari terbit","Sunset":"Matahari terbenam",
    "STALE · SD CACHE":"DATA LAMA · CACHE SD","STALE FORECAST":"PRAKIRAAN LAMA",
    "RESTORED · SD CACHE":"DIPULIHKAN · CACHE SD","FORECAST AVAILABLE":"PRAKIRAAN TERSEDIA",
    "WEATHER API UNAVAILABLE":"API CUACA TIDAK TERSEDIA","REQUEST FAILED":"PERMINTAAN GAGAL",
    "SENDING LOCATION":"MENGIRIM LOKASI",
    "LOCATION ACCEPTED":"LOKASI DITERIMA","Weather location saved. Forecast request queued.":"Lokasi cuaca disimpan. Permintaan prakiraan masuk antrean.",
    "LOCATION REJECTED":"LOKASI DITOLAK","Could not set weather location.":"Tidak dapat mengatur lokasi cuaca.",
    "REFRESH QUEUED":"PEMUTAKHIRAN MASUK ANTREAN",
    "Weather refresh could not be queued.":"Permintaan pemutakhiran cuaca tidak dapat dimasukkan ke antrean.",
    "Enter valid coordinates and an IANA time zone.":"Masukkan koordinat dan zona waktu IANA yang valid.",

    "DEVICE ACCESS":"AKSES PERANGKAT",
    "Sign in to your device":"Masuk ke perangkat",
    "Sign in with your Owner, Co-owner, Admin or Member account to access the device dashboard.":"Masuk dengan akun Owner, Co-owner, Admin, atau Member untuk mengakses dasbor perangkat.",
    "Username":"Nama pengguna","Password":"Kata sandi","Confirm password":"Konfirmasi kata sandi",
    "Sign in":"Masuk","Local account login · HTTP traffic is not encrypted":"Login lokal · lalu lintas HTTP tidak dienkripsi",
    "Keep me signed in for up to 7 days":"Tetap masuk hingga 7 hari",
    "CO-OWNER":"CO-OWNER","Co-owner":"Co-owner","Co-owner account":"Akun Co-owner",
    "New accounts start as Members. Owner can assign Co-owner; Owner and Co-owner can change Member/Admin roles.":"Akun baru dimulai sebagai Member. Owner dapat menetapkan Co-owner; Owner dan Co-owner dapat mengubah peran Member/Admin.",
    "This account will receive Co-owner privileges, including the ability to revoke Owner browser sessions. It cannot change Owner credentials or manage Co-owner access.":"Akun ini akan memperoleh hak Co-owner, termasuk mencabut sesi browser Owner. Akun ini tidak dapat mengubah kredensial Owner atau mengelola akses Co-owner.",
    "This account's role will change from ":"Peran akun ini akan berubah dari ",
    ". All of its existing sessions will be revoked and it must sign in again.":". Semua sesi yang ada akan dicabut dan akun harus masuk kembali.",
    "Your role is not allowed to revoke this account's session.":"Peran Anda tidak diizinkan mencabut sesi akun ini.",
    "Remember me is available only for Owner, Co-owner and Admin accounts. Your credentials are valid; sign in again without checking this option.":"Fitur Ingat saya hanya tersedia untuk akun Owner, Co-owner, dan Admin. Kredensial Anda benar; masuk kembali tanpa mencentang opsi ini.",

    "remember_not_allowed":"Opsi Ingat saya hanya tersedia untuk Owner, Co-owner, dan Admin. Masuk kembali tanpa mencentang opsi tersebut.",
    "session_revoke_forbidden":"Peran Anda tidak diizinkan mencabut sesi akun ini.",
    "Remembered Sessions":"Sesi yang Diingat",
    "Review browsers that can restore sign-in without entering a password.":"Tinjau browser yang dapat memulihkan login tanpa memasukkan kata sandi.",
    "REVOKE ALL REMEMBERED LOGINS":"CABUT SEMUA LOGIN TERSIMPAN",
    "REVOKE ACCOUNT":"CABUT AKUN",
    "REVOKE":"CABUT",
    "Refresh":"Muat ulang",
    "No remembered browser logins are stored.":"Tidak ada login browser yang diingat.",
    "Browser metadata unavailable":"Metadata browser tidak tersedia",
    "Unknown browser":"Browser tidak dikenal",
    "Metadata unavailable":"Metadata tidak tersedia",
    "IP address unavailable":"Alamat IP tidak tersedia",
    "Revoke this remembered browser login? The browser will need to sign in again.":"Cabut login browser yang diingat ini? Browser harus masuk kembali.",
    "Revoke every remembered login for ":"Cabut semua login yang diingat untuk ",
    "? All of that account's remembered browsers will need to sign in again.":"? Semua browser akun tersebut harus masuk kembali.",
    "Revoke all remembered logins on this device? Every remembered browser will need to sign in again.":"Cabut semua login yang diingat pada perangkat ini? Semua browser harus masuk kembali.",
    "Remembered browser login revoked.":"Login browser yang diingat telah dicabut.",
    "Remembered logins revoked for ":"Login yang diingat telah dicabut untuk ",
    "All remembered logins have been revoked.":"Semua login yang diingat telah dicabut.",
    "Added ":"Ditambahkan ",
    "Expires ":"Kedaluwarsa ",
    "No stored creation time":"Waktu pembuatan tidak tersimpan",
    "Persistent access · Owner / Co-owner":"Akses persisten · Owner / Co-owner",
    "This privileged browser session will be remembered for up to 7 days.":"Sesi browser dengan hak istimewa ini akan diingat hingga 7 hari.",
    "Privileged session restored.":"Sesi dengan hak istimewa dipulihkan.",
    "Only the Owner can grant or change Co-owner access.":"Hanya Owner yang dapat memberikan atau mengubah akses Co-owner.",
    "Co-owner access can manage Member and Admin accounts and revoke Owner sessions, but cannot change Owner credentials or Co-owner access.":"Co-owner dapat mengelola akun Member dan Admin serta mencabut sesi Owner, tetapi tidak dapat mengubah kredensial Owner atau akses Co-owner.",
    "Change account role":"Ubah peran akun","UPDATE ROLE":"PERBARUI PERAN",
    "REVOKE SELF":"CABUT SESI SENDIRI","Revoke this session":"Cabut sesi ini",
    "This is your current Owner session. Revoking it will immediately sign you out.":"Ini adalah sesi Owner Anda saat ini. Mencabutnya akan langsung mengeluarkan Anda dari perangkat.",
    "Owner, Co-owner and Admin accounts only. HTTP is not encrypted; use only on a trusted local network.":"Khusus akun Owner, Co-owner, dan Admin. HTTP tidak terenkripsi; gunakan hanya di jaringan lokal tepercaya.",
    "A saved privileged session was found. Waiting for trusted SNTP or DS3231 time and its reserved session slot before restoring access.":"Sesi dengan hak istimewa tersimpan ditemukan. Menunggu waktu SNTP atau DS3231 tepercaya dan slot sesi yang telah disediakan sebelum memulihkan akses.",
    "The device needs trusted time from SNTP or a valid DS3231 clock before it can remember this session. Sign in without the option or synchronize device time first.":"Perangkat memerlukan waktu tepercaya dari SNTP atau DS3231 yang valid untuk mengingat sesi ini. Masuk tanpa opsi tersebut atau sinkronkan waktu perangkat terlebih dahulu.",
    "Persistent sign-in is available to Owner, Co-owner and Admin accounts only.":"Login persisten hanya tersedia untuk akun Owner, Co-owner, dan Admin.",
    "Could not revoke the remembered browser login.":"Tidak dapat mencabut login browser yang diingat.",
    "Could not revoke remembered logins for this account.":"Tidak dapat mencabut login yang diingat untuk akun ini.",
    "Could not revoke all remembered logins.":"Tidak dapat mencabut semua login yang diingat.",
    "Could not load remembered browser sessions.":"Tidak dapat memuat sesi browser yang diingat.",
    "This privileged browser session will be remembered for up to 7 days.":"Sesi browser dengan hak istimewa ini akan diingat hingga 7 hari.",
    "Privileged session restored.":"Sesi dengan hak istimewa dipulihkan.",
    "Owner, Co-owner or Admin access is required to manage accounts.":"Akses Owner, Co-owner, atau Admin diperlukan untuk mengelola akun.",
    "SESSION LIMIT REACHED. Ask the Owner, Co-owner or Admin to revoke an inactive session and try again.":"BATAS SESI TERCAPAI. Minta Owner, Co-owner, atau Admin mencabut sesi yang tidak aktif lalu coba lagi.",
    "BOARD CONTROLLER":"BOARD KENDALI","WORKSPACE":"RUANG KERJA",
    "Home":"Beranda","Charging":"Pengisian","Main Battery":"Baterai Utama",
    "Discharging":"Pengosongan","MCU Battery":"Baterai MCU","File Lists":"Daftar File",
    "Users":"Pengguna","Terminal":"Terminal","English":"Bahasa Inggris","Waiting for device":"Menunggu perangkat",
    "Trying to reach the board":"Mencoba menghubungi board","Settings":"Pengaturan",
    "LOCAL DEVICE INTERFACE":"ANTARMUKA PERANGKAT LOKAL",
    "Device overview":"Ringkasan perangkat","Charging input":"Masukan pengisian",
    "Main battery":"Baterai utama","Power output":"Daya output",
    "Controller supply":"Catu daya pengendali","Storage browser":"Penjelajah penyimpanan",
    "Access sessions":"Akses sesi-sesi","Terminal & logs":"Terminal & log","Device settings":"Pengaturan perangkat",
    "HOME":"BERANDA","CHARGING":"PENGISIAN","MAIN BATTERY":"BATERAI UTAMA",
    "DISCHARGING":"PENGOSONGAN","MCU BATTERY":"BATERAI MCU",
    "FILE LISTS":"DAFTAR BERKAS","USERS":"PENGGUNA","TERMINAL":"TERMINAL","SETTINGS":"PENGATURAN",
    "OFFLINE":"OFFLINE","LOCAL TIME":"WAKTU LOKAL",
    "OVERVIEW / DASHBOARD":"IKHTISAR / DASBOR","Your device at a glance":"Ringkasan perangkat Anda",
    "Monitor your board, connectivity and output from one place.":"Pantau board Anda, konektivitas, dan keluarannya dari satu tempat.",
    "ESP32-S3 CONTROL CENTER":"PUSAT KONTROL ESP32-S3",
    "Powering your":"Menggerakkan","energy insights.":"wawasan energi Anda.",
    "One place for device health, electrical data and board controls.":"Satu tempat untuk kesehatan perangkat, data listrik, dan kontrol board.",
    "LIVE DEVICE":"PERANGKAT LANGSUNG","LOCAL CONTROLLER":"PENGENDALI LOKAL",
    "LIVE CONNECTION":"KONEKSI LANGSUNG","Device status":"Status perangkat","AUTO REFRESH":"PERBARUI OTOMATIS",
    "WI-FI STATION":"STASIUN WI-FI","Not connected":"Tidak terhubung",
    "IP address unavailable":"Alamat IP tidak tersedia","NETWORK LINK":"KONEKSI JARINGAN",
    "Waiting for connection":"Menunggu koneksi","HTTP SERVER":"SERVER HTTP",
    "WAITING":"MENUNGGU","Waiting for Wi-Fi address":"Menunggu alamat Wi-Fi",
    "LISTENING PORT":"MENDENGAR PORT","BOARD OUTPUT":"OUTPUT BOARD","UNKNOWN":"TIDAK DIKETAHUI",
    "OUTPUT MODE":"MODE OUTPUT","ACTIVE HIGH":"AKTIF HIGH",
    "HARDWARE CONTROL":"KONTROL PERANGKAT KERAS","Contactor + LED output":"Output Kontaktor + LED",
    "DEVICE LINK":"KONEKSI PERANGKAT","Output unavailable":"Output tidak tersedia",
    "Connect to the ESP32-S3 web server to send an output command.":"Hubungkan ke server web ESP32-S3 untuk mengirim perintah output.",
    "TURN ON":"NYALAKAN","TURN OFF":"MATIKAN","Waiting for device API.":"Menunggu API perangkat.",
    "GPIO output resets to":"Output GPIO akan kembali","after the board reboots.":"setelah board dimulai ulang.",
    "SYSTEM HEALTH":"KESEHATAN SISTEM","Connected components":"Komponen terhubung",
    "Details":"Detail","Wi-Fi STA":"Wi-Fi STA","Network connectivity":"Konektivitas jaringan",
    "HTTP server":"Server HTTP","Browser interface":"Antarmuka peramban",
    "Clock ·":"Jam ·","Time unavailable":"Waktu tidak tersedia",
    "Controller rail monitor":"Monitor jalur daya pengendali","AC output monitor":"Monitor output AC",
    "DC battery monitor":"Monitor baterai DC","Internal silicon temperature":"Suhu internal chip",
    "Configuration partition":"Partisi konfigurasi","SPI3 · FAT filesystem":"SPI3 · sistem berkas FAT",
    "Reserved 8 MiB partition":"Partisi 8 MiB yang dicadangkan",
    "ENERGY MONITORING":"PEMANTAUAN ENERGI","Measurement overview":"Ikhtisar pengukuran",
    "WAITING FOR SNAPSHOT":"MENUNGGU SNAPSHOT","MAIN BATTERY VOLTAGE":"TEGANGAN BATERAI UTAMA",
    "PZEM-017 live snapshot":"Snapshot langsung PZEM-017","CHARGING POWER":"DAYA PENGISIAN",
    "No charging-input source configured":"Sumber masukan pengisian belum dikonfigurasi",
    "OUTPUT POWER":"DAYA OUTPUT","PZEM-004T live snapshot":"Snapshot langsung PZEM-004T",
    "MCU BATTERY":"BATERAI MCU","INA226 bus voltage":"Tegangan bus INA226",
    "RTC TEMPERATURE":"SUHU RTC","DS3231 sensor":"Sensor DS3231","MCU DIE TEMPERATURE":"SUHU CHIP MCU",
    "ESP32-S3 internal sensor":"Sensor internal ESP32-S3","DS18B20 TEMPERATURE":"SUHU DS18B20",
    "External 1-Wire probe":"Probe 1-Wire eksternal","External 1-Wire temperature probe":"Probe suhu 1-Wire eksternal",
    "SYSTEM RESOURCES":"SUMBER DAYA SISTEM",
    "System monitor":"Monitor sistem","CORE RESOURCE SNAPSHOT":"SNAPSHOT SUMBER DAYA INTI",
    "INTERNAL DMA HEAP · FREE":"HEAP DMA INTERNAL · BEBAS",
    "INTERNAL SRAM HEAP · FREE":"HEAP SRAM INTERNAL · BEBAS","Largest block":"Blok terbesar",
    "minimum free":"bebas minimum",
    "· total":"· total","EXTERNAL PSRAM HEAP · FREE":"HEAP PSRAM EKSTERNAL · BEBAS",
    "NVS FLASH · ENTRIES USED":"NVS FLASH · ENTRI TERPAKAI","Available":"Tersedia",
    "· partition":"· partisi","SD CARD STORAGE":"PENYIMPANAN KARTU SD",
    "Waiting":"Menunggu","Capacity unavailable until mounted":"Kapasitas tidak tersedia sebelum dipasang",
    "LITTLEFS STORAGE":"PENYIMPANAN LITTLEFS","INTERNAL FLASH":"FLASH INTERNAL",
    "Internal flash":"Flash internal","Internal flash is mounted":"Flash internal terpasang",
    "LittleFS Flash":"Flash LittleFS","Reserved":"Dicadangkan",
    "Partition capacity unavailable":"Kapasitas partisi tidak tersedia",
    "SYSTEM UPTIME":"WAKTU AKTIF SISTEM","Since last reset":"Sejak reset terakhir",
    "Memory values describe allocatable heaps, not total physical memory. NVS usage is tracked in entries; reserved partition size is shown separately.":"Nilai memori menunjukkan heap yang dapat dialokasikan, bukan total memori fisik. Penggunaan NVS dihitung berdasarkan entri; ukuran partisi cadangan ditampilkan terpisah.",
    "LOCAL NETWORK CONTROL ·":"KONTROL JARINGAN LOKAL ·","ENERGY FLOW / INPUT":"ALIRAN ENERGI / MASUK",
    "Live electrical input and energy accumulation.":"Masukan listrik dan akumulasi energi langsung.",
    "SOURCE NOT EXPOSED":"SUMBER BELUM TERSEDIA","VOLTAGE":"TEGANGAN",
    "Input voltage":"Tegangan masukan","CURRENT":"ARUS","Input current":"Arus masukan",
    "POWER":"DAYA","Instantaneous power":"Daya sesaat","ENERGY":"ENERGI",
    "Accumulated energy":"Energi terakumulasi","HISTORY":"RIWAYAT",
    "Power collected (W)":"Daya yang diterima (W)","Charging power":"Daya pengisian",
    "Discharging power":"Daya pengosongan","NO SAMPLES":"BELUM ADA SAMPEL",
    "Waiting for telemetry":"Menunggu telemetri",
    "No charging-input source is currently included in the published sensor snapshot.":"Saat ini tidak ada sumber masukan pengisian dalam snapshot sensor yang dipublikasikan.",
    "No dedicated charging-input sensor is configured in the current firmware snapshot. The PZEM-017 battery meter is shown on Main Battery and is not assumed to be a separate charger measurement.":"Sensor khusus masukan pengisian belum dikonfigurasi pada firmware saat ini. Pengukur baterai PZEM-017 ditampilkan pada halaman Baterai Utama dan tidak dianggap sebagai pengukuran pengisi daya terpisah.",
    "CHARGING INPUT":"MASUKAN PENGISIAN","ENERGY STORAGE / BATTERY 01":"PENYIMPANAN ENERGI / BATERAI 01",
    "Voltage, current, power and stored energy.":"Tegangan, arus, daya, dan energi tersimpan.",
    "WAITING FOR SENSOR":"MENUNGGU SENSOR","SOC NOT INITIALIZED":"SOC BELUM DIINISIALISASI",
    "MAIN ENERGY STORAGE":"PENYIMPANAN ENERGI UTAMA","Waiting for PZEM-017":"Menunggu PZEM-017","80 Ah CAPACITY · SOC INITIALIZATION REQUIRED":"KAPASITAS 80 Ah · PERLU INISIALISASI SOC","CHEMISTRY":"KIMIA BATERAI","24V LiFePO4":"LiFePO4 24V",
    "Rated capacity is configured as 80 Ah (80,000 mAh). State of charge remains unavailable until a trusted initial SOC or validated pack-specific OCV/SOC curve is supplied.":"Kapasitas terukur dikonfigurasi sebesar 80 Ah (80.000 mAh). Persentase kapasitas baterai belum tersedia sampai SOC awal yang tepercaya atau kurva OCV/SOC khusus baterai yang tervalidasi disediakan.",
    "BATTERY VOLTAGE":"TEGANGAN BATERAI","CAPACITY":"KAPASITAS",
    "ALARM":"ALARM","Battery voltage":"Tegangan baterai","Battery current":"Arus baterai",
    "Battery power":"Daya baterai","Stored energy":"Energi tersimpan","RECENT SAMPLES":"SAMPEL TERBARU",
    "Battery voltage history":"Riwayat tegangan baterai",
    "SAVED HISTORY":"RIWAYAT TERSIMPAN","DATE":"TANGGAL","MISSING DATA":"DATA HILANG","Unavailable / gaps":"Tidak tersedia / jeda","Zero-fill":"Isi dengan nol","LOAD HISTORY":"MUAT RIWAYAT","VALID":"VALID","ROWS":"BARIS","ZERO-FILLED":"DIISI NOL","NO CSV FILE":"FILE CSV TIDAK ADA","NO HISTORY":"TIDAK ADA RIWAYAT","HISTORY UNAVAILABLE":"RIWAYAT TIDAK TERSEDIA","No telemetry history":"Riwayat telemetri tidak tersedia","One valid sample":"Satu sampel valid","No valid samples":"Tidak ada sampel valid","1 VALID SAMPLE":"1 SAMPEL VALID","NO VALID SAMPLES":"TIDAK ADA SAMPEL VALID","No readable electrical.csv history exists for the selected date.":"Riwayat electrical.csv yang dapat dibaca tidak tersedia untuk tanggal yang dipilih.","Unavailable measurements remain gaps; choose Zero-fill only when zero is an intentional assumption.":"Pengukuran yang tidak tersedia tetap menjadi jeda; pilih Isi dengan nol hanya bila nol memang diasumsikan.","PZEM-017 voltage (V) · stored on the SD card":"Tegangan PZEM-017 (V) · tersimpan di kartu SD",
    "COLLECTING":"MENGUMPULKAN","Waiting for saved battery-voltage history":"Menunggu riwayat tegangan baterai tersimpan",
    "History is read from the selected day's electrical.csv. Rated capacity is 80 Ah; SOC initialization is still required before a percentage can be calculated.":"Riwayat dibaca dari electrical.csv pada tanggal yang dipilih. Kapasitas terukur adalah 80 Ah; SOC tetap perlu diinisialisasi sebelum persentase dapat dihitung.",
    "MAIN BATTERY · PZEM-017":"BATERAI UTAMA · PZEM-017",
    "ENERGY FLOW / OUTPUT":"ALIRAN ENERGI / KELUAR",
    "Output electrical characteristics and connected load.":"Karakteristik output listrik dan beban terhubung.",
    "Output voltage":"Tegangan output","Load current":"Arus beban","Active power":"Daya aktif",
    "FREQUENCY":"FREKUENSI","Line frequency":"Frekuensi jaringan","POWER FACTOR":"FAKTOR DAYA",
    "Load power factor":"Faktor daya beban","Delivered energy":"Energi tersalurkan",
    "Meter alarm:":"Alarm meter:","Waiting for PZEM-004T":"Menunggu PZEM-004T",
    "Power delivered (W)":"Daya yang disalurkan (W)","Waiting for saved output-power history":"Menunggu riwayat daya output tersimpan",
    "Unavailable intervals remain gaps unless Zero-fill is selected in the history controls.":"Interval yang tidak tersedia tetap menjadi jeda kecuali Isi dengan nol dipilih pada kontrol riwayat.","PZEM-004T power delivered (W) · SD card":"Daya yang disalurkan PZEM-004T (W) · kartu SD",
    "OUTPUT LOAD · PZEM-004T":"BEBAN OUTPUT · PZEM-004T",
    "CONTROLLER / AUXILIARY POWER":"DAYA PENGENDALI / TAMBAHAN",
    "Monitor the controller supply and auxiliary battery.":"Pantau catu daya pengendali dan baterai tambahan.",
    "ESP32-S3 POWER RAIL":"JALUR DAYA ESP32-S3","Live supply measurements":"Pengukuran catu daya langsung",
    "Live INA226 measurements are read from the shared Core 0 sensor snapshot.":"Pengukuran INA226 langsung dibaca dari snapshot sensor bersama Core 0.",
    "MONITOR":"MONITOR","DIE TEMP":"SUHU CHIP","Supply voltage":"Tegangan catu daya",
    "Rail current":"Arus jalur","Supply power":"Daya catu daya","SHUNT VOLTAGE":"TEGANGAN SHUNT",
    "INA226 shunt voltage":"Tegangan shunt INA226","MCU rail power history":"Riwayat daya jalur MCU",
    "INA226 power (W) · SD card":"Daya INA226 (W) · kartu SD",
    "Waiting for saved rail-power history":"Menunggu riwayat daya jalur tersimpan",
    "Unavailable intervals remain gaps unless Zero-fill is selected in the history controls.":"Interval yang tidak tersedia tetap menjadi jeda kecuali Isi dengan nol dipilih pada kontrol riwayat.",
    "MCU BATTERY · INA226":"BATERAI MCU · INA226",
    "STORAGE / BROWSER":"PENYIMPANAN / PERAMBAN",
    "DIAGNOSTICS / LIVE OUTPUT":"DIAGNOSTIK / OUTPUT LANGSUNG",
    "Inspect application logs and run the device's existing diagnostic commands.":"Periksa log aplikasi dan jalankan perintah diagnostik perangkat yang tersedia.",
    "APPLICATION LOG STREAM":"ALIRAN LOG APLIKASI","Live ESP-IDF logs":"Log ESP-IDF langsung",
    "ESP_LOGI/W/E only · RAM buffer · not persistent":"Hanya ESP_LOGI/W/E · buffer RAM · tidak persisten",
    "Pause":"Jeda","Resume":"Lanjutkan","Clear view":"Bersihkan tampilan","Clear terminal":"Bersihkan terminal","PRIVILEGE ONLY":"KHUSUS HAK AKSES",
    "Log severity filter":"Filter tingkat log","Waiting for log entries…":"Menunggu entri log…",
    "Application logs will appear here once the board is running.":"Log aplikasi akan muncul di sini setelah board berjalan.",
    "DEVICE COMMAND CONSOLE":"KONSOL PERINTAH PERANGKAT",
    "Run a diagnostic command":"Jalankan perintah diagnostik",
    "Uses the existing Core 0 / Core 1 device command handlers. USB Serial/JTAG remains available.":"Menggunakan handler perintah perangkat Core 0 / Core 1 yang sudah ada. USB Serial/JTAG tetap tersedia.",
    "Only the existing device commands are accepted. No general-purpose shell is exposed.":"Hanya perintah perangkat yang sudah tersedia yang diterima. Tidak ada shell umum yang dibuka.",
    "CONNECTING TO LOG STREAM":"MENGHUBUNGKAN ALIRAN LOG",
    "LIVE LOG CAPTURE":"PENANGKAPAN LOG LANGSUNG",
    "LOG BUFFER OVERRUN · OLDER ENTRIES LOST":"BUFFER LOG PENUH · ENTRI LAMA HILANG",
    "DEVICE RESTART DETECTED · SYNCING LOGS":"PERANGKAT DIMULAI ULANG · MENYINKRONKAN LOG",
    "Device restarted · loading new log stream…":"Perangkat dimulai ulang · memuat aliran log baru…",
    "LOG STREAM UNAVAILABLE":"ALIRAN LOG TIDAK TERSEDIA",
    "No entries match this severity filter.":"Tidak ada entri sesuai filter tingkat ini.",
    "Log stream unavailable":"Aliran log tidak tersedia",
    "Browser command worker is not enabled.":"Worker perintah browser belum diaktifkan.",
    "Command is already running.":"Perintah lain masih berjalan.",
    "Command result is no longer available.":"Hasil perintah tidak lagi tersedia.",
    "Command output was truncated.":"Output perintah dipotong.",
    "Browse files and directories available on the board.":"Jelajahi berkas dan direktori yang tersedia pada board.",
    "CHECKING STORAGE":"MEMERIKSA PENYIMPANAN","DEVICE STORAGE":"PENYIMPANAN PERANGKAT",
    "Checking storage":"Memeriksa penyimpanan",
    "Browse the SD card and inspect NVS Flash with privileged account access.":"Jelajahi kartu SD dan periksa NVS Flash dengan akun berhak istimewa.",
    "SD CARD":"KARTU SD","SD Card":"Kartu SD","NVS FLASH":"NVS FLASH",
    "Browse the SD card, internal flash and protected NVS entries.":"Jelajahi kartu SD, flash internal, dan entri NVS yang terlindungi.",
    "Browse SD Card and Internal Flash; inspect protected NVS entries with privileged access.":"Jelajahi Kartu SD dan Flash Internal; periksa entri NVS terlindungi dengan akses administrator.",
    "Choose SD Card, Internal Flash or NVS Flash to browse device storage.":"Pilih Kartu SD, Flash Internal, atau NVS Flash untuk menjelajahi penyimpanan perangkat.",
    "SD CARD · INTERNAL FLASH · NVS FLASH · ADMIN STORAGE TOOLS":"KARTU SD · FLASH INTERNAL · NVS FLASH · ALAT PENYIMPANAN ADMIN",
    "ADMIN":"ADMIN",
    "Go to parent directory":"Buka direktori induk","Refresh ↻":"Muat ulang ↻","NAME":"NAMA","TYPE":"JENIS","SIZE":"UKURAN",
    "UPLOAD":"UNGGAH","Uploading…":"Mengunggah…",
    "New Folder":"Folder Baru","Upload":"Unggah","Download":"Unduh",
    "DELETE":"HAPUS","Refresh":"Muat ulang",
    "Download (":"Unduh (","DELETE (":"HAPUS (",
    "Folder name":"Nama folder","Folder created.":"Folder berhasil dibuat.",
    "Enter one folder name without slashes.":"Masukkan satu nama folder tanpa garis miring.",
    "Delete selected items? Files are permanently removed. Folders must be empty.":"Hapus item yang dipilih? Berkas akan dihapus permanen. Folder harus kosong.",
    "Deleted ":"Berhasil menghapus "," item(s).":" item.",
    " items could not be deleted. Non-empty folders are kept.":" item gagal dihapus. Folder yang tidak kosong tetap disimpan.",
    "Could not create that folder.":"Folder tidak dapat dibuat.",
    "Started downloading ":"Memulai unduhan "," file(s).":" berkas.",
    "Select one or more files to download.":"Pilih satu atau beberapa berkas untuk diunduh.",
    "Download selected files":"Unduh berkas yang dipilih",
    "Files larger than 8 MiB cannot be uploaded.":"Berkas lebih besar dari 8 MiB tidak dapat diunggah.",
    "A file with that name already exists. Rename it on your computer and retry.":"Berkas dengan nama tersebut sudah ada. Ubah namanya di komputer lalu coba lagi.",
    "The selected SD-card directory is no longer available.":"Direktori Kartu SD yang dipilih tidak lagi tersedia.",
    "The file name or SD-card path is not valid.":"Nama berkas atau jalur Kartu SD tidak valid.",
    "The upload request was rejected by the origin check.":"Permintaan unggah ditolak oleh pemeriksaan asal.",
    "The file could not be uploaded. Check the SD card and try again.":"Berkas gagal diunggah. Periksa Kartu SD lalu coba lagi.",
    "Waiting for storage data":"Menunggu data penyimpanan",
    "Choose SD Card or NVS Flash to browse device storage.":"Pilih Kartu SD atau NVS Flash untuk menjelajahi penyimpanan perangkat.",
    "FILE PREVIEW":"PRATINJAU BERKAS","File details":"Detail berkas",
    "DOWNLOAD":"UNDUH","SD CARD · READ ONLY":"KARTU SD · HANYA BACA",
    "This file is larger than the 64 KiB preview limit. Download the original file to inspect it.":"Berkas ini melebihi batas pratinjau 64 KiB. Unduh berkas asli untuk memeriksanya.",
    "READ ONLY · NO FILE CHANGES":"HANYA BACA · BERKAS TIDAK DIUBAH",
    "CLOSE":"TUTUP","SD CARD · NVS FLASH · ADMIN STORAGE TOOLS":"KARTU SD · NVS FLASH · ALAT PENYIMPANAN ADMIN",
    "Browse the mounted SD card. Administrators can upload files, create folders, and delete files or empty folders.":"Jelajahi kartu SD yang terpasang. Administrator dapat mengunggah berkas, membuat folder, dan menghapus berkas atau folder kosong.",
    "ACCESS / SESSIONS":"AKSES / SESI","Web Clients":"Klien Web",
    "See visitors who contacted the HTTP server and identify authenticated sessions.":"Lihat pengunjung yang menghubungi server HTTP dan identifikasi sesi terautentikasi.",
    "LOCAL AUTHENTICATION":"AUTENTIKASI LOKAL","SIGNED-IN ACCOUNT":"AKUN YANG MASUK",
    "Signed in":"Sudah masuk","Your account provides access to the device dashboard.":"Akun Anda memberikan akses ke dasbor perangkat.",
    "ACCOUNT MANAGEMENT":"MANAJEMEN AKUN","Registered user accounts":"Akun pengguna terdaftar",
    "Create accounts for additional dashboard users.":"Buat akun untuk pengguna dasbor tambahan.",
    "ACCOUNT":"AKUN","USERNAME":"NAMA PENGGUNA","PASSWORD":"KATA SANDI",
    "Owner":"Pemilik","Owner account":"Akun Pemilik","Owner account updated successfully.":"Akun Pemilik berhasil diperbarui.",
    "NVS FLASH PIN":"PIN NVS FLASH","Set or change the touchscreen NVS PIN":"Atur atau ubah PIN NVS pada layar sentuh",
    "Owner and Co-owner only · Six digits · This is separate from your account password. Admins can still inspect NVS from the web dashboard.":"Khusus Owner dan Co-owner · Enam digit · Terpisah dari kata sandi akun. Admin tetap dapat memeriksa NVS melalui dasbor web.",
    "NEW SIX-DIGIT PIN":"PIN BARU ENAM DIGIT","CONFIRM PIN":"KONFIRMASI PIN",
    "The NVS PIN is stored as a salted PBKDF2 verifier.":"PIN NVS disimpan sebagai verifier PBKDF2 dengan salt.",
    "NVS PIN updated. The touchscreen NVS Flash lock now uses this PIN.":"PIN NVS diperbarui. Kunci NVS Flash pada layar sentuh sekarang menggunakan PIN ini.",
    "NVS PIN updated.":"PIN NVS diperbarui.","UPDATE NVS PIN":"PERBARUI PIN NVS",
    "Sign in with your Owner, Co-owner, Admin or Member account.":"Masuk dengan akun Owner, Co-owner, Admin, atau Member Anda.",
    "Admin":"Admin",
    "Admin account":"Akun Admin","Member":"Anggota","Member account":"Akun Anggota",
    "ROLE":"PERAN","Promote to Admin":"Promosikan ke Admin",
    "Demote to Member":"Turunkan ke Anggota","Promote account":"Promosikan akun",
    "Demote account":"Turunkan akun","PROMOTE":"PROMOSIKAN","DEMOTE":"TURUNKAN",
    "Promote member to Admin?":"Promosikan anggota ini menjadi Admin?",
    "Demote Admin to Member?":"Turunkan Admin ini menjadi Anggota?",
    "This account will gain administrator privileges. Its existing sessions will be revoked and it must sign in again.":"Akun ini akan memperoleh hak administrator. Semua sesi yang ada akan dicabut dan pengguna harus masuk kembali.",
    "This account will lose administrator privileges. Its existing sessions will be revoked and it must sign in again.":"Akun ini akan kehilangan hak administrator. Semua sesi yang ada akan dicabut dan pengguna harus masuk kembali.",
    "Delete account?":"Hapus akun?","This account will be permanently removed. All active sessions will be revoked. This action cannot be undone.":"Akun ini akan dihapus secara permanen. Semua sesi aktif akan dicabut. Tindakan ini tidak dapat dibatalkan.",
    "Are you sure you want to permanently delete this account?":"Yakin ingin menghapus akun ini secara permanen?",
    "All active sessions will be revoked. This cannot be undone.":"Semua sesi aktif akan dicabut. Tindakan ini tidak dapat dibatalkan.",
    "Role updated successfully.":"Peran akun berhasil diperbarui.",
    "Could not update the account role.":"Tidak dapat memperbarui peran akun.",
    "OWNER ONLY":"KHUSUS PEMILIK","UPDATE OWNER ACCOUNT":"PERBARUI AKUN PEMILIK",
    "OWNER USERNAME":"NAMA PENGGUNA PEMILIK","DELETE ACCOUNT":"HAPUS AKUN",
    "DELETING…":"MENGHAPUS…","UPDATING…":"MEMPERBARUI…",
    "Only the Owner or Co-owner can change Member/Admin roles; only Owner can grant Co-owner.":"Hanya Pemilik yang dapat mengubah peran akun.",
    "Only the Owner can manage Co-owner accounts.":"Hanya Owner yang dapat mengelola akun Co-owner.",
    "Only the Owner can change these credentials.":"Hanya Pemilik yang dapat mengubah kredensial ini.",
    "Use Owner Credentials to change the Owner password.":"Gunakan Kredensial Pemilik untuk mengubah kata sandi Pemilik.",
    "The protected Owner account cannot be deleted.":"Akun Pemilik yang dilindungi tidak dapat dihapus.",
    "Owner credentials updated.":"Kredensial Pemilik diperbarui.",
    "Change account password":"Ubah kata sandi akun",
    "New accounts start as Members. Owner can assign Co-owner; Owner and Co-owner can change Member/Admin roles.":"Akun baru dibuat sebagai Anggota. Hanya Pemilik yang dapat mempromosikannya menjadi Admin.",
    "Rename the Owner or change its password":"Ganti nama Pemilik atau kata sandinya",
    "OWNER CREDENTIALS":"KREDENSIAL PEMILIK",
    "OWNER USERNAME":"NAMA PENGGUNA PEMILIK",
    "Create Owner account":"Buat akun Pemilik",
    "OWNER":"PEMILIK","ADMIN":"ADMIN","MEMBER":"ANGGOTA",
    "CONFIRM PASSWORD":"KONFIRMASI KATA SANDI",
    "3–32 characters for username · 12–128 for password":"Nama pengguna 3–32 karakter · kata sandi 12–128 karakter",
    "CREATE USER":"BUAT PENGGUNA","Loading accounts…":"Memuat akun…",
    "ADMINISTRATOR CREDENTIALS":"KREDENSIAL PEMILIK",
    "Rename administrator or change its password":"Ganti nama Pemilik atau kata sandinya",
    "Leave both password fields blank to keep the current password.":"Kosongkan kedua kolom kata sandi untuk mempertahankan kata sandi saat ini.",
    "ADMIN USERNAME":"NAMA PENGGUNA ADMIN","NEW PASSWORD (OPTIONAL)":"KATA SANDI BARU (OPSIONAL)",
    "CONFIRM NEW PASSWORD":"KONFIRMASI KATA SANDI BARU",
    "UPDATE ADMIN ACCOUNT":"PERBARUI AKUN PEMILIK","CHANGE PASSWORD":"UBAH KATA SANDI",
    "DELETE USER":"HAPUS PENGGUNA","UPDATING…":"MEMPERBARUI…",
    "Username: 3–32 characters · Password: 12–128 characters":"Nama pengguna: 3–32 karakter · Kata sandi: 12–128 karakter",
    "12–128 CHARACTERS · SESSIONS REVOKED":"12–128 KARAKTER · SESI DICABUT",
    "Change member password":"Ubah kata sandi anggota",
    "Update the password for":"Perbarui kata sandi untuk",
    "All active sessions for this account will be revoked.":"Semua sesi aktif akun ini akan dicabut.",
    "UPDATE PASSWORD":"PERBARUI KATA SANDI","CANCEL":"BATAL",
    "Close password dialog":"Tutup dialog kata sandi",
    "HTTP CLIENT MONITOR":"MONITOR KLIEN HTTP","Recently observed clients":"Klien yang baru terdeteksi",
    "Nudge visitor":"Kirim pengingat ke pengunjung","Revoke client session":"Cabut sesi klien",
    "Send a short sound cue to the selected visitor's login page.":"Kirim isyarat suara singkat ke halaman login pengunjung yang dipilih.",
    "Revoke access for this browser session? The client will need to sign in again.":"Cabut akses sesi peramban ini? Klien harus masuk kembali.",
    "VISITOR LOGIN PAGE ONLY":"KHUSUS HALAMAN LOGIN PENGUNJUNG",
    "SESSION ACCESS":"AKSES SESI","NOTIFY":"BERI NOTIFIKASI","REVOKE SESSION":"CABUT SESI",
    "REVOKE":"CABUT","CHANGE":"UBAH","DELETE":"HAPUS",
    "VISITOR NOTIFIED":"PENGUNJUNG DIBERI NOTIFIKASI","SESSION REVOKED":"SESI DICABUT",
    "The visitor is no longer active. Refresh the client list.":"Pengunjung tidak lagi aktif. Muatkan ulang daftar klien.",
    "The selected browser session has been revoked.":"Sesi peramban yang dipilih telah dicabut.",
    "The visitor's browser may need one user interaction before sound can play.":"Peramban pengunjung mungkin memerlukan satu interaksi pengguna sebelum suara dapat diputar.",
    "Sending visitor notification…":"Mengirim notifikasi ke pengunjung…",
    "Revoking browser session…":"Mencabut sesi peramban…",
    "A sound cue was queued for the visitor's login page.":"Isyarat suara telah dimasukkan ke antrean halaman login pengunjung.",
    "NOTIFICATION SENT":"NOTIFIKASI TERKIRIM","ACCESS REVOKED":"AKSES DICABUT",
    "Visitor notified.":"Pengunjung telah diberi notifikasi.",
    "Client session revoked.":"Sesi klien telah dicabut.",
    "CLIENTS":"KLIEN","Waiting for web requests…":"Menunggu permintaan web…",
    "Authenticated accounts are listed separately, even when they share an IP address and browser family. Unauthenticated visitors are grouped by IP and browser. Active means seen within 60 seconds; records expire after 10 minutes.":"Akun terautentikasi ditampilkan terpisah meskipun menggunakan alamat IP dan jenis peramban yang sama. Pengunjung tanpa autentikasi dikelompokkan berdasarkan IP dan peramban. Aktif berarti terlihat dalam 60 detik; catatan kedaluwarsa setelah 10 menit.",
    "ACCOUNT SECURITY":"KEAMANAN AKUN","Current session":"Sesi saat ini","Account":"Akun",
    "Role":"Peran","User":"Pengguna","Session":"Sesi",
    "HttpOnly session cookie · 8-hour sliding expiry":"Cookie sesi HttpOnly · masa berlaku bergulir 8 jam",
    "Credential storage":"Penyimpanan kredensial",
    "Salted PBKDF2-SHA256 verifier in NVS":"Verifikator PBKDF2-SHA256 bersalt di NVS",
    "SIGN OUT":"KELUAR","ACCESS CONTROL":"KONTROL AKSES",
    "Client records identify an IP address and browser family, not a guaranteed physical device. Multiple devices behind the same router may share one IP address. Authenticated entries display their account name and role.":"Catatan klien mengidentifikasi alamat IP dan jenis peramban, bukan perangkat fisik tertentu. Beberapa perangkat di balik router yang sama dapat berbagi satu alamat IP. Entri terautentikasi menampilkan nama akun dan perannya.",
    "PREFERENCES / DEVICE":"PREFERENSI / PERANGKAT","Interface preferences and current device connection details.":"Preferensi antarmuka dan detail koneksi perangkat saat ini.",
    "CHECKING LINK":"MEMERIKSA KONEKSI","CHECKING":"MEMERIKSA","LANGUAGE":"BAHASA","Interface language":"Bahasa antarmuka",
    "Choose the language used by this browser. The selection is saved on this browser.":"Pilih bahasa yang digunakan peramban ini. Pilihan disimpan pada peramban ini.",
    "Display in English":"Tampilkan dalam Bahasa Inggris","Tampilan Bahasa Indonesia":"Tampilan Bahasa Indonesia",
    "APPEARANCE":"TAMPILAN","Interface theme":"Tema antarmuka",
    "Choose a palette for this browser. Your selection is stored locally on this device.":"Pilih palet warna untuk peramban ini. Pilihan disimpan secara lokal pada perangkat ini.",
    "Dark":"Gelap","Deep navy":"Biru navy gelap","Light":"Terang","Soft neutral":"Netral lembut",
    "NETWORK":"JARINGAN","Wi-Fi station":"Stasiun Wi-Fi","Connection":"Koneksi",
    "Unknown":"Tidak diketahui","Network name":"Nama jaringan","IPv4 address":"Alamat IPv4",
    "Manage Wi-Fi credentials from the device's existing display configuration panel.":"Kelola kredensial Wi-Fi dari panel konfigurasi layar perangkat.",
    "LOCAL WEB SERVICE":"LAYANAN WEB LOKAL","Server status":"Status server",
    "Listen port":"Port dengar","Board output":"Output board","GPIO":"GPIO",
    "SECURITY":"KEAMANAN","Local network access":"Akses jaringan lokal",
    "Device APIs require an authenticated privileged session. This HTTP connection does not encrypt passwords, session cookies, sensor data or control requests.":"API perangkat memerlukan sesi administrator terautentikasi. Koneksi HTTP ini tidak mengenkripsi kata sandi, cookie sesi, data sensor, atau permintaan kontrol.",
    "Trusted LAN only":"Hanya LAN tepercaya",
    "Use this prototype only on a trusted local network. Do not use public Wi-Fi or expose this HTTP service to the internet. HTTPS is planned for a future domain-based version.":"Gunakan prototipe ini hanya pada jaringan lokal tepercaya. Jangan gunakan Wi-Fi publik atau membuka layanan HTTP ini ke internet. HTTPS direncanakan untuk versi berbasis domain mendatang.",
    "INTERFACE SETTINGS":"PENGATURAN ANTARMUKA",
    "Device unavailable":"Perangkat tidak tersedia","API not responding":"API tidak merespons",
    "Web server not reachable":"Server web tidak dapat dijangkau",
    "The ESP32-S3 API is not reachable. This browser can still preview the interface.":"API ESP32-S3 tidak dapat dijangkau. Peramban ini tetap dapat menampilkan pratinjau antarmuka.",
    "Preview mode — connect to the board to control GPIO.":"Mode pratinjau — hubungkan ke board untuk mengontrol GPIO.",
    "DEVICE ONLINE":"PERANGKAT ONLINE","WI-FI CONNECTED":"WI-FI TERHUBUNG",
    "BOARD / 01":"BOARD / 01","SD Card":"Kartu SD","CHECKING":"MEMERIKSA",
    "DEVICE LINKED":"PERANGKAT TERHUBUNG","Device online":"Perangkat online",
    "Device connected":"Perangkat terhubung","HTTP interface active":"Antarmuka HTTP aktif",
    "Waiting for server":"Menunggu server","Station connected":"Stasiun terhubung",
    "HTTP interface listening":"Antarmuka HTTP mendengarkan",
    "DEVICE LINK ACTIVE":"KONEKSI PERANGKAT AKTIF","DEVICE LINK":"KONEKSI PERANGKAT",
    "ON":"NYALA","OFF":"MATI","OUTPUT ON":"OUTPUT NYALA","OUTPUT OFF":"OUTPUT MATI",
    "Output is active":"Output aktif","Output is inactive":"Output tidak aktif",
    "Synced with the ESP32-S3.":"Tersinkron dengan ESP32-S3.",
    "Output command failed. Check the connection.":"Perintah output gagal. Periksa koneksi.",
    "Sending command to GPIO…":"Mengirim perintah ke GPIO…",
    "GPIO output switched ON.":"Output GPIO dinyalakan.","GPIO output switched OFF.":"Output GPIO dimatikan.",
    "LIVE SNAPSHOT":"SNAPSHOT LANGSUNG","COLLECTING":"MENGUMPULKAN",
    "No files or folders were found in this SD-card directory.":"Tidak ada berkas atau folder pada direktori kartu SD ini.",
    "This directory is empty":"Direktori ini kosong","SD card is mounted":"Kartu SD terpasang",
    "SD-card support is disabled":"Dukungan kartu SD dinonaktifkan",
    "SD card is not mounted":"Kartu SD belum dipasang","Storage listing unavailable":"Daftar penyimpanan tidak tersedia",
    "NVS Flash is unavailable":"NVS Flash tidak tersedia","NVS Flash is available":"NVS Flash tersedia",
    "The authenticated privileged session could not read the default NVS partition.":"Sesi dengan hak istimewa tidak dapat membaca partisi NVS bawaan.",
    "The browser only reads the existing SD-card mount; it does not mount or format the card.":"Peramban hanya membaca kartu SD yang sudah terpasang; peramban tidak memasang atau memformat kartu.",
    "CLIENT":"KLIEN","Active":"Aktif","Inactive":"Tidak aktif",
    "Administrator":"Administrator","Administrator account":"Akun administrator",
    "User account":"Akun pengguna","Visitor":"Pengunjung","Unknown IP":"IP tidak diketahui",
    "Unknown browser":"Peramban tidak diketahui","Could not load the registered accounts.":"Tidak dapat memuat akun terdaftar.",
    "Client tracking is temporarily unavailable.":"Pelacakan klien sementara tidak tersedia.",
    "No web clients observed yet. Open the dashboard from another device to see it here.":"Belum ada klien web yang terdeteksi. Buka dasbor dari perangkat lain untuk melihatnya di sini.",
    "Use 3–32 letters, digits, dots, underscores or hyphens for the username.":"Gunakan 3–32 huruf, angka, titik, garis bawah, atau tanda hubung untuk nama pengguna.",
    "Use a password between 12 and 128 characters.":"Gunakan kata sandi sepanjang 12 hingga 128 karakter.",
    "The passwords do not match.":"Kata sandi tidak cocok.",
    "CREATING…":"MEMBUAT…","User account created successfully.":"Akun pengguna berhasil dibuat.",
    "Could not create the account.":"Tidak dapat membuat akun.",
    "That username is already in use.":"Nama pengguna tersebut sudah digunakan.",
    "The maximum number of additional user accounts has been reached.":"Jumlah maksimum akun pengguna tambahan telah tercapai.",
    "No changes to Owner credentials were requested.":"Tidak ada perubahan kredensial administrator yang diminta.",
    "Owner account updated successfully.":"Akun administrator berhasil diperbarui.",
    "Could not update Owner credentials.":"Tidak dapat memperbarui kredensial administrator.",
    "Delete user account":"Hapus akun pengguna",
    "Delete user ":"Hapus pengguna ",
    "? All active sessions for this account will be revoked.":"? Semua sesi aktif akun ini akan dicabut.",
    "User account deleted.":"Akun pengguna dihapus.",
    "Could not delete the user account.":"Tidak dapat menghapus akun pengguna.",
    "User password updated. All active sessions were revoked.":"Kata sandi pengguna diperbarui. Semua sesi aktif telah dicabut.",
    "Could not update the user password.":"Tidak dapat memperbarui kata sandi pengguna.",
    "The account no longer exists. Refresh the account list.":"Akun tersebut sudah tidak ada. Muat ulang daftar akun.",
    "The built-in administrator account cannot be deleted.":"Akun administrator bawaan tidak dapat dihapus.",
    "The username is invalid.":"Nama pengguna tidak valid.",
    "The user account was not found.":"Akun pengguna tidak ditemukan.",
    "Use the administrator credentials form to change the administrator password.":"Gunakan formulir kredensial administrator untuk mengubah kata sandi administrator.",
    "Sign in as administrator to change user passwords.":"Masuk sebagai Owner atau Admin untuk mengubah kata sandi pengguna.",
    "Could not authenticate.":"Autentikasi gagal.",
    "Could not reach the authentication service. Check the HTTP connection and reload.":"Tidak dapat menghubungi layanan autentikasi. Periksa koneksi HTTP lalu muat ulang.",
    "Create Owner account":"Buat akun Pemilik","FIRST-TIME SETUP":"PENGATURAN AWAL",
    "Create the local Owner account. It controls all accounts and device settings.":"Buat akun Owner lokal. Akun ini mengelola semua akun dan pengaturan perangkat.",
    "Sign in with your Owner, Co-owner, Admin or Member account.":"Masuk dengan akun Owner, Co-owner, Admin, atau Member Anda.",
    "CREATE ACCOUNT":"BUAT AKUN","SIGN IN":"MASUK","SIGNING IN…":"SEDANG MASUK…",
    "ADMINISTRATOR":"ADMINISTRATOR","USER":"PENGGUNA",
    "Privileged access includes account management, the Web Clients tracker and NVS Flash inspection.":"Akses administrator mencakup pengelolaan akun, pemantau Klien Web, dan pemeriksaan NVS Flash.",
    "This account can view the device dashboard. Administrator-only storage and account controls are restricted.":"Akun ini dapat melihat dasbor perangkat. Kontrol penyimpanan dan akun khusus administrator dibatasi.",
    "You have signed out.":"Anda telah keluar.",
    "Your session expired. Sign in again to continue.":"Sesi Anda telah berakhir. Masuk kembali untuk melanjutkan.",
    "Username or password is incorrect.":"Nama pengguna atau kata sandi salah.",
    "An Owner account already exists. Reload and sign in.":"Akun Owner sudah ada. Muat ulang lalu masuk.",
    "Could not update the board output.":"Tidak dapat memperbarui output board.",
    "Awaiting system snapshot":"Menunggu snapshot sistem",
    "Filesystem capacity is temporarily unavailable":"Kapasitas sistem berkas sementara tidak tersedia",
    "Insert and mount a card to read capacity":"Masukkan dan pasang kartu untuk membaca kapasitas",
    "SD-card support is disabled in this build":"Dukungan kartu SD dinonaktifkan pada build ini",
    "Partition not found":"Partisi tidak ditemukan","Not mounted":"Belum dipasang",
    "Mounted":"Terpasang","Disabled":"Dinonaktifkan","Unavailable":"Tidak tersedia",
    "HIGH VOLTAGE":"TEGANGAN HIGH","LOW VOLTAGE":"TEGANGAN LOW",
    "CLEAR":"NORMAL","HIGH + LOW":"HIGH + LOW",
    "Close navigation":"Tutup navigasi","Open navigation":"Buka navigasi",
    "Sign out":"Keluar","Switch to light theme":"Ganti ke tema terang",
    "Switch to dark theme":"Ganti ke tema gelap","Switch theme":"Ganti tema",
    "Close file preview":"Tutup pratinjau berkas",
    "Switch to English":"Ganti ke bahasa Inggris",
    "Switch to Bahasa Indonesia":"Ganti ke bahasa Indonesia",
    "DISPLAY":"TAMPILAN","Page scale":"Skala tampilan",
    "Increase the overall size of the dashboard. This preference is saved in this browser.":"Perbesar tampilan dasbor secara keseluruhan. Pengaturan ini disimpan di peramban ini.",
    "Standard":"Standar","Large":"Besar","Extra large":"Sangat besar",
    "DISCONNECTED":"TERPUTUS","CONNECTED":"TERHUBUNG",
    "Output starts":"Output dimulai","after reboot":"setelah mulai ulang",
    "Hardware switch:":"Sakelar perangkat keras:","Last control:":"Kontrol terakhir:",
    "BOOT":"SAAT MULAI","HARDWARE":"SAKELAR","WEB":"WEB",
    "ON (BOOT LOCKOUT)":"NYALA (PENGUNCIAN AWAL)","NOT READY":"BELUM SIAP"
  });
  const languagePairsReverse = Object.freeze(
    Object.fromEntries(Object.entries(languagePairs).map(([english, indonesian]) => [indonesian, english]))
  );
  let languageObserver = null;

  function translateValue(value) {
    if (typeof value !== "string" || !value.trim()) return value;
    const leading = value.match(/^\s*/)[0];
    const trailing = value.match(/\s*$/)[0];
    const core = value.slice(leading.length, value.length - trailing.length || undefined);
    const dictionary = state.language === "id" ? languagePairs : languagePairsReverse;
    if (dictionary[core]) return leading + dictionary[core] + trailing;

    if (state.language === "id") {
      let match = core.match(/^(\d+)(\+)? ITEMS$/);
      if (match) return leading + match[1] + (match[2] || "") + " ITEM" + trailing;
      match = core.match(/^(\d+) CLIENTS?$/);
      if (match) return leading + match[1] + " KLIEN" + trailing;
      match = core.match(/^(\d+) ACCOUNTS?$/);
      if (match) return leading + match[1] + " AKUN" + trailing;
      match = core.match(/^(\d+) req$/i);
      if (match) return leading + match[1] + " permintaan" + trailing;
      match = core.match(/^UPDATED (\d+) MIN AGO$/);
      if (match) return leading + "DIPERBARUI " + match[1] + " MENIT LALU" + trailing;
      match = core.match(/^(\d+) DAYS$/);
      if (match) return leading + match[1] + " HARI" + trailing;
    } else {
      let match = core.match(/^(\d+)(\+)? ITEM$/);
      if (match) return leading + match[1] + (match[2] || "") + " ITEMS" + trailing;
      match = core.match(/^(\d+) KLIEN$/);
      if (match) return leading + match[1] + " CLIENTS" + trailing;
      match = core.match(/^(\d+) AKUN$/);
      if (match) return leading + match[1] + " ACCOUNTS" + trailing;
      match = core.match(/^DIPERBARUI (\d+) MENIT LALU$/);
      if (match) return leading + "UPDATED " + match[1] + " MIN AGO" + trailing;
      match = core.match(/^(\d+) HARI$/);
      if (match) return leading + match[1] + " DAYS" + trailing;
    }
    return value;
  }

  function translateDocument(root = document.body) {
    if (!root) return;
    const walker = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
    let node;
    while ((node = walker.nextNode())) {
      const parent = node.parentElement;
      if (!parent || parent.closest("script,style,noscript,[data-no-translate],[data-telemetry-value]")) continue;
      const translated = translateValue(node.nodeValue);
      if (translated !== node.nodeValue) node.nodeValue = translated;
    }

    if (root.querySelectorAll) {
      root.querySelectorAll("[aria-label],[title],[placeholder]").forEach((element) => {
        ["aria-label","title","placeholder"].forEach((attribute) => {
          if (!element.hasAttribute(attribute) ||
              element.closest("[data-no-translate],[data-telemetry-value]")) return;
          const current = element.getAttribute(attribute);
          const translated = translateValue(current);
          if (translated !== current) element.setAttribute(attribute, translated);
        });
      });
    }
  }

  function setLanguageText(element, value, preserve = false) {
    if (!element) return;
    if (preserve) {
      element.dataset.noTranslate = "true";
      element.textContent = value == null ? "" : String(value);
    } else {
      delete element.dataset.noTranslate;
      element.textContent = translateValue(value == null ? "" : String(value));
    }
  }

  function applyLanguage(language) {
    state.language = language === "id" ? "id" : "en";
    document.documentElement.lang = state.language === "id" ? "id" : "en";
    storageSet("yotta-language", state.language);
    $$("[data-language-choice]").forEach((button) => {
      const active = button.dataset.languageChoice === state.language;
      button.classList.toggle("active", active);
      button.setAttribute("aria-pressed", String(active));
    });
    translateDocument();
    formatClock();
    if (state.activePage === "weather" && state.weather &&
        typeof renderWeather === "function") {
      renderWeather(state.weather);
    }
    const languageToggle = $("#topbar-language-toggle");
    if (languageToggle) {
      const nextLanguage = state.language === "id" ? "English" : "Bahasa Indonesia";
      $("#topbar-language-label").textContent = state.language === "id" ? "ID" : "EN";
      const switchLabel = translateValue("Switch to " + nextLanguage);
      languageToggle.setAttribute("aria-label", switchLabel);
      languageToggle.setAttribute("title", switchLabel);
      languageToggle.setAttribute("aria-pressed", String(state.language === "id"));
    }
    if (pageMeta[state.activePage]) {
      document.title = translateValue(pageMeta[state.activePage].title) + " · SIBOS Solar Energy Monitor";
    }
  }

  function startLanguageObserver() {
    if (languageObserver || !document.body || !window.MutationObserver) return;
    languageObserver = new MutationObserver((records) => {
      records.forEach((record) => {
        if (record.type === "characterData") {
          const parent = record.target.parentElement;
          if (!parent || parent.closest("[data-no-translate],[data-telemetry-value]")) return;
          const translated = translateValue(record.target.nodeValue);
          if (translated !== record.target.nodeValue) record.target.nodeValue = translated;
        } else if (record.type === "attributes") {
          if (record.target.closest("[data-no-translate],[data-telemetry-value]")) return;
          const translated = translateValue(record.target.getAttribute(record.attributeName));
          if (translated !== record.target.getAttribute(record.attributeName)) {
            record.target.setAttribute(record.attributeName, translated);
          }
        } else {
          record.addedNodes.forEach((node) => {
            if (node.nodeType === Node.TEXT_NODE) {
              const parent = node.parentElement;
              if (!parent || parent.closest("[data-no-translate],[data-telemetry-value]")) return;
              const translated = translateValue(node.nodeValue);
              if (translated !== node.nodeValue) node.nodeValue = translated;
            } else if (node.nodeType === Node.ELEMENT_NODE) {
              translateDocument(node);
            }
          });
        }
      });
    });
    languageObserver.observe(document.body, {
      subtree: true, childList: true, characterData: true,
      attributes: true, attributeFilter: ["aria-label","title","placeholder"]
    });
  }

  function storageGet(key) { try { return localStorage.getItem(key); } catch (_) { return null; } }
  function storageSet(key,value) { try { localStorage.setItem(key,value); } catch (_) {} }

  function applyPageScale(scale) {
    const allowed = [100, 110, 120];
    const parsed = Number(scale);
    const selected = allowed.includes(parsed) ? parsed : 100;
    state.pageScale = selected;
    document.documentElement.style.setProperty("--page-scale", String(selected / 100));
    document.body.dataset.pageScale = String(selected);
    $$("[data-scale-choice]").forEach((button) => {
      const active = Number(button.dataset.scaleChoice) === selected;
      button.classList.toggle("active", active);
      button.setAttribute("aria-pressed", String(active));
    });
    storageSet("yotta-page-scale", String(selected));
  }

  function applyTheme(theme) {
    const selected = theme === "light" ? "light" : "dark";
    document.documentElement.dataset.theme = selected;
    const toggle = $("#theme-toggle");
    toggle.setAttribute("aria-label", selected === "dark" ? "Switch to light theme" : "Switch to dark theme");
    toggle.setAttribute("title", selected === "dark" ? "Switch to light theme" : "Switch to dark theme");
    toggle.setAttribute("aria-pressed", String(selected === "light"));
    const themeColor = $('meta[name="theme-color"]');
    if (themeColor) themeColor.setAttribute("content", selected === "dark" ? "#0b1220" : "#f4f7fb");
    $$("[data-theme-choice]").forEach((button) => {
      const active = button.dataset.themeChoice === selected;
      button.classList.toggle("active", active);
      button.setAttribute("aria-pressed", String(active));
    });
    storageSet("yotta-theme", selected);
  }

  function showToast(message) {
    const toast = $("#toast");
    toast.textContent = message;
    toast.classList.add("show");
    window.clearTimeout(state.toastTimer);
    state.toastTimer = window.setTimeout(() => toast.classList.remove("show"), 2600);
  }

  const WEATHER_LOCATION_STORAGE_KEY = "sibos-weather-location";
  const WEATHER_DEFAULT_LOCATION = Object.freeze({
    latitude: -7.6103,
    longitude: 110.877191,
    timezone: "Asia/Jakarta"
  });

