  function bindEvents() {
    $("#auth-form").addEventListener("submit", submitAuthentication);
    $("#logout-button").addEventListener("click", logout);
    $("#telemetry-history-load").addEventListener("click", () => refreshTelemetryHistory(true));
    $("#telemetry-history-missing").addEventListener("change", () => refreshTelemetryHistory(true));
    $("#weather-location-form").addEventListener("submit", (event) => { event.preventDefault(); configureWeatherLocation(); });
    $("#weather-refresh-button").addEventListener("click", requestWeatherRefresh);
    bindWeatherChartEvents();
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
