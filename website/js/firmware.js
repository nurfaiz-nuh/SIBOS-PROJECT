let firmwareStatus = null;
  let firmwareSelectedFile = null;
  let firmwareUploadPending = false;
  let firmwareHandshakeId = null;

  function formatFirmwareSize(bytes) {
    const value = Number(bytes);
    if (!Number.isFinite(value) || value <= 0) return "Unavailable";
    if (value >= 1024 * 1024) return (value / (1024 * 1024)).toFixed(2) + " MiB";
    if (value >= 1024) return (value / 1024).toFixed(1) + " KiB";
    return value + " bytes";
  }

  function setFirmwareFeedback(message, tone = "") {
    const feedback = $("#firmware-feedback");
    if (!feedback) return;
    feedback.textContent = translateValue(message);
    feedback.dataset.tone = tone;
  }

  function updateFirmwareControls() {
    const allowed = state.auth.authenticated && isAdminRole();
    const ready = allowed && firmwareStatus && firmwareStatus.ok === true &&
      firmwareStatus.rollback_pending !== true &&
      Boolean(firmwareStatus.next_partition) &&
      firmwareSelectedFile &&
      firmwareSelectedFile.size > 0 &&
      firmwareSelectedFile.size <= Number(firmwareStatus.max_image_bytes);
    $("#firmware-upload-button").disabled = !ready || firmwareUploadPending;
    $("#firmware-file-select").disabled = firmwareUploadPending || !allowed;
    $("#firmware-refresh").disabled = firmwareUploadPending || !allowed;
    $("#firmware-file").disabled = firmwareUploadPending || !allowed;
  }

  function updateFirmwareAccess() {
    const allowed = state.auth.authenticated && isAdminRole();
    const navigation = $("#firmware-nav");
    if (navigation) navigation.hidden = !allowed;
    if (!allowed && state.activePage === "firmware" && pageMeta.firmware) {
      showPage("home");
    }
    updateFirmwareControls();
  }

  function renderFirmwareStatus(status) {
    firmwareStatus = status;
    $("#firmware-running-version").textContent = status.running_version || "Unknown";
    $("#firmware-project-name").textContent = status.project_name || "Unknown";
    $("#firmware-running-partition").textContent = status.running_partition || "Unknown";
    $("#firmware-next-partition").textContent = status.next_partition || "Unavailable";
    $("#firmware-max-size").textContent = formatFirmwareSize(status.max_image_bytes);
    const rollback = status.rollback_enabled === true
      ? (status.rollback_pending === true ? "Validation pending" : "Enabled")
      : "Disabled";
    $("#firmware-rollback-state").textContent = rollback;

    const chip = $("#firmware-status-chip");
    chip.classList.remove("status-live", "status-error");
    if (status.rollback_pending === true) {
      chip.classList.add("status-error");
      chip.innerHTML = "<i></i> VALIDATING PREVIOUS UPDATE";
      setFirmwareFeedback("The previous firmware is still being checked. A new update is locked until startup validation finishes.");
    } else if (!status.next_partition) {
      chip.classList.add("status-error");
      chip.innerHTML = "<i></i> OTA SLOT UNAVAILABLE";
      setFirmwareFeedback("This firmware does not have a usable OTA update slot. Install the OTA-enabled firmware over USB first.", "error");
    } else {
      chip.classList.add("status-live");
      chip.innerHTML = "<i></i> OTA SLOT READY";
      setFirmwareFeedback("Ready to receive a firmware image.");
    }
    updateFirmwareControls();
  }

  async function refreshFirmwareStatus() {
    if (!state.auth.authenticated || !isAdminRole() || firmwareUploadPending) return;
    const chip = $("#firmware-status-chip");
    chip.classList.remove("status-live", "status-error");
    chip.innerHTML = "<i></i> CHECKING UPDATE SLOT";
    try {
      const status = await requestJson("/api/ota/status");
      if (!status || status.ok !== true) throw new Error("Firmware information is unavailable.");
      renderFirmwareStatus(status);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      firmwareStatus = null;
      chip.classList.add("status-error");
      chip.innerHTML = "<i></i> UPDATE INFORMATION UNAVAILABLE";
      setFirmwareFeedback(
        "Could not read OTA information. The new OTA partition layout must be installed by USB before wireless updates are available.",
        "error"
      );
      updateFirmwareControls();
    }
  }

  function updateFirmwareSelection() {
    const meta = $("#firmware-file-meta");
    if (!firmwareSelectedFile) {
      meta.textContent = "No firmware image selected.";
      updateFirmwareControls();
      return;
    }

    const file = firmwareSelectedFile;
    const size = formatFirmwareSize(file.size);
    const validExtension = /\.bin$/i.test(file.name);
    const fits = firmwareStatus &&
      file.size > 0 &&
      file.size <= Number(firmwareStatus.max_image_bytes);
    meta.textContent = file.name + " · " + size;
    if (!validExtension) {
      setFirmwareFeedback("Select a firmware .bin file.", "error");
    } else if (!fits) {
      setFirmwareFeedback("This image is larger than the inactive OTA slot.", "error");
    } else if (firmwareStatus && firmwareStatus.rollback_pending === true) {
      setFirmwareFeedback("Wait until the previous firmware finishes startup validation.");
    } else {
      setFirmwareFeedback("Image selected. The device will verify it before changing the boot partition.");
    }
    updateFirmwareControls();
  }

  function setFirmwareHandshakeSpinner(visible) {
    const spinner = $("#firmware-handshake-spinner");
    if (spinner) spinner.hidden = !visible;
  }

  function finishFirmwareHandshake(message, tone = "error") {
    firmwareUploadPending = false;
    firmwareHandshakeId = null;
    setFirmwareHandshakeSpinner(false);
    $("#firmware-progress").hidden = true;
    $("#firmware-upload-button").textContent = translateValue("VERIFY & INSTALL");
    setFirmwareFeedback(message, tone);
    updateFirmwareControls();
  }

  function sendFirmwareImage(file, handshakeId) {
    const progress = $("#firmware-progress");
    const uploadButton = $("#firmware-upload-button");
    progress.hidden = false;
    progress.value = 0;
    uploadButton.textContent = translateValue("UPLOADING…");
    setFirmwareHandshakeSpinner(true);
    setFirmwareFeedback("The display approved the handshake. Uploading firmware now.");

    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/api/ota/update", true);
    xhr.withCredentials = true;
    xhr.timeout = 10 * 60 * 1000;
    xhr.setRequestHeader("Content-Type", "application/octet-stream");
    xhr.setRequestHeader("Accept", "application/json");
    xhr.setRequestHeader("X-OTA-Handshake", handshakeId);

    xhr.upload.addEventListener("progress", (event) => {
      if (!event.lengthComputable) return;
      const percent = Math.max(0, Math.min(100, event.loaded / event.total * 100));
      progress.value = percent;
      setFirmwareFeedback("Uploading firmware: " + Math.round(percent) + "%");
    });

    xhr.addEventListener("load", () => {
      let response = {};
      try { response = JSON.parse(xhr.responseText || "{}"); } catch (_) {}
      if (xhr.status >= 200 && xhr.status < 300 && response.ok === true) {
        progress.value = 100;
        uploadButton.textContent = translateValue("VERIFIED");
        setFirmwareFeedback(
          "Firmware " + (response.new_version || "") +
          " verified. The board is restarting; this page will reconnect automatically.",
          "success"
        );
        window.setTimeout(() => window.location.reload(), 12000);
        return;
      }

      finishFirmwareHandshake(
        "Firmware update failed: " + (response.error || ("HTTP " + xhr.status)),
        "error"
      );
    });

    xhr.addEventListener("error", () => {
      finishFirmwareHandshake(
        "The connection ended before the browser received an update result. Reconnect and check the running version before retrying.",
        "error"
      );
    });

    xhr.addEventListener("timeout", () => {
      finishFirmwareHandshake(
        "The upload timed out. Refresh firmware information before trying again.",
        "error"
      );
    });

    xhr.addEventListener("abort", () => {
      finishFirmwareHandshake("The upload was cancelled.", "error");
    });

    xhr.send(file);
  }

  async function waitForFirmwareHandshake(file, handshakeId) {
    while (firmwareUploadPending && firmwareHandshakeId === handshakeId) {
      let status;
      try {
        status = await requestJson(
          "/api/ota/handshake/status?id=" + encodeURIComponent(handshakeId)
        );
      } catch (error) {
        if (error && error.status === 401) {
          finishFirmwareHandshake("Your administrator session expired. Sign in again.", "error");
          handleAuthenticationExpired();
          return;
        }
        finishFirmwareHandshake(
          "The device handshake could not be read. Start the verification again.",
          "error"
        );
        return;
      }

      switch (status.state) {
        case "waiting_for_display":
          setFirmwareFeedback(
            "Waiting for the Firmware screen. Tap VERIFY on the ESP32-S3 within 15 seconds."
          );
          break;

        case "display_ready":
          setFirmwareFeedback(
            "The ESP32-S3 is ready. Enter the six-digit OTA PIN on its display."
          );
          break;

        case "authorized":
          setFirmwareFeedback("The OTA PIN was accepted. Starting firmware upload.");
          sendFirmwareImage(file, handshakeId);
          return;

        case "locked":
          finishFirmwareHandshake(
            "Too many incorrect OTA PIN attempts. The device is locked for 30 seconds.",
            "error"
          );
          return;

        case "expired":
          finishFirmwareHandshake(
            "The 15-second handshake window or the PIN-entry window expired. Start again.",
            "error"
          );
          return;

        case "cancelled":
          finishFirmwareHandshake(
            "The local PIN dialog was cancelled. Start the verification again.",
            "error"
          );
          return;

        case "failed":
          finishFirmwareHandshake(
            "The device rejected the firmware transfer. Refresh and try again.",
            "error"
          );
          return;

        case "uploading":
          setFirmwareFeedback("Firmware upload is active.");
          return;

        default:
          finishFirmwareHandshake(
            "The device returned an unexpected handshake state. Start again.",
            "error"
          );
          return;
      }

      await new Promise((resolve) => window.setTimeout(resolve, 300));
    }
  }

  async function uploadFirmwareImage() {
    if (firmwareUploadPending || !state.auth.authenticated ||
        !isAdminRole() || !firmwareSelectedFile || !firmwareStatus) return;

    const file = firmwareSelectedFile;
    if (!/\.bin$/i.test(file.name) || file.size <= 0 ||
        file.size > Number(firmwareStatus.max_image_bytes)) {
      updateFirmwareSelection();
      return;
    }
    if (firmwareStatus.rollback_pending === true) {
      setFirmwareFeedback("The previous firmware is still being validated. Please wait.", "error");
      return;
    }
    if (!window.confirm(
      "Start verification for " + file.name + " (" + formatFirmwareSize(file.size) + ")?\n\n" +
      "Tap VERIFY on the ESP32-S3 and enter the local OTA PIN. The board restarts after the image is verified."
    )) return;

    firmwareUploadPending = true;
    firmwareHandshakeId = null;
    $("#firmware-progress").hidden = true;
    $("#firmware-upload-button").textContent = translateValue("WAITING FOR DEVICE…");
    setFirmwareHandshakeSpinner(true);
    setFirmwareFeedback(
      "Sending a handshake request. Open the Firmware screen and tap VERIFY on the ESP32-S3."
    );
    updateFirmwareControls();

    try {
      const response = await requestJson("/api/ota/handshake", { method: "POST" });
      if (!response || response.ok !== true ||
          !/^[0-9a-f]{32}$/.test(response.handshake_id || "")) {
        throw new Error("The device returned an invalid handshake response.");
      }
      firmwareHandshakeId = response.handshake_id;
      await waitForFirmwareHandshake(file, firmwareHandshakeId);
    } catch (error) {
      if (error && error.status === 401) {
        finishFirmwareHandshake("Your administrator session expired. Sign in again.", "error");
        handleAuthenticationExpired();
        return;
      }
      const reason = error && error.code
        ? error.code.replaceAll("_", " ")
        : (error && error.message ? error.message : "handshake request failed");
      finishFirmwareHandshake("Could not start OTA verification: " + reason, "error");
    }
  }

  function bindFirmwareEvents() {
    $("#firmware-refresh").addEventListener("click", refreshFirmwareStatus);
    $("#firmware-file-select").addEventListener("click", () => {
      if (!firmwareUploadPending && state.auth.authenticated && isAdminRole()) {
        $("#firmware-file").click();
      }
    });
    $("#firmware-file").addEventListener("change", () => {
      firmwareSelectedFile = $("#firmware-file").files &&
        $("#firmware-file").files.length ? $("#firmware-file").files[0] : null;
      updateFirmwareSelection();
    });
    $("#firmware-upload-button").addEventListener("click", uploadFirmwareImage);
  }
