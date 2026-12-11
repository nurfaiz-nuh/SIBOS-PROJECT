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

