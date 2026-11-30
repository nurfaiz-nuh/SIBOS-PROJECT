(() => {
  "use strict";
  const state = {
    status: null, apiAvailable: false, pending: false,
    telemetry: null, telemetryPending: false,
    filesPending: false, files: null, filesPath: "/",
    clientsPending: false,
    activePage: "home", toastTimer: null,
    auth: { configured: false, authenticated: false, username: "", setupMode: false, busy: false },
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
    if (name === "users") refreshClients();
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

  function updateDeviceIndicators(data) {
    const devices = {
      rtc: data.rtc,
      ina226: data.ina226,
      pzem004t: data.pzem004t,
      pzem017: data.pzem017,
      mcu_temperature: data.mcu_temperature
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
        unavailable: "UNAVAILABLE", recovering: "RECOVERING", unknown: "UNKNOWN"
      };
      element.innerHTML = "<i></i> " + (labels[status] || "UNKNOWN");
    });
  }

  function setTelemetryUnavailable(label) {
    state.telemetry = null;
    renderTelemetryValues({});
    updateDeviceIndicators({
      rtc: { status: "uninitialized", valid: false },
      ina226: { status: "uninitialized", valid: false },
      pzem004t: { status: "uninitialized", valid: false },
      pzem017: { status: "uninitialized", valid: false },
      mcu_temperature: { valid: false }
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
  }

  function formatFileSize(bytes) {
    const value = Number(bytes);
    if (!Number.isFinite(value) || value < 0) return "—";
    if (value < 1024) return value + " B";
    if (value < 1024 * 1024) return (value / 1024).toFixed(1) + " KB";
    if (value < 1024 * 1024 * 1024) return (value / (1024 * 1024)).toFixed(1) + " MB";
    return (value / (1024 * 1024 * 1024)).toFixed(1) + " GB";
  }

  function renderFiles(data) {
    state.files = data;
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
      $("#storage-summary-description").textContent = "The browser only reads the existing mount; it does not mount or format the card.";
      return;
    }

    state.filesPath = typeof data.path === "string" && data.path.startsWith("/") ? data.path : "/";
    $("#file-path-label").textContent = state.filesPath;
    $("#file-up").disabled = state.filesPath === "/";
    const rows = $("#file-rows");
    rows.replaceChildren();
    data.items.forEach((entry) => {
      const isDirectory = entry.type === "directory";
      const row = document.createElement(isDirectory ? "button" : "div");
      if (isDirectory) row.type = "button";
      row.className = isDirectory ? "file-row file-row-folder" : "file-row";
      const name = document.createElement("span");
      name.className = "file-row-name";
      name.textContent = (isDirectory ? "▰ " : "▤ ") + entry.name;
      const type = document.createElement("span");
      type.textContent = isDirectory ? "Folder" : "File";
      const size = document.createElement("span");
      size.textContent = isDirectory ? "—" : formatFileSize(entry.size_bytes);
      row.append(name, type, size);
      if (isDirectory) {
        row.setAttribute("aria-label", "Open folder " + entry.name);
        row.addEventListener("click", () => {
          state.filesPath = (state.filesPath === "/" ? "" : state.filesPath) + "/" + entry.name;
          refreshFiles();
        });
      }
      rows.append(row);
    });

    const count = Number(data.count) || data.items.length;
    $("#file-count").textContent = String(count) + (data.truncated ? "+" : "") + " ITEMS";
    $("#file-empty").hidden = data.items.length > 0;
    rows.hidden = data.items.length === 0;
    $("#file-empty-title").textContent = "This directory is empty";
    $("#file-empty-description").textContent = "No files or folders were found in the SD-card root.";
    $("#storage-summary-title").textContent = "SD card is mounted";
    $("#storage-summary-description").textContent = data.truncated
      ? "Showing the first " + count + " entries. The list is capped to keep responses bounded."
      : "Read-only listing of the mounted SD-card root.";
    updateFileState("MOUNTED", "online");
  }

  async function refreshFiles() {
    if (!state.auth.authenticated || state.filesPending) return;
    state.filesPending = true;
    const button = $("#file-refresh");
    if (button) button.disabled = true;
    updateFileState("REFRESHING", "");
    try {
      const relativePath = state.filesPath === "/" ? "" : state.filesPath.slice(1);
      const data = await requestJson("/api/files?path=" + encodeURIComponent(relativePath));
      renderFiles(data);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      renderFiles({ available: false, reason: "error" });
    } finally {
      state.filesPending = false;
      if (button) button.disabled = false;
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
      stateTag.className = "client-state " + (client.authenticated ? "is-authenticated" : "is-visitor");
      stateTag.textContent = client.authenticated ? "LOGGED IN" : "VISITOR";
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
    state.auth.setupMode = !state.auth.configured;
    state.apiAvailable = false;
    state.status = null;
    $("#app-shell").hidden = true;
    $("#auth-gate").hidden = false;
    $("#auth-eyebrow").textContent = state.auth.setupMode ? "FIRST-TIME SETUP" : "DEVICE ACCESS";
    $("#auth-title").textContent = state.auth.setupMode ? "Create administrator account" : "Sign in to your device";
    $("#auth-description").textContent = state.auth.setupMode
      ? "Create the one local administrator account. This account controls telemetry, storage and GPIO."
      : "Use your administrator account to access the device dashboard.";
    $("#auth-confirm-wrap").hidden = !state.auth.setupMode;
    $("#auth-confirm").required = state.auth.setupMode;
    $("#auth-password").setAttribute("autocomplete", state.auth.setupMode ? "new-password" : "current-password");
    $("#auth-submit").textContent = state.auth.setupMode ? "CREATE ACCOUNT" : "SIGN IN";
    $("#auth-feedback").textContent = message;
    $("#auth-user-chip").hidden = true;
    $("#logout-button").hidden = true;
  }

  function showAuthenticatedApp(username) {
    state.auth.configured = true;
    state.auth.authenticated = true;
    state.auth.setupMode = false;
    state.auth.username = username || "admin";
    $("#auth-gate").hidden = true;
    $("#app-shell").hidden = false;
    $("#auth-user-name").textContent = state.auth.username;
    $("#auth-user-chip").hidden = false;
    $("#logout-button").hidden = false;
    $("#users-account-name").textContent = state.auth.username;
    $("#users-account-detail").textContent = state.auth.username;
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
        showAuthenticatedApp(auth.username);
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
      showAuthenticatedApp(username);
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
    $("#file-up").addEventListener("click",() => {
      const parts = state.filesPath.split("/").filter(Boolean);
      parts.pop();
      state.filesPath = parts.length ? "/" + parts.join("/") : "/";
      refreshFiles();
    });
    $("#theme-toggle").addEventListener("click",() => applyTheme(document.documentElement.dataset.theme === "dark" ? "light" : "dark"));
    $$("[data-theme-choice]").forEach((button) => button.addEventListener("click",() => applyTheme(button.dataset.themeChoice)));
    $$("[data-output]").forEach((button) => button.addEventListener("click",() => setOutput(button.dataset.output)));
    window.addEventListener("hashchange",() => {
      const target = window.location.hash.slice(1);
      if (pageMeta[target]) showPage(target);
    });
    document.addEventListener("keydown",(event) => { if (event.key === "Escape") closeSidebar(); });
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
