const $ = (selector) => document.querySelector(selector);
let activeSession = null;
let pollTimer = null;

function escapeText(value) {
  return String(value ?? "");
}

function formatFrequency(hz) {
  const value = Number(hz || 0);
  return value >= 1000000 ? `${(value / 1000000).toFixed(value % 1000000 ? 3 : 0)} MHz` : `${value} Hz`;
}

function formatDate(value) {
  if (!value) return "—";
  const date = new Date(value);
  return Number.isNaN(date.getTime()) ? escapeText(value) : date.toLocaleString();
}

function showToast(message, error = false) {
  const toast = $("#toast");
  toast.textContent = message;
  toast.className = `toast visible ${error ? "error" : ""}`;
  window.clearTimeout(showToast.timer);
  showToast.timer = window.setTimeout(() => { toast.className = "toast"; }, 4200);
}

async function api(path, options = {}) {
  const response = await fetch(path, { cache: "no-store", ...options });
  const contentType = response.headers.get("content-type") || "";
  const body = contentType.includes("json") ? await response.json() : await response.text();
  if (!response.ok) throw new Error(body?.error?.message || `Request failed (${response.status})`);
  return body;
}

function setBusy(kind, busy) {
  const isScan = kind === "scan";
  $(`#${isScan ? "scanStart" : "captureStart"}`).disabled = busy;
  $(`#${isScan ? "scanCancel" : "captureCancel"}`).disabled = !busy;
}

function renderHealth(data) {
  const backend = data.backends?.selected_backend || "none";
  const rtlSdr = data.backends?.backends?.rtl_sdr;
  $("#serviceStatus").textContent = data.status === "ok" ? "Service online" : "Service degraded";
  $("#serviceStatus").className = `status-pill ${data.status === "ok" ? "online" : "degraded"}`;
  $("#backendName").textContent = backend;
  $("#rtlSdrState").textContent = rtlSdr?.available ? "tool ready" : "tool missing";
  $("#mqttState").textContent = data.mqtt?.status || "disabled";
  $("#lastScanState").textContent = data.last_session_id ? "available" : "none yet";
  $("#aiState").textContent = data.ai?.status || "disabled";
  $("#discoveryState").textContent = data.discovery?.enabled ? "enabled" : "off";
  $("#observationState").textContent = String(data.catalog?.observations ?? 0);
  if (data.state !== "running") {
    activeSession = null;
    setBusy("scan", false);
    setBusy("capture", false);
  }
}

function renderInterest(items) {
  const root = $("#interestList");
  root.replaceChildren();
  if (!items.length) {
    const empty = document.createElement("p");
    empty.className = "empty";
    empty.textContent = "No catalog evidence yet.";
    root.append(empty);
    return;
  }
  items.slice(0, 25).forEach((item) => {
    const card = document.createElement("article");
    card.className = "interest-item";
    const heading = document.createElement("div");
    heading.className = "session-heading";
    const title = document.createElement("h3");
    title.textContent = `Unknown signal · ${String(item.cluster_id || "cluster").slice(0, 16)}`;
    const score = document.createElement("span");
    score.className = "score";
    score.textContent = `${Number(item.score || 0).toFixed(1)} / 100`;
    heading.append(title, score);
    card.append(heading);
    const reasons = document.createElement("p");
    reasons.className = "session-details";
    reasons.textContent = (item.reasons || []).join(" · ") || "No score explanation available.";
    card.append(reasons);
    const actions = document.createElement("div");
    actions.className = "session-actions";
    const explain = document.createElement("button");
    explain.className = "link-button";
    explain.type = "button";
    explain.textContent = "Optional AI explanation";
    explain.addEventListener("click", () => explainInterest(item.cluster_id));
    actions.append(explain);
    card.append(actions);
    root.append(card);
  });
}

function renderKnownDevices(items) {
  const root = $("#knownDevices");
  root.replaceChildren();
  $("#knownDeviceState").textContent = String(items.length);
  if (!items.length) {
    const empty = document.createElement("p");
    empty.className = "empty";
    empty.textContent = "No explicitly confirmed Explorer devices.";
    root.append(empty);
    return;
  }
  items.forEach((item) => {
    const row = document.createElement("div");
    row.className = "mini-row";
    const label = document.createElement("strong");
    label.textContent = item.label || "Unnamed device";
    const id = document.createElement("span");
    id.textContent = item.device_id || "unknown id";
    row.append(label, id);
    root.append(row);
  });
}

async function explainInterest(clusterId) {
  try {
    const data = await api(`/api/v1/interest/${encodeURIComponent(clusterId)}/explain`, { method: "POST" });
    const result = data.result || {};
    const root = $("#aiResult");
    root.hidden = false;
    root.replaceChildren();
    const title = document.createElement("strong");
    title.textContent = result.status === "disabled" ? "AI is disabled" : "Non-authoritative explanation";
    const body = document.createElement("p");
    body.textContent = result.explanation?.summary || result.reason || "No explanation returned.";
    root.append(title, body);
    showToast(result.status === "disabled" ? "AI remains disabled; evidence is unchanged." : "Explanation loaded.");
  } catch (error) { showToast(error.message, true); }
}

async function loadObservatory() {
  const [interest, known] = await Promise.all([
    api("/api/v1/interest?limit=25"),
    api("/api/v1/known-devices"),
  ]);
  renderInterest(interest.interest || []);
  renderKnownDevices(known.known_devices || []);
}

function makeLink(label, href, className = "") {
  const link = document.createElement("a");
  link.textContent = label;
  link.href = href;
  link.className = className;
  link.target = "_blank";
  link.rel = "noopener";
  return link;
}

function renderSessions(items) {
  const root = $("#sessions");
  root.replaceChildren();
  if (!items.length) {
    const empty = document.createElement("p");
    empty.className = "empty";
    empty.textContent = "No sessions yet. Start a passive scan above.";
    root.append(empty);
    return;
  }
  items.forEach((item) => {
    const card = document.createElement("article");
    card.className = `session ${item.state}`;
    const heading = document.createElement("div");
    heading.className = "session-heading";
    const title = document.createElement("h3");
    title.textContent = item.kind === "capture" ? "Raw I/Q capture" : "Passive scan";
    const badge = document.createElement("span");
    badge.className = `badge ${item.state}`;
    badge.textContent = item.state;
    heading.append(title, badge);
    card.append(heading);
    const details = document.createElement("p");
    details.className = "session-details";
    details.textContent = item.kind === "capture"
      ? `${formatFrequency(item.frequency_hz)} · ${item.bytes_written || 0} bytes · ${formatDate(item.created_at)}`
      : `${(item.frequencies_hz || []).map(formatFrequency).join(", ")} · ${item.evidence_count || 0} evidence record(s) · ${formatDate(item.created_at)}`;
    card.append(details);
    if (item.error) {
      const error = document.createElement("p");
      error.className = "session-error";
      error.textContent = item.error;
      card.append(error);
    }
    const actions = document.createElement("div");
    actions.className = "session-actions";
    if (item.kind === "scan") {
      const inspect = document.createElement("button");
      inspect.className = "link-button";
      inspect.textContent = "Inspect findings";
      inspect.type = "button";
      inspect.addEventListener("click", () => loadEvidence(item));
      actions.append(inspect);
      if (item.links?.evidence_download && Number(item.evidence_count || 0) > 0) {
        actions.append(makeLink("Download JSONL", item.links.evidence_download));
      }
    } else if (item.links?.download && item.state === "completed") {
      actions.append(makeLink("Download I/Q", item.links.download));
    }
    if (item.state === "running") {
      const cancel = document.createElement("button");
      cancel.className = "link-button danger-text";
      cancel.type = "button";
      cancel.textContent = "Cancel";
      cancel.addEventListener("click", () => cancelSession(item));
      actions.append(cancel);
    }
    card.append(actions);
    root.append(card);
  });
}

async function loadEvidence(session) {
  try {
    const data = await api(`/api/v1/evidence/${encodeURIComponent(session.session_id)}`);
    $("#evidencePanel").hidden = false;
    $("#evidenceTitle").textContent = `${data.count} finding(s) · ${session.session_id.slice(0, 8)}`;
    const root = $("#evidenceList");
    root.replaceChildren();
    if (!data.evidence.length) {
      const empty = document.createElement("p");
      empty.className = "empty";
      empty.textContent = "No decoded or spectrum evidence was produced.";
      root.append(empty);
      return;
    }
    data.evidence.slice(0, 50).forEach((record) => {
      const item = document.createElement("details");
      item.className = "evidence-item";
      const summary = document.createElement("summary");
      summary.textContent = `${record.kind} · ${record.source} · ${formatFrequency(record.frequency_hz)}`;
      const pre = document.createElement("pre");
      pre.textContent = JSON.stringify(record.data, null, 2);
      item.append(summary, pre);
      root.append(item);
    });
  } catch (error) {
    showToast(error.message, true);
  }
}

async function loadSessions() {
  const data = await api("/api/v1/sessions?limit=40");
  renderSessions(data.sessions || []);
  const running = (data.sessions || []).find((session) => session.state === "running");
  if (running) {
    activeSession = running;
    setBusy(running.kind, true);
  }
}

async function refresh() {
  try {
    const health = await api("/api/v1/health");
    renderHealth(health);
    await loadSessions();
    await loadObservatory();
  } catch (error) {
    $("#serviceStatus").textContent = "Service unavailable";
    $("#serviceStatus").className = "status-pill degraded";
    showToast(error.message, true);
  }
}

async function startScan(event) {
  event.preventDefault();
  const frequencies = [...document.querySelectorAll(".scan-frequency:checked")].map((input) => Number(input.value));
  if (!frequencies.length) return showToast("Choose at least one channel.", true);
  try {
    const data = await api("/api/v1/scans", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        frequencies_hz: frequencies,
        duration_seconds: Number($("#scanDuration").value),
        label: $("#scanLabel").value.trim(),
      }),
    });
    activeSession = data.session;
    setBusy("scan", true);
    showToast("Passive scan started.");
    await loadSessions();
  } catch (error) { showToast(error.message, true); }
}

async function startCapture(event) {
  event.preventDefault();
  try {
    const data = await api("/api/v1/captures", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        frequency_hz: Number($("#captureFrequency").value),
        duration_seconds: Number($("#captureDuration").value),
        sample_rate_hz: Number($("#sampleRate").value),
      }),
    });
    activeSession = data.capture;
    setBusy("capture", true);
    showToast("I/Q capture started.");
    await loadSessions();
  } catch (error) { showToast(error.message, true); }
}

async function cancelSession(session = activeSession) {
  if (!session) return;
  try {
    const prefix = session.kind === "capture" ? "captures" : "scans";
    await api(`/api/v1/${prefix}/${encodeURIComponent(session.session_id)}/cancel`, { method: "POST" });
    showToast("Cancellation requested.");
    await refresh();
  } catch (error) { showToast(error.message, true); }
}

$("#scanForm").addEventListener("submit", startScan);
$("#captureForm").addEventListener("submit", startCapture);
$("#scanCancel").addEventListener("click", () => cancelSession());
$("#captureCancel").addEventListener("click", () => cancelSession());
$("#refreshButton").addEventListener("click", refresh);
$("#closeEvidence").addEventListener("click", () => { $("#evidencePanel").hidden = true; });

refresh();
pollTimer = window.setInterval(refresh, 2500);
