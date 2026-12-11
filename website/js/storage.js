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

