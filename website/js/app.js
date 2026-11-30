(() => {
  "use strict";
  const state = {
    status: null, apiAvailable: false, pending: false,
    telemetry: null, telemetryPending: false,
    filesPending: false, files: null, filesPath: "/", filesSource: "sd",
    filesNamespace: "", filePreviewPending: false,
    clientsPending: false, accountsPending: false, accountCreatePending: false,
    activePage: "home", toastTimer: null,
    auth: { configured: false, authenticated: false, username: "", role: "user", setupMode: false, busy: false },
    lastHistorySequence: null,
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
    files:{title:"Storage browser",breadcrumb:"FILE LISTS"},
    users:{title:"Access sessions",breadcrumb:"USERS"},
    settings:{title:"Device settings",breadcrumb:"SETTINGS"}
  };
  const $ = (selector, root=document) => root.querySelector(selector);
  const $$ = (selector, root=document) => Array.from(root.querySelectorAll(selector));

  function storageGet(key) { try { return localStorage.getItem(key); } catch (_) { return null; } }
  function storageSet(key,value) { try { localStorage.setItem(key,value); } catch (_) {} }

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

  function showPage(name) {
    if (!pageMeta[name]) name = "home";
    if (name === "users" && state.auth.role !== "admin") name = "home";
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
    $("#topbar-title").textContent = pageMeta[name].title;
    $("#breadcrumb-current").textContent = pageMeta[name].breadcrumb;
    document.title = pageMeta[name].title + " · Yotta Energy Monitor";
    closeSidebar();
    if (name === "files") refreshFiles();
    if (name === "users" && state.auth.role === "admin") {
      refreshClients();
      refreshUserAccounts();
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
    $("#clock").textContent = new Intl.DateTimeFormat(undefined,{hour:"2-digit",minute:"2-digit"}).format(now);
    $("#date-label").textContent = new Intl.DateTimeFormat(undefined,{weekday:"short",month:"short",day:"numeric"}).format(now).toUpperCase();
    $("#today-label").textContent = new Intl.DateTimeFormat(undefined,{weekday:"long",month:"long",day:"numeric",year:"numeric"}).format(now);
  }

  async function requestJson(url,options={}) {
    const response = await fetch(url,{
      cache:"no-store",credentials:"same-origin",...options,
      headers:{Accept:"application/json",...(options.headers||{})}
    });
    if (!response.ok) {
      const error = new Error("HTTP " + response.status);
      error.status = response.status;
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
    $("#wifi-ssid").textContent = "Not connected";
    $("#wifi-ip").textContent = "IP address unavailable";
    $("#wifi-state-detail").textContent = "Waiting for connection";
    setTag($("#wifi-state-tag"),"OFFLINE","error");
    $("#server-address").textContent = "—";
    $("#server-description").textContent = "Web server not reachable";
    $("#server-port").textContent = "—";
    setTag($("#server-state-tag"),"OFFLINE","error");
    $("#output-state").textContent = "—";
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

    $("#topbar-connect").dataset.state = wifiConnected && serverRunning ? "online" : "waiting";
    $("#topbar-connect-text").textContent = serverRunning ? "DEVICE ONLINE" : (wifiConnected ? "WI-FI CONNECTED" : "DEVICE LINKED");
    $("#device-live-dot").classList.toggle("online",serverRunning);
    $("#sidebar-status-dot").classList.toggle("online",serverRunning);
    $("#sidebar-status-title").textContent = serverRunning ? "Device online" : "Device connected";
    $("#sidebar-status-caption").textContent = serverRunning ? "HTTP interface active" : "Waiting for server";

    $("#wifi-ssid").textContent = wifiConnected ? (wifi.ssid || "Connected") : wifiState.replaceAll("_"," ");
    $("#wifi-ip").textContent = ip ? "IPv4 · " + ip : "IP address unavailable";
    $("#wifi-state-detail").textContent = wifiConnected ? "Station connected" : "Station " + wifiState.replaceAll("_"," ");
    setTag($("#wifi-state-tag"),wifiConnected ? "CONNECTED" : wifiState.toUpperCase(),wifiConnected ? "online" : "error");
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
    $("#settings-wifi-state").textContent = wifiState.replaceAll("_"," ");
    $("#settings-ssid").textContent = wifi.ssid || "—";
    $("#settings-ip").textContent = ip || "—";
    $("#settings-server-state").textContent = serverState.toUpperCase();
    $("#settings-port").textContent = String(port);
    $("#settings-output").textContent = outputOn ? "ON · HIGH" : "OFF · LOW";
    $("#settings-gpio").textContent = "GPIO " + gpio;
  }

  async function refreshStatus() {
    if (!state.auth.authenticated) return;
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
    const spiffs = storage.spiffs || {};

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

    const spiffsState = $("#system-spiffs-state");
    const spiffsCapacity = $("#system-spiffs-capacity");
    if (spiffsState && spiffsCapacity) {
      if (!system || !spiffs.partition_present) {
        spiffsState.textContent = "Unavailable";
        spiffsCapacity.textContent = "Partition not found";
      } else if (spiffs.mounted === true && spiffs.valid === true) {
        spiffsState.textContent = "Mounted";
        spiffsCapacity.textContent = formatFileSize(spiffs.used_bytes) + " used / " +
          formatFileSize(spiffs.total_bytes) + " total · " +
          formatFileSize(spiffs.free_bytes) + " free";
      } else {
        spiffsState.textContent = "Not mounted";
        spiffsCapacity.textContent = formatFileSize(spiffs.partition_size_bytes) +
          " reserved partition · filesystem not mounted";
      }
    }
  }

  function updateDeviceIndicators(data) {
    const systemStorage = data.system && data.system.storage
      ? data.system.storage : {};
    const nvs = systemStorage.nvs || {};
    const sd = systemStorage.sd || {};
    const spiffs = systemStorage.spiffs || {};
    const devices = {
      rtc: data.rtc,
      ina226: data.ina226,
      pzem004t: data.pzem004t,
      pzem017: data.pzem017,
      mcu_temperature: data.mcu_temperature,
      nvs: { status: nvs.valid === true ? "ready" : "unavailable", valid: nvs.valid === true },
      sd: {
        status: sd.enabled !== true ? "disabled" :
          (sd.mounted === true
            ? (sd.valid === true ? "ready" : "unavailable")
            : "not_mounted"),
        valid: sd.mounted === true && sd.valid === true
      },
      spiffs: {
        status: spiffs.mounted === true
          ? (spiffs.valid === true ? "ready" : "unavailable")
          : (spiffs.partition_present === true ? "not_mounted" : "unavailable"),
        valid: spiffs.mounted === true && spiffs.valid === true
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
    updateSystemMonitor(null);
    updateDeviceIndicators({
      rtc: { status: "uninitialized", valid: false },
      ina226: { status: "uninitialized", valid: false },
      pzem004t: { status: "uninitialized", valid: false },
      pzem017: { status: "uninitialized", valid: false },
      mcu_temperature: { valid: false },
      nvs: { status: "uninitialized", valid: false },
      sd: { status: "uninitialized", valid: false }
    });
    const indicator = $("[data-telemetry-state]");
    if (indicator) indicator.textContent = label;
  }

  function updateTelemetry(data) {
    if (!data || data.available !== true) {
      setTelemetryUnavailable(data && data.reason === "no_snapshot" ? "WAITING FOR SNAPSHOT" : "NO SENSOR DATA");
      return;
    }
    state.telemetry = data;
    renderTelemetryValues(data);
    updateSystemMonitor(data);
    updateDeviceIndicators(data);
    const indicator = $("[data-telemetry-state]");
    if (indicator) {
      const age = Number(data.sample_age_ms);
      indicator.textContent = "LIVE SNAPSHOT · #" + (Number(data.sequence) || 0) +
        (Number.isFinite(age) ? " · " + age + " ms old" : "");
    }
    recordTelemetrySample(data);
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

  function recordTelemetrySample(data) {
    const sequence = Number(data.sequence);
    if (!Number.isFinite(sequence) || sequence === state.lastHistorySequence) return;
    state.lastHistorySequence = sequence;
    const sources = {
      "pzem017.voltage_v": data.pzem017,
      "pzem004t.active_power_w": data.pzem004t,
      "ina226.power_w": data.ina226
    };
    Object.entries(sources).forEach(([key, source]) => {
      if (!source || source.valid !== true) return;
      const field = key.slice(key.lastIndexOf(".") + 1);
      const value = Number(source[field]);
      if (!Number.isFinite(value)) return;
      const samples = state.history[key];
      samples.push({ sequence: sequence, value: value });
      if (samples.length > 96) samples.shift();
    });
    renderCharts();
  }

  function renderCharts() {
    Object.entries(state.history).forEach(([key, samples]) => {
      const line = $('[data-chart-line="' + key + '"]');
      const empty = $('[data-chart-empty="' + key + '"]');
      const status = $('[data-chart-status="' + key + '"]');
      if (!line) return;
      if (samples.length < 2) {
        line.setAttribute("d", "");
        if (empty) empty.hidden = false;
        if (status) status.textContent = samples.length === 1 ? "1 SAMPLE · COLLECTING" : "COLLECTING";
        return;
      }
      const values = samples.map((sample) => sample.value);
      let min = Math.min.apply(null, values);
      let max = Math.max.apply(null, values);
      if (max === min) {
        const padding = Math.max(Math.abs(max) * 0.05, 0.5);
        min -= padding;
        max += padding;
      }
      const range = max - min;
      const path = samples.map((sample, index) => {
        const x = (index / (samples.length - 1)) * 900;
        const y = 230 - ((sample.value - min) / range) * 200;
        return (index === 0 ? "M" : "L") + x.toFixed(1) + " " + y.toFixed(1);
      }).join(" ");
      line.setAttribute("d", path);
      if (empty) empty.hidden = true;
      if (status) status.textContent = "LIVE · " + samples.length + " SAMPLES";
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

  function updateStorageSourceTabs() {
    const isNvs = state.filesSource === "nvs";
    const sd = $("#storage-source-sd");
    const nvs = $("#storage-source-nvs");
    sd.classList.toggle("active", !isNvs);
    nvs.classList.toggle("active", isNvs);
    sd.setAttribute("aria-pressed", String(!isNvs));
    nvs.setAttribute("aria-pressed", String(isNvs));
    $("#file-source-label").textContent = isNvs ? "NVS FLASH" : "SD CARD";
  }

  function createStorageRow(rows, nameText, typeText, sizeText, className, onClick, ariaLabel) {
    const row = document.createElement(onClick ? "button" : "div");
    if (onClick) row.type = "button";
    row.className = "file-row" + (className ? " " + className : "");
    const isFolder = typeText === "Folder" || typeText === "Namespace";
    const name = document.createElement("span");
    name.className = "file-row-name";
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
    label.textContent = nameText;
    name.append(icon, label);
    const type = document.createElement("span");
    type.textContent = typeText;
    const size = document.createElement("span");
    size.textContent = sizeText;
    row.append(name, type, size);
    if (onClick) {
      if (ariaLabel) row.setAttribute("aria-label", ariaLabel);
      row.addEventListener("click", onClick);
    }
    rows.append(row);
  }

  function showStorageDialog(title, meta, content) {
    $("#storage-dialog-title").textContent = title || "File preview";
    $("#storage-dialog-meta").textContent = meta || "";
    $("#storage-dialog-content").textContent = content || "";
    $("#storage-file-dialog").hidden = false;
    $("#storage-dialog-close").focus();
  }

  function closeStorageDialog() {
    const dialog = $("#storage-file-dialog");
    if (dialog) dialog.hidden = true;
  }

  async function openSdFile(relativePath, displayName) {
    if (!state.auth.authenticated || state.filePreviewPending || state.filesSource !== "sd") return;
    state.filePreviewPending = true;
    try {
      const data = await requestJson("/api/files/read?path=" + encodeURIComponent(relativePath));
      if (data.available !== true) {
        showToast(data.reason === "not_mounted" ? "The SD card is not mounted." : "File preview is unavailable.");
        return;
      }
      const metadata = formatFileSize(data.size_bytes) +
        (data.binary ? " · Binary file" : data.truncated ? " · Preview truncated to 1 KB" : " · Text file");
      showStorageDialog(data.name || displayName, metadata, data.preview || "");
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      showToast("Could not open that file.");
    } finally {
      state.filePreviewPending = false;
    }
  }

  function renderFiles(data) {
    state.files = data;
    updateStorageSourceTabs();
    if (!data || data.available !== true || !Array.isArray(data.items)) {
      const reason = data && data.reason;
      if (reason === "disabled") {
        updateFileState("DISABLED", "");
        $("#storage-summary-title").textContent = "SD-card support is disabled";
        setFileMessage("Storage feature not included", "Enable CONFIG_DEVICES_ENABLE_SD_CARD in this firmware build to use the browser file list.");
      } else if (reason === "not_mounted") {
        updateFileState("NOT MOUNTED", "");
        $("#storage-summary-title").textContent = "SD card is not mounted";
        setFileMessage("No mounted SD card", "Mount the SD card using the existing device initialization or terminal check flow, then refresh this page.");
      } else {
        updateFileState("UNAVAILABLE", "error");
        $("#storage-summary-title").textContent = "Storage listing unavailable";
        setFileMessage("Could not retrieve directory listing", "Check the device connection and SD-card state, then refresh.");
      }
      $("#storage-summary-description").textContent = "The browser only reads the existing SD-card mount; it does not mount or format the card.";
      return;
    }

    state.filesPath = typeof data.path === "string" && data.path.startsWith("/") ? data.path : "/";
    $("#file-path-label").textContent = state.filesPath;
    $("#file-up").disabled = state.filesPath === "/";
    const rows = $("#file-rows");
    rows.replaceChildren();
    data.items.forEach((entry) => {
      const isDirectory = entry.type === "directory";
      const relativePath = state.filesPath === "/"
        ? entry.name : state.filesPath.slice(1) + "/" + entry.name;
      createStorageRow(
        rows,
        entry.name,
        isDirectory ? "Folder" : "File",
        isDirectory ? "—" : formatFileSize(entry.size_bytes),
        isDirectory ? "file-row-folder" : "file-row-key",
        isDirectory ? () => {
          state.filesPath = (state.filesPath === "/" ? "" : state.filesPath) + "/" + entry.name;
          refreshFiles();
        } : () => openSdFile(relativePath, entry.name),
        isDirectory ? "Open folder " + entry.name : "Open file " + entry.name
      );
    });

    const count = Number(data.count) || data.items.length;
    $("#file-count").textContent = String(count) + (data.truncated ? "+" : "") + " ITEMS";
    $("#file-empty").hidden = data.items.length > 0;
    rows.hidden = data.items.length === 0;
    $("#file-empty-title").textContent = "This directory is empty";
    $("#file-empty-description").textContent = "No files or folders were found in this SD-card directory.";
    $("#storage-summary-title").textContent = "SD card is mounted";
    $("#storage-summary-description").textContent = data.truncated
      ? "Showing the first " + count + " entries. The list is capped to keep responses bounded."
      : "Read-only listing of the mounted SD-card directory.";
    updateFileState("MOUNTED", "online");
  }

  function renderNvs(data) {
    state.files = data;
    updateStorageSourceTabs();
    if (!data || data.available !== true || !Array.isArray(data.items)) {
      updateFileState("UNAVAILABLE", "error");
      $("#storage-summary-title").textContent = "NVS Flash is unavailable";
      $("#storage-summary-description").textContent = "The authenticated administrator session could not read the default NVS partition.";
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
    $("#file-path-label").textContent = isNamespaceList ? "/" : "/" + state.filesNamespace;
    $("#file-up").disabled = isNamespaceList;
    const rows = $("#file-rows");
    rows.replaceChildren();

    data.items.forEach((entry) => {
      if (isNamespaceList) {
        createStorageRow(
          rows, entry.name, "Namespace", "—", "file-row-folder",
          () => {
            state.filesNamespace = entry.name;
            closeStorageDialog();
            refreshFiles();
          },
          "Open NVS namespace " + entry.name
        );
      } else {
        createStorageRow(
          rows, entry.name, entry.type || "Key",
          formatFileSize(entry.size_bytes), "file-row-key",
          () => openNvsValue(entry.name),
          "Preview NVS key " + entry.name
        );
      }
    });

    const count = Number(data.count) || data.items.length;
    $("#file-count").textContent = String(count) + (data.truncated ? "+" : "") +
      (isNamespaceList ? " NAMESPACES" : " KEYS");
    $("#file-empty").hidden = data.items.length > 0;
    rows.hidden = data.items.length === 0;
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
    if (!state.auth.authenticated || state.filesPending) return;
    state.filesPending = true;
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
        url = "/api/files?path=" + encodeURIComponent(relativePath);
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
      else renderFiles({ available: false, reason: "error" });
    } finally {
      state.filesPending = false;
      if (button) button.disabled = false;
      if (selectionChanged && state.activePage === "files") refreshFiles();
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
      title.textContent = client.authenticated ? (client.username || "Administrator") : "Visitor";
      const subtitle = document.createElement("span");
      subtitle.textContent = String(client.ip || "Unknown IP") + " · " + String(client.browser || "Unknown browser");
      identity.append(title, subtitle);

      const details = document.createElement("div");
      details.className = "client-details";
      const stateTag = document.createElement("span");
      stateTag.className = "client-state " + (client.authenticated
        ? (client.administrator ? "is-authenticated is-admin" : "is-authenticated")
        : "is-visitor");
      stateTag.textContent = client.authenticated
        ? (client.administrator ? "ADMINISTRATOR" : "USER")
        : "VISITOR";
      const activity = document.createElement("span");
      const age = Math.max(0, Number(client.last_seen_seconds) || 0);
      activity.textContent = (client.active ? "Active" : "Inactive") + " · " +
        (age < 60 ? age + "s ago" : Math.floor(age / 60) + "m ago") +
        " · " + (Number(client.requests) || 0) + " requests";
      details.append(stateTag, activity);
      row.append(identity, details);
      list.append(row);
    });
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

  async function refreshUserAccounts() {
    if (!state.auth.authenticated || state.auth.role !== "admin" ||
        state.accountsPending) return;
    state.accountsPending = true;
    try {
      const data = await requestJson("/api/auth/users");
      const list = $("#registered-user-list");
      if (!Array.isArray(data.users)) throw new Error("Invalid account list response");
      $("#users-account-count").textContent =
        data.count + (Number(data.count) === 1 ? " ACCOUNT" : " ACCOUNTS");
      list.replaceChildren();

      data.users.forEach((account) => {
        const row = document.createElement("div");
        row.className = "registered-user-row";
        const identity = document.createElement("div");
        identity.className = "registered-user-identity";
        const username = document.createElement("strong");
        username.textContent = account.username || "Unknown";
        const role = document.createElement("small");
        role.textContent = account.role === "administrator" ? "Administrator account" : "User account";
        identity.append(username, role);

        const badge = document.createElement("span");
        badge.className = "registered-user-role" +
          (account.role === "administrator" ? " admin" : "");
        badge.textContent = account.role === "administrator" ? "ADMIN" : "USER";
        row.append(identity, badge);
        list.append(row);
      });
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else if (error && error.status === 403) {
        showToast("Administrator access is required to manage accounts.");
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

  async function createUserAccount(event) {
    event.preventDefault();
    if (state.auth.role !== "admin" || state.accountCreatePending) return;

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
          administrator_required: "Only the administrator can create accounts."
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
      const data = await requestJson("/api/telemetry");
      updateTelemetry(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      setTelemetryUnavailable("TELEMETRY API UNAVAILABLE");
    } finally {
      state.telemetryPending = false;
    }
  }

  async function setOutput(value) {
    if (!state.apiAvailable || !state.status || state.pending) return;
    if (state.status.server !== "running") { showToast("The HTTP server is not currently listening."); return; }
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
      $("#output-feedback").textContent = value === "1" ? "GPIO output switched ON." : "GPIO output switched OFF.";
      showToast(value === "1" ? "Board output enabled." : "Board output disabled.");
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
    state.auth.role = "user";
    state.auth.setupMode = !state.auth.configured;
    state.filesSource = "sd";
    state.filesPath = "/";
    state.filesNamespace = "";
    closeStorageDialog();
    state.apiAvailable = false;
    state.status = null;
    $("#app-shell").hidden = true;
    $("#auth-gate").hidden = false;
    $("#auth-eyebrow").textContent = state.auth.setupMode ? "FIRST-TIME SETUP" : "DEVICE ACCESS";
    $("#auth-title").textContent = state.auth.setupMode ? "Create administrator account" : "Sign in to your device";
    $("#auth-description").textContent = state.auth.setupMode
      ? "Create the local administrator account. It can manage users and inspect device storage."
      : "Sign in with the administrator account or a user account created by the administrator.";
    $("#auth-confirm-wrap").hidden = !state.auth.setupMode;
    $("#auth-confirm").required = state.auth.setupMode;
    $("#auth-password").setAttribute("autocomplete", state.auth.setupMode ? "new-password" : "current-password");
    $("#auth-submit").textContent = state.auth.setupMode ? "CREATE ACCOUNT" : "SIGN IN";
    $("#auth-feedback").textContent = message;
    $("#auth-user-chip").hidden = true;
    $("#logout-button").hidden = true;
  }

  function showAuthenticatedApp(username, role = "user") {
    state.auth.configured = true;
    state.auth.authenticated = true;
    state.auth.setupMode = false;
    state.auth.username = username || "admin";
    state.auth.role = role === "admin" ? "admin" : "user";
    const isAdmin = state.auth.role === "admin";
    $("#auth-gate").hidden = true;
    $("#app-shell").hidden = false;
    $("#auth-user-name").textContent = state.auth.username;
    $("#auth-user-role").textContent = isAdmin ? "ADMINISTRATOR" : "USER";
    $("#auth-user-chip").hidden = false;
    $("#logout-button").hidden = false;
    const usersNav = $('[data-page-target="users"]');
    if (usersNav) usersNav.hidden = !isAdmin;
    $("#storage-source-nvs").hidden = !isAdmin;
    if (!isAdmin && state.filesSource === "nvs") {
      state.filesSource = "sd";
      state.filesNamespace = "";
      state.filesPath = "/";
      updateStorageSourceTabs();
    }
    $("#users-account-name").textContent = state.auth.username;
    $("#users-account-detail").textContent = state.auth.username;
    $("#users-account-initial").textContent = state.auth.username.slice(0, 1).toUpperCase();
    $("#users-account-kicker").textContent = isAdmin ? "ADMINISTRATOR ACCOUNT" : "USER ACCOUNT";
    $("#users-account-description").textContent = isAdmin
      ? "Administrator access includes account management, the Web Clients tracker and NVS Flash inspection."
      : "This account can view the device dashboard. Administrator-only storage and account controls are restricted.";
    $("#users-role-tag").textContent = isAdmin ? "ADMINISTRATOR" : "USER";
    $("#users-account-role").textContent = isAdmin ? "Administrator" : "User";
    $("#users-account-management").hidden = !isAdmin;
    $("#users-client-panel").hidden = !isAdmin;
    showPage(pageMeta[window.location.hash.slice(1)] ? window.location.hash.slice(1) : "home");
    setConnectionUnavailable();
    refreshStatus();
    refreshTelemetry();
  }

  async function loadAuthStatus() {
    try {
      const auth = await requestJson("/api/auth/status");
      state.auth.configured = auth.configured === true;
      if (auth.authenticated === true) {
        showAuthenticatedApp(auth.username, auth.role);
      } else {
        showAuthGate(state.auth.configured);
      }
    } catch (_) {
      showAuthGate(true, "Could not reach the authentication service. Check the HTTP connection and reload.");
    }
  }

  async function submitAuthentication(event) {
    event.preventDefault();
    if (state.auth.busy) return;

    const username = $("#auth-username").value.trim();
    const password = $("#auth-password").value;
    const confirmation = $("#auth-confirm").value;
    if (state.auth.setupMode && password !== confirmation) {
      $("#auth-feedback").textContent = "The passwords do not match.";
      return;
    }
    if (password.length < 12 || password.length > 128) {
      $("#auth-feedback").textContent = "Use a password between 12 and 128 characters.";
      return;
    }

    state.auth.busy = true;
    $("#auth-submit").disabled = true;
    $("#auth-submit").textContent = state.auth.setupMode ? "CREATING…" : "SIGNING IN…";
    $("#auth-feedback").textContent = "";

    try {
      const endpoint = state.auth.setupMode ? "/api/auth/setup" : "/api/auth/login";
      const body = new URLSearchParams({ username, password });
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
      try { data = await response.json(); } catch (_) {}
      if (!response.ok || data.ok !== true) {
        const messages = {
          invalid_credentials: "Username or password is incorrect.",
          login_temporarily_locked: "Too many failed attempts. Wait 30 seconds and try again.",
          already_configured: "An administrator account already exists. Reload and sign in."
        };
        throw new Error(messages[data.error] || "Authentication failed (HTTP " + response.status + ").");
      }

      $("#auth-password").value = "";
      $("#auth-confirm").value = "";
      showAuthenticatedApp(username, data.role || (state.auth.setupMode ? "admin" : "user"));
    } catch (error) {
      $("#auth-feedback").textContent = error.message || "Could not authenticate.";
    } finally {
      state.auth.busy = false;
      $("#auth-submit").disabled = false;
      $("#auth-submit").textContent = state.auth.setupMode ? "CREATE ACCOUNT" : "SIGN IN";
    }
  }

  async function logout() {
    try {
      await fetch("/api/auth/logout", {
        method: "POST",
        cache: "no-store",
        credentials: "same-origin",
        headers: { "Accept": "application/json" }
      });
    } catch (_) {}
    $("#auth-password").value = "";
    $("#auth-confirm").value = "";
    showAuthGate(true, "You have signed out.");
  }

  function handleAuthenticationExpired() {
    if (!state.auth.authenticated) return;
    showAuthGate(true, "Your session expired. Sign in again to continue.");
  }

  function bindEvents() {
    $("#auth-form").addEventListener("submit", submitAuthentication);
    $("#logout-button").addEventListener("click", logout);
    $("#users-logout-button").addEventListener("click", logout);
    $$("[data-page-target]").forEach((button) => button.addEventListener("click",() => showPage(button.dataset.pageTarget)));
    $("#menu-button").addEventListener("click",() => $("#sidebar").classList.contains("is-open") ? closeSidebar() : openSidebar());
    $("#sidebar-close").addEventListener("click",closeSidebar);
    $("#sidebar-backdrop").addEventListener("click",closeSidebar);
    $("#file-refresh").addEventListener("click",refreshFiles);
    $("#user-create-form").addEventListener("submit",createUserAccount);
    $("#storage-dialog-close").addEventListener("click",closeStorageDialog);
    $("#storage-dialog-done").addEventListener("click",closeStorageDialog);
    $("#storage-file-dialog").addEventListener("click",(event) => {
      if (event.target === $("#storage-file-dialog")) closeStorageDialog();
    });
    $$(".storage-source").forEach((button) => button.addEventListener("click",() => {
      const nextSource = button.dataset.storageSource === "nvs" ? "nvs" : "sd";
      if (state.filesSource === nextSource) return;
      state.filesSource = nextSource;
      state.filesPath = "/";
      state.filesNamespace = "";
      closeStorageDialog();
      updateStorageSourceTabs();
      refreshFiles();
    }));
    $("#file-up").addEventListener("click",() => {
      if (state.filesSource === "nvs") {
        state.filesNamespace = "";
        closeStorageDialog();
      } else {
        const parts = state.filesPath.split("/").filter(Boolean);
        parts.pop();
        state.filesPath = parts.length ? "/" + parts.join("/") : "/";
      }
      refreshFiles();
    });
    $("#theme-toggle").addEventListener("click",() => applyTheme(document.documentElement.dataset.theme === "dark" ? "light" : "dark"));
    $$("[data-theme-choice]").forEach((button) => button.addEventListener("click",() => applyTheme(button.dataset.themeChoice)));
    $$("[data-output]").forEach((button) => button.addEventListener("click",() => setOutput(button.dataset.output)));
    window.addEventListener("hashchange",() => {
      const target = window.location.hash.slice(1);
      if (pageMeta[target]) showPage(target);
    });
    document.addEventListener("keydown",(event) => {
      if (event.key === "Escape") {
        if (!$("#storage-file-dialog").hidden) closeStorageDialog();
        else closeSidebar();
      }
    });
  }

  function init() {
    const savedTheme = storageGet("yotta-theme");
    const systemPrefersLight = window.matchMedia && window.matchMedia("(prefers-color-scheme: light)").matches;
    applyTheme(savedTheme || (systemPrefersLight ? "light" : "dark"));
    bindEvents();
    formatClock();
    window.setInterval(formatClock,30000);
    loadAuthStatus();
    window.setInterval(refreshStatus,2500);
    window.setInterval(refreshTelemetry,2500);
    window.setInterval(() => { if (state.activePage === "files") refreshFiles(); },15000);
    window.setInterval(() => { if (state.activePage === "users") refreshClients(); },3000);
    window.setInterval(() => { if (!state.auth.authenticated) requestJson("/api/auth/status").catch(() => {}); },15000);
  }

  document.addEventListener("DOMContentLoaded",init,{once:true});
})();
