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
    updateFirmwareAccess();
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
    updateFirmwareAccess();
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


