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

