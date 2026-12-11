  async function refreshUserAccounts() {
    if (!state.auth.authenticated || !isAdminRole() || state.accountsPending) return;
    state.accountsPending = true;
    try {
      const data = await requestJson("/api/auth/users");
      const list = $("#registered-user-list");
      if (!Array.isArray(data.users)) throw new Error("Invalid account list response");
      $("#users-account-count").textContent =
        data.count + (Number(data.count) === 1 ? " ACCOUNT" : " ACCOUNTS");
      list.replaceChildren();

      data.users.forEach((account) => {
        const accountRole = ["owner", "co-owner", "admin", "member"].includes(account.role)
          ? account.role : "member";
        const accountName = account.username || "Unknown";
        const roleLabel = accountRole === "owner" ? "Owner account"
          : accountRole === "co-owner" ? "Co-owner account"
            : accountRole === "admin" ? "Admin account" : "Member account";
        const row = document.createElement("div");
        row.className = "registered-user-row";

        const identity = document.createElement("div");
        identity.className = "registered-user-identity";
        const username = document.createElement("strong");
        username.dataset.noTranslate = "true";
        username.textContent = accountName;
        const role = document.createElement("small");
        role.textContent = translateValue(roleLabel);
        identity.append(username, role);

        const controls = document.createElement("div");
        controls.className = "registered-user-actions";
        const badge = document.createElement("span");
        badge.className = "registered-user-role " + accountRole;
        badge.textContent = translateValue(accountRole.toUpperCase());

        const canManageAccount = accountRole !== "owner" &&
          (isOwnerRole() ||
            (isCoOwnerRole() && accountRole !== "co-owner") ||
            (state.auth.role === "admin" && accountRole === "member"));
        const canChangeRole = isOwnerRole() ||
          (isCoOwnerRole() && ["member", "admin"].includes(accountRole));

        if (canManageAccount) {
          if (canChangeRole) {
            const roleButton = document.createElement("button");
            roleButton.type = "button";
            roleButton.className = "account-row-action role";
            roleButton.innerHTML =
              '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M7 19V5m-4 4 4-4 4 4M17 5v14m-4-4 4 4 4-4"/></svg>' +
              '<span>' + translateValue("ROLE") + '</span>';
            roleButton.title = translateValue("Change account role");
            roleButton.setAttribute("aria-label",
              translateValue("Change account role") + ": " + accountName);
            roleButton.addEventListener("click", () =>
              openAccountRoleDialog(accountName, accountRole));
            controls.append(roleButton);
          }

          const changePassword = document.createElement("button");
          changePassword.type = "button";
          changePassword.className = "account-row-action";
          changePassword.innerHTML =
            '<svg viewBox="0 0 24 24" aria-hidden="true"><circle cx="8" cy="15" r="4"/><path d="m11 12 9-9m-3 3 3 3m-6-1 3 3"/></svg><span>' +
            translateValue("CHANGE") + '</span>';
          changePassword.setAttribute("aria-label", "Change password for " + accountName);
          changePassword.addEventListener("click", () =>
            openMemberPasswordDialog(accountName, accountRole));

          const deleteButton = document.createElement("button");
          deleteButton.type = "button";
          deleteButton.className = "account-row-action danger";
          deleteButton.innerHTML =
            '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 7h16M9 7V4h6v3m-8 0 1 13h8l1-13M10 11v5m4-5v5"/></svg><span>' +
            translateValue("DELETE") + '</span>';
          deleteButton.setAttribute("aria-label", "Delete account " + accountName);
          deleteButton.addEventListener("click", () => deleteManagedUser(accountName));
          controls.append(changePassword, deleteButton);
        }

        row.append(identity, controls, badge);
        list.append(row);
      });
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
      } else if (error && error.status === 403) {
        showToast("Owner, Co-owner or Admin access is required to manage accounts.");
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

  async function postAccountForm(path, fields) {
    const response = await fetch(path, {
      method: "POST",
      cache: "no-store",
      credentials: "same-origin",
      headers: {
        "Content-Type": "application/x-www-form-urlencoded; charset=UTF-8",
        "Accept": "application/json"
      },
      body: new URLSearchParams(fields).toString()
    });
    let data = {};
    try { data = await response.json(); } catch (_) {}
    if (!response.ok || data.ok !== true) {
      const error = new Error(data.error || "account_request_failed");
      error.status = response.status;
      error.code = data.error || "account_request_failed";
      throw error;
    }
    return data;
  }

  function updateAccountRoleDialogPreview() {
    const select = $("#account-role-select");
    if (!select) return;
    state.roleChangeTargetRole = select.value;
    const labels = { member: "Member", admin: "Admin", "co-owner": "Co-owner" };
    const currentLabel = translateValue(labels[state.roleChangeCurrentRole] || "Member");
    const nextLabel = translateValue(labels[state.roleChangeTargetRole] || "Member");
    const message = state.roleChangeTargetRole === "co-owner"
      ? "This account will receive Co-owner privileges, including the ability to revoke Owner browser sessions. It cannot change Owner credentials or manage Co-owner access."
      : "This account's role will change from " + currentLabel + " to " + nextLabel +
        ". All of its existing sessions will be revoked and it must sign in again.";
    $("#account-role-message").textContent = translateValue(message);
    $("#account-role-message").classList.remove("error");
    $("#account-role-submit").disabled =
      state.roleChangePending || state.roleChangeTargetRole === state.roleChangeCurrentRole;
    $("#account-role-submit").textContent = translateValue("UPDATE ROLE");
  }

  function openAccountRoleDialog(username, currentRole) {
    const allowed = isOwnerRole() ||
      (isCoOwnerRole() && ["member", "admin"].includes(currentRole));
    if (!allowed || !username ||
        !["member", "admin", "co-owner"].includes(currentRole)) return;
    state.roleChangeUsername = username;
    state.roleChangeCurrentRole = currentRole;
    state.roleChangeTargetRole = currentRole;
    state.roleChangePending = false;
    const labels = { member: "Member", admin: "Admin", "co-owner": "Co-owner" };
    $("#account-role-target").textContent = username + " · " +
      translateValue(labels[currentRole]);
    $("#account-role-title").textContent = translateValue("Change account role");
    const select = $("#account-role-select");
    select.replaceChildren();
    const choices = isOwnerRole() ? ["member", "admin", "co-owner"] : ["member", "admin"];
    choices.forEach((value) => {
      const option = document.createElement("option");
      option.value = value;
      option.textContent = translateValue(labels[value]);
      select.append(option);
    });
    select.value = currentRole;
    $("#account-role-dialog").hidden = false;
    updateAccountRoleDialogPreview();
    select.focus();
  }

  function closeAccountRoleDialog() {
    $("#account-role-dialog").hidden = true;
    state.roleChangeUsername = "";
    state.roleChangeTargetRole = "";
    state.roleChangeCurrentRole = "";
    state.roleChangePending = false;
  }

  async function confirmAccountRoleChange() {
    if ((!isOwnerRole() && !isCoOwnerRole()) || state.roleChangePending ||
        !state.roleChangeUsername || !state.roleChangeTargetRole ||
        state.roleChangeTargetRole === state.roleChangeCurrentRole) return;
    state.roleChangePending = true;
    const button = $("#account-role-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    try {
      const username = state.roleChangeUsername;
      await postAccountForm("/api/auth/users/role", {
        username, role: state.roleChangeTargetRole
      });
      closeAccountRoleDialog();
      showToast(translateValue("Role updated successfully.") + " " + username);
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        owner_required: "Only the Owner can grant or change Co-owner access.",
        owner_or_coowner_required: "Only the Owner or Co-owner can change account roles.",
        user_not_found: "The user account was not found.",
        invalid_role_request: "The requested account role is invalid.",
        role_update_failed: "Could not update the account role."
      };
      $("#account-role-message").textContent =
        translateValue(messages[error.code] || "Could not update the account role.");
      $("#account-role-message").classList.add("error");
    } finally {
      state.roleChangePending = false;
      if (button && button.isConnected && !$("#account-role-dialog").hidden) {
        button.disabled = state.roleChangeTargetRole === state.roleChangeCurrentRole;
        button.textContent = translateValue("UPDATE ROLE");
      }
    }
  }

  function openMemberPasswordDialog(username, role = "member") {
    if (!isAdminRole() || !username ||
        (role === "co-owner" && !isOwnerRole()) ||
        (role === "admin" && !isOwnerRole() && !isCoOwnerRole())) return;
    state.memberPasswordUsername = username;
    $("#member-password-username").textContent = username;
    $("#member-password-form").reset();
    const feedback = $("#member-password-feedback");
    feedback.classList.remove("error");
    feedback.textContent = "All active sessions for this account will be revoked.";
    $("#member-password-submit").disabled = false;
    $("#member-password-submit").textContent = translateValue("UPDATE PASSWORD");
    $("#member-password-dialog").hidden = false;
    $("#member-new-password").focus();
  }

  function closeMemberPasswordDialog() {
    const dialog = $("#member-password-dialog");
    if (dialog) dialog.hidden = true;
    state.memberPasswordUsername = "";
    if ($("#member-password-form")) $("#member-password-form").reset();
  }

  function deleteManagedUser(username) {
    if (!isAdminRole() || !username || state.accountDeletePendingUsername) return;
    state.accountDeleteTargetUsername = username;
    $("#account-delete-target").textContent = username;
    $("#account-delete-message").textContent = translateValue(
      "This account will be permanently removed. All active sessions will be revoked. This action cannot be undone.");
    $("#account-delete-message").classList.remove("error");
    $("#account-delete-submit").disabled = false;
    $("#account-delete-submit").textContent = translateValue("DELETE ACCOUNT");
    $("#account-delete-dialog").hidden = false;
    $("#account-delete-submit").focus();
  }

  function closeAccountDeleteDialog() {
    $("#account-delete-dialog").hidden = true;
    state.accountDeleteTargetUsername = "";
    if ($("#account-delete-message")) $("#account-delete-message").classList.remove("error");
  }

  async function confirmManagedUserDeletion() {
    if (!isAdminRole() || !state.accountDeleteTargetUsername ||
        state.accountDeletePendingUsername) return;
    const username = state.accountDeleteTargetUsername;
    const nativeConfirmation = translateValue(
      "Are you sure you want to permanently delete this account?") + "\n\n" +
      username + "\n\n" + translateValue(
        "All active sessions will be revoked. This cannot be undone.");
    if (!window.confirm(nativeConfirmation)) return;

    state.accountDeletePendingUsername = username;
    const button = $("#account-delete-submit");
    button.disabled = true;
    button.textContent = translateValue("DELETING…");
    try {
      await postAccountForm("/api/auth/users/delete", { username });
      closeAccountDeleteDialog();
      showToast("Deleted account: " + username);
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        user_not_found: "The account no longer exists. Refresh the account list.",
        administrator_protected: "The protected Owner account cannot be deleted.",
        owner_required: "Only the Owner can manage Co-owner accounts or credentials.",
        invalid_username: "The username is invalid."
      };
      $("#account-delete-message").textContent =
        translateValue(messages[error.code] || "Could not delete the user account.");
      $("#account-delete-message").classList.add("error");
    } finally {
      state.accountDeletePendingUsername = "";
      if (button && button.isConnected && !$("#account-delete-dialog").hidden) {
        button.disabled = false;
        button.textContent = translateValue("DELETE ACCOUNT");
      }
    }
  }

  async function updateMemberPassword(event) {
    event.preventDefault();
    if (!isAdminRole() || state.memberPasswordPending ||
        !state.memberPasswordUsername) return;

    const username = state.memberPasswordUsername;
    const password = $("#member-new-password").value;
    const confirmation = $("#member-new-confirm").value;
    const feedback = $("#member-password-feedback");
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

    state.memberPasswordPending = true;
    const button = $("#member-password-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    feedback.classList.remove("error");
    feedback.textContent = "";
    try {
      await postAccountForm("/api/auth/users/password", {
        username, password, confirm: confirmation
      });
      closeMemberPasswordDialog();
      showToast("Password updated for " + username + ". All sessions were revoked.");
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        user_not_found: "The user account was not found.",
        administrator_protected: "Use Owner Credentials to change the Owner password.",
        owner_required: "Only the Owner can manage Co-owner accounts or credentials.",
        password_mismatch: "The passwords do not match.",
        invalid_account: "Use a password between 12 and 128 characters.",
        authentication_required: "Sign in as administrator to change user passwords."
      };
      feedback.textContent = messages[error.code] || "Could not update the user password.";
      feedback.classList.add("error");
    } finally {
      state.memberPasswordPending = false;
      if (button && button.isConnected) {
        button.disabled = false;
        button.textContent = translateValue("UPDATE PASSWORD");
      }
    }
  }

  async function updateAdminCredentials(event) {
    event.preventDefault();
    if (!isOwnerRole() || state.adminCredentialsPending) return;

    const username = $("#admin-new-username").value.trim();
    const password = $("#admin-new-password").value;
    const confirmation = $("#admin-new-confirm").value;
    const feedback = $("#admin-credentials-feedback");
    if (!/^[A-Za-z0-9_.-]{3,32}$/.test(username)) {
      feedback.textContent = "Use 3–32 letters, digits, dots, underscores or hyphens for the username.";
      feedback.classList.add("error");
      return;
    }
    if (password.length > 0 && (password.length < 12 || password.length > 128)) {
      feedback.textContent = "Use a password between 12 and 128 characters.";
      feedback.classList.add("error");
      return;
    }
    if (password !== confirmation) {
      feedback.textContent = "The passwords do not match.";
      feedback.classList.add("error");
      return;
    }
    if (username.toLowerCase() === state.auth.username.toLowerCase() && !password) {
      feedback.textContent = "No changes to Owner credentials were requested.";
      feedback.classList.add("error");
      return;
    }

    state.adminCredentialsPending = true;
    const button = $("#admin-credentials-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    feedback.classList.remove("error");
    feedback.textContent = "";
    try {
      const data = await postAccountForm("/api/auth/admin/credentials", {
        username, password, confirm: confirmation
      });
      state.auth.username = data.username || username;
      state.auth.remembered = false;
      updateAdministratorExitGuard();
      $("#auth-user-name").textContent = state.auth.username;
      $("#users-account-name").textContent = state.auth.username;
      $("#users-account-detail").textContent = state.auth.username;
      $("#users-account-initial").textContent = state.auth.username.slice(0, 1).toUpperCase();
      $("#admin-new-username").value = state.auth.username;
      $("#admin-new-password").value = "";
      $("#admin-new-confirm").value = "";
      feedback.textContent = translateValue("Owner account updated successfully.");
      showToast(translateValue("Owner credentials updated."));
      await Promise.all([refreshUserAccounts(), refreshClients()]);
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        username_exists: "That username is already in use.",
        no_changes: "No changes to Owner credentials were requested.",
        invalid_account: "Check the username and password requirements.",
        owner_required: "Only the Owner can change these credentials."
      };
      feedback.textContent = messages[error.code] || "Could not update Owner credentials.";
      feedback.classList.add("error");
    } finally {
      state.adminCredentialsPending = false;
      if (button && button.isConnected) {
        button.disabled = false;
        button.textContent = translateValue("UPDATE OWNER ACCOUNT");
      }
    }
  }

  async function updateNvsPin(event) {
    event.preventDefault();
    if ((!isOwnerRole() && !isCoOwnerRole()) || state.nvsPinPending) return;

    const pin = $("#nvs-new-pin").value;
    const confirmation = $("#nvs-new-pin-confirm").value;
    const feedback = $("#nvs-pin-feedback");
    if (!/^\d{6}$/.test(pin)) {
      feedback.textContent = "Use exactly six numeric digits for the NVS PIN.";
      feedback.classList.add("error");
      return;
    }
    if (pin !== confirmation) {
      feedback.textContent = "The NVS PIN entries do not match.";
      feedback.classList.add("error");
      return;
    }

    state.nvsPinPending = true;
    const button = $("#nvs-pin-submit");
    button.disabled = true;
    button.textContent = translateValue("UPDATING…");
    feedback.classList.remove("error");
    feedback.textContent = "";
    try {
      await postAccountForm("/api/auth/nvs-pin", { pin, confirm: confirmation });
      $("#nvs-new-pin").value = "";
      $("#nvs-new-pin-confirm").value = "";
      feedback.textContent = translateValue("NVS PIN updated. The touchscreen NVS Flash lock now uses this PIN.");
      showToast(translateValue("NVS PIN updated."));
    } catch (error) {
      if (error && error.status === 401) {
        handleAuthenticationExpired();
        return;
      }
      const messages = {
        invalid_nvs_pin: "Use matching six-digit numeric PIN entries.",
        owner_or_coowner_required: "Only Owner or Co-owner can change the NVS PIN.",
        nvs_pin_update_failed: "Could not save the NVS PIN."
      };
      feedback.textContent = messages[error.code] || "Could not update the NVS PIN.";
      feedback.classList.add("error");
    } finally {
      state.nvsPinPending = false;
      if (button && button.isConnected) {
        button.disabled = false;
        button.textContent = translateValue("UPDATE NVS PIN");
      }
    }
  }

  async function createUserAccount(event) {
    event.preventDefault();
    if (!isAdminRole() || state.accountCreatePending) return;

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
          administrator_required: "Only Owner, Co-owner or Admin can create accounts."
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

