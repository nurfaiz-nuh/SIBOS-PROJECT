  function showPage(name) {
    if (!pageMeta[name]) name = "home";
    if ((name === "users" || name === "terminal" || name === "firmware") &&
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
    if (name === "firmware" && isAdminRole()) {
      refreshFirmwareStatus();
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
      { key: "main", source: data && data.main_battery, maxWidth: 16 },
      { key: "mcu", source: data && data.mcu_battery, maxWidth: 11.6 },
      /* The hero SVG scales the entire battery group by 5.4. Fill width
       * remains in the original 11.6-unit battery coordinate system and is
       * scaled together with the outline; do not pre-scale it a second time. */
      { key: "mcu-hero", source: data && data.mcu_battery, maxWidth: 11.6 }
    ];
    const testPercent = (websiteIconGlyphTestStep % 7) * (100 / 6);
    batteries.forEach(({ key, source, maxWidth }) => {
      const valid = source && source.soc_valid === true;
      const percent = WEBSITE_ICON_GLYPH_TEST_MODE
        ? testPercent : (valid ? Number(source.soc_percent) : NaN);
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



