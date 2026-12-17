let firmwareStatus = null;
  let firmwareSelectedFile = null;
  let firmwareUploadPending = false;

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

  function uploadFirmwareImage() {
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
      "Install " + file.name + " (" + formatFirmwareSize(file.size) + ")?\n\n" +
      "The ESP32-S3 will restart after the image is verified. Keep the board powered."
    )) return;

    firmwareUploadPending = true;
    const progress = $("#firmware-progress");
    const uploadButton = $("#firmware-upload-button");
    progress.hidden = false;
    progress.value = 0;
    uploadButton.textContent = "UPLOADING…";
    setFirmwareFeedback("Uploading firmware to the inactive OTA partition.");
    updateFirmwareControls();

    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/api/ota/update", true);
    xhr.withCredentials = true;
    xhr.timeout = 10 * 60 * 1000;
    xhr.setRequestHeader("Content-Type", "application/octet-stream");
    xhr.setRequestHeader("Accept", "application/json");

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
        uploadButton.textContent = "VERIFIED";
        setFirmwareFeedback(
          "Firmware " + (response.new_version || "") +
          " verified. The board is restarting; this page will reconnect automatically.",
          "success"
        );
        window.setTimeout(() => window.location.reload(), 12000);
        return;
      }

      firmwareUploadPending = false;
      uploadButton.textContent = "VERIFY & INSTALL";
      progress.hidden = true;
      const reason = response.error || ("HTTP " + xhr.status);
      setFirmwareFeedback("Firmware update failed: " + reason, "error");
      updateFirmwareControls();
    });

    xhr.addEventListener("error", () => {
      firmwareUploadPending = false;
      uploadButton.textContent = "VERIFY & INSTALL";
      progress.hidden = true;
      setFirmwareFeedback("The connection ended before the browser received an update result. Reconnect and check the running version before retrying.", "error");
      updateFirmwareControls();
    });

    xhr.addEventListener("timeout", () => {
      firmwareUploadPending = false;
      uploadButton.textContent = "VERIFY & INSTALL";
      progress.hidden = true;
      setFirmwareFeedback("The upload timed out. Refresh firmware information before trying again.", "error");
      updateFirmwareControls();
    });

    xhr.addEventListener("abort", () => {
      firmwareUploadPending = false;
      uploadButton.textContent = "VERIFY & INSTALL";
      progress.hidden = true;
      setFirmwareFeedback("The upload was cancelled.", "error");
      updateFirmwareControls();
    });

    xhr.send(file);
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
