(() => {
  "use strict";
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
    settings:{title:"Device settings",breadcrumb:"SETTINGS"}
  };
  const $ = (selector, root=document) => root.querySelector(selector);
  const $$ = (selector, root=document) => Array.from(root.querySelectorAll(selector));
  const isAdminRole = () => ["owner", "co-owner", "admin"].includes(state.auth.role);
  const isOwnerRole = () => state.auth.role === "owner";
  const isCoOwnerRole = () => state.auth.role === "co-owner";

  const languagePairs = Object.freeze({
    "Weather":"Cuaca","WEATHER / FORECAST":"CUACA / PRAKIRAAN",
    "Hourly rain, solar radiation and daily weather outlook from Open-Meteo for your selected site.":"Prakiraan hujan, radiasi surya per jam, dan cuaca harian Open-Meteo untuk lokasi yang dipilih.",
    "FORECAST LOCATION":"LOKASI PRAKIRAAN","Site coordinates":"Koordinat lokasi",
    "Enter the latitude, longitude and local IANA time zone for your installation.":"Masukkan lintang, bujur, dan zona waktu IANA lokal untuk instalasi Anda.",
    "LATITUDE":"LINTANG","LONGITUDE":"BUJUR","TIME ZONE":"ZONA WAKTU",
    "APPLY LOCATION":"TERAPKAN LOKASI","REFRESH FORECAST":"SEGARKAN PRAKIRAAN",
    "Coordinates are stored in this browser and sent to the board after sign-in. They are not inferred from your device location.":"Koordinat disimpan di browser ini dan dikirim ke papan setelah masuk. Lokasi tidak ditentukan otomatis.",
    "TODAY AT YOUR SITE":"HARI INI DI LOKASI","TEMPERATURE HIGH":"SUHU MAKSIMUM",
    "TEMPERATURE LOW":"SUHU MINIMUM","RAIN PROBABILITY":"PROBABILITAS HUJAN",
    "PRECIPITATION":"CURAH HUJAN","MAXIMUM WIND":"ANGIN MAKSIMUM",
    "SUNRISE":"MATAHARI TERBIT","SUNSET":"MATAHARI TERBENAM","WEATHER CODE":"KODE CUACA",
    "SOLAR PANEL CONFIGURATION":"KONFIGURASI PANEL SURYA",
    "PANEL-PLANE EXPOSURE":"PAPARAN BIDANG PANEL",
    "GROSS ENERGY REFERENCE":"ACUAN ENERGI BRUTO",
    "HOURLY SOLAR RESOURCE":"SUMBER DAYA SURYA PER JAM",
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
    "Refresh":"Segarkan",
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
    "Go to parent directory":"Buka direktori induk","Refresh ↻":"Segarkan ↻","NAME":"NAMA","TYPE":"JENIS","SIZE":"UKURAN",
    "UPLOAD":"UNGGAH","Uploading…":"Mengunggah…",
    "New Folder":"Folder Baru","Upload":"Unggah","Download":"Unduh",
    "DELETE":"HAPUS","Refresh":"Segarkan",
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
    "The visitor is no longer active. Refresh the client list.":"Pengunjung tidak lagi aktif. Segarkan daftar klien.",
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
    } else {
      let match = core.match(/^(\d+)(\+)? ITEM$/);
      if (match) return leading + match[1] + (match[2] || "") + " ITEMS" + trailing;
      match = core.match(/^(\d+) KLIEN$/);
      if (match) return leading + match[1] + " CLIENTS" + trailing;
      match = core.match(/^(\d+) AKUN$/);
      if (match) return leading + match[1] + " ACCOUNTS" + trailing;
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

  function readWeatherLocation() {
    try {
      const saved = JSON.parse(storageGet(WEATHER_LOCATION_STORAGE_KEY) || "null");
      if (saved && Number.isFinite(Number(saved.latitude)) &&
          Number.isFinite(Number(saved.longitude))) {
        return {
          latitude: Number(saved.latitude),
          longitude: Number(saved.longitude),
          timezone: typeof saved.timezone === "string" ? saved.timezone : "Asia/Jakarta"
        };
      }
    } catch (_) { /* Use the configured site default below. */ }
    return {...WEATHER_DEFAULT_LOCATION};
  }

  function loadWeatherLocationForm() {
    const saved = readWeatherLocation();
    const latitude = $("#weather-latitude");
    const longitude = $("#weather-longitude");
    const timezone = $("#weather-timezone");
    if (saved) {
      latitude.value = String(saved.latitude);
      longitude.value = String(saved.longitude);
      timezone.value = saved.timezone;
    } else if (!timezone.value) {
      timezone.value = "Asia/Jakarta";
    }
  }

  function weatherSetStatus(message, tone = "") {
    const element = $("#weather-state");
    if (!element) return;
    element.replaceChildren(document.createElement("i"), document.createTextNode(message));
    element.classList.remove("online", "error", "restored", "status-na");
    element.classList.add(tone || "status-na");
  }

  function weatherNumber(value, decimals = 1) {
    const number = Number(value);
    return value === null || value === undefined || !Number.isFinite(number)
      ? "--" : number.toFixed(decimals);
  }

  function weatherTime(value) {
    if (typeof value !== "string" || value.length < 16) return "--:--";
    return value.slice(11, 16);
  }

  function weatherCurrentLocalHour(timezone) {
    const zone = typeof timezone === "string" && timezone ? timezone : "UTC";
    try {
      const parts = new Intl.DateTimeFormat("en-CA", {
        timeZone: zone, year: "numeric", month: "2-digit", day: "2-digit",
        hour: "2-digit", hourCycle: "h23"
      }).formatToParts(new Date());
      const values = Object.fromEntries(parts.map(part => [part.type, part.value]));
      if (values.year && values.month && values.day && values.hour) {
        return {
          key: values.year + "-" + values.month + "-" + values.day + "T" + values.hour,
          date: values.year + "-" + values.month + "-" + values.day
        };
      }
    } catch (_) { /* Fall through to a UTC clock if the time zone is unavailable. */ }
    const now = new Date().toISOString();
    return {key: now.slice(0, 13), date: now.slice(0, 10)};
  }

  function weatherHourLabel(timestamp, currentDate, locale) {
    const time = weatherTime(timestamp);
    const date = typeof timestamp === "string" ? timestamp.slice(0, 10) : "";
    if (!date || date === currentDate) return time;
    const parsed = new Date(date + "T12:00:00Z");
    const day = Number.isNaN(parsed.getTime()) ? date :
      new Intl.DateTimeFormat(locale, {timeZone: "UTC", weekday: "short"}).format(parsed);
    return day + " " + time;
  }

  function weatherConditionIcon(code, timestamp) {
    const hour = Number(typeof timestamp === "string" ? timestamp.slice(11, 13) : 12);
    if (hour >= 5 && hour < 7) return {symbol:"🌅", label:"Sunrise"};
    if (hour >= 17 && hour < 19 && Number(code) <= 3) return {symbol:"🌇", label:"Sunset"};
    const value = Number(code);
    if (value === 0) return {symbol: hour >= 19 || hour < 5 ? "🌙" : "☀️", label:"Clear sky"};
    if (value <= 2) return {symbol:"🌤️", label:"Partly cloudy"};
    if (value === 3) return {symbol:"☁️", label:"Overcast"};
    if (value === 45 || value === 48) return {symbol:"🌫️", label:"Fog"};
    if (value >= 51 && value <= 57) return {symbol:"🌦️", label:"Drizzle"};
    if (value >= 61 && value <= 67) return {symbol: value >= 65 ? "🌧️" : "🌦️", label: value >= 65 ? "Heavy rain" : "Rain"};
    if (value >= 71 && value <= 77 || value >= 85 && value <= 86) return {symbol:"🌨️", label:"Snow"};
    if (value >= 80 && value <= 82) return {symbol: value === 82 ? "🌧️" : "🌦️", label: value === 82 ? "Heavy showers" : "Rain showers"};
    if (value >= 95) return {symbol:"⛈️", label:"Thunderstorm"};
    return {symbol:"🌥️", label:"Variable conditions"};
  }

  function renderWeatherHourlyRain(hourly, timezone) {
    const body = $("#weather-hourly-rain-body");
    const count = $("#weather-hour-count");
    if (!body || !count) return;
    body.replaceChildren();

    if (!hourly || !Array.isArray(hourly.time)) {
      const card = document.createElement("article");
      card.className = "weather-hour-card weather-hour-card-empty";
      card.textContent = translateValue("Waiting for hourly forecast data");
      body.append(card);
      count.textContent = translateValue("24 HOURS");
      return;
    }

    const localClock = weatherCurrentLocalHour(timezone);
    const indexes = hourly.time.map((timestamp, index) =>
      typeof timestamp === "string" && timestamp.length >= 13 &&
      timestamp.slice(0, 13) > localClock.key ? index : -1
    ).filter(index => index >= 0).slice(0, 24);

    if (indexes.length === 0) {
      const card = document.createElement("article");
      card.className = "weather-hour-card weather-hour-card-empty";
      card.textContent = translateValue("Waiting for hourly forecast data");
      body.append(card);
      count.textContent = translateValue("0 HOURS");
      return;
    }

    const locale = state.language === "id" ? "id-ID" : "en-US";
    indexes.forEach(index => {
      const timestamp = hourly.time[index];
      const condition = weatherConditionIcon(hourly.weather_code?.[index], timestamp);
      const probability = hourly.precipitation_probability?.[index];
      const precipitation = hourly.precipitation?.[index];
      const rain = hourly.rain?.[index];
      const showers = hourly.showers?.[index];
      const cloud = hourly.cloud_cover?.[index];
      const humidity = hourly.relative_humidity_2m?.[index];
      const card = document.createElement("article");
      card.className = "weather-hour-card";
      const top = document.createElement("div");
      top.className = "weather-hour-card-top";
      const time = document.createElement("strong");
      time.className = "weather-hour-time";
      time.textContent = weatherHourLabel(timestamp, localClock.date, locale);
      const localTag = document.createElement("span");
      localTag.className = "weather-hour-local";
      localTag.textContent = "LOCAL";
      top.append(time, localTag);

      const icon = document.createElement("div");
      icon.className = "weather-hour-icon";
      icon.setAttribute("role", "img");
      icon.setAttribute("aria-label", condition.label);
      icon.textContent = condition.symbol;

      const label = document.createElement("div");
      label.className = "weather-hour-condition";
      label.textContent = weatherCondition(hourly.weather_code?.[index]);

      const chance = document.createElement("div");
      chance.className = "weather-hour-chance";
      const chanceValue = document.createElement("strong");
      const chancePercent = Math.max(0, Math.min(100, Number(probability) || 0));
      chanceValue.style.color = `color-mix(in srgb, var(--accent) ${chancePercent}%, #fff)`;
      chanceValue.textContent = weatherNumber(probability, 0) + "%";
      const chanceLabel = document.createElement("span");
      chanceLabel.textContent = "rain chance";
      chance.append(chanceValue, chanceLabel);

      const chanceLine = document.createElement("div");
      chanceLine.className = "weather-hour-rain-line";
      const chanceFill = document.createElement("i");
      chanceFill.style.width = Math.max(0, Math.min(100, Number(probability) || 0)) + "%";
      chanceLine.append(chanceFill);

      const rainRow = document.createElement("div");
      rainRow.className = "weather-hour-rain-amount";
      const rainLabel = document.createElement("span");
      rainLabel.textContent = "Rain";
      const rainValue = document.createElement("strong");
      rainValue.textContent = weatherNumber(rain, 1) + " mm";
      rainRow.append(rainLabel, rainValue);

      const details = document.createElement("div");
      details.className = "weather-hour-details";
      details.innerHTML = "<span>☁ " + weatherNumber(cloud, 0) + "%</span><span>💧 " + weatherNumber(humidity, 0) + "% RH</span>";
      card.append(top, icon, label, chance, chanceLine, rainRow, details);
      body.append(card);
    });
    count.textContent = translateValue(indexes.length + " HOURS");
  }

  function weatherCondition(code) {
    const labels = {
      0:"Clear sky",1:"Mainly clear",2:"Partly cloudy",3:"Overcast",
      45:"Fog",48:"Depositing rime fog",51:"Light drizzle",
      53:"Moderate drizzle",55:"Dense drizzle",56:"Freezing drizzle",
      57:"Dense freezing drizzle",61:"Slight rain",63:"Moderate rain",
      65:"Heavy rain",66:"Light freezing rain",67:"Heavy freezing rain",
      71:"Slight snow fall",73:"Moderate snow fall",75:"Heavy snow fall",
      77:"Snow grains",80:"Slight rain showers",81:"Moderate rain showers",
      82:"Violent rain showers",85:"Slight snow showers",86:"Heavy snow showers",
      95:"Thunderstorm",96:"Thunderstorm with slight hail",
      99:"Thunderstorm with heavy hail"
    };
    return labels[Number(code)] || "Unknown condition";
  }

  function weatherDailySolarExposure(hourly, date) {
    if (!hourly || !Array.isArray(hourly.time) || !Array.isArray(hourly.global_tilted_irradiance)) return null;
    let sumWh = 0, validHours = 0;
    hourly.time.forEach((timestamp, index) => {
      const value = hourly.global_tilted_irradiance[index];
      if (typeof timestamp === "string" && timestamp.slice(0, 10) === date && typeof value === "number" && Number.isFinite(value)) {
        sumWh += value; validHours += 1;
      }
    });
    return validHours >= 20 ? sumWh / 1000 : null;
  }

  function renderWeatherSolarChart(hourly, date) {
    const ghiPath = $("#weather-ghi-line"), gtiPath = $("#weather-gti-line");
    const empty = $("#weather-solar-chart-empty");
    if (!hourly || !Array.isArray(hourly.time)) {
      ghiPath.setAttribute("d", ""); gtiPath.setAttribute("d", ""); empty.hidden = false; return;
    }
    const indexes = hourly.time.map((time, index) => typeof time === "string" && time.slice(0, 10) === date ? index : -1).filter(index => index >= 0);
    const ghi = indexes.map(index => hourly.shortwave_radiation?.[index]);
    const gti = indexes.map(index => hourly.global_tilted_irradiance?.[index]);
    const all = ghi.concat(gti).filter(value => typeof value === "number" && Number.isFinite(value));
    if (indexes.length < 12 || all.length < 12) {
      ghiPath.setAttribute("d", ""); gtiPath.setAttribute("d", ""); empty.hidden = false; return;
    }
    const maximum = Math.max(100, ...all);
    const makePath = values => {
      let path = "", connected = false;
      values.forEach((value, index) => {
        if (typeof value !== "number" || !Number.isFinite(value)) { connected = false; return; }
        const x = indexes.length <= 1 ? 0 : index / (indexes.length - 1) * 900;
        const y = 220 - Math.max(0, value) / maximum * 195;
        path += (connected ? " L" : "M") + x.toFixed(1) + " " + y.toFixed(1); connected = true;
      });
      return path;
    };
    ghiPath.setAttribute("d", makePath(ghi)); gtiPath.setAttribute("d", makePath(gti)); empty.hidden = true;
  }

  function renderWeather(data) {
    state.weather = data;
    const available = data && data.available === true &&
      data.data && data.data.daily && Array.isArray(data.data.daily.time) &&
      data.data.hourly && Array.isArray(data.data.hourly.time);
    if (!available) {
      const status = data && data.status ? data.status.replace(/_/g, " ").toUpperCase() : "WAITING";
      weatherSetStatus(status, data && data.status === "error" ? "error" : "");
      $("#weather-updated").textContent = data && data.last_error
        ? "LAST REQUEST FAILED" : "NOT UPDATED";
      $("#weather-gti").textContent = "--";
      $("#weather-energy").textContent = "--";
      renderWeatherSolarChart(null, "");
      renderWeatherHourlyRain(null, null);
      if (data && data.status === "not_configured") {
        $("#weather-today-title").textContent = "Set a forecast location";
      }
      return;
    }

    const daily = data.data.daily;
    const hourly = data.data.hourly;
    renderWeatherHourlyRain(hourly, data.data.timezone || readWeatherLocation()?.timezone || "UTC");
    const panelWp = Number(data.solar_config?.panel_rated_power_wp) || 580;
    const panelKwp = panelWp / 1000;
    const panelPrPercent = Number(data.solar_config?.performance_ratio_percent) || 100;
    const panelPr = panelPrPercent / 100;
    $("#weather-panel-wp").textContent = String(panelWp);
    $("#weather-panel-tilt").textContent = String(data.solar_config?.panel_tilt_deg ?? 10);
    $("#weather-panel-direction").textContent = data.solar_config?.panel_direction || "South";
    $("#weather-panel-azimuth").textContent = String(data.solar_config?.panel_azimuth_deg ?? 0);
    $("#weather-panel-pr").textContent = String(panelPrPercent);
    $("#weather-energy-foot").textContent = panelWp + " Wp · PR " + panelPrPercent + "%";
    const count = daily.time.length;
    const todayIndex = count >= 8 ? 7 : Math.min(0, count - 1);
    const todayGti = weatherDailySolarExposure(hourly, daily.time[todayIndex]);
    const todayGrossEnergy = todayGti === null ? null : todayGti * panelKwp * panelPr;
    const code = daily.weather_code && daily.weather_code[todayIndex];
    $("#weather-today-title").textContent = weatherCondition(code);
    $("#weather-high").textContent = weatherNumber(daily.temperature_2m_max?.[todayIndex]);
    $("#weather-low").textContent = weatherNumber(daily.temperature_2m_min?.[todayIndex]);
    $("#weather-rain-probability").textContent = weatherNumber(
      daily.precipitation_probability_max?.[todayIndex], 0);
    $("#weather-precipitation").textContent = weatherNumber(
      daily.precipitation_sum?.[todayIndex]);
    $("#weather-wind").textContent = weatherNumber(
      daily.wind_speed_10m_max?.[todayIndex]);
    $("#weather-sunrise").textContent = weatherTime(daily.sunrise?.[todayIndex]);
    $("#weather-sunset").textContent = weatherTime(daily.sunset?.[todayIndex]);
    $("#weather-code").textContent = Number.isFinite(Number(code)) ? String(code) : "--";
    $("#weather-gti").textContent = weatherNumber(todayGti, 2);
    $("#weather-energy").textContent = weatherNumber(todayGrossEnergy, 2);
    renderWeatherSolarChart(hourly, daily.time[todayIndex]);
    $("#weather-count").textContent = count + " DAYS";
    $("#weather-updated").textContent = data.updated_ago_s === null
      ? (data.cache_restored ? "RESTORED FROM SD CARD" : "UPDATED")
      : "UPDATED " + Math.max(0, Math.floor(Number(data.updated_ago_s) / 60)) + " MIN AGO";
    if (data.status === "stale" && data.cache_restored) {
      weatherSetStatus("STALE · SD CACHE", "restored");
    } else if (data.status === "stale") {
      weatherSetStatus("STALE FORECAST", "error");
    } else if (data.cache_restored) {
      weatherSetStatus("RESTORED · SD CACHE", "restored");
    } else {
      weatherSetStatus("FORECAST AVAILABLE", "online");
    }

    const list = $("#weather-daily-list");
    list.replaceChildren();
    const locale = state.language === "id" ? "id-ID" : "en-US";
    const dailyGrossEnergies = daily.time.map(date => {
      const gti = weatherDailySolarExposure(hourly, date);
      return gti === null ? null : gti * panelKwp * panelPr;
    });
    const validGrossEnergies = dailyGrossEnergies.filter(value =>
      typeof value === "number" && Number.isFinite(value) && value >= 0);
    const maxGrossEnergy = validGrossEnergies.length ? Math.max(...validGrossEnergies) : 0;
    daily.time.forEach((date, index) => {
      const type = index < todayIndex ? "history" : index === todayIndex ? "today" : "future";
      const row = document.createElement("article");
      row.className = "weather-day " + type;
      const day = document.createElement("div");
      day.className = "weather-day-top";
      const dateLabel = document.createElement("strong");
      const parsedDate = new Date(date + "T12:00:00Z");
      dateLabel.textContent = Number.isNaN(parsedDate.getTime()) ? date :
        new Intl.DateTimeFormat(locale, {timeZone:"UTC", weekday:"short", month:"short", day:"numeric"}).format(parsedDate);
      const category = document.createElement("small");
      category.className = "weather-day-type";
      category.textContent = type === "history" ? "PREVIOUS" : type === "today" ? "TODAY" : "FORECAST";
      day.append(dateLabel, category);

      const dayGti = weatherDailySolarExposure(hourly, date);
      const dayGrossEnergy = dailyGrossEnergies[index];
      const energyRatio = dayGrossEnergy === null || maxGrossEnergy <= 0
        ? null : Math.max(0, Math.min(1, dayGrossEnergy / maxGrossEnergy));
      if (energyRatio !== null) row.style.setProperty("--energy-hue", String(8 + energyRatio * 112));
      const energyStage = document.createElement("div");
      energyStage.className = "weather-day-bar-stage";
      const energyBar = document.createElement("div");
      energyBar.className = "weather-day-energy" + (energyRatio === null ? " no-data" : "");
      energyBar.setAttribute("role", "img");
      energyBar.setAttribute("aria-label", "Estimated gross energy: " +
        (dayGrossEnergy === null ? "unavailable" : weatherNumber(dayGrossEnergy, 2) + " kWh"));
      if (energyRatio !== null) {
        energyBar.style.setProperty("--energy-hue", String(8 + energyRatio * 112));
        energyBar.style.setProperty("--energy-height", Math.round(47 + energyRatio * 72) + "px");
      }
      const energyLabel = document.createElement("span");
      energyLabel.className = "weather-day-energy-label";
      energyLabel.textContent = "GROSS ENERGY";
      const energyValue = document.createElement("strong");
      energyValue.className = "weather-day-energy-value";
      energyValue.textContent = dayGrossEnergy === null ? "-- kWh" : weatherNumber(dayGrossEnergy, 2) + " kWh";
      energyBar.append(energyLabel, energyValue);
      energyStage.append(energyBar);

      const values = document.createElement("div");
      values.className = "weather-day-values";
      const ghiMj = daily.shortwave_radiation_sum?.[index];
      const dayGhi = typeof ghiMj === "number" && Number.isFinite(ghiMj) ? ghiMj / 3.6 : null;
      const valueItems = [
        ["PANEL GTI", weatherNumber(dayGti, 2) + " kWh/m²"],
        ["HORIZONTAL GHI", weatherNumber(dayGhi, 2) + " kWh/m²"],
        ["GROSS ENERGY", weatherNumber(dayGrossEnergy, 2) + " kWh"],
        ["HIGH / LOW", weatherNumber(daily.temperature_2m_max?.[index]) + "° / " +
          weatherNumber(daily.temperature_2m_min?.[index]) + "°C"],
        ["RAIN CHANCE", weatherNumber(daily.precipitation_probability_max?.[index], 0) + "%"],
        ["RAIN TOTAL", weatherNumber(daily.precipitation_sum?.[index]) + " mm"],
        ["WIND", weatherNumber(daily.wind_speed_10m_max?.[index]) + " km/h"]
      ];
      valueItems.forEach(([label, value]) => {
        const item = document.createElement("span");
        const itemLabel = document.createElement("small");
        itemLabel.textContent = label;
        const itemValue = document.createElement("strong");
        itemValue.textContent = value;
        item.append(itemLabel, itemValue);
        values.append(item);
      });
      values.classList.add("weather-day-metrics");
      row.append(day, energyStage, values);
      list.append(row);
    });
  }

  async function refreshWeather() {
    if (!state.auth.authenticated || state.weatherPending) return;
    state.weatherPending = true;
    try {
      const data = await requestJson("/api/weather");
      renderWeather(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      weatherSetStatus("WEATHER API UNAVAILABLE", "error");
      $("#weather-updated").textContent = error.message || "REQUEST FAILED";
    } finally {
      state.weatherPending = false;
    }
  }

  async function configureWeatherLocation() {
    if (state.weatherConfigPending) return;
    const latitude = Number($("#weather-latitude").value);
    const longitude = Number($("#weather-longitude").value);
    const timezone = $("#weather-timezone").value.trim();
    if (!Number.isFinite(latitude) || latitude < -90 || latitude > 90 ||
        !Number.isFinite(longitude) || longitude < -180 || longitude > 180 ||
        !/^[A-Za-z0-9_+/-]{1,48}$/.test(timezone)) {
      showToast("Enter valid coordinates and an IANA time zone.");
      return;
    }

    const location = {latitude, longitude, timezone};
    storageSet(WEATHER_LOCATION_STORAGE_KEY, JSON.stringify(location));
    const query = new URLSearchParams({
      latitude: String(latitude), longitude: String(longitude), timezone
    });
    state.weatherConfigPending = true;
    $("#weather-save-location").disabled = true;
    weatherSetStatus("SENDING LOCATION");
    try {
      await requestJson("/api/weather/location?" + query.toString(), {method:"POST"});
      state.weatherLocationSent = true;
      weatherSetStatus("LOCATION ACCEPTED");
      showToast("Weather location saved. Forecast request queued.");
      window.setTimeout(refreshWeather, 1200);
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else {
        weatherSetStatus("LOCATION REJECTED", "error");
        showToast(error.message || "Could not set weather location.");
      }
    } finally {
      state.weatherConfigPending = false;
      $("#weather-save-location").disabled = false;
    }
  }

  async function requestWeatherRefresh() {
    if (state.weatherConfigPending) return;
    state.weatherConfigPending = true;
    $("#weather-refresh-button").disabled = true;
    try {
      await requestJson("/api/weather/refresh", {method:"POST"});
      weatherSetStatus("REFRESH QUEUED");
      window.setTimeout(refreshWeather, 1200);
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else showToast(error.message || "Weather refresh could not be queued.");
    } finally {
      state.weatherConfigPending = false;
      $("#weather-refresh-button").disabled = false;
    }
  }

  function enterWeatherPage() {
    loadWeatherLocationForm();
    if (!state.weatherLocationSent) {
      const saved = readWeatherLocation();
      if (saved) {
        $("#weather-latitude").value = String(saved.latitude);
        $("#weather-longitude").value = String(saved.longitude);
        $("#weather-timezone").value = saved.timezone;
        void configureWeatherLocation();
      } else {
        void refreshWeather();
      }
    } else {
      void refreshWeather();
    }
  }

  function showPage(name) {
    if (!pageMeta[name]) name = "home";
    if ((name === "users" || name === "terminal") &&
        !isAdminRole()) name = "home";
    state.activePage = name;
    $$(".page").forEach((page) => {
      const active = page.dataset.page === name;
      page.hidden = !active;
      page.classList.toggle("active", active);
    });
    $$("[data-page-target]").forEach((button) => {
      const active = button.dataset.pageTarget === name;
      button.classList.toggle("active", active);
      if (active) button.setAttribute("aria-current","page");
      else button.removeAttribute("aria-current");
    });
    $("#topbar-title").textContent = translateValue(pageMeta[name].title);
    $("#breadcrumb-current").textContent = translateValue(pageMeta[name].breadcrumb);
    document.title = translateValue(pageMeta[name].title) + " · SIBOS Solar Energy Monitor";
    closeSidebar();
    if (name === "weather") enterWeatherPage();
    if (name === "files") refreshFiles();
    if (name === "terminal" && isAdminRole()) {
      refreshTerminalLogs();
    }
    if (name === "users" && isAdminRole()) {
      refreshClients();
      refreshUserAccounts();
      refreshRememberedSessions();
    }
    window.scrollTo({top:0,behavior:"smooth"});
    if (window.location.hash !== "#" + name) history.replaceState(null,"","#" + name);
  }

  function openSidebar() {
    $("#sidebar").classList.add("is-open");
    $("#sidebar-backdrop").classList.add("is-visible");
    $("#menu-button").setAttribute("aria-expanded","true");
  }
  function closeSidebar() {
    $("#sidebar").classList.remove("is-open");
    $("#sidebar-backdrop").classList.remove("is-visible");
    $("#menu-button").setAttribute("aria-expanded","false");
  }

  function formatClock() {
    const now = new Date();
    const locale = state.language === "id" ? "id-ID" : "en-US";
    $("#clock").textContent = new Intl.DateTimeFormat(locale,{hour:"2-digit",minute:"2-digit"}).format(now);
    $("#date-label").textContent = new Intl.DateTimeFormat(locale,{weekday:"short",month:"short",day:"numeric"}).format(now).toUpperCase();
    $("#today-label").textContent = new Intl.DateTimeFormat(locale,{weekday:"long",month:"long",day:"numeric",year:"numeric"}).format(now);
  }

  async function requestJson(url,options={}) {
    const response = await fetch(url,{
      cache:"no-store",credentials:"same-origin",...options,
      headers:{Accept:"application/json",...(options.headers||{})}
    });
    if (!response.ok) {
      let details = {};
      try { details = await response.json(); } catch (_) {}
      const error = new Error(details.reason || details.error || ("HTTP " + response.status));
      error.status = response.status;
      error.code = details.reason || details.error || "";
      error.details = details;
      throw error;
    }
    return response.json();
  }

  function setTag(element,text,tone) {
    element.textContent = text;
    element.classList.remove("online","error");
    if (tone) element.classList.add(tone);
  }
  function setComponentState(id,text,tone) {
    const element = $("#" + id);
    element.innerHTML = "<i></i> " + text;
    element.classList.remove("online","error");
    if (tone) element.classList.add(tone);
  }

  function setConnectionUnavailable() {
    state.apiAvailable = false;
    state.status = null;
    $("#topbar-connect").dataset.state = "offline";
    $("#topbar-connect-text").textContent = "OFFLINE";
    $("#device-live-dot").classList.remove("online");
    $("#sidebar-status-dot").classList.remove("online");
    $("#sidebar-status-title").textContent = "Device unavailable";
    $("#sidebar-status-caption").textContent = "API not responding";
    setLanguageText($("#wifi-ssid"), "DISCONNECTED");
    $("#wifi-ip").textContent = "IP address unavailable";
    $("#wifi-state-detail").textContent = "STATION DISCONNECTED";
    setTag($("#wifi-state-tag"),"OFFLINE","error");
    $("#server-address").textContent = "—";
    $("#server-description").textContent = "Web server not reachable";
    $("#server-port").textContent = "—";
    setTag($("#server-state-tag"),"OFFLINE","error");
    $("#output-state").textContent = "—";
    setLanguageText($("#hardware-switch-state"), "UNKNOWN");
    setLanguageText($("#output-source-state"), "BOOT");
    $("#output-pin").textContent = "BOARD_OPTO_AND_LED · GPIO —";
    setTag($("#output-state-tag"),"UNKNOWN","error");
    $("#output-visual").dataset.outputState = "unknown";
    $("#output-visual-label").textContent = "UNKNOWN";
    $("#output-control-title").textContent = "Output unavailable";
    $("#output-control-description").textContent = "The ESP32-S3 API is not reachable. This browser can still preview the interface.";
    $("#output-live-indicator").innerHTML = "<i></i> NO DEVICE LINK";
    $("#output-feedback").textContent = "Preview mode — connect to the board to control GPIO.";
    $$("[data-output]").forEach((button) => { button.disabled = true; });
    setComponentState("component-wifi","OFFLINE","error");
    setComponentState("component-server","OFFLINE","error");
    $("#settings-link-state").className = "source-status status-na";
    $("#settings-link-state").innerHTML = "<i></i> DEVICE OFFLINE";
    $("#settings-wifi-state").textContent = "Unavailable";
    $("#settings-ssid").textContent = "—";
    $("#settings-ip").textContent = "—";
    $("#settings-server-state").textContent = "Unavailable";
    $("#settings-port").textContent = "—";
    $("#settings-output").textContent = "—";
    $("#settings-gpio").textContent = "—";
  }

  function formatConnectionState(value) {
    const normalized = String(value || "unknown").replaceAll("_", " ").trim();
    if (!normalized) return "UNKNOWN";
    return normalized.toLowerCase() === "unavailable" ? "Unavailable" : normalized.toUpperCase();
  }

  function updateConnection(data) {
    state.status = data;
    state.apiAvailable = true;
    const wifi = data.wifi || {};
    const wifiState = String(wifi.state || "unknown").toLowerCase();
    const wifiConnected = wifiState === "connected";
    const serverState = String(data.server || "unknown").toLowerCase();
    const serverRunning = serverState === "running";
    const outputOn = data.output === true;
    const ip = wifi.ip || "";
    const port = Number(data.port) || 80;
    const gpio = Number.isFinite(Number(data.gpio)) ? Number(data.gpio) : "—";
    const hardwareSwitch = data.switch && typeof data.switch === "object"
      ? data.switch : {};
    const switchLabel = hardwareSwitch.valid !== true
      ? "NOT READY"
      : (hardwareSwitch.boot_lockout === true
        ? "ON (BOOT LOCKOUT)"
        : (hardwareSwitch.on === true ? "ON" : "OFF"));
    const outputSource = ["boot", "hardware", "web"].includes(
      String(data.output_source || "").toLowerCase()
    ) ? String(data.output_source).toUpperCase() : "UNKNOWN";

    setLanguageText($("#hardware-switch-state"), switchLabel);
    setLanguageText($("#output-source-state"), outputSource);

    $("#topbar-connect").dataset.state = wifiConnected && serverRunning ? "online" : "waiting";
    $("#topbar-connect-text").textContent = serverRunning ? "DEVICE ONLINE" : (wifiConnected ? "WI-FI CONNECTED" : "DEVICE LINKED");
    $("#device-live-dot").classList.toggle("online",serverRunning);
    $("#sidebar-status-dot").classList.toggle("online",serverRunning);
    $("#sidebar-status-title").textContent = serverRunning ? "Device online" : "Device connected";
    $("#sidebar-status-caption").textContent = serverRunning ? "HTTP interface active" : "Waiting for server";

    setLanguageText($("#wifi-ssid"),
      wifiConnected && wifi.ssid ? wifi.ssid :
        formatConnectionState(wifiConnected ? "connected" : wifiState),
      wifiConnected && Boolean(wifi.ssid));
    $("#wifi-ip").textContent = ip ? "IPv4 · " + ip : "IP address unavailable";
    $("#wifi-state-detail").textContent = "STATION " + formatConnectionState(wifiState);
    setTag($("#wifi-state-tag"),
      wifiConnected ? "CONNECTED" : formatConnectionState(wifiState),
      wifiConnected ? "online" : "error");
    $("#server-address").textContent = serverRunning && ip ? ip : (serverState === "waiting" ? "Waiting…" : "—");
    $("#server-description").textContent = serverRunning ? "HTTP interface listening" : "Server " + serverState;
    $("#server-port").textContent = serverRunning ? String(port) : "—";
    setTag($("#server-state-tag"),serverState.toUpperCase(),serverRunning ? "online" : (serverState === "error" ? "error" : ""));
    $("#output-state").textContent = outputOn ? "ON" : "OFF";
    $("#output-pin").textContent = "BOARD_OPTO_AND_LED · GPIO " + gpio;
    setTag($("#output-state-tag"),outputOn ? "OUTPUT HIGH" : "OUTPUT LOW",outputOn ? "online" : "");
    $("#output-visual").dataset.outputState = outputOn ? "on" : "off";
    $("#output-visual-label").textContent = outputOn ? "OUTPUT ON" : "OUTPUT OFF";
    $("#output-control-title").textContent = outputOn ? "Output is active" : "Output is inactive";
    $("#output-control-description").textContent = outputOn ? "GPIO " + gpio + " is currently driven HIGH." : "GPIO " + gpio + " is currently driven LOW.";
    $("#output-live-indicator").innerHTML = "<i></i> DEVICE LINK";
    $("#output-feedback").textContent = "Synced with the ESP32-S3.";
    $$("[data-output]").forEach((button) => { button.disabled = state.pending || !serverRunning; });

    setComponentState("component-wifi",wifiConnected ? "CONNECTED" : wifiState.toUpperCase(),wifiConnected ? "online" : "error");
    setComponentState("component-server",serverState.toUpperCase(),serverRunning ? "online" : (serverState === "error" ? "error" : ""));
    $("#settings-link-state").className = "source-status " + (serverRunning ? "status-live" : "status-na");
    $("#settings-link-state").innerHTML = "<i></i> " + (serverRunning ? "DEVICE LINK ACTIVE" : "DEVICE LINK");
    $("#settings-wifi-state").textContent = formatConnectionState(wifiState);
    setLanguageText($("#settings-ssid"), wifi.ssid || "—", Boolean(wifi.ssid));
    setLanguageText($("#settings-ip"), ip || "—", Boolean(ip));
    $("#settings-server-state").textContent = serverState.toUpperCase();
    $("#settings-port").textContent = String(port);
    $("#settings-output").textContent = outputOn ? "ON · HIGH" : "OFF · LOW";
    $("#settings-gpio").textContent = "GPIO " + gpio;
  }

  async function refreshStatus() {
    if (!state.auth.authenticated || state.statusPending) return;
    state.statusPending = true;
    try {
      const data = await requestJson("/api/status");
      if (!data || typeof data !== "object" || typeof data.output !== "boolean") throw new Error("Invalid device status response");
      updateConnection(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      if (state.apiAvailable) showToast("Lost connection to the device.");
      setConnectionUnavailable();
    } finally {
      state.statusPending = false;
    }
  }

  function valueAtPath(object, path) {
    return path.split(".").reduce((value, key) => value == null ? undefined : value[key], object);
  }

  function renderTelemetryValues(data) {
    $$("[data-telemetry-value]").forEach((element) => {
      const value = valueAtPath(data, element.dataset.telemetryValue);
      if (value === null || value === undefined || value === "") {
        element.textContent = "--";
        return;
      }
      if (typeof value === "number") {
        const format = element.dataset.telemetryFormat;
        if (format === "bytes") {
          element.textContent = formatFileSize(value);
          return;
        }
        if (format === "uptime") {
          element.textContent = formatUptime(value);
          return;
        }
        const scale = Number(element.dataset.telemetryScale) || 1;
        const decimals = element.dataset.decimals !== undefined
          ? Math.max(0, Math.min(3, Number(element.dataset.decimals)))
          : (element.dataset.telemetryValue.endsWith("energy_wh") ? 0 : 2);
        const scaled = value * scale;
        element.textContent = Number.isFinite(scaled)
          ? new Intl.NumberFormat(undefined, { minimumFractionDigits: decimals, maximumFractionDigits: decimals }).format(scaled)
          : "--";
        return;
      }
      element.textContent = String(value);
    });
  }

  function updateSystemMonitor(data) {
    const sdState = $("#system-sd-state");
    const sdCapacity = $("#system-sd-capacity");
    const system = data && data.system ? data.system : null;
    const memory = system && system.memory ? system.memory : {};
    const storage = system && system.storage ? system.storage : {};
    const nvs = storage.nvs || {};
    const sd = storage.sd || {};
    const littlefs = storage.littlefs || {};

    const unavailablePaths = [];
    if (!memory.internal_sram || memory.internal_sram.valid !== true) {
      unavailablePaths.push(
        "system.memory.internal_sram.free_bytes",
        "system.memory.internal_sram.largest_free_block_bytes",
        "system.memory.internal_sram.total_bytes"
      );
    }
    if (!memory.psram || memory.psram.valid !== true) {
      unavailablePaths.push(
        "system.memory.psram.free_bytes",
        "system.memory.psram.largest_free_block_bytes",
        "system.memory.psram.total_bytes"
      );
    }
    const taskStacks = memory.task_stacks || {};
    ["core0_stack", "core1_stack"].forEach((taskName) => {
      const task = taskStacks[taskName];
      if (!task || task.valid !== true) {
        ["minimum_free_bytes", "peak_used_bytes", "total_bytes"].forEach((field) => {
          unavailablePaths.push("system.memory.task_stacks." + taskName + "." + field);
        });
      }
    });
    if (nvs.valid !== true) {
      unavailablePaths.push(
        "system.storage.nvs.used_entries",
        "system.storage.nvs.total_entries",
        "system.storage.nvs.available_entries"
      );
    }
    if (data && data.ina226 && data.ina226.valid !== true) {
      unavailablePaths.push("ina226.bus_voltage_v");
    }
    unavailablePaths.forEach((path) => {
      const selector = '[data-telemetry-value="' + path + '"]';
      $$(selector).forEach((element) => { element.textContent = "--"; });
    });

    if (!sdState || !sdCapacity) return;
    if (!system) {
      sdState.textContent = "Waiting";
      sdCapacity.textContent = "Awaiting system snapshot";
    } else if (sd.enabled !== true) {
      sdState.textContent = "Disabled";
      sdCapacity.textContent = "SD-card support is disabled in this build";
    } else if (sd.mounted !== true) {
      sdState.textContent = "Not mounted";
      sdCapacity.textContent = "Insert and mount a card to read capacity";
    } else if (sd.valid === true) {
      sdState.textContent = "Mounted";
      sdCapacity.textContent = formatFileSize(sd.free_bytes) + " free / " +
        formatFileSize(sd.total_bytes) + " total";
    } else {
      sdState.textContent = "Mounted";
      sdCapacity.textContent = "Filesystem capacity is temporarily unavailable";
    }

    const littlefsState = $("#system-littlefs-state");
    const littlefsCapacity = $("#system-littlefs-capacity");
    if (littlefsState && littlefsCapacity) {
      if (!system || !littlefs.partition_present) {
        littlefsState.textContent = "Unavailable";
        littlefsCapacity.textContent = "Partition not found";
      } else if (littlefs.mounted === true && littlefs.valid === true) {
        littlefsState.textContent = "Mounted";
        littlefsCapacity.textContent = formatFileSize(littlefs.used_bytes) + " used / " +
          formatFileSize(littlefs.total_bytes) + " total · " +
          formatFileSize(littlefs.free_bytes) + " free";
      } else {
        littlefsState.textContent = "Not mounted";
        littlefsCapacity.textContent = formatFileSize(littlefs.partition_size_bytes) +
          " reserved partition · filesystem not mounted";
      }
    }
  }

  function updateDeviceIndicators(data) {
    const systemStorage = data.system && data.system.storage
      ? data.system.storage : {};
    const nvs = systemStorage.nvs || {};
    const sd = systemStorage.sd || {};
    const littlefs = systemStorage.littlefs || {};
    const devices = {
      rtc: data.rtc,
      ina226: data.ina226,
      pzem004t: data.pzem004t,
      pzem017: data.pzem017,
      mcu_temperature: data.mcu_temperature,
      ds18b20: data.ds18b20,
      nvs: { status: nvs.valid === true ? "ready" : "unavailable", valid: nvs.valid === true },
      sd: {
        status: sd.enabled !== true ? "disabled" :
          (sd.mounted === true
            ? (sd.valid === true ? "ready" : "unavailable")
            : "not_mounted"),
        valid: sd.mounted === true && sd.valid === true
      },
      littlefs: {
        status: littlefs.mounted === true
          ? (littlefs.valid === true ? "ready" : "unavailable")
          : (littlefs.partition_present === true ? "not_mounted" : "unavailable"),
        valid: littlefs.mounted === true && littlefs.valid === true
      }
    };
    $$("[data-device-status]").forEach((element) => {
      const device = devices[element.dataset.deviceStatus];
      if (!device) return;
      const status = String(device.status || (device.valid ? "ready" : "unavailable")).toLowerCase();
      const ready = status === "ready" && device.valid === true;
      const failed = status === "unavailable" || status === "recovering" || status === "unknown";
      element.classList.remove("online", "error", "state-na", "status-na", "status-live", "status-error");
      if (element.classList.contains("component-state")) {
        if (ready) element.classList.add("online");
        else if (failed) element.classList.add("error");
        else element.classList.add("state-na");
      } else if (ready) {
        element.classList.add("status-live");
      } else if (failed) {
        element.classList.add("status-error");
      } else {
        element.classList.add("status-na");
      }
      const labels = {
        disabled: "DISABLED", uninitialized: "STARTING", ready: "READY",
        not_mounted: "NOT MOUNTED", unavailable: "UNAVAILABLE",
        recovering: "RECOVERING", unknown: "UNKNOWN"
      };
      element.innerHTML = "<i></i> " + (labels[status] || "UNKNOWN");
    });
  }

  function setTelemetryUnavailable(label) {
    state.telemetry = null;
    renderTelemetryValues({});
    updateBatteryIcons(null);
    updateSystemMonitor(null);
    updateDeviceIndicators({
      rtc: { status: "uninitialized", valid: false },
      ina226: { status: "uninitialized", valid: false },
      pzem004t: { status: "uninitialized", valid: false },
      pzem017: { status: "uninitialized", valid: false },
      mcu_temperature: { valid: false },
      ds18b20: { status: "uninitialized", valid: false },
      nvs: { status: "uninitialized", valid: false },
      sd: { status: "uninitialized", valid: false }
    });
    const indicator = $("[data-telemetry-state]");
    if (indicator) indicator.textContent = label;
  }

  function updateBatteryIcons(data) {
    const batteries = [
      { key: "main", source: data && data.main_battery, maxWidth: 15 },
      { key: "mcu", source: data && data.mcu_battery, maxWidth: 9 },
      { key: "mcu-hero", source: data && data.mcu_battery, maxWidth: 72 }
    ];
    batteries.forEach(({ key, source, maxWidth }) => {
      const valid = source && source.soc_valid === true;
      const percent = valid ? Number(source.soc_percent) : NaN;
      const usable = Number.isFinite(percent) && percent >= 0 && percent <= 100;
      const width = usable ? maxWidth * percent / 100 : 0;
      document.querySelectorAll('[data-battery-fill="' + key + '"]').forEach(fill => {
        fill.setAttribute("width", String(width));
      });
    });
  }

  function updateTelemetry(data) {
    if (!data || data.available !== true) {
      setTelemetryUnavailable(data && data.reason === "no_snapshot" ? "WAITING FOR SNAPSHOT" : "NO SENSOR DATA");
      return;
    }
    state.telemetry = data;
    renderTelemetryValues(data);
    updateBatteryIcons(data);
    updateSystemMonitor(data);
    updateDeviceIndicators(data);
    const indicator = $("[data-telemetry-state]");
    if (indicator) {
      const age = Number(data.sample_age_ms);
      indicator.textContent = "LIVE SNAPSHOT · #" + (Number(data.sequence) || 0) +
        (Number.isFinite(age) ? " · " + age + " ms old" : "");
    }
    const batteryAlarm = $("#pzem017-alarm-state");
    if (batteryAlarm) {
      if (!data.pzem017 || data.pzem017.valid !== true) {
        batteryAlarm.textContent = "UNKNOWN";
      } else if (data.pzem017.high_voltage_alarm && data.pzem017.low_voltage_alarm) {
        batteryAlarm.textContent = "HIGH + LOW";
      } else if (data.pzem017.high_voltage_alarm) {
        batteryAlarm.textContent = "HIGH VOLTAGE";
      } else if (data.pzem017.low_voltage_alarm) {
        batteryAlarm.textContent = "LOW VOLTAGE";
      } else {
        batteryAlarm.textContent = "CLEAR";
      }
    }
    const outputAlarm = $("#pzem004t-alarm-state");
    if (outputAlarm) {
      outputAlarm.textContent = !data.pzem004t || data.pzem004t.valid !== true
        ? "Waiting for PZEM-004T"
        : (data.pzem004t.alarm ? "Meter alarm asserted" : "No meter alarm");
    }
    const summary = $("#main-battery-summary");
    if (summary) {
      summary.textContent = data.pzem017 && data.pzem017.valid
        ? "PZEM-017 data received"
        : "Waiting for PZEM-017 data";
    }
  }


  async function refreshTelemetryHistory(forceRefresh = false) {
    if (!state.auth.authenticated || state.historyPending) return;

    const dateInput = $("#telemetry-history-date");
    const requestedDate = dateInput ? dateInput.value : "";
    if (!forceRefresh && requestedDate) return;

    const policyInput = $("#telemetry-history-missing");
    const policy = policyInput && policyInput.value === "zero"
      ? "zero" : "unavailable";
    state.historyMissingPolicy = policy;
    state.historyPending = true;

    try {
      const query = "missing=" + encodeURIComponent(policy) +
        (requestedDate ? "&date=" + encodeURIComponent(requestedDate) : "");
      const data = await requestJson("/api/telemetry/history?" + query);
      state.historyAvailable = data && data.available === true;
      state.historyDate = data && typeof data.date === "string" ? data.date : "";
      if (!state.historyAvailable) {
        state.history = {
          "pzem017.voltage_v": [],
          "pzem004t.active_power_w": [],
          "ina226.power_w": []
        };
        renderCharts(data && data.reason === "no_file" ? "NO CSV FILE" : "NO HISTORY");
        return;
      }

      const samples = Array.isArray(data.samples) ? data.samples : [];
      state.history = {
        "pzem017.voltage_v": samples.map((sample) => ({
          sequence: Number(sample.sequence),
          value: sample.pzem017_voltage_v === null ? null : Number(sample.pzem017_voltage_v),
          valid: sample.pzem017_voltage_valid === true,
          zeroFilled: sample.pzem017_voltage_zero_filled === true
        })),
        "pzem004t.active_power_w": samples.map((sample) => ({
          sequence: Number(sample.sequence),
          value: sample.pzem004t_active_power_w === null ? null : Number(sample.pzem004t_active_power_w),
          valid: sample.pzem004t_power_valid === true,
          zeroFilled: sample.pzem004t_power_zero_filled === true
        })),
        "ina226.power_w": samples.map((sample) => ({
          sequence: Number(sample.sequence),
          value: sample.ina226_power_w === null ? null : Number(sample.ina226_power_w),
          valid: sample.ina226_power_valid === true,
          zeroFilled: sample.ina226_power_zero_filled === true
        }))
      };
      renderCharts();
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      state.historyAvailable = false;
      renderCharts("HISTORY UNAVAILABLE");
    } finally {
      state.historyPending = false;
    }
  }

  function renderCharts(unavailableLabel) {
    Object.entries(state.history).forEach(([key, samples]) => {
      const line = $('[data-chart-line="' + key + '"]');
      const area = $('[data-chart-area="' + key + '"]');
      const empty = $('[data-chart-empty="' + key + '"]');
      const status = $('[data-chart-status="' + key + '"]');
      if (!line) return;

      const drawable = samples.filter((sample) =>
        Number.isFinite(sample.value) &&
        (sample.valid === true || sample.zeroFilled === true));
      const measuredCount = samples.filter((sample) => sample.valid === true).length;
      const zeroCount = samples.filter((sample) => sample.zeroFilled === true).length;

      if (!state.historyAvailable || drawable.length < 2) {
        line.setAttribute("d", "");
        if (area) area.setAttribute("d", "");
        if (empty) {
          empty.hidden = false;
          const title = $("strong", empty);
          const detail = $("small", empty);
          if (title) {
            title.textContent = translateValue(!state.historyAvailable
              ? (unavailableLabel || "No telemetry history")
              : (drawable.length === 1 ? "One valid sample" : "No valid samples"));
          }
          if (detail) {
            detail.textContent = translateValue(!state.historyAvailable
              ? "No readable electrical.csv history exists for the selected date."
              : "Unavailable measurements remain gaps; choose Zero-fill only when zero is an intentional assumption.");
          }
        }
        if (status) {
          status.textContent = translateValue(!state.historyAvailable
            ? (unavailableLabel || "NO HISTORY")
            : (drawable.length === 1 ? "1 VALID SAMPLE" : "NO VALID SAMPLES"));
        }
        return;
      }

      const values = drawable.map((sample) => sample.value);
      let min = Math.min.apply(null, values);
      let max = Math.max.apply(null, values);
      if (max === min) {
        const padding = Math.max(Math.abs(max) * 0.05, 0.5);
        min -= padding;
        max += padding;
      }
      const range = max - min;
      const denominator = Math.max(samples.length - 1, 1);
      let penDown = false;
      const path = [];
      const areaPaths = [];
      let segment = [];
      const finishAreaSegment = () => {
        if (segment.length >= 2) {
          const first = segment[0];
          const last = segment[segment.length - 1];
          const upperEdge = segment.slice(1)
            .map((point) => "L" + point.x.toFixed(1) + " " + point.y.toFixed(1))
            .join(" ");
          areaPaths.push(
            "M" + first.x.toFixed(1) + " " + first.y.toFixed(1) + " " +
            upperEdge + " L" + last.x.toFixed(1) + " 230 L" +
            first.x.toFixed(1) + " 230 Z"
          );
        }
        segment = [];
      };
      samples.forEach((sample, index) => {
        const isDrawable = Number.isFinite(sample.value) &&
          (sample.valid === true || sample.zeroFilled === true);
        if (!isDrawable) {
          penDown = false;
          finishAreaSegment();
          return;
        }
        const x = (index / denominator) * 900;
        const y = 230 - ((sample.value - min) / range) * 200;
        path.push((penDown ? "L" : "M") + x.toFixed(1) + " " + y.toFixed(1));
        segment.push({ x, y });
        penDown = true;
      });
      finishAreaSegment();
      line.setAttribute("d", path.join(" "));
      if (area) area.setAttribute("d", areaPaths.join(" "));
      if (empty) empty.hidden = true;
      if (status) {
        status.textContent = measuredCount + " " + translateValue("VALID") +
          " · " + samples.length + " " + translateValue("ROWS") +
          (zeroCount > 0 ? " · " + zeroCount + " " + translateValue("ZERO-FILLED") : "");
      }
    });
  }



  function updateFileState(text, tone) {
    const stateBadge = $("#files-state");
    const indicator = $("#storage-indicator");
    if (stateBadge) {
      stateBadge.className = "source-status " + (tone === "online" ? "status-live" : tone === "error" ? "status-error" : "status-na");
      stateBadge.innerHTML = "<i></i> " + text;
    }
    if (indicator) {
      indicator.className = "storage-indicator " + (tone || "");
      indicator.innerHTML = "<i></i> " + text;
    }
  }

  function setFileMessage(title, description, countLabel) {
    $("#file-empty-title").textContent = title;
    $("#file-empty-description").textContent = description;
    $("#file-count").textContent = countLabel || "0 ITEMS";
    $("#file-empty").hidden = false;
    $("#file-rows").hidden = true;
    $("#file-rows").replaceChildren();
    closeStorageDialog();
  }

  function formatUptime(seconds) {
    const value = Math.max(0, Math.floor(Number(seconds) || 0));
    const days = Math.floor(value / 86400);
    const hours = Math.floor((value % 86400) / 3600);
    const minutes = Math.floor((value % 3600) / 60);
    const secs = value % 60;
    return days > 0
      ? days + "d " + String(hours).padStart(2, "0") + "h"
      : String(hours).padStart(2, "0") + ":" +
        String(minutes).padStart(2, "0") + ":" +
        String(secs).padStart(2, "0");
  }

  function formatFileSize(bytes) {
    const value = Number(bytes);
    if (!Number.isFinite(value) || value < 0) return "—";
    if (value < 1024) return value + " B";
    if (value < 1024 * 1024) return (value / 1024).toFixed(1) + " KB";
    if (value < 1024 * 1024 * 1024) return (value / (1024 * 1024)).toFixed(1) + " MB";
    return (value / (1024 * 1024 * 1024)).toFixed(1) + " GB";
  }

  function fileApiBase() {
    return state.filesSource === "flash" ? "/api/flash-files" : "/api/files";
  }

  function isFilesystemSource() {
    return state.filesSource === "sd" || state.filesSource === "flash";
  }

  function renderFilePathBreadcrumbs() {
    const sourceButton = $("#file-source-label");
    const crumbs = $("#file-path-label");
    if (!sourceButton || !crumbs) return;

    const sourceName = state.filesSource === "nvs"
      ? "NVS FLASH" : state.filesSource === "flash" ? "INTERNAL FLASH" : "SD CARD";
    sourceButton.textContent = translateValue(sourceName);
    sourceButton.title = "Go to " + sourceName.toLowerCase() + " root";
    $("#file-path-home").title = sourceButton.title;
    $("#file-path-home").setAttribute("aria-label", sourceButton.title);

    crumbs.replaceChildren();
    const segments = state.filesSource === "nvs"
      ? (state.filesNamespace ? [state.filesNamespace] : [])
      : state.filesPath.split("/").filter(Boolean);

    let pathPrefix = "";
    segments.forEach((segment, index) => {
      const separator = document.createElement("span");
      separator.className = "file-path-separator";
      separator.setAttribute("aria-hidden", "true");
      separator.textContent = "/";

      const crumb = document.createElement("button");
      crumb.type = "button";
      crumb.className = "file-path-link file-path-segment";
      crumb.dataset.noTranslate = "true";
      crumb.textContent = segment;
      crumb.title = segment;
      crumb.setAttribute("aria-label", "Open " + segment);
      if (index === segments.length - 1) {
        crumb.setAttribute("aria-current", "location");
      }

      if (state.filesSource === "nvs") {
        const targetNamespace = segment;
        crumb.addEventListener("click", () => navigateToNvsNamespace(targetNamespace));
      } else {
        pathPrefix += "/" + segment;
        const targetPath = pathPrefix;
        crumb.addEventListener("click", () => navigateToFilePath(targetPath));
      }

      crumbs.append(separator, crumb);
    });
  }

  function navigateToFileRoot() {
    if (state.filesSource === "nvs") state.filesNamespace = "";
    else state.filesPath = "/";
    clearFilesSelection();
    closeStorageDialog();
    renderFilePathBreadcrumbs();
    refreshFiles();
  }

  function navigateToFilePath(path) {
    if (!isFilesystemSource()) return;
    const normalized = "/" + String(path || "").split("/").filter(Boolean).join("/");
    state.filesPath = normalized === "" ? "/" : normalized;
    clearFilesSelection();
    closeStorageDialog();
    renderFilePathBreadcrumbs();
    refreshFiles();
  }

  function navigateToNvsNamespace(namespace) {
    if (state.filesSource !== "nvs") return;
    state.filesNamespace = String(namespace || "");
    clearFilesSelection();
    closeStorageDialog();
    renderFilePathBreadcrumbs();
    refreshFiles();
  }

  function currentFileRelativePath(name) {
    const directory = state.filesPath === "/" ? "" : state.filesPath.slice(1) + "/";
    return directory + name;
  }

  function selectedFilePaths() {
    if (!isFilesystemSource() || !state.files || !Array.isArray(state.files.items)) return [];
    return state.files.items
      .filter((entry) => entry && entry.type !== "directory" &&
        state.filesSelectedPaths.has(currentFileRelativePath(entry.name)))
      .map((entry) => currentFileRelativePath(entry.name));
  }

  function updateStorageSourceTabs() {
    const isNvs = state.filesSource === "nvs";
    const isFlash = state.filesSource === "flash";
    const sd = $("#storage-source-sd");
    const flash = $("#storage-source-flash");
    const nvs = $("#storage-source-nvs");
    sd.classList.toggle("active", !isNvs && !isFlash);
    flash.classList.toggle("active", isFlash);
    nvs.classList.toggle("active", isNvs);
    sd.setAttribute("aria-pressed", String(!isNvs && !isFlash));
    flash.setAttribute("aria-pressed", String(isFlash));
    nvs.setAttribute("aria-pressed", String(isNvs));
    $("#file-source-label").textContent = translateValue(
      isNvs ? "NVS FLASH" : isFlash ? "INTERNAL FLASH" : "SD CARD");
    const head = $("#file-table-head");
    if (head) head.classList.toggle("file-table-head-nvs", isNvs);

    const canManage = isFilesystemSource() && isAdminRole();
    const busyMutation = state.filesManagePending || state.filesUploadPending;
    const newFolder = $("#file-new-folder-trigger");
    const upload = $("#file-upload-trigger");
    const download = $("#file-download-selected-trigger");
    const deleteSelected = $("#file-delete-selected-trigger");
    const formatFlash = $("#file-format-flash-trigger");
    if (newFolder) {
      newFolder.hidden = !canManage;
      newFolder.disabled = busyMutation || state.filesPending;
    }
    if (upload) {
      upload.hidden = !canManage;
      upload.disabled = busyMutation || state.filesPending;
    }
    const downloadCount = selectedFilePaths().length;
    if (download) {
      download.hidden = !canManage;
      download.disabled = !canManage || downloadCount === 0 || busyMutation || state.filesPending;
      const label = $("#file-download-selected-label");
      if (label) label.textContent = translateValue("Download (") + downloadCount + ")";
    }
    if (deleteSelected) {
      const count = state.filesSelectedPaths.size;
      deleteSelected.hidden = !canManage;
      deleteSelected.disabled = !canManage || count === 0 || busyMutation || state.filesPending;
      deleteSelected.classList.toggle("has-selection", canManage && count > 0);
      const label = $("#file-delete-selected-label");
      if (label) label.textContent = translateValue("DELETE (") + count + ")";
    }
    if (formatFlash) {
      const needsFormat = isFlash && state.files && state.files.available !== true &&
        state.files.reason === "not_mounted";
      formatFlash.hidden = !needsFormat || !isAdminRole();
      formatFlash.disabled = busyMutation || state.filesPending;
    }
    const refresh = $("#file-refresh");
    if (refresh) refresh.disabled = state.filesPending || busyMutation;
  }

  function clearFilesSelection() {
    state.filesSelectedPaths.clear();
    updateStorageSourceTabs();
  }

  function createStorageRow(rows, nameText, typeText, sizeText, className, onClick, ariaLabel, selectionPath, nvsReadOnlyRadio = false) {
    const selectable = typeof selectionPath === "string" && selectionPath.length > 0;
    const readOnlyRadio = Boolean(nvsReadOnlyRadio);
    const row = document.createElement(selectable || readOnlyRadio ? "div" : (onClick ? "button" : "div"));
    if (onClick && !selectable && !readOnlyRadio) row.type = "button";
    row.className = "file-row" + (className ? " " + className : "");
    const isFolder = typeText === "Folder" || typeText === "Namespace";
    const name = document.createElement(selectable || readOnlyRadio ? "button" : "span");
    if (selectable || readOnlyRadio) name.type = "button";
    name.className = "file-row-name" + (selectable || readOnlyRadio ? " file-row-name-button" : "");
    const icon = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    icon.setAttribute("viewBox", "0 0 24 24");
    icon.setAttribute("aria-hidden", "true");
    icon.classList.add("storage-entry-icon");
    const path = document.createElementNS("http://www.w3.org/2000/svg", "path");
    path.setAttribute("d", isFolder
      ? "M2.75 7.25A2.25 2.25 0 0 1 5 5h5l2 2h7A2.25 2.25 0 0 1 21.25 9.25v8.5A2.25 2.25 0 0 1 19 20H5a2.25 2.25 0 0 1-2.25-2.25z"
      : "M6 2.75h7l5 5v13.5H6z");
    icon.append(path);
    if (!isFolder) {
      const fold = document.createElementNS("http://www.w3.org/2000/svg", "path");
      fold.setAttribute("d", "M13 2.75v5h5M8.5 12h7M8.5 15.5h7");
      icon.append(fold);
    }
    const label = document.createElement("span");
    label.dataset.noTranslate = "true";
    label.textContent = nameText;
    name.append(icon, label);
    const type = document.createElement("span");
    type.textContent = typeText;
    const size = document.createElement("span");
    size.textContent = sizeText;
    if (selectable) {
      const checkbox = document.createElement("input");
      checkbox.type = "checkbox";
      checkbox.className = "file-row-select";
      checkbox.checked = state.filesSelectedPaths.has(selectionPath);
      checkbox.setAttribute("aria-label", "Select " + nameText);
      row.classList.add("file-row-selectable");
      row.classList.toggle("is-selected", checkbox.checked);
      checkbox.addEventListener("change", () => {
        if (checkbox.checked) state.filesSelectedPaths.add(selectionPath);
        else state.filesSelectedPaths.delete(selectionPath);
        row.classList.toggle("is-selected", checkbox.checked);
        updateStorageSourceTabs();
      });
      if (onClick) name.addEventListener("click", onClick);
      if (ariaLabel) name.setAttribute("aria-label", ariaLabel);
      /* SD selection sits at the far right, matching the NVS row marker. */
      row.append(name, type, size, checkbox);
    } else if (readOnlyRadio) {
      const radio = document.createElement("input");
      radio.type = "radio";
      radio.className = "file-row-readonly-radio";
      radio.disabled = true;
      radio.tabIndex = -1;
      radio.setAttribute("aria-label", "Read-only NVS entry; selection is disabled");
      row.classList.add("file-row-nvs");
      if (onClick) name.addEventListener("click", onClick);
      if (ariaLabel) name.setAttribute("aria-label", ariaLabel);
      row.append(name, type, size, radio);
    } else {
      const gutter = document.createElement("span");
      gutter.className = "file-row-gutter";
      gutter.setAttribute("aria-hidden", "true");
      row.append(name, type, size, gutter);
      if (onClick) {
        if (ariaLabel) row.setAttribute("aria-label", ariaLabel);
        row.addEventListener("click", onClick);
      }
    }
    rows.append(row);
  }

  function navigateToParentDirectory() {
    if (state.filesSource === "nvs") {
      if (!state.filesNamespace) return;
      state.filesNamespace = "";
      clearFilesSelection();
      closeStorageDialog();
    } else {
      const parts = state.filesPath.split("/").filter(Boolean);
      if (!parts.length) return;
      parts.pop();
      state.filesPath = parts.length ? "/" + parts.join("/") : "/";
      clearFilesSelection();
    }
    renderFilePathBreadcrumbs();
    refreshFiles();
  }

  function showStorageDialog(title, meta, content, downloadHref = "", previewMode = "text") {
    setLanguageText($("#storage-dialog-title"), title || "File preview", Boolean(title));
    $("#storage-dialog-meta").dataset.noTranslate = "true";
    $("#storage-dialog-content").dataset.noTranslate = "true";
    $("#storage-dialog-content").classList.toggle("storage-hex-preview", previewMode === "hex");
    $("#storage-dialog-meta").textContent = meta || "";
    $("#storage-dialog-content").textContent = content || "";
    const download = $("#storage-dialog-download");
    download.hidden = !downloadHref;
    download.href = downloadHref || "#";
    $("#storage-file-dialog").hidden = false;
    $("#storage-dialog-close").focus();
  }

  function closeStorageDialog() {
    const dialog = $("#storage-file-dialog");
    if (dialog) dialog.hidden = true;
  }

  async function openStorageFile(relativePath, displayName) {
    if (!state.auth.authenticated || state.filePreviewPending || !isFilesystemSource()) return;
    state.filePreviewPending = true;
    const apiBase = fileApiBase();
    try {
      const data = await requestJson(apiBase + "/read?path=" + encodeURIComponent(relativePath));
      if (data.available !== true) {
        showToast(data.reason === "not_mounted" ? "This storage volume is not mounted." : "File preview is unavailable.");
        return;
      }
      const previewDescription = data.binary === true
        ? "Binary file · preview not shown"
        : data.truncated ? "Preview truncated to 1 KB" : "Text file";
      const metadata = formatFileSize(data.size_bytes) + " · " + previewDescription;
      const downloadHref = apiBase + "/download?path=" + encodeURIComponent(relativePath);
      showStorageDialog(data.name || displayName, metadata, data.preview || "",
                        downloadHref, data.preview_mode || "text");
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      if (error && error.code === "preview_too_large") {
        const data = error.details || {};
        const size = Number(data.size_bytes) || 0;
        const downloadHref = apiBase + "/download?path=" + encodeURIComponent(relativePath);
        showStorageDialog(
          displayName || "File preview",
          size > 0 ? formatFileSize(size) + " · Preview size limit" : "Preview size limit",
          "This file is larger than the 64 KiB preview limit. Download the original file to inspect it.",
          downloadHref);
        return;
      }
      showToast("Could not open that file.");
    } finally {
      state.filePreviewPending = false;
    }
  }

  async function uploadSelectedFile() {
    const input = $("#file-upload-input");
    const file = input && input.files ? input.files[0] : null;
    if (!file) return;
    if (!state.auth.authenticated || !isAdminRole() ||
        !isFilesystemSource() || state.filesUploadPending) {
      input.value = "";
      return;
    }

    const maxBytes = 8 * 1024 * 1024;
    if (file.size > maxBytes) {
      showToast("Files larger than 8 MiB cannot be uploaded.");
      input.value = "";
      return;
    }

    const relativePath = (state.filesPath === "/"
      ? "" : state.filesPath.slice(1) + "/") + file.name;
    state.filesUploadPending = true;
    updateStorageSourceTabs();
    updateFileState("UPLOADING", "");
    try {
      await requestJson(fileApiBase() + "/upload?path=" + encodeURIComponent(relativePath), {
        method: "POST",
        headers: { "Content-Type": "application/octet-stream" },
        body: file
      });
      showToast("Upload complete: " + file.name);
      await refreshFiles();
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      if (error && error.code === "file_exists") {
        showToast("A file with that name already exists. Rename it on your computer and retry.");
      } else if (error && error.code === "upload_too_large") {
        showToast("Files larger than 8 MiB cannot be uploaded.");
      } else if (error && error.code === "directory_missing") {
        showToast("The selected storage directory is no longer available.");
      } else if (error && error.code === "invalid_path") {
        showToast("The file name or SD-card path is not valid.");
      } else if (error && error.code === "not_mounted") {
        showToast("The selected storage volume is not mounted.");
      } else if (error && error.code === "same_origin_required") {
        showToast("The upload request was rejected by the origin check.");
      } else {
        showToast("The file could not be uploaded. Check the selected storage volume and try again.");
      }
    } finally {
      state.filesUploadPending = false;
      if (input) input.value = "";
      updateStorageSourceTabs();
    }
  }

  async function formatInternalFlash() {
    if (!state.auth.authenticated || !isAdminRole() || state.filesSource !== "flash" ||
        state.filesManagePending || state.filesUploadPending || state.filesPending) return;
    const warning = "This permanently erases ALL contents of the internal 8 MiB storage partition and creates a new LittleFS volume. It does NOT migrate SPIFFS files. Back up any existing data with the previous firmware before proceeding.\n\nFormat internal flash now?";
    if (!window.confirm(warning)) return;
    state.filesManagePending = true;
    updateStorageSourceTabs();
    try {
      await requestJson("/api/flash-files/format", { method: "POST" });
      state.files = null;
      state.filesPath = "/";
      showToast("Internal flash formatted as LittleFS.");
      await refreshFiles();
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else if (error && error.code === "already_mounted") showToast("LittleFS is already mounted.");
      else showToast("Internal flash could not be formatted.");
    } finally {
      state.filesManagePending = false;
      updateStorageSourceTabs();
    }
  }

  async function createStorageFolder() {
    if (!state.auth.authenticated || !isAdminRole() || !isFilesystemSource() ||
        state.filesManagePending || state.filesUploadPending) return;
    const name = window.prompt(translateValue("Folder name"));
    if (name === null) return;
    const folderName = name.trim();
    if (!folderName || folderName === "." || folderName === ".." ||
        /[\\/\x00-\x1f\x7f]/.test(folderName)) {
      showToast(translateValue("Enter one folder name without slashes."));
      return;
    }

    state.filesManagePending = true;
    updateStorageSourceTabs();
    try {
      const path = currentFileRelativePath(folderName);
      await requestJson(fileApiBase() + "/manage?action=mkdir&path=" + encodeURIComponent(path),
                        { method: "POST" });
      showToast(translateValue("Folder created."));
      await refreshFiles();
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else if (error && error.code === "entry_exists") {
        showToast("A file or folder with that name already exists.");
      } else if (error && error.code === "directory_missing") {
        showToast("The selected storage directory is no longer available.");
      } else {
        showToast(translateValue("Could not create that folder."));
      }
    } finally {
      state.filesManagePending = false;
      updateStorageSourceTabs();
    }
  }

  function downloadSelectedFiles() {
    if (!state.auth.authenticated || !isAdminRole() || !isFilesystemSource() ||
        state.filesManagePending || state.filesUploadPending || state.filesPending) return;
    const paths = selectedFilePaths();
    if (paths.length === 0) {
      showToast(translateValue("Select one or more files to download."));
      return;
    }
    const base = fileApiBase();
    for (const path of paths) {
      const link = document.createElement("a");
      link.href = base + "/download?path=" + encodeURIComponent(path);
      link.download = "";
      link.hidden = true;
      document.body.append(link);
      link.click();
      link.remove();
    }
    showToast(translateValue("Started downloading ") + paths.length +
      translateValue(" file(s)."));
  }

  async function deleteSelectedEntries() {
    if (!state.auth.authenticated || !isAdminRole() || !isFilesystemSource() ||
        state.filesManagePending || state.filesUploadPending || state.filesPending) return;
    const paths = Array.from(state.filesSelectedPaths);
    if (paths.length === 0) return;
    const names = paths.map((path) => path.split("/").pop());
    const preview = names.slice(0, 4).join(", ") + (names.length > 4 ? "…" : "");
    const promptText = translateValue("Delete selected items? Files are permanently removed. Folders must be empty.") +
      "\n\n" + preview;
    if (!window.confirm(promptText)) return;

    state.filesManagePending = true;
    updateStorageSourceTabs();
    let deleted = 0;
    let failed = 0;
    let authenticationExpired = false;
    try {
      const base = fileApiBase();
      for (const path of paths) {
        try {
          await requestJson(base + "/manage?action=delete&path=" + encodeURIComponent(path),
                            { method: "POST" });
          deleted++;
        } catch (error) {
          if (error && error.status === 401) {
            authenticationExpired = true;
            break;
          }
          failed++;
        }
      }
      if (authenticationExpired) {
        handleAuthenticationExpired();
        return;
      }
      state.filesSelectedPaths.clear();
      if (failed === 0) {
        showToast(translateValue("Deleted ") + deleted + translateValue(" item(s)."));
      } else {
        showToast(deleted + " deleted; " + failed +
          translateValue(" items could not be deleted. Non-empty folders are kept."));
      }
      await refreshFiles();
    } finally {
      state.filesManagePending = false;
      updateStorageSourceTabs();
    }
  }

  function renderFiles(data) {
    state.files = data;
    updateStorageSourceTabs();
    const isFlash = state.filesSource === "flash";
    const storageName = isFlash ? "Internal flash" : "SD card";
    if (!data || data.available !== true || !Array.isArray(data.items)) {
      renderFilePathBreadcrumbs();
      state.filesSelectedPaths.clear();
      updateStorageSourceTabs();
      const reason = data && data.reason;
      if (reason === "disabled") {
        updateFileState("DISABLED", "");
        $("#storage-summary-title").textContent = "SD-card support is disabled";
        setFileMessage("Storage feature not included", "Enable CONFIG_DEVICES_ENABLE_SD_CARD in this firmware build to use the browser file list.");
      } else if (reason === "not_mounted") {
        updateFileState("NOT MOUNTED", "");
        $("#storage-summary-title").textContent = storageName + " filesystem is not mounted";
        setFileMessage(isFlash ? "LittleFS is not mounted" : "No mounted SD card",
          isFlash
            ? "The partition may contain an older SPIFFS filesystem or may need initialization. It has not been automatically formatted. Back up any existing data before using the explicit Format Flash action."
            : "Mount the SD card using the existing device initialization or terminal check flow, then refresh this page.");
      } else {
        updateFileState("UNAVAILABLE", "error");
        $("#storage-summary-title").textContent = "Storage listing unavailable";
        setFileMessage("Could not retrieve directory listing", "Check the device connection and storage state, then refresh.");
      }
      $("#storage-summary-description").textContent = isFlash
        ? "LittleFS uses the internal 8 MiB storage partition. Mounting never formats it automatically."
        : "The browser only reads the existing SD-card mount; it does not mount or format the card.";
      return;
    }

    state.filesPath = typeof data.path === "string" && data.path.startsWith("/") ? data.path : "/";
    renderFilePathBreadcrumbs();
    const visiblePaths = new Set(data.items.map((entry) => currentFileRelativePath(entry.name)));
    for (const selectedPath of Array.from(state.filesSelectedPaths)) {
      if (!visiblePaths.has(selectedPath)) state.filesSelectedPaths.delete(selectedPath);
    }
    updateStorageSourceTabs();
    const rows = $("#file-rows");
    rows.replaceChildren();
    const hasParent = state.filesPath !== "/";
    if (hasParent) {
      createStorageRow(
        rows, "..", "Folder", "—", "file-row-folder",
        navigateToParentDirectory, "Go to parent directory"
      );
    }
    data.items.forEach((entry) => {
      const isDirectory = entry.type === "directory";
      const relativePath = currentFileRelativePath(entry.name);
      createStorageRow(
        rows,
        entry.name,
        isDirectory ? "Folder" : "File",
        isDirectory ? "—" : formatFileSize(entry.size_bytes),
        isDirectory ? "file-row-folder" : "file-row-key",
        isDirectory ? () => {
          const nextPath = (state.filesPath === "/" ? "" : state.filesPath) + "/" + entry.name;
          navigateToFilePath(nextPath);
        } : () => openStorageFile(relativePath, entry.name),
        isDirectory ? "Open folder " + entry.name : "Open file " + entry.name,
        isAdminRole() ? relativePath : ""
      );
    });

    const count = Number(data.count) || data.items.length;
    $("#file-count").textContent = String(count) + (data.truncated ? "+" : "") + " ITEMS";
    $("#file-empty").hidden = data.items.length > 0 || hasParent;
    rows.hidden = rows.childElementCount === 0;
    $("#file-empty-title").textContent = "This directory is empty";
    $("#file-empty-description").textContent = "No files or folders were found in this directory.";
    $("#storage-summary-title").textContent = storageName + " is mounted";
    $("#storage-summary-description").textContent = data.truncated
      ? "Showing the first " + count + " entries. The list is capped to keep responses bounded."
      : isFlash
        ? "Browse the internal LittleFS volume. Administrators can upload files, create folders, download and delete files or empty folders."
        : translateValue("Browse the mounted SD card. Administrators can upload files, create folders, and delete files or empty folders.");
    updateFileState("MOUNTED", "online");
    updateStorageSourceTabs();
  }

  function renderNvs(data) {
    state.files = data;
    updateStorageSourceTabs();
    if (!data || data.available !== true || !Array.isArray(data.items)) {
      renderFilePathBreadcrumbs();
      updateFileState("UNAVAILABLE", "error");
      $("#storage-summary-title").textContent = "NVS Flash is unavailable";
      $("#storage-summary-description").textContent = "The authenticated privileged session could not read the default NVS partition.";
      setFileMessage("Could not retrieve NVS entries", "Check the device firmware and administrator session, then refresh.");
      return;
    }

    const isNamespaceList = data.kind === "namespaces";
    if (!isNamespaceList && data.kind !== "keys") {
      updateFileState("UNAVAILABLE", "error");
      setFileMessage("Unexpected NVS response", "The device returned an unsupported NVS listing format.");
      return;
    }

    const nextNamespace = isNamespaceList ? "" : String(data.namespace || "");
    if (isNamespaceList || nextNamespace !== state.filesNamespace) {
      closeStorageDialog();
    }
    state.filesNamespace = nextNamespace;
    renderFilePathBreadcrumbs();
    const rows = $("#file-rows");
    rows.replaceChildren();
    const hasParent = !isNamespaceList;
    if (hasParent) {
      createStorageRow(
        rows, "..", "Namespace", "—", "file-row-folder",
        navigateToParentDirectory, "Go to parent directory", "", true
      );
    }

    data.items.forEach((entry) => {
      if (isNamespaceList) {
        createStorageRow(
          rows, entry.name, "Namespace", "—", "file-row-folder",
          () => navigateToNvsNamespace(entry.name),
          "Open NVS namespace " + entry.name, "", true
        );
      } else {
        createStorageRow(
          rows, entry.name, entry.type || "Key",
          formatFileSize(entry.size_bytes), "file-row-key",
          () => openNvsValue(entry.name),
          "Preview NVS key " + entry.name, "", true
        );
      }
    });

    const count = Number(data.count) || data.items.length;
    $("#file-count").textContent = String(count) + (data.truncated ? "+" : "") +
      (isNamespaceList ? " NAMESPACES" : " KEYS");
    $("#file-empty").hidden = data.items.length > 0 || hasParent;
    rows.hidden = rows.childElementCount === 0;
    $("#file-empty-title").textContent = isNamespaceList
      ? "No NVS namespaces found" : "This namespace is empty";
    $("#file-empty-description").textContent = isNamespaceList
      ? "No keys are currently enumerated in the default NVS partition."
      : "No keys were found in this namespace.";

    if (isNamespaceList) {
      const stats = data.stats || {};
      const used = Number(stats.used_entries) || 0;
      const total = Number(stats.total_entries) || 0;
      const namespaces = Number(stats.namespace_count) || data.items.length;
      $("#storage-summary-title").textContent = "NVS Flash is available";
      $("#storage-summary-description").textContent =
        namespaces + " namespaces · " + used + "/" + total +
        " entries used. Administrator-only, read-only inspection.";
    } else {
      $("#storage-summary-title").textContent = "NVS namespace · " + state.filesNamespace;
      $("#storage-summary-description").textContent =
        "Read-only key listing. Select a key to preview its value; binary blobs are shown as metadata only.";
    }
    updateFileState("NVS READY", "online");
  }

  async function openNvsValue(key) {
    if (!state.auth.authenticated || state.filePreviewPending || !state.filesNamespace) return;
    state.filePreviewPending = true;
    try {
      const url = "/api/nvs/value?namespace=" + encodeURIComponent(state.filesNamespace) +
        "&key=" + encodeURIComponent(key);
      const data = await requestJson(url);
      const metadata = String(data.namespace || state.filesNamespace) + " · " +
        String(data.type || "NVS") + " · " + formatFileSize(data.size_bytes);
      showStorageDialog(data.key || key, metadata, data.value || "");
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      showToast("Could not read that NVS value.");
    } finally {
      state.filePreviewPending = false;
    }
  }

  async function refreshFiles() {
    if (!state.auth.authenticated) return;
    if (state.filesPending) {
      state.filesRefreshQueued = true;
      return;
    }
    state.filesPending = true;
    updateStorageSourceTabs();
    const button = $("#file-refresh");
    if (button) button.disabled = true;
    updateFileState("REFRESHING", "");
    const source = state.filesSource;
    const path = state.filesPath;
    const namespace = state.filesNamespace;
    let selectionChanged = false;
    try {
      let url;
      if (source === "nvs") {
        url = namespace
          ? "/api/nvs/keys?namespace=" + encodeURIComponent(namespace)
          : "/api/nvs";
      } else {
        const relativePath = path === "/" ? "" : path.slice(1);
        const base = source === "flash" ? "/api/flash-files" : "/api/files";
        url = base + "?path=" + encodeURIComponent(relativePath);
      }
      const data = await requestJson(url);
      selectionChanged = source !== state.filesSource ||
        (source === "nvs" ? namespace !== state.filesNamespace : path !== state.filesPath);
      if (!selectionChanged) {
        if (source === "nvs") renderNvs(data);
        else renderFiles(data);
      }
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      if (source === "nvs") renderNvs({ available: false, reason: "error" });
      else renderFiles({ available: false, reason: error && error.code ? error.code : "error" });
    } finally {
      state.filesPending = false;
      const refreshQueued = state.filesRefreshQueued;
      state.filesRefreshQueued = false;
      updateStorageSourceTabs();
      if ((selectionChanged || refreshQueued) && state.activePage === "files") refreshFiles();
    }
  }

  function renderClients(data) {
    const list = $("#users-client-list");
    const count = Number(data.count) || 0;
    $("#users-client-count").textContent = count + (count === 1 ? " CLIENT" : " CLIENTS");
    list.replaceChildren();

    if (!Array.isArray(data.clients) || data.clients.length === 0) {
      const empty = document.createElement("div");
      empty.className = "client-empty";
      empty.textContent = "No web clients observed yet. Open the dashboard from another device to see it here.";
      list.append(empty);
      return;
    }

    data.clients.forEach((client) => {
      const row = document.createElement("article");
      row.className = "client-row";
      const identity = document.createElement("div");
      identity.className = "client-identity";
      const title = document.createElement("strong");
      if (client.authenticated) title.dataset.noTranslate = "true";
      title.textContent = client.authenticated ? (client.username || "Administrator") : translateValue("Visitor");
      const subtitle = document.createElement("span");
      subtitle.dataset.noTranslate = "true";
      subtitle.textContent = String(client.ip || "Unknown IP") + " · " + String(client.browser || "Unknown browser");
      identity.append(title, subtitle);

      const details = document.createElement("div");
      details.className = "client-details";
      const stateTag = document.createElement("span");
      stateTag.className = "client-state " + (client.authenticated
        ? (client.role === "owner" ? "is-authenticated is-owner"
          : client.role === "co-owner" ? "is-authenticated is-co-owner"
            : client.role === "admin" ? "is-authenticated is-admin" : "is-authenticated")
        : "is-visitor");
      stateTag.textContent = client.authenticated
        ? (client.role === "owner" ? translateValue("OWNER")
          : client.role === "co-owner" ? translateValue("CO-OWNER")
            : client.role === "admin" ? translateValue("ADMIN") : translateValue("MEMBER"))
        : "VISITOR";
      const activity = document.createElement("span");
      const age = Math.max(0, Number(client.last_seen_seconds) || 0);
      activity.textContent = (client.active ? "Active" : "Inactive") + " · " +
        (age < 60 ? age + "s ago" : Math.floor(age / 60) + "m ago") +
        " · " + (Number(client.requests) || 0) + " requests";
      details.append(stateTag, activity);

      const visitorId = Number(client.visitor_id) || 0;
      const sessionId = Number(client.session_id) || 0;
      const actions = document.createElement("div");
      actions.className = "client-actions";
      const mayManageTargetSession = isOwnerRole() || isCoOwnerRole() ||
        (state.auth.role === "admin" &&
         (client.role === "member" || client.role === "admin"));
      const mayRevokeThisSession = client.authenticated && sessionId > 0 &&
        mayManageTargetSession &&
        (client.current_session !== true || isOwnerRole());
      if ((!client.authenticated && client.active === true && visitorId > 0) ||
          mayRevokeThisSession) {
        const action = document.createElement("button");
        action.type = "button";
        action.className = "client-action-button";
        if (client.authenticated) {
          const selfRevoke = client.current_session === true;
          action.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 2v9"/><path d="M6.3 5.8a8 8 0 1 0 11.4 0"/></svg>' +
            '<span>' + translateValue(selfRevoke ? "REVOKE SELF" : "REVOKE") + '</span>';
          action.setAttribute("aria-label", translateValue(
            selfRevoke ? "Revoke this session" : "Revoke client session"));
          action.addEventListener("click", () => openClientAction("revoke", sessionId, client));
        } else {
          action.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M18 9a6 6 0 0 0-12 0c0 7-3 7-3 9h18c0-2-3-2-3-9M10 21h4"/><path d="M12 3V1"/></svg>' +
            '<span>' + translateValue("NOTIFY") + '</span>';
          action.setAttribute("aria-label", translateValue("Nudge visitor"));
          action.addEventListener("click", () => openClientAction("nudge", visitorId, client));
        }
        actions.append(action);
      }
      row.append(identity, actions, details);
      list.append(row);
    });
  }

  function openClientAction(type, identifier, client) {
    if (!identifier || state.clientActionPending) return;
    state.clientAction = { type, identifier };
    const nudge = type === "nudge";
    setLanguageText($("#client-action-title"), nudge ? "Nudge visitor" : "Revoke client session");
    const targetName = client && client.authenticated
      ? (client.username || "User")
      : "Visitor";
    $("#client-action-target").textContent = targetName + " · " +
      String(client && client.ip || "Unknown IP") + " · " +
      String(client && client.browser || "Unknown browser");
    const selfRevoke = !nudge && client && client.current_session === true;
    setLanguageText($("#client-action-message"), nudge
      ? "Send a short sound cue to the selected visitor's login page."
      : selfRevoke
        ? "This is your current Owner session. Revoking it will immediately sign you out."
        : "Revoke access for this browser session? The client will need to sign in again.");
    setLanguageText($("#client-action-footnote"), nudge ? "VISITOR LOGIN PAGE ONLY" : "SESSION ACCESS");
    setLanguageText($("#client-action-submit"), nudge ? "NOTIFY" : selfRevoke ? "REVOKE SELF" : "REVOKE SESSION");
    $("#client-action-submit").hidden = false;
    $("#client-action-submit").disabled = false;
    setLanguageText($("#client-action-cancel"), "CANCEL");
    $("#client-action-dialog").hidden = false;
  }

  function closeClientActionDialog() {
    if (state.clientActionPending) return;
    $("#client-action-dialog").hidden = true;
    $("#account-role-dialog").hidden = true;
    $("#account-delete-dialog").hidden = true;
    state.roleChangeUsername = "";
    state.roleChangeTargetRole = "";
    state.roleChangeCurrentRole = "";
    state.accountDeleteTargetUsername = "";
    state.clientAction = null;
  }

  async function submitClientAction() {
    if (!state.clientAction || state.clientActionPending) return;
    const action = state.clientAction;
    const nudge = action.type === "nudge";
    state.clientActionPending = true;
    const submit = $("#client-action-submit");
    submit.disabled = true;
    setLanguageText(submit, nudge ? "NOTIFY" : "REVOKE SESSION");
    setLanguageText($("#client-action-message"), nudge ? "Sending visitor notification…" : "Revoking browser session…");

    try {
      await requestJson(nudge ? "/api/clients/nudge" : "/api/clients/revoke", {
        method: "POST",
        headers: { "Content-Type": "text/plain" },
        body: String(action.identifier)
      });
      setLanguageText($("#client-action-title"), nudge ? "VISITOR NOTIFIED" : "SESSION REVOKED");
      setLanguageText($("#client-action-message"), nudge
        ? "A sound cue was queued for the visitor's login page."
        : "The selected browser session has been revoked.");
      setLanguageText($("#client-action-footnote"), nudge ? "NOTIFICATION SENT" : "ACCESS REVOKED");
      submit.hidden = true;
      setLanguageText($("#client-action-cancel"), "CLOSE");
      showToast(nudge ? "Visitor notified." : "Client session revoked.");
      await refreshClients();
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else if (error && error.status === 404 && nudge) {
        setLanguageText($("#client-action-message"), "The visitor is no longer active. Refresh the client list.");
      } else if (error && error.status === 404 && !nudge) {
        setLanguageText($("#client-action-message"), "The selected session is no longer active. Refresh the client list.");
      } else if (error && error.status === 403) {
        setLanguageText($("#client-action-message"),
          "Your role is not allowed to revoke this account's session.");
      } else {
        $("#client-action-message").textContent =
          "The action could not be completed (HTTP " + (error && error.status || "network") + ").";
      }
      submit.disabled = false;
    } finally {
      state.clientActionPending = false;
    }
  }

  async function pollVisitorNudge() {
    if (state.visitorNudgePending || state.auth.authenticated ||
        !state.auth.configured || state.auth.setupMode || $("#auth-gate").hidden) return;
    state.visitorNudgePending = true;
    try {
      const data = await requestJson("/api/visitor/nudge-status");
      if (data.visitor !== true) {
        state.visitorNudgeId = 0;
        state.visitorNudgeSequence = 0;
        return;
      }
      const visitorId = Number(data.visitor_id) || 0;
      const sequence = Number(data.sequence) || 0;
      if (!visitorId) return;
      if (state.visitorNudgeId !== visitorId) {
        state.visitorNudgeId = visitorId;
        state.visitorNudgeSequence = 0;
      }
      if (sequence !== state.visitorNudgeSequence) {
        state.visitorNudgeSequence = sequence;
        if (sequence !== 0) playVisitorNudgeSound();
      }
    } catch (_) {
      /* The login form remains usable while the optional nudge API is offline. */
    } finally {
      state.visitorNudgePending = false;
    }
  }

  function visitorNudgePollingAllowed() {
    return !state.auth.authenticated && state.auth.configured &&
      !state.auth.setupMode && !$("#auth-gate").hidden &&
      document.visibilityState === "visible";
  }

  function scheduleVisitorNudgePoll(delayMs = 5000) {
    if (state.visitorNudgeTimer !== null) {
      window.clearTimeout(state.visitorNudgeTimer);
      state.visitorNudgeTimer = null;
    }
    if (!visitorNudgePollingAllowed()) return;

    state.visitorNudgeTimer = window.setTimeout(async () => {
      state.visitorNudgeTimer = null;
      await pollVisitorNudge();
      scheduleVisitorNudgePoll(5000);
    }, delayMs);
  }

  function syncVisitorNudgePolling() {
    if (!visitorNudgePollingAllowed()) {
      if (state.visitorNudgeTimer !== null) {
        window.clearTimeout(state.visitorNudgeTimer);
        state.visitorNudgeTimer = null;
      }
      return;
    }
    if (state.visitorNudgeTimer === null && !state.visitorNudgePending) {
      void pollVisitorNudge().finally(() => scheduleVisitorNudgePoll(5000));
    }
  }

  async function refreshClients() {
    if (!state.auth.authenticated || state.clientsPending) return;
    state.clientsPending = true;
    try {
      const data = await requestJson("/api/clients");
      renderClients(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else {
        const list = $("#users-client-list");
        if (list && !list.children.length) {
          const message = document.createElement("div");
          message.className = "client-empty";
          message.textContent = "Client tracking is temporarily unavailable.";
          list.append(message);
        }
      }
    } finally {
      state.clientsPending = false;
    }
  }

  function rememberedBrowserLabel(userAgent) {
    const ua = String(userAgent || "");
    if (!ua) return translateValue("Browser metadata unavailable");
    let browser = "";
    if (/EdgA?\//i.test(ua) || /EdgiOS\//i.test(ua)) browser = "Microsoft Edge";
    else if (/OPR\//i.test(ua)) browser = "Opera";
    else if (/SamsungBrowser\//i.test(ua)) browser = "Samsung Internet";
    else if (/Firefox\//i.test(ua) || /FxiOS\//i.test(ua)) browser = "Firefox";
    else if (/CriOS\//i.test(ua)) browser = "Chrome";
    else if (/Chrome\//i.test(ua)) browser = "Chrome";
    else if (/Safari\//i.test(ua) && /Version\//i.test(ua)) browser = "Safari";
    else if (/MSIE|Trident\//i.test(ua)) browser = "Internet Explorer";
    else browser = translateValue("Unknown browser");

    let platform = "";
    if (/Windows NT/i.test(ua)) platform = "Windows";
    else if (/Android/i.test(ua)) platform = "Android";
    else if (/iPhone|iPad|iPod/i.test(ua)) platform = "iOS / iPadOS";
    else if (/Macintosh|Mac OS X/i.test(ua)) platform = "macOS";
    else if (/CrOS/i.test(ua)) platform = "ChromeOS";
    else if (/Linux/i.test(ua)) platform = "Linux";
    return platform ? browser + " · " + platform : browser;
  }

  function rememberedDateLabel(epoch) {
    const timestamp = Number(epoch) || 0;
    if (timestamp <= 0) return translateValue("No stored creation time");
    const date = new Date(timestamp * 1000);
    if (!Number.isFinite(date.getTime())) return translateValue("Metadata unavailable");
    return date.toLocaleString(state.language === "id" ? "id-ID" : "en-US", {
      dateStyle: "medium", timeStyle: "short"
    });
  }

  function renderRememberedSessions(data) {
    const list = $("#remembered-session-list");
    const records = Array.isArray(data.records) ? data.records : [];
    const count = records.length;
    $("#remembered-session-count").textContent =
      count + (count === 1 ? " SESSION" : " SESSIONS");
    $("#remembered-revoke-all").disabled = count === 0;
    list.replaceChildren();
    if (count === 0) {
      const empty = document.createElement("div");
      empty.className = "client-empty";
      empty.textContent = translateValue("No remembered browser logins are stored.");
      list.append(empty);
      return;
    }

    const groups = new Map();
    records.forEach((record) => {
      const username = String(record.username || "Unknown account");
      if (!groups.has(username)) groups.set(username, []);
      groups.get(username).push(record);
    });

    groups.forEach((accountRecords, username) => {
      const group = document.createElement("section");
      group.className = "remembered-account-group";
      const heading = document.createElement("div");
      heading.className = "remembered-account-heading";
      const headingIdentity = document.createElement("div");
      const accountName = document.createElement("strong");
      accountName.dataset.noTranslate = "true";
      accountName.textContent = username;
      const accountRole = String(accountRecords[0].role || "member").toUpperCase();
      const accountMeta = document.createElement("small");
      accountMeta.textContent = accountRole + " · " + accountRecords.length +
        (accountRecords.length === 1 ? " remembered browser" : " remembered browsers");
      headingIdentity.append(accountName, accountMeta);
      const accountRevoke = document.createElement("button");
      accountRevoke.type = "button";
      accountRevoke.className = "client-action-button remembered-account-revoke";
      accountRevoke.textContent = translateValue("REVOKE ACCOUNT");
      accountRevoke.addEventListener("click", () => revokeRememberedAccount(username));
      heading.append(headingIdentity, accountRevoke);
      group.append(heading);

      accountRecords.forEach((record) => {
        const row = document.createElement("article");
        row.className = "remembered-session-row";
        const identity = document.createElement("div");
        identity.className = "remembered-session-identity";
        const browser = document.createElement("strong");
        browser.textContent = rememberedBrowserLabel(record.user_agent);
        const ip = document.createElement("span");
        ip.dataset.noTranslate = "true";
        ip.textContent = "IP · " + String(record.ip || translateValue("IP address unavailable"));
        identity.append(browser, ip);

        const details = document.createElement("div");
        details.className = "remembered-session-details";
        const created = document.createElement("span");
        created.textContent = translateValue("Added ") + rememberedDateLabel(record.created_at);
        const expires = document.createElement("span");
        expires.textContent = translateValue("Expires ") + rememberedDateLabel(record.expires_at);
        details.append(created, expires);

        const actions = document.createElement("div");
        actions.className = "remembered-session-actions";
        const revoke = document.createElement("button");
        revoke.type = "button";
        revoke.className = "client-action-button";
        revoke.textContent = translateValue("REVOKE");
        revoke.addEventListener("click", () => revokeRememberedSession(String(record.id || "")));
        actions.append(revoke);
        row.append(identity, details, actions);
        group.append(row);
      });
      list.append(group);
    });
  }

  async function refreshRememberedSessions() {
    if (!state.auth.authenticated ||
        (!isOwnerRole() && !isCoOwnerRole()) ||
        state.rememberedSessionsPending) return;
    state.rememberedSessionsPending = true;
    try {
      const data = await requestJson("/api/auth/remembered");
      renderRememberedSessions(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else {
        const list = $("#remembered-session-list");
        if (list && !list.children.length) {
          const message = document.createElement("div");
          message.className = "client-empty";
          message.textContent = "Could not load remembered browser sessions.";
          list.append(message);
        }
      }
    } finally {
      state.rememberedSessionsPending = false;
    }
  }

  async function postRememberedAction(path, fields = {}) {
    return requestJson(path, {
      method: "POST",
      headers: { "Content-Type": "application/x-www-form-urlencoded; charset=UTF-8" },
      body: new URLSearchParams(fields).toString()
    });
  }

  async function completeRememberedRevocation(successMessage) {
    showToast(translateValue(successMessage));
    await loadAuthStatus();
    if (state.auth.authenticated && (isOwnerRole() || isCoOwnerRole())) {
      await Promise.all([refreshRememberedSessions(), refreshClients()]);
    }
  }

  async function revokeRememberedSession(recordId) {
    if ((!isOwnerRole() && !isCoOwnerRole()) || !/^[0-9a-f]{16}$/i.test(recordId)) return;
    if (!window.confirm(translateValue(
        "Revoke this remembered browser login? The browser will need to sign in again."))) return;
    try {
      await postRememberedAction("/api/auth/remembered/revoke", { id: recordId });
      await completeRememberedRevocation("Remembered browser login revoked.");
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else showToast(translateValue("Could not revoke the remembered browser login."));
    }
  }

  async function revokeRememberedAccount(username) {
    if ((!isOwnerRole() && !isCoOwnerRole()) || !username) return;
    const prompt = translateValue("Revoke every remembered login for ") +
      username + translateValue(
        "? All of that account's remembered browsers will need to sign in again.");
    if (!window.confirm(prompt)) return;
    try {
      await postRememberedAction("/api/auth/remembered/revoke-account", { username });
      await completeRememberedRevocation("Remembered logins revoked for " + username);
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else showToast(translateValue("Could not revoke remembered logins for this account."));
    }
  }

  async function revokeAllRememberedSessions() {
    if ((!isOwnerRole() && !isCoOwnerRole()) || $("#remembered-revoke-all").disabled) return;
    if (!window.confirm(translateValue(
        "Revoke all remembered logins on this device? Every remembered browser will need to sign in again."))) return;
    try {
      await postRememberedAction("/api/auth/remembered/revoke-all");
      await completeRememberedRevocation("All remembered logins have been revoked.");
    } catch (error) {
      if (error && error.status === 401) handleAuthenticationExpired();
      else showToast(translateValue("Could not revoke all remembered logins."));
    }
  }

  async function refreshUserAccounts() {
    if (!state.auth.authenticated || !isAdminRole() || state.accountsPending) return;
    state.accountsPending = true;
    try {
      const data = await requestJson("/api/auth/users");
      const list = $("#registered-user-list");
      if (!Array.isArray(data.users)) throw new Error("Invalid account list response");
      $("#users-account-count").textContent =
        data.count + (Number(data.count) === 1 ? " ACCOUNT" : " ACCOUNTS");
      list.replaceChildren();

      data.users.forEach((account) => {
        const accountRole = ["owner", "co-owner", "admin", "member"].includes(account.role)
          ? account.role : "member";
        const accountName = account.username || "Unknown";
        const roleLabel = accountRole === "owner" ? "Owner account"
          : accountRole === "co-owner" ? "Co-owner account"
            : accountRole === "admin" ? "Admin account" : "Member account";
        const row = document.createElement("div");
        row.className = "registered-user-row";

        const identity = document.createElement("div");
        identity.className = "registered-user-identity";
        const username = document.createElement("strong");
        username.dataset.noTranslate = "true";
        username.textContent = accountName;
        const role = document.createElement("small");
        role.textContent = translateValue(roleLabel);
        identity.append(username, role);

        const controls = document.createElement("div");
        controls.className = "registered-user-actions";
        const badge = document.createElement("span");
        badge.className = "registered-user-role " + accountRole;
        badge.textContent = translateValue(accountRole.toUpperCase());

        const canManageAccount = accountRole !== "owner" &&
          (isOwnerRole() ||
            (isCoOwnerRole() && accountRole !== "co-owner") ||
            (state.auth.role === "admin" && accountRole === "member"));
        const canChangeRole = isOwnerRole() ||
          (isCoOwnerRole() && ["member", "admin"].includes(accountRole));

        if (canManageAccount) {
          if (canChangeRole) {
            const roleButton = document.createElement("button");
            roleButton.type = "button";
            roleButton.className = "account-row-action role";
            roleButton.innerHTML =
              '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M7 19V5m-4 4 4-4 4 4M17 5v14m-4-4 4 4 4-4"/></svg>' +
              '<span>' + translateValue("ROLE") + '</span>';
            roleButton.title = translateValue("Change account role");
            roleButton.setAttribute("aria-label",
              translateValue("Change account role") + ": " + accountName);
            roleButton.addEventListener("click", () =>
              openAccountRoleDialog(accountName, accountRole));
            controls.append(roleButton);
          }

          const changePassword = document.createElement("button");
          changePassword.type = "button";
          changePassword.className = "account-row-action";
          changePassword.innerHTML =
            '<svg viewBox="0 0 24 24" aria-hidden="true"><circle cx="8" cy="15" r="4"/><path d="m11 12 9-9m-3 3 3 3m-6-1 3 3"/></svg><span>' +
            translateValue("CHANGE") + '</span>';
          changePassword.setAttribute("aria-label", "Change password for " + accountName);
          changePassword.addEventListener("click", () =>
            openMemberPasswordDialog(accountName, accountRole));

          const deleteButton = document.createElement("button");
          deleteButton.type = "button";
          deleteButton.className = "account-row-action danger";
          deleteButton.innerHTML =
            '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h16M9 7V4h6v3m-8 0 1 13h8l1-13M10 11v5m4-5v5"/></svg><span>' +
            translateValue("DELETE") + '</span>';
          deleteButton.setAttribute("aria-label", "Delete account " + accountName);
          deleteButton.addEventListener("click", () => deleteManagedUser(accountName));
          controls.append(changePassword, deleteButton);
        }

        row.append(identity, controls, badge);
        list.append(row);
      });
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else if (error && error.status === 403) {
        showToast("Owner, Co-owner or Admin access is required to manage accounts.");
      } else {
        const list = $("#registered-user-list");
        list.replaceChildren();
        const message = document.createElement("div");
        message.className = "client-empty";
        message.textContent = "Could not load the registered accounts.";
        list.append(message);
      }
    } finally {
      state.accountsPending = false;
    }
  }

  async function postAccountForm(path, fields) {
    const response = await fetch(path, {
      method: "POST",
      cache: "no-store",
      credentials: "same-origin",
      headers: {
        "Content-Type": "application/x-www-form-urlencoded; charset=UTF-8",
        "Accept": "application/json"
      },
      body: new URLSearchParams(fields).toString()
    });
    let data = {};
    try { data = await response.json(); } catch (_) {}
    if (!response.ok || data.ok !== true) {
      const error = new Error(data.error || "account_request_failed");
      error.status = response.status;
      error.code = data.error || "account_request_failed";
      throw error;
    }
    return data;
  }

  function updateAccountRoleDialogPreview() {
    const select = $("#account-role-select");
    if (!select) return;
    state.roleChangeTargetRole = select.value;
    const labels = { member: "Member", admin: "Admin", "co-owner": "Co-owner" };
    const currentLabel = translateValue(labels[state.roleChangeCurrentRole] || "Member");
    const nextLabel = translateValue(labels[state.roleChangeTargetRole] || "Member");
    const message = state.roleChangeTargetRole === "co-owner"
      ? "This account will receive Co-owner privileges, including the ability to revoke Owner browser sessions. It cannot change Owner credentials or manage Co-owner access."
      : "This account's role will change from " + currentLabel + " to " + nextLabel +
        ". All of its existing sessions will be revoked and it must sign in again.";
    $("#account-role-message").textContent = translateValue(message);
    $("#account-role-message").classList.remove("error");
    $("#account-role-submit").disabled =
      state.roleChangePending || state.roleChangeTargetRole === state.roleChangeCurrentRole;
    $("#account-role-submit").textContent = translateValue("UPDATE ROLE");
  }

  function openAccountRoleDialog(username, currentRole) {
    const allowed = isOwnerRole() ||
      (isCoOwnerRole() && ["member", "admin"].includes(currentRole));
    if (!allowed || !username ||
        !["member", "admin", "co-owner"].includes(currentRole)) return;
    state.roleChangeUsername = username;
    state.roleChangeCurrentRole = currentRole;
    state.roleChangeTargetRole = currentRole;
    state.roleChangePending = false;
    const labels = { member: "Member", admin: "Admin", "co-owner": "Co-owner" };
    $("#account-role-target").textContent = username + " · " +
      translateValue(labels[currentRole]);
    $("#account-role-title").textContent = translateValue("Change account role");
    const select = $("#account-role-select");
    select.replaceChildren();
    const choices = isOwnerRole() ? ["member", "admin", "co-owner"] : ["member", "admin"];
    choices.forEach((value) => {
      const option = document.createElement("option");
      option.value = value;
      option.textContent = translateValue(labels[value]);
      select.append(option);
    });
    select.value = currentRole;
    $("#account-role-dialog").hidden = false;
    updateAccountRoleDialogPreview();
    select.focus();
  }

  function closeAccountRoleDialog() {
    $("#account-role-dialog").hidden = true;
    state.roleChangeUsername = "";
    state.roleChangeTargetRole = "";
    state.roleChangeCurrentRole = "";
    state.roleChangePending = false;
  }

  async function confirmAccountRoleChange() {
    if ((!isOwnerRole() && !isCoOwnerRole()) || state.roleChangePending ||
        !state.roleChangeUsername || !state.roleChangeTargetRole ||
        state.roleChangeTargetRole === state.roleChangeCurrentRole) return;
    state.roleChangePending = true;
    const button = $("#account-role-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    try {
      const username = state.roleChangeUsername;
      await postAccountForm("/api/auth/users/role", {
        username, role: state.roleChangeTargetRole
      });
      closeAccountRoleDialog();
      showToast(translateValue("Role updated successfully.") + " " + username);
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        owner_required: "Only the Owner can grant or change Co-owner access.",
        owner_or_coowner_required: "Only the Owner or Co-owner can change account roles.",
        user_not_found: "The user account was not found.",
        invalid_role_request: "The requested account role is invalid.",
        role_update_failed: "Could not update the account role."
      };
      $("#account-role-message").textContent =
        translateValue(messages[error.code] || "Could not update the account role.");
      $("#account-role-message").classList.add("error");
    } finally {
      state.roleChangePending = false;
      if (button && button.isConnected && !$("#account-role-dialog").hidden) {
        button.disabled = state.roleChangeTargetRole === state.roleChangeCurrentRole;
        button.textContent = translateValue("UPDATE ROLE");
      }
    }
  }

  function openMemberPasswordDialog(username, role = "member") {
    if (!isAdminRole() || !username ||
        (role === "co-owner" && !isOwnerRole()) ||
        (role === "admin" && !isOwnerRole() && !isCoOwnerRole())) return;
    state.memberPasswordUsername = username;
    $("#member-password-username").textContent = username;
    $("#member-password-form").reset();
    const feedback = $("#member-password-feedback");
    feedback.classList.remove("error");
    feedback.textContent = "All active sessions for this account will be revoked.";
    $("#member-password-submit").disabled = false;
    $("#member-password-submit").textContent = translateValue("UPDATE PASSWORD");
    $("#member-password-dialog").hidden = false;
    $("#member-new-password").focus();
  }

  function closeMemberPasswordDialog() {
    const dialog = $("#member-password-dialog");
    if (dialog) dialog.hidden = true;
    state.memberPasswordUsername = "";
    if ($("#member-password-form")) $("#member-password-form").reset();
  }

  function deleteManagedUser(username) {
    if (!isAdminRole() || !username || state.accountDeletePendingUsername) return;
    state.accountDeleteTargetUsername = username;
    $("#account-delete-target").textContent = username;
    $("#account-delete-message").textContent = translateValue(
      "This account will be permanently removed. All active sessions will be revoked. This action cannot be undone.");
    $("#account-delete-message").classList.remove("error");
    $("#account-delete-submit").disabled = false;
    $("#account-delete-submit").textContent = translateValue("DELETE ACCOUNT");
    $("#account-delete-dialog").hidden = false;
    $("#account-delete-submit").focus();
  }

  function closeAccountDeleteDialog() {
    $("#account-delete-dialog").hidden = true;
    state.accountDeleteTargetUsername = "";
    if ($("#account-delete-message")) $("#account-delete-message").classList.remove("error");
  }

  async function confirmManagedUserDeletion() {
    if (!isAdminRole() || !state.accountDeleteTargetUsername ||
        state.accountDeletePendingUsername) return;
    const username = state.accountDeleteTargetUsername;
    const nativeConfirmation = translateValue(
      "Are you sure you want to permanently delete this account?") + "\n\n" +
      username + "\n\n" + translateValue(
        "All active sessions will be revoked. This cannot be undone.");
    if (!window.confirm(nativeConfirmation)) return;

    state.accountDeletePendingUsername = username;
    const button = $("#account-delete-submit");
    button.disabled = true;
    button.textContent = translateValue("DELETING…");
    try {
      await postAccountForm("/api/auth/users/delete", { username });
      closeAccountDeleteDialog();
      showToast("Deleted account: " + username);
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        user_not_found: "The account no longer exists. Refresh the account list.",
        administrator_protected: "The protected Owner account cannot be deleted.",
        owner_required: "Only the Owner can manage Co-owner accounts or credentials.",
        invalid_username: "The username is invalid."
      };
      $("#account-delete-message").textContent =
        translateValue(messages[error.code] || "Could not delete the user account.");
      $("#account-delete-message").classList.add("error");
    } finally {
      state.accountDeletePendingUsername = "";
      if (button && button.isConnected && !$("#account-delete-dialog").hidden) {
        button.disabled = false;
        button.textContent = translateValue("DELETE ACCOUNT");
      }
    }
  }

  async function updateMemberPassword(event) {
    event.preventDefault();
    if (!isAdminRole() || state.memberPasswordPending ||
        !state.memberPasswordUsername) return;

    const username = state.memberPasswordUsername;
    const password = $("#member-new-password").value;
    const confirmation = $("#member-new-confirm").value;
    const feedback = $("#member-password-feedback");
    if (password.length < 12 || password.length > 128) {
      feedback.textContent = "Use a password between 12 and 128 characters.";
      feedback.classList.add("error");
      return;
    }
    if (password !== confirmation) {
      feedback.textContent = "The passwords do not match.";
      feedback.classList.add("error");
      return;
    }

    state.memberPasswordPending = true;
    const button = $("#member-password-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    feedback.classList.remove("error");
    feedback.textContent = "";
    try {
      await postAccountForm("/api/auth/users/password", {
        username, password, confirm: confirmation
      });
      closeMemberPasswordDialog();
      showToast("Password updated for " + username + ". All sessions were revoked.");
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        user_not_found: "The user account was not found.",
        administrator_protected: "Use Owner Credentials to change the Owner password.",
        owner_required: "Only the Owner can manage Co-owner accounts or credentials.",
        password_mismatch: "The passwords do not match.",
        invalid_account: "Use a password between 12 and 128 characters.",
        authentication_required: "Sign in as administrator to change user passwords."
      };
      feedback.textContent = messages[error.code] || "Could not update the user password.";
      feedback.classList.add("error");
    } finally {
      state.memberPasswordPending = false;
      if (button && button.isConnected) {
        button.disabled = false;
        button.textContent = translateValue("UPDATE PASSWORD");
      }
    }
  }

  async function updateAdminCredentials(event) {
    event.preventDefault();
    if (!isOwnerRole() || state.adminCredentialsPending) return;

    const username = $("#admin-new-username").value.trim();
    const password = $("#admin-new-password").value;
    const confirmation = $("#admin-new-confirm").value;
    const feedback = $("#admin-credentials-feedback");
    if (!/^[A-Za-z0-9_.-]{3,32}$/.test(username)) {
      feedback.textContent = "Use 3–32 letters, digits, dots, underscores or hyphens for the username.";
      feedback.classList.add("error");
      return;
    }
    if (password.length > 0 && (password.length < 12 || password.length > 128)) {
      feedback.textContent = "Use a password between 12 and 128 characters.";
      feedback.classList.add("error");
      return;
    }
    if (password !== confirmation) {
      feedback.textContent = "The passwords do not match.";
      feedback.classList.add("error");
      return;
    }
    if (username.toLowerCase() === state.auth.username.toLowerCase() && !password) {
      feedback.textContent = "No changes to Owner credentials were requested.";
      feedback.classList.add("error");
      return;
    }

    state.adminCredentialsPending = true;
    const button = $("#admin-credentials-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    feedback.classList.remove("error");
    feedback.textContent = "";
    try {
      const data = await postAccountForm("/api/auth/admin/credentials", {
        username, password, confirm: confirmation
      });
      state.auth.username = data.username || username;
      state.auth.remembered = false;
      updateAdministratorExitGuard();
      $("#auth-user-name").textContent = state.auth.username;
      $("#users-account-name").textContent = state.auth.username;
      $("#users-account-detail").textContent = state.auth.username;
      $("#users-account-initial").textContent = state.auth.username.slice(0, 1).toUpperCase();
      $("#admin-new-username").value = state.auth.username;
      $("#admin-new-password").value = "";
      $("#admin-new-confirm").value = "";
      feedback.textContent = translateValue("Owner account updated successfully.");
      showToast(translateValue("Owner credentials updated."));
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        username_exists: "That username is already in use.",
        no_changes: "No changes to Owner credentials were requested.",
        invalid_account: "Check the username and password requirements.",
        owner_required: "Only the Owner can change these credentials."
      };
      feedback.textContent = messages[error.code] || "Could not update Owner credentials.";
      feedback.classList.add("error");
    } finally {
      state.adminCredentialsPending = false;
      if (button && button.isConnected) {
        button.disabled = false;
        button.textContent = translateValue("UPDATE OWNER ACCOUNT");
      }
    }
  }

  async function updateNvsPin(event) {
    event.preventDefault();
    if ((!isOwnerRole() && !isCoOwnerRole()) || state.nvsPinPending) return;

    const pin = $("#nvs-new-pin").value;
    const confirmation = $("#nvs-new-pin-confirm").value;
    const feedback = $("#nvs-pin-feedback");
    if (!/^\d{6}$/.test(pin)) {
      feedback.textContent = "Use exactly six numeric digits for the NVS PIN.";
      feedback.classList.add("error");
      return;
    }
    if (pin !== confirmation) {
      feedback.textContent = "The NVS PIN entries do not match.";
      feedback.classList.add("error");
      return;
    }

    state.nvsPinPending = true;
    const button = $("#nvs-pin-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    feedback.classList.remove("error");
    feedback.textContent = "";
    try {
      await postAccountForm("/api/auth/nvs-pin", { pin, confirm: confirmation });
      $("#nvs-new-pin").value = "";
      $("#nvs-new-pin-confirm").value = "";
      feedback.textContent = translateValue("NVS PIN updated. The touchscreen NVS Flash lock now uses this PIN.");
      showToast(translateValue("NVS PIN updated."));
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        invalid_nvs_pin: "Use matching six-digit numeric PIN entries.",
        owner_or_coowner_required: "Only Owner or Co-owner can change the NVS PIN.",
        nvs_pin_update_failed: "Could not save the NVS PIN."
      };
      feedback.textContent = messages[error.code] || "Could not update the NVS PIN.";
      feedback.classList.add("error");
    } finally {
      state.nvsPinPending = false;
      if (button && button.isConnected) {
        button.disabled = false;
        button.textContent = translateValue("UPDATE NVS PIN");
      }
    }
  }

  async function createUserAccount(event) {
    event.preventDefault();
    if (!isAdminRole() || state.accountCreatePending) return;

    const username = $("#new-user-username").value.trim();
    const password = $("#new-user-password").value;
    const confirmation = $("#new-user-confirm").value;
    const feedback = $("#user-create-feedback");

    if (!/^[A-Za-z0-9_.-]{3,32}$/.test(username)) {
      feedback.textContent = "Use 3–32 letters, digits, dots, underscores or hyphens for the username.";
      feedback.classList.add("error");
      return;
    }
    if (password.length < 12 || password.length > 128) {
      feedback.textContent = "Use a password between 12 and 128 characters.";
      feedback.classList.add("error");
      return;
    }
    if (password !== confirmation) {
      feedback.textContent = "The passwords do not match.";
      feedback.classList.add("error");
      return;
    }

    state.accountCreatePending = true;
    const button = $("#user-create-submit");
    button.disabled = true;
    button.textContent = "CREATING…";
    feedback.classList.remove("error");
    feedback.textContent = "";

    try {
      const response = await fetch("/api/auth/users/create", {
        method: "POST",
        cache: "no-store",
        credentials: "same-origin",
        headers: {
          "Content-Type": "application/x-www-form-urlencoded; charset=UTF-8",
          "Accept": "application/json"
        },
        body: new URLSearchParams({ username, password }).toString()
      });
      let data = {};
      try { data = await response.json(); } catch (_) {}
      if (!response.ok || data.ok !== true) {
        const messages = {
          username_exists: "That username is already in use.",
          account_limit_reached: "The maximum number of additional user accounts has been reached.",
          invalid_account: "Check the username and password requirements.",
          administrator_required: "Only Owner, Co-owner or Admin can create accounts."
        };
        const error = new Error(messages[data.error] ||
          "Could not create the account (HTTP " + response.status + ").");
        error.status = response.status;
        throw error;
      }

      $("#new-user-username").value = "";
      $("#new-user-password").value = "";
      $("#new-user-confirm").value = "";
      feedback.textContent = "User account created successfully.";
      showToast("Created account: " + username);
      await refreshUserAccounts();
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      feedback.textContent = error.message || "Could not create the account.";
      feedback.classList.add("error");
    } finally {
      state.accountCreatePending = false;
      button.disabled = false;
      button.textContent = "CREATE USER";
    }
  }

  async function refreshTelemetry() {
    if (!state.auth.authenticated || state.telemetryPending) return;
    state.telemetryPending = true;
    try {
      let data;
      try {
        data = await requestJson("/api/telemetry");
      } catch (error) {
        if (error && error.status === 401) {
          handleAuthenticationExpired();
          return;
        }

        /* Do not hide telemetry transport/HTTP/JSON failures: these are
         * distinct from a valid snapshot containing unavailable sensors. */
        console.error("Telemetry API request failed:", error);
        const detail = error && Number.isFinite(error.status)
          ? "HTTP " + error.status
          : "NETWORK / RESPONSE ERROR";
        setTelemetryUnavailable("TELEMETRY API ERROR · " + detail);
        return;
      }

      try {
        updateTelemetry(data);
      } catch (error) {
        console.error("Telemetry response received, but frontend rendering failed:", error);
        const indicator = $("[data-telemetry-state]");
        if (indicator) indicator.textContent = "TELEMETRY RENDER ERROR · SEE CONSOLE";
      }
    } finally {
      state.telemetryPending = false;
    }
  }

  function prepareOutputAudio() {
    const AudioContextConstructor = window.AudioContext || window.webkitAudioContext;
    if (!AudioContextConstructor) return Promise.resolve(null);

    try {
      if (!state.outputAudioContext) {
        state.outputAudioContext = new AudioContextConstructor();
      }
      const context = state.outputAudioContext;
      if (context.state === "suspended") {
        return context.resume().then(() => context).catch(() => null);
      }
      return Promise.resolve(context);
    } catch (_) {
      return Promise.resolve(null);
    }
  }

  function playOutputConfirmationSound(context) {
    if (!context || context.state !== "running") return;

    try {
      const oscillator = context.createOscillator();
      const gain = context.createGain();
      const startAt = context.currentTime;
      oscillator.type = "sine";
      oscillator.frequency.setValueAtTime(880, startAt);
      gain.gain.setValueAtTime(0.0001, startAt);
      gain.gain.exponentialRampToValueAtTime(0.045, startAt + 0.012);
      gain.gain.exponentialRampToValueAtTime(0.0001, startAt + 0.15);
      oscillator.connect(gain);
      gain.connect(context.destination);
      oscillator.start(startAt);
      oscillator.stop(startAt + 0.16);
    } catch (_) {
      /* Audio is optional; output control must still work without it. */
    }
  }

  function playVisitorNudgeSoundNow(context) {
    if (!context || context.state !== "running") return;
    try {
      const startAt = context.currentTime;
      [660, 880, 1046].forEach((frequency, index) => {
        const oscillator = context.createOscillator();
        const gain = context.createGain();
        const toneStart = startAt + index * 0.14;
        oscillator.type = "sine";
        oscillator.frequency.setValueAtTime(frequency, toneStart);
        gain.gain.setValueAtTime(0.0001, toneStart);
        gain.gain.exponentialRampToValueAtTime(0.035, toneStart + 0.012);
        gain.gain.exponentialRampToValueAtTime(0.0001, toneStart + 0.11);
        oscillator.connect(gain);
        gain.connect(context.destination);
        oscillator.start(toneStart);
        oscillator.stop(toneStart + 0.12);
      });
      state.visitorNudgeSoundPending = false;
    } catch (_) {
      /* Browser audio is optional and must never block login. */
    }
  }

  function playVisitorNudgeSound() {
    state.visitorNudgeSoundPending = true;
    prepareOutputAudio().then((context) => {
      if (context && context.state === "running") {
        playVisitorNudgeSoundNow(context);
      }
    }).catch(() => {});
  }

  function unlockBrowserAudio() {
    prepareOutputAudio().then((context) => {
      if (state.visitorNudgeSoundPending && context && context.state === "running") {
        playVisitorNudgeSoundNow(context);
      }
    }).catch(() => {});
  }

  async function setOutput(value) {
    if (!state.apiAvailable || !state.status || state.pending) return;
    if (state.status.server !== "running") { showToast("The HTTP server is not currently listening."); return; }
    /* Start/resume the audio context within the click gesture; play only after confirmation. */
    const outputAudioReady = prepareOutputAudio();
    state.pending = true;
    $$("[data-output]").forEach((button) => { button.disabled = true; });
    $("#output-feedback").textContent = "Sending command to GPIO…";
    try {
      const response = await fetch("/api/output",{
        method:"POST",cache:"no-store",credentials:"same-origin",
        headers:{"Content-Type":"text/plain","Accept":"application/json"},body:String(value)
      });
      if (!response.ok) {
        const error = new Error("Command rejected (HTTP " + response.status + ")");
        error.status = response.status;
        throw error;
      }
      const data = await response.json();
      updateConnection(data);
      if (data.output_changed === true) {
        playOutputConfirmationSound(await outputAudioReady);
        $("#output-feedback").textContent = value === "1" ? "GPIO output switched ON." : "GPIO output switched OFF.";
        showToast(value === "1" ? "Board output enabled." : "Board output disabled.");
      } else {
        const alreadySetMessage = value === "1" ? "Output is already ON." : "Output is already OFF.";
        $("#output-feedback").textContent = alreadySetMessage;
        showToast(alreadySetMessage);
      }
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      $("#output-feedback").textContent = error.message || "Could not update the board output.";
      showToast("Output command failed. Check the connection.");
    } finally {
      state.pending = false;
      if (state.status) updateConnection(state.status);
    }
  }

  function showAuthGate(configured, message = "") {
    state.auth.configured = configured === true;
    state.auth.authenticated = false;
    state.auth.username = "";
    state.auth.role = "member";
    state.auth.remembered = false;
    state.auth.restorePending = false;
    state.auth.restorePendingMessage = false;
    state.auth.setupMode = !state.auth.configured;
    updateAdministratorExitGuard();
    state.filesSource = "sd";
    state.filesPath = "/";
    state.filesNamespace = "";
    closeStorageDialog();
    $("#client-action-dialog").hidden = true;
    $("#account-role-dialog").hidden = true;
    $("#account-delete-dialog").hidden = true;
    state.roleChangeUsername = "";
    state.roleChangeTargetRole = "";
    state.roleChangeCurrentRole = "";
    state.accountDeleteTargetUsername = "";
    state.clientAction = null;
    state.clientActionPending = false;
    state.apiAvailable = false;
    state.status = null;
    $("#app-shell").hidden = true;
    $("#auth-gate").hidden = false;
    $("#auth-eyebrow").textContent = state.auth.setupMode ? "FIRST-TIME SETUP" : "DEVICE ACCESS";
    $("#auth-title").textContent = state.auth.setupMode ? "Create Owner account" : "Sign in to your device";
    $("#auth-description").textContent = state.auth.setupMode
      ? "Create the local Owner account. It controls all accounts and device settings."
      : "Sign in with your Owner, Co-owner, Admin or Member account.";
    $("#auth-form").method = "post";
    $("#auth-form").action = state.auth.setupMode ? "/api/auth/setup" : "/api/auth/login";
    $("#auth-confirm-wrap").hidden = !state.auth.setupMode;
    $("#auth-confirm").disabled = !state.auth.setupMode;
    $("#auth-confirm").required = state.auth.setupMode;
    $("#auth-remember-wrap").hidden = state.auth.setupMode;
    $("#auth-remember").checked = false;
    $("#auth-password").setAttribute("autocomplete", state.auth.setupMode ? "new-password" : "current-password");
    $("#auth-submit").textContent = state.auth.setupMode ? "CREATE ACCOUNT" : "SIGN IN";
    $("#auth-feedback").textContent = message;
    $("#auth-user-chip").hidden = true;
    $("#logout-button").hidden = true;
    syncVisitorNudgePolling();
  }

  function showAuthenticatedApp(username, role = "member", remembered = false) {
    const normalizedRole = ["owner", "co-owner", "admin", "member"].includes(role) ? role : "member";
    state.auth.configured = true;
    state.auth.authenticated = true;
    state.auth.setupMode = false;
    state.auth.remembered = remembered === true && normalizedRole !== "member";
    state.auth.restorePending = false;
    state.auth.restorePendingMessage = false;
    state.auth.username = username || "owner";
    state.auth.role = normalizedRole;
    updateStorageSourceTabs();
    updateAdministratorExitGuard();
    syncVisitorNudgePolling();
    const isAdmin = isAdminRole();
    const isOwner = isOwnerRole();
    const roleLabel = normalizedRole === "owner" ? "OWNER"
      : normalizedRole === "co-owner" ? "CO-OWNER"
        : normalizedRole === "admin" ? "ADMIN" : "MEMBER";

    $("#auth-gate").hidden = true;
    $("#app-shell").hidden = false;
    $("#auth-user-name").dataset.noTranslate = "true";
    $("#auth-user-name").textContent = state.auth.username;
    $("#auth-user-role").textContent = translateValue(roleLabel);
    $("#auth-user-chip").hidden = false;
    $("#logout-button").hidden = false;
    const usersNav = $('[data-page-target="users"]');
    if (usersNav) usersNav.hidden = !isAdmin;
    const terminalNav = $('[data-page-target="terminal"]');
    if (terminalNav) terminalNav.hidden = !isAdmin;
    $("#storage-source-nvs").hidden = !isAdmin;
    if (!isAdmin && state.filesSource === "nvs") {
      state.filesSource = "sd";
      state.filesNamespace = "";
      state.filesPath = "/";
      updateStorageSourceTabs();
    }
    $("#users-account-name").dataset.noTranslate = "true";
    $("#users-account-detail").dataset.noTranslate = "true";
    $("#users-account-initial").dataset.noTranslate = "true";
    $("#users-account-name").textContent = state.auth.username;
    $("#users-account-detail").textContent = state.auth.username;
    $("#users-account-initial").textContent = state.auth.username.slice(0, 1).toUpperCase();
    const accountRoleLabel = normalizedRole === "owner" ? "Owner account"
      : normalizedRole === "co-owner" ? "Co-owner account"
        : normalizedRole === "admin" ? "Admin account" : "Member account";
    $("#users-account-kicker").textContent = translateValue(accountRoleLabel).toUpperCase();
    $("#users-account-description").textContent = isOwner
      ? "Owner access includes every account and device-management permission."
      : isCoOwnerRole()
        ? "Co-owner access can manage Member and Admin accounts and revoke Owner sessions, but cannot change Owner credentials or Co-owner access."
        : isAdmin
          ? "Admin access includes device administration and management of Member accounts."
          : "Member access provides the normal device dashboard without administrator controls.";
    $("#users-role-tag").textContent = translateValue(roleLabel);
    $("#users-account-role").textContent = translateValue(normalizedRole === "owner" ? "Owner"
      : normalizedRole === "co-owner" ? "Co-owner"
        : normalizedRole === "admin" ? "Admin" : "Member");
    $("#admin-credentials-form").hidden = !isOwner;
    $("#nvs-pin-form").hidden = !(isOwner || isCoOwnerRole());
    if (isOwner) $("#admin-new-username").value = state.auth.username;
    $("#users-account-management").hidden = !isAdmin;
    $("#users-client-panel").hidden = !isAdmin;
    $("#remembered-sessions-panel").hidden = !(isOwner || isCoOwnerRole());
    showPage(pageMeta[window.location.hash.slice(1)] ? window.location.hash.slice(1) : "home");
    setConnectionUnavailable();
    refreshStatus();
    refreshTelemetry();
    refreshTelemetryHistory(true);
  }

  async function loadAuthStatus() {
    try {
      const auth = await requestJson("/api/auth/status");
      state.auth.configured = auth.configured === true;
      if (auth.authenticated === true) {
        showAuthenticatedApp(auth.username, auth.role, auth.remembered === true);
      } else {
        showAuthGate(state.auth.configured);
        if (auth.restore_pending === true) {
          state.auth.restorePending = true;
          state.auth.restorePendingMessage = true;
          $("#auth-feedback").textContent = translateValue(
            "A saved privileged session was found. Waiting for trusted SNTP or DS3231 time and its reserved session slot before restoring access.");
        }
      }
    } catch (_) {
      showAuthGate(true, "Could not reach the authentication service. Check the HTTP connection and reload.");
    }
  }

  async function pollAuthenticationRestore() {
    if (state.auth.authenticated || state.auth.busy || document.visibilityState === "hidden") return;
    try {
      const auth = await requestJson("/api/auth/status");
      state.auth.configured = auth.configured === true;
      if (auth.authenticated === true) {
        showAuthenticatedApp(auth.username, auth.role, auth.remembered === true);
        showToast(translateValue("Privileged session restored."));
        return;
      }
      if (auth.restore_pending === true) {
        state.auth.restorePending = true;
        if (!state.auth.restorePendingMessage) {
          $("#auth-feedback").textContent = translateValue(
            "A saved privileged session was found. Waiting for trusted SNTP or DS3231 time and its reserved session slot before restoring access.");
          state.auth.restorePendingMessage = true;
        }
      } else {
        state.auth.restorePending = false;
        if (state.auth.restorePendingMessage) {
          $("#auth-feedback").textContent = "";
          state.auth.restorePendingMessage = false;
        }
      }
    } catch (_) {}
  }

  async function submitAuthentication(event) {
    event.preventDefault();
    if (state.auth.busy) return;

    const username = $("#auth-username").value.trim();
    const password = $("#auth-password").value;
    const confirmation = $("#auth-confirm").value;
    const rememberRequested = !state.auth.setupMode && $("#auth-remember").checked;
    if (state.auth.setupMode && password !== confirmation) {
      $("#auth-feedback").textContent = "The passwords do not match.";
      return;
    }
    const passwordBytes = new TextEncoder().encode(password).length;
    if (passwordBytes < 12 || passwordBytes > 128) {
      $("#auth-feedback").textContent = "Use a password between 12 and 128 bytes.";
      return;
    }

    state.auth.busy = true;
    $("#auth-submit").disabled = true;
    $("#auth-submit").textContent = state.auth.setupMode ? "CREATING…" : "SIGNING IN…";
    $("#auth-feedback").textContent = "";

    try {
      const endpoint = state.auth.setupMode ? "/api/auth/setup" : "/api/auth/login";
      const body = new URLSearchParams({ username, password });
      if (rememberRequested) body.set("remember", "1");
      const response = await fetch(endpoint, {
        method: "POST",
        cache: "no-store",
        credentials: "same-origin",
        headers: {
          "Content-Type": "application/x-www-form-urlencoded; charset=UTF-8",
          "Accept": "application/json"
        },
        body: body.toString()
      });
      let data = {};
      let responseBody = "";
      try {
        responseBody = await response.text();
        data = responseBody ? JSON.parse(responseBody) : {};
      } catch (_) {}
      if (!response.ok || data.ok !== true) {
        const retryAfter = Math.max(1, Number(response.headers.get("Retry-After")) || 1);
        const lockedMessage = state.language === "id"
          ? "Terlalu banyak percobaan gagal dari alamat jaringan ini. Coba lagi dalam " + retryAfter + " detik."
          : "Too many failed attempts from this network address. Try again in " + retryAfter + " seconds.";
        const pacedMessage = state.language === "id"
          ? "Harap tunggu " + retryAfter + " detik sebelum mencoba masuk lagi."
          : "Please wait " + retryAfter + " second(s) before trying another sign-in.";
        const sourceMessage = state.language === "id"
          ? "Server tidak dapat memverifikasi alamat sumber koneksi Anda. Silakan coba lagi."
          : "The server could not verify your connection source. Please try again.";
        const messages = {
          invalid_credentials: state.language === "id" ? "Nama pengguna atau kata sandi salah." : "Username or password is incorrect.",
          remember_not_allowed: state.language === "id" ? "Opsi Ingat saya hanya tersedia untuk Owner, Co-owner, dan Admin. Masuk kembali tanpa mencentang opsi tersebut." : "Remember me is available only for Owner, Co-owner and Admin accounts. Your credentials are valid; sign in again without checking this option.",
          login_temporarily_locked: lockedMessage,
          login_rate_limited: pacedMessage,
          rate_limit_unavailable: sourceMessage,
          session_limit_reached: "SESSION LIMIT REACHED. Ask the Owner, Co-owner or Admin to revoke an inactive session and try again.",
          member_login_paused_low_memory: state.language === "id"
            ? "Login Member sementara dijeda untuk melindungi SRAM internal perangkat. Coba lagi setelah penggunaan memori menurun."
            : "Member sign-in is temporarily paused to protect internal SRAM. Try again after memory pressure has decreased.",
          trusted_time_unavailable: state.language === "id"
            ? "Perangkat memerlukan waktu tepercaya dari SNTP atau DS3231 yang valid untuk mengingat sesi ini. Masuk tanpa opsi tersebut atau sinkronkan waktu perangkat terlebih dahulu."
            : "The device needs trusted time from SNTP or a valid DS3231 clock before it can remember this session. Sign in without the option or synchronize device time first.",
          session_storage_failed: state.language === "id"
            ? "Sesi yang diingat tidak dapat disimpan dengan aman. Coba lagi tanpa opsi tersebut."
            : "Could not safely store the remembered session. Please try again without the option.",
          invalid_setup_form: state.language === "id"
            ? "Permintaan pengaturan tidak dapat dibaca. Muat ulang halaman lalu coba lagi."
            : "The setup request could not be read. Reload the page and try again.",
          invalid_setup_username: state.language === "id"
            ? "Nama pengguna harus 3–32 karakter: huruf, angka, garis bawah, tanda hubung, atau titik."
            : "Username must be 3–32 characters using letters, numbers, underscore, hyphen or period.",
          invalid_setup_password: state.language === "id"
            ? "Kata sandi harus sepanjang 12–128 byte."
            : "Password must be 12–128 bytes long.",
          already_configured: "An administrator account already exists. Reload and sign in."
        };
        throw new Error(
          messages[data.error] || responseBody.trim() ||
          "Authentication failed (HTTP " + response.status + ")."
        );
      }

      $("#auth-password").value = "";
      $("#auth-confirm").value = "";
      const remembered = data.remembered === true;
      showAuthenticatedApp(username, data.role || (state.auth.setupMode ? "owner" : "member"), remembered);
      if (rememberRequested && remembered) {
        showToast(translateValue("This privileged browser session will be remembered for up to 7 days."));
      }
    } catch (error) {
      $("#auth-feedback").textContent = error.message || "Could not authenticate.";
    } finally {
      state.auth.busy = false;
      $("#auth-submit").disabled = false;
      $("#auth-submit").textContent = state.auth.setupMode ? "CREATE ACCOUNT" : "SIGN IN";
    }
  }

  function updateAdministratorExitGuard() {
    const shouldAttach = state.auth.authenticated && isAdminRole() && !state.auth.remembered;
    if (shouldAttach && !state.auth.adminExitGuardAttached) {
      window.addEventListener("beforeunload", confirmAdministratorExit);
      window.addEventListener("pagehide", logoutAdministratorOnPageHide);
      state.auth.adminExitGuardAttached = true;
    } else if (!shouldAttach && state.auth.adminExitGuardAttached) {
      window.removeEventListener("beforeunload", confirmAdministratorExit);
      window.removeEventListener("pagehide", logoutAdministratorOnPageHide);
      state.auth.adminExitGuardAttached = false;
    }
  }

  function confirmAdministratorExit(event) {
    if (!state.auth.authenticated || !isAdminRole() || state.auth.remembered) return;

    /* Browsers intentionally ignore custom beforeunload text. Setting
     * returnValue requests the browser's generic leave-page confirmation. */
    event.preventDefault();
    event.returnValue = "";
    return "";
  }

  function logoutAdministratorOnPageHide() {
    if (!state.auth.authenticated || !isAdminRole() || state.auth.remembered) return;

    /* pagehide occurs after the browser proceeds with navigation/close;
     * unlike beforeunload, it does not run when the user chooses to stay. */
    let queued = false;
    if (typeof navigator.sendBeacon === "function") {
      try {
        queued = navigator.sendBeacon("/api/auth/logout");
      } catch (_) {
        queued = false;
      }
    }
    if (!queued) {
      try {
        void fetch("/api/auth/logout", {
          method: "POST",
          cache: "no-store",
          credentials: "same-origin",
          keepalive: true,
          headers: { "Accept": "application/json" }
        });
      } catch (_) {
        /* Closing the page must not be blocked by a best-effort logout. */
      }
    }
  }

  async function logout() {
    try {
      const response = await fetch("/api/auth/logout", {
        method: "POST",
        cache: "no-store",
        credentials: "same-origin",
        headers: { "Accept": "application/json" }
      });
      let data = {};
      try { data = await response.json(); } catch (_) {}
      if (!response.ok || data.ok !== true) {
        throw new Error("The server could not revoke this browser session.");
      }
    } catch (error) {
      showToast(error.message || "Could not sign out. Check the connection and try again.");
      return;
    }
    $("#auth-password").value = "";
    $("#auth-confirm").value = "";
    showAuthGate(true, "You have signed out.");
  }

  function handleAuthenticationExpired() {
    if (!state.auth.authenticated) return;
    showAuthGate(true, "Your session expired. Sign in again to continue.");
  }


  function renderTerminalLogs() {
    const windowElement = $("#terminal-log-window");
    if (!windowElement) return;

    const visibleEntries = state.terminalLogEntries.filter((entry) =>
      state.terminalLogFilter === "all" || entry.level === state.terminalLogFilter
    );
    const fragment = document.createDocumentFragment();

    if (visibleEntries.length === 0) {
      const empty = document.createElement("div");
      empty.className = "terminal-log-empty";
      empty.textContent = state.terminalLogEntries.length === 0
        ? "Application logs will appear here once the board is running."
        : "No entries match this severity filter.";
      empty.dataset.noTranslate = "true";
      fragment.appendChild(empty);
    } else {
      visibleEntries.forEach((entry) => {
        const row = document.createElement("div");
        row.className = "terminal-log-entry";
        row.dataset.level = entry.level;
        const time = document.createElement("span");
        time.className = "terminal-log-time";
        time.textContent = "+" + (Number(entry.time_ms || 0) / 1000).toFixed(3) + "s";
        const level = document.createElement("span");
        level.className = "terminal-log-level";
        level.textContent = entry.level;
        const message = document.createElement("span");
        message.className = "terminal-log-text";
        message.textContent = entry.text || "";
        message.dataset.noTranslate = "true";
        row.append(time, level, message);
        fragment.appendChild(row);
      });
    }

    windowElement.replaceChildren(fragment);
    windowElement.scrollTop = windowElement.scrollHeight;
    $("#terminal-log-count").textContent =
      visibleEntries.length + (visibleEntries.length === 1 ? " ENTRY" : " ENTRIES");
  }

  async function refreshTerminalLogs() {
    if (state.terminalLogPending || state.terminalLogPaused ||
        !state.auth.authenticated || !isAdminRole() ||
        state.activePage !== "terminal") return;

    state.terminalLogPending = true;
    try {
      const query = "?after=" + encodeURIComponent(state.terminalLogSequence) + "&limit=24";
      const data = await requestJson("/api/terminal/logs" + query);
      const bootId = Number(data.boot_id) >>> 0;
      if (bootId !== 0 && state.terminalLogBootId !== 0 &&
          bootId !== state.terminalLogBootId) {
        state.terminalLogBootId = bootId;
        state.terminalLogSequence = 0;
        state.terminalLogEntries = [];
        renderTerminalLogs();
        setTag($("#terminal-capture-status"),
               "DEVICE RESTART DETECTED · SYNCING LOGS", "online");
        $("#terminal-log-status").textContent =
          "Device restarted · loading new log stream…";
        return;
      }
      if (bootId !== 0) state.terminalLogBootId = bootId;
      if (Array.isArray(data.entries)) {
        data.entries.forEach((entry) => {
          const sequence = Number(entry.sequence);
          if (!Number.isFinite(sequence) || sequence <= state.terminalLogSequence) return;
          state.terminalLogEntries.push({
            sequence,
            time_ms: Number(entry.time_ms) || 0,
            level: entry.level === "W" || entry.level === "E" ? entry.level : "I",
            text: String(entry.text || "")
          });
          state.terminalLogSequence = sequence;
        });
      }
      if (state.terminalLogEntries.length > 120) {
        state.terminalLogEntries.splice(0, state.terminalLogEntries.length - 120);
      }
      const status = $("#terminal-capture-status");
      if (data.dropped === true) {
        setTag(status, "LOG BUFFER OVERRUN · OLDER ENTRIES LOST", "error");
      } else {
        setTag(status, "LIVE LOG CAPTURE", "online");
      }
      $("#terminal-log-status").textContent = "Latest sequence · #" + (state.terminalLogSequence || 0);
      renderTerminalLogs();
    } catch (error) {
      if (error.status === 401) {
        handleAuthenticationExpired();
      } else if (error.status === 403) {
        showPage("home");
      } else {
        setTag($("#terminal-capture-status"), "LOG STREAM UNAVAILABLE", "error");
        $("#terminal-log-status").textContent = error.message || "Log stream unavailable";
      }
    } finally {
      state.terminalLogPending = false;
    }
  }

  function appendTerminalCommandOutput(text) {
    const output = $("#terminal-command-output");
    const next = String(text || "");
    output.textContent += next;
    if (output.textContent.length > 12000) {
      output.textContent = output.textContent.slice(-12000);
    }
    $("#terminal-command-history").scrollTop =
      $("#terminal-command-history").scrollHeight;
  }

  function clearTerminalCommandOutput() {
    if (state.terminalCommandPending) return;
    $("#terminal-command-output").textContent =
      'SIBOS browser terminal ready.\nType "help" to list the available device commands.';
    $("#terminal-command-history").scrollTop = 0;
  }

  async function submitTerminalCommand(event) {
    event.preventDefault();
    if (state.terminalCommandPending || !isAdminRole()) return;

    const input = $("#terminal-command-input");
    const button = $("#terminal-command-submit");
    const clearButton = $("#terminal-command-clear");
    const command = input.value.trim();
    if (!command) return;

    state.terminalCommandPending = true;
    input.disabled = true;
    button.disabled = true;
    if (clearButton) clearButton.disabled = true;
    button.textContent = "RUNNING…";
    appendTerminalCommandOutput("\ndevice> " + command + "\n");

    try {
      const response = await fetch("/api/terminal/command", {
        method: "POST",
        cache: "no-store",
        credentials: "same-origin",
        headers: {
          "Accept": "application/json",
          "Content-Type": "text/plain"
        },
        body: command
      });
      let submitted = {};
      try { submitted = await response.json(); } catch (_) {}
      if (!response.ok || submitted.ok !== true || !submitted.id) {
        const error = new Error(
          response.status === 409 ? "Command is already running." :
          response.status === 503 ? "Browser command worker is not enabled." :
          "The command could not be submitted (HTTP " + response.status + ")."
        );
        error.status = response.status;
        throw error;
      }

      state.terminalCommandId = Number(submitted.id);
      let result = null;
      for (let attempt = 0; attempt < 80; ++attempt) {
        await new Promise((resolve) => window.setTimeout(resolve, 250));
        result = await requestJson(
          "/api/terminal/command/result?id=" +
          encodeURIComponent(state.terminalCommandId)
        );
        if (result.done === true) break;
      }
      if (!result || result.done !== true) {
        appendTerminalCommandOutput("Command is still running. Submit no further command until its result is retrieved.\n");
      } else {
        appendTerminalCommandOutput(result.output || "");
        if (result.output && !result.output.endsWith("\n")) {
          appendTerminalCommandOutput("\n");
        }
        if (result.truncated === true) {
          appendTerminalCommandOutput("[Command output was truncated.]\n");
        }
      }
      input.value = "";
    } catch (error) {
      appendTerminalCommandOutput(
        (error.message || "Command failed.") + "\n"
      );
      if (error.status === 401) handleAuthenticationExpired();
    } finally {
      state.terminalCommandPending = false;
      input.disabled = false;
      button.disabled = false;
      if (clearButton) clearButton.disabled = false;
      button.textContent = "RUN";
      input.focus();
    }
  }

  function setTerminalLogFilter(filter) {
    state.terminalLogFilter = filter;
    $$(".terminal-filter").forEach((button) => {
      const active = button.dataset.terminalFilter === filter;
      button.classList.toggle("active", active);
      button.setAttribute("aria-pressed", String(active));
    });
    renderTerminalLogs();
  }

  function bindEvents() {
    $("#auth-form").addEventListener("submit", submitAuthentication);
    $("#logout-button").addEventListener("click", logout);
    $("#telemetry-history-load").addEventListener("click", () => refreshTelemetryHistory(true));
    $("#telemetry-history-missing").addEventListener("change", () => refreshTelemetryHistory(true));
    $("#weather-location-form").addEventListener("submit", (event) => { event.preventDefault(); configureWeatherLocation(); });
    $("#weather-refresh-button").addEventListener("click", requestWeatherRefresh);
    $("#users-logout-button").addEventListener("click", logout);
    $$("[data-page-target]").forEach((button) => button.addEventListener("click",() => showPage(button.dataset.pageTarget)));
    $("#menu-button").addEventListener("click",() => $("#sidebar").classList.contains("is-open") ? closeSidebar() : openSidebar());
    $("#sidebar-close").addEventListener("click",closeSidebar);
    $("#sidebar-backdrop").addEventListener("click",closeSidebar);
    $("#file-refresh").addEventListener("click",refreshFiles);
    $("#file-new-folder-trigger").addEventListener("click",createStorageFolder);
    $("#file-download-selected-trigger").addEventListener("click",downloadSelectedFiles);
    $("#file-delete-selected-trigger").addEventListener("click",deleteSelectedEntries);
    $("#file-format-flash-trigger").addEventListener("click",formatInternalFlash);
    $("#file-upload-trigger").addEventListener("click",() => {
      if (state.auth.authenticated && isAdminRole() && isFilesystemSource() &&
          !state.filesUploadPending) {
        $("#file-upload-input").click();
      }
    });
    $("#file-upload-input").addEventListener("change",uploadSelectedFile);
    $("#terminal-command-form").addEventListener("submit", submitTerminalCommand);
    $("#terminal-command-clear").addEventListener("click", clearTerminalCommandOutput);
    $("#terminal-log-pause").addEventListener("click", () => {
      state.terminalLogPaused = !state.terminalLogPaused;
      setLanguageText($("#terminal-log-pause"),
                      state.terminalLogPaused ? "Resume" : "Pause");
      if (!state.terminalLogPaused) refreshTerminalLogs();
    });
    $("#terminal-log-clear").addEventListener("click", () => {
      state.terminalLogEntries = [];
      renderTerminalLogs();
    });
    $$(".terminal-filter").forEach((button) => {
      button.addEventListener("click", () => setTerminalLogFilter(button.dataset.terminalFilter));
    });
    $("#user-create-form").addEventListener("submit",createUserAccount);
    document.addEventListener("visibilitychange", syncVisitorNudgePolling);
    $("#admin-credentials-form").addEventListener("submit",updateAdminCredentials);
    $("#nvs-pin-form").addEventListener("submit",updateNvsPin);
    $("#member-password-form").addEventListener("submit",updateMemberPassword);
    $("#client-action-submit").addEventListener("click",submitClientAction);
    $("#remembered-session-refresh").addEventListener("click",refreshRememberedSessions);
    $("#remembered-revoke-all").addEventListener("click",revokeAllRememberedSessions);
    $("#client-action-close").addEventListener("click",closeClientActionDialog);
    $("#client-action-cancel").addEventListener("click",closeClientActionDialog);
    $("#client-action-dialog").addEventListener("click",(event) => {
      if (event.target === $("#client-action-dialog")) closeClientActionDialog();
    });
    $("#member-password-close").addEventListener("click",closeMemberPasswordDialog);
    $("#member-password-cancel").addEventListener("click",closeMemberPasswordDialog);
    $("#member-password-dialog").addEventListener("click",(event) => {
      if (event.target === $("#member-password-dialog")) closeMemberPasswordDialog();
    });
    $("#account-role-submit").addEventListener("click",confirmAccountRoleChange);
    $("#account-role-select").addEventListener("change",updateAccountRoleDialogPreview);
    $("#account-role-close").addEventListener("click",closeAccountRoleDialog);
    $("#account-role-cancel").addEventListener("click",closeAccountRoleDialog);
    $("#account-role-dialog").addEventListener("click",(event) => {
      if (event.target === $("#account-role-dialog")) closeAccountRoleDialog();
    });
    $("#account-delete-submit").addEventListener("click",confirmManagedUserDeletion);
    $("#account-delete-close").addEventListener("click",closeAccountDeleteDialog);
    $("#account-delete-cancel").addEventListener("click",closeAccountDeleteDialog);
    $("#account-delete-dialog").addEventListener("click",(event) => {
      if (event.target === $("#account-delete-dialog")) closeAccountDeleteDialog();
    });
    $("#storage-dialog-close").addEventListener("click",closeStorageDialog);
    $("#storage-dialog-done").addEventListener("click",closeStorageDialog);
    $("#storage-file-dialog").addEventListener("click",(event) => {
      if (event.target === $("#storage-file-dialog")) closeStorageDialog();
    });
    $("#file-path-home").addEventListener("click", navigateToFileRoot);
    $("#file-source-label").addEventListener("click", navigateToFileRoot);
    $$(".storage-source").forEach((button) => button.addEventListener("click",() => {
      const nextSource = ["sd", "flash", "nvs"].includes(button.dataset.storageSource)
        ? button.dataset.storageSource : "sd";
      if (state.filesSource === nextSource) {
        navigateToFileRoot();
        return;
      }
      state.filesSource = nextSource;
      state.filesPath = "/";
      state.filesNamespace = "";
      state.files = null;
      state.filesSelectedPaths.clear();
      closeStorageDialog();
      updateStorageSourceTabs();
      renderFilePathBreadcrumbs();
      refreshFiles();
    }));
    $("#theme-toggle").addEventListener("click",() => applyTheme(document.documentElement.dataset.theme === "dark" ? "light" : "dark"));
    $("#topbar-language-toggle").addEventListener("click",() => applyLanguage(state.language === "id" ? "en" : "id"));
    $$("[data-theme-choice]").forEach((button) => button.addEventListener("click",() => applyTheme(button.dataset.themeChoice)));
    $$("[data-language-choice]").forEach((button) => button.addEventListener("click",() => applyLanguage(button.dataset.languageChoice)));
    $$("[data-scale-choice]").forEach((button) => button.addEventListener("click",() => applyPageScale(button.dataset.scaleChoice)));
    $$("[data-output]").forEach((button) => button.addEventListener("click",() => setOutput(button.dataset.output)));
    window.addEventListener("hashchange",() => {
      const target = window.location.hash.slice(1);
      if (pageMeta[target]) showPage(target);
    });
    document.addEventListener("keydown",(event) => {
      if (event.key !== "Escape") return;
      if (!$("#account-role-dialog").hidden) closeAccountRoleDialog();
      else if (!$("#account-delete-dialog").hidden) closeAccountDeleteDialog();
      else if (!$("#member-password-dialog").hidden) closeMemberPasswordDialog();
      else if (!$("#storage-file-dialog").hidden) closeStorageDialog();
      else if (!$("#client-action-dialog").hidden) closeClientActionDialog();
      else closeSidebar();
    });
  }

  function init() {
    const savedTheme = storageGet("yotta-theme");
    const systemPrefersLight = window.matchMedia && window.matchMedia("(prefers-color-scheme: light)").matches;
    applyTheme(savedTheme || (systemPrefersLight ? "light" : "dark"));
    const savedLanguage = storageGet("yotta-language");
    applyPageScale(storageGet("yotta-page-scale"));
    applyLanguage(savedLanguage === "id" ? "id" : "en");
    startLanguageObserver();
    bindEvents();
    document.addEventListener("pointerdown", unlockBrowserAudio, { once: true, passive: true });
    document.addEventListener("keydown", unlockBrowserAudio, { once: true });
    formatClock();
    window.setInterval(formatClock,30000);
    loadAuthStatus();
    window.setInterval(refreshStatus,1000);
    window.setInterval(refreshTelemetry,1000);
    window.setInterval(refreshTelemetryHistory,15000);
    window.setInterval(() => { if (state.activePage === "weather") refreshWeather(); },20000);
    window.setInterval(() => { if (state.activePage === "files" && !state.filesUploadPending) refreshFiles(); },15000);
    window.setInterval(() => { if (state.activePage === "users") refreshClients(); },1000);
    window.setInterval(() => {
      if (state.activePage === "terminal" && !state.terminalLogPaused) refreshTerminalLogs();
    },1000);
    window.setInterval(pollAuthenticationRestore, 5000);
  }

  document.addEventListener("DOMContentLoaded",init,{once:true});
})();
