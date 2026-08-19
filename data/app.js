const $ = (id) => document.getElementById(id);
const elements = {
  connectionBadge: $("connectionBadge"), status: $("status"), firmware: $("firmware"), ip: $("ip"), wifiMode: $("wifiMode"),
  radioChip: $("radioChip"), radioMode: $("radioMode"), doorMonitoring: $("doorMonitoring"), radioProfile: $("radioProfile"), radioOperation: $("radioOperation"), radioFrequency: $("radioFrequency"), radioRssi: $("radioRssi"), mqttStatus: $("mqttStatus"), freeHeap: $("freeHeap"), heapFragmentation: $("heapFragmentation"), uptime: $("uptime"),
  rawPulseCount: $("rawPulseCount"), rawDuration: $("rawDuration"), rawRssi: $("rawRssi"), rawSequence: $("rawSequence"), rawAge: $("rawAge"), rawPreview: $("rawPreview"),
  refreshStatusButton: $("refreshStatusButton"), settingsForm: $("settingsForm"), hostname: $("hostname"), replayCount: $("replayCount"), wifiSsid: $("wifiSsid"), wifiPassword: $("wifiPassword"), wifiPasswordState: $("wifiPasswordState"), mqttEnabled: $("mqttEnabled"), mqttFields: $("mqttFields"), mqttHost: $("mqttHost"), mqttPort: $("mqttPort"), mqttUser: $("mqttUser"), mqttPassword: $("mqttPassword"), homeAssistantDiscovery: $("homeAssistantDiscovery"), passwordState: $("passwordState"), saveMessage: $("saveMessage"), saveButton: $("saveButton"),
  analyzerSequence: $("analyzerSequence"), analyzerBadge: $("analyzerBadge"), analyzerFrequency: $("analyzerFrequency"), analyzerRssi: $("analyzerRssi"), analyzerProtocol: $("analyzerProtocol"), analyzerEncoding: $("analyzerEncoding"), analyzerBits: $("analyzerBits"), analyzerBasePulse: $("analyzerBasePulse"), analyzerFrameCount: $("analyzerFrameCount"), analyzerQuality: $("analyzerQuality"), analyzerPulseCount: $("analyzerPulseCount"), analyzerDuration: $("analyzerDuration"), analyzerCode: $("analyzerCode"), analyzerClasses: $("analyzerClasses"), analyzerCandidates: $("analyzerCandidates"), analyzerAccepted: $("analyzerAccepted"), analyzerRejected: $("analyzerRejected"), analyzerDecoded: $("analyzerDecoded"), analyzerUnknown: $("analyzerUnknown"), analyzerDetailTitle: $("analyzerDetailTitle"), analyzerAge: $("analyzerAge"), analyzerBitstream: $("analyzerBitstream"), refreshAnalyzerButton: $("refreshAnalyzerButton"), copyAnalyzerButton: $("copyAnalyzerButton"),
  learnState: $("learnState"), learnBadge: $("learnBadge"), learnMessage: $("learnMessage"), learnStartButton: $("learnStartButton"), learnAcceptButton: $("learnAcceptButton"), learnSaveButton: $("learnSaveButton"), learnTestSendButton: $("learnTestSendButton"), learnDiscardButton: $("learnDiscardButton"), learnPulseCount: $("learnPulseCount"), learnDuration: $("learnDuration"), learnRssi: $("learnRssi"), learnNoiseFloor: $("learnNoiseFloor"), learnRejected: $("learnRejected"), learnRejectReason: $("learnRejectReason"), learnPreviewTitle: $("learnPreviewTitle"), learnRawPreview: $("learnRawPreview"),
  rfLabHomeBadge: $("rfLabHomeBadge"), rfLabFrequency: $("rfLabFrequency"), rfLabDuration: $("rfLabDuration"), rfLabLabel: $("rfLabLabel"), rfLabStartButton: $("rfLabStartButton"), rfLabSaveButton: $("rfLabSaveButton"), rfLabCancelButton: $("rfLabCancelButton"), rfLabMessage: $("rfLabMessage"), rfLabOperation: $("rfLabOperation"), rfLabActiveFrequency: $("rfLabActiveFrequency"), rfLabRemaining: $("rfLabRemaining"), rfLabLearnState: $("rfLabLearnState"), rfLabPreview: $("rfLabPreview"),
  scanHomeBadge: $("scanHomeBadge"), scanHomeFrequency: $("scanHomeFrequency"), scanDwell: $("scanDwell"), scanLabel: $("scanLabel"), scanStartButton: $("scanStartButton"), scanCancelButton: $("scanCancelButton"), scanRefreshButton: $("scanRefreshButton"), scanMessage: $("scanMessage"), scanStateBadge: $("scanStateBadge"), scanOperation: $("scanOperation"), scanFrequency: $("scanFrequency"), scanRemaining: $("scanRemaining"), scanCompleted: $("scanCompleted"), scanHomeVerified: $("scanHomeVerified"), scanResults: $("scanResults"),
  refreshSlotsButton: $("refreshSlotsButton"), slotUsage: $("slotUsage"), slotMessage: $("slotMessage"), slotGrid: $("slotGrid"),
  refreshRxSlotsButton: $("refreshRxSlotsButton"), rxSlotUsage: $("rxSlotUsage"), rxSlotMessage: $("rxSlotMessage"), rxSlotGrid: $("rxSlotGrid"),
  slotSaveModal: $("slotSaveModal"), slotSaveSelect: $("slotSaveSelect"), slotSaveName: $("slotSaveName"), slotSaveWarning: $("slotSaveWarning"), slotSaveCancel: $("slotSaveCancel"), slotSaveConfirm: $("slotSaveConfirm"),
  otaFile: $("otaFile"), otaUploadButton: $("otaUploadButton"), otaProgress: $("otaProgress"), otaMessage: $("otaMessage"),
  backupFile: $("backupFile"), backupRestoreButton: $("backupRestoreButton"), backupProgress: $("backupProgress"), backupMessage: $("backupMessage"), uiVersion: $("uiVersion")
};

function setConnectionBadge(state, text) { elements.connectionBadge.className = `badge badge-${state}`; elements.connectionBadge.textContent = text; }
function showPage(name) { document.querySelectorAll(".page").forEach(p => p.classList.toggle("active", p.id === `page-${name}`)); document.querySelectorAll(".tab-button").forEach(b => b.classList.toggle("active", b.dataset.page === name)); }
function updateMqttFieldState() { const enabled = elements.mqttEnabled.checked; elements.mqttFields.querySelectorAll("input").forEach(i => i.disabled = !enabled); elements.mqttHost.required = enabled; }
function setSaveMessage(message, type = "") { elements.saveMessage.textContent = message; elements.saveMessage.className = `form-message ${type}`.trim(); }
function setSlotMessage(message, type = "") { elements.slotMessage.textContent = message; elements.slotMessage.className = `form-message ${type}`.trim(); }
function formatAge(ms) { if (!Number.isFinite(ms)) return "-"; if (ms < 1000) return "just now"; return `${Math.floor(ms / 1000)} s ago`; }
function formatUptime(seconds) {
  const total = Math.max(0, Number(seconds) || 0);
  const days = Math.floor(total / 86400);
  const hours = Math.floor((total % 86400) / 3600);
  const minutes = Math.floor((total % 3600) / 60);
  return days > 0 ? `${days} d ${hours} h` : `${hours} h ${minutes} min`;
}
function fingerprintHex(value) { return Number(value || 0).toString(16).toUpperCase().padStart(8, "0"); }
async function requestJson(url, options = {}) {
  const controller = new AbortController();
  const timeout = window.setTimeout(() => controller.abort(), 8000);
  try {
    const response = await fetch(url, { cache: "no-store", signal: controller.signal, ...options });
    const text = await response.text();
    let data;
    try {
      data = JSON.parse(text);
    } catch {
      const preview = text.slice(0, 180).replace(/\s+/g, " ");
      throw new Error(`Invalid server response (HTTP ${response.status}, ${text.length} bytes): ${preview || "empty body"}`);
    }
    if (!response.ok) throw new Error(data.message || `HTTP ${response.status}`);
    return data;
  } catch (error) {
    if (error.name === "AbortError") throw new Error("The device did not answer within 8 seconds.");
    throw error;
  } finally {
    window.clearTimeout(timeout);
  }
}
async function postJson(url, payload) { return requestJson(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(payload) }); }

async function loadRadioStatus() {
  try {
    const d = await requestJson("/api/radio");
    elements.radioChip.textContent = d.chip || "-";
    elements.radioMode.textContent = d.mode || "-";
    elements.radioFrequency.textContent = `${Number(d.frequency_mhz).toFixed(3)} MHz`;
    elements.radioRssi.textContent = `${Number(d.rssi_dbm).toFixed(1)} dBm`;
    if (elements.doorMonitoring) elements.doorMonitoring.textContent = d.two_gig_monitoring ? "Active" : (d.restore_pending ? "Restoring" : "Paused");
    if (elements.radioProfile) elements.radioProfile.textContent = d.active_profile || "-";
    if (elements.radioOperation) elements.radioOperation.textContent = d.operation_name || "Idle";
    if (elements.rfLabHomeBadge) {
      elements.rfLabHomeBadge.className = `badge ${d.home_profile_verified && d.two_gig_monitoring ? "badge-online" : "badge-loading"}`;
      elements.rfLabHomeBadge.textContent = d.home_profile_verified && d.two_gig_monitoring ? "Door monitoring active" : (d.restore_pending ? "Returning to doors" : "Temporarily paused");
    }
  } catch {
    elements.radioMode.textContent = "API error";
    if (elements.rfLabHomeBadge) { elements.rfLabHomeBadge.className = "badge badge-error"; elements.rfLabHomeBadge.textContent = "Radio status unavailable"; }
  }
}

async function loadRfLabStatus() {
  if (!elements.rfLabOperation) return;
  try {
    const d = await requestJson("/api/rf/capture");
    elements.rfLabOperation.textContent = d.operation_name || (d.active ? "Temporary RF session" : "Idle");
    elements.rfLabActiveFrequency.textContent = Number(d.frequency_mhz) > 0 ? `${Number(d.frequency_mhz).toFixed(3)} MHz` : "Home / idle";
    elements.rfLabRemaining.textContent = d.active ? `${Math.ceil(Number(d.remaining_ms || 0) / 1000)} s` : "-";
    elements.rfLabLearnState.textContent = d.learn_state || "IDLE";
    elements.rfLabPreview.textContent = d.preview_available ? `${d.preview_pulses || 0} pulses` : "None";
    elements.rfLabStartButton.disabled = Boolean(d.active) || !d.home_profile_verified;
    elements.rfLabSaveButton.disabled = Boolean(d.active) || !d.preview_available;
    elements.rfLabCancelButton.disabled = !d.active;
    if (d.restore_pending) elements.rfLabMessage.textContent = "The radio is restoring the 345 MHz home profile. New sessions stay locked until it is verified.";
  } catch (e) {
    elements.rfLabMessage.textContent = e.message;
  }
}

async function saveRfLabPreview() {
  await saveLearnToSlot();
  elements.rfLabMessage.textContent = elements.learnMessage.textContent || "Preview saved to an RF slot.";
  await loadRfLabStatus();
}

async function startRfLabCapture() {
  const frequency = Number(elements.rfLabFrequency.value);
  const duration = Math.max(1, Math.min(60, Number(elements.rfLabDuration.value) || 30));
  const label = elements.rfLabLabel.value.trim() || "RF appliance capture";
  if (frequency !== 345 && !window.confirm("This temporarily pauses 345 MHz door monitoring. Continue with the short, timed capture?")) return;
  elements.rfLabStartButton.disabled = true;
  try {
    const d = await postJson("/api/rf/capture/start", { frequency_mhz: frequency, duration_seconds: duration, label });
    elements.rfLabMessage.textContent = d.warning || "Capture started. Press the remote once.";
    await loadRfLabStatus();
  } catch (e) {
    elements.rfLabMessage.textContent = e.message;
    await loadRfLabStatus();
  }
}

async function cancelRfLabCapture() {
  elements.rfLabCancelButton.disabled = true;
  try {
    const d = await requestJson("/api/rf/capture/cancel", { method: "POST" });
    elements.rfLabMessage.textContent = d.message || "Home profile restored.";
  } catch (e) {
    elements.rfLabMessage.textContent = e.message;
  }
  await loadRfLabStatus();
  await loadRadioStatus();
}

function selectedScanFrequencies() {
  return [...document.querySelectorAll(".scan-frequency:checked")].map(input => Number(input.value));
}

function scanBadgeClass(state) {
  if (state === "complete" || state === "cancelled") return "badge-online";
  if (state === "error") return "badge-error";
  return "badge-loading";
}

function scanResultCard(result) {
  const card = document.createElement("article");
  card.className = `card scan-result-card ${result.signal_seen ? "signal" : "quiet"}`;
  const badge = document.createElement("span");
  badge.className = `badge ${result.signal_seen ? (result.accepted ? "badge-online" : "badge-loading") : "badge-loading"}`;
  badge.textContent = result.status || (result.signal_seen ? "candidate" : "quiet");
  const heading = document.createElement("h3");
  heading.textContent = `${Number(result.frequency_mhz).toFixed(3)} MHz`;
  const meta = document.createElement("div");
  meta.className = "scan-result-meta";
  const fields = [
    ["Signals", result.candidate_frames || 0],
    ["RSSI", result.signal_seen ? `${Number(result.rssi_dbm).toFixed(1)} dBm` : "-"],
    ["Noise floor", Number(result.noise_floor_dbm) > -126 ? `${Number(result.noise_floor_dbm).toFixed(1)} dBm` : "-"],
    ["Quality", result.signal_seen ? `${result.quality || 0}%` : "-"],
    ["Repeats", result.repeat_count || 0],
    ["Protocol", result.protocol || "Unknown"],
    ["Pulses", result.pulse_count || 0],
    ["Decoded / unknown", `${result.decoded_frames || 0} / ${result.unknown_frames || 0}`]
  ];
  fields.forEach(([label, value]) => {
    const item = document.createElement("span");
    item.textContent = label;
    const strong = document.createElement("strong");
    strong.textContent = String(value);
    item.append(strong);
    meta.append(item);
  });
  const message = document.createElement("p");
  message.textContent = result.message || "No validated RF burst in this dwell.";
  card.append(badge, heading, meta, message);
  return card;
}

function renderScan(d) {
  const state = d.state || "idle";
  const active = Boolean(d.active);
  const homeReady = Boolean(d.home_profile_verified);
  elements.scanStateBadge.className = `badge ${scanBadgeClass(state)}`;
  elements.scanStateBadge.textContent = state.replaceAll("_", " ");
  elements.scanOperation.textContent = d.label || (active ? "Passive discovery scan" : "Idle");
  elements.scanMessage.textContent = d.message || "Ready for an explicit receive-only scan.";
  elements.scanFrequency.textContent = active && Number(d.current_index) < (d.frequencies_mhz || []).length
    ? `${Number(d.frequencies_mhz[d.current_index]).toFixed(3)} MHz` : "Home / idle";
  elements.scanRemaining.textContent = active ? `${Math.ceil(Number(d.current_remaining_ms || 0) / 1000)} s` : "-";
  elements.scanCompleted.textContent = `${d.completed_count || 0} / ${(d.frequencies_mhz || []).length || 0}`;
  elements.scanHomeVerified.textContent = homeReady ? "Active" : (d.state === "restoring" ? "Restoring" : "Paused");
  elements.scanHomeBadge.className = `badge ${homeReady ? "badge-online" : "badge-loading"}`;
  elements.scanHomeBadge.textContent = homeReady ? "Door monitoring active" : (d.state === "restoring" ? "Returning to doors" : "Temporarily paused");
  elements.scanStartButton.disabled = active || !homeReady;
  elements.scanCancelButton.disabled = !active;
  const results = Array.isArray(d.results) ? d.results : [];
  if (!results.length) {
    elements.scanResults.replaceChildren(Object.assign(document.createElement("article"), { className: "card empty-state" }));
    const empty = elements.scanResults.firstElementChild;
    const strong = document.createElement("strong"); strong.textContent = "No scan results yet";
    const p = document.createElement("p"); p.textContent = "Run a short scan, or use the host SDR companion for a true wideband view without pausing the door receiver.";
    empty.append(strong, p);
  } else {
    elements.scanResults.replaceChildren(...results.map(scanResultCard));
  }
}

async function loadRfScan() {
  if (!elements.scanResults) return;
  try {
    renderScan(await requestJson("/api/rf/scan"));
  } catch (error) {
    elements.scanMessage.textContent = error.message;
    elements.scanStateBadge.className = "badge badge-error";
    elements.scanStateBadge.textContent = "API error";
  }
}

async function startRfScan() {
  const frequencies = selectedScanFrequencies();
  const dwellSeconds = Number(elements.scanDwell.value || 3);
  if (!frequencies.length) { elements.scanMessage.textContent = "Select at least one frequency."; return; }
  if (frequencies.length * dwellSeconds > 60) { elements.scanMessage.textContent = "That plan is longer than the 60-second safety limit."; return; }
  if (frequencies.includes(345) && !window.confirm("345 MHz is the permanent door-monitoring channel. Include it only for this explicit short scan?")) return;
  elements.scanStartButton.disabled = true;
  try {
    await postJson("/api/rf/scan/start", { frequencies_mhz: frequencies, dwell_seconds: dwellSeconds, permit_home_profile: frequencies.includes(345), label: elements.scanLabel.value.trim() || "Passive discovery scan" });
    await loadRfScan();
  } catch (error) {
    elements.scanMessage.textContent = error.message;
    await loadRfScan();
  }
}

async function cancelRfScan() {
  elements.scanCancelButton.disabled = true;
  try { await postJson("/api/rf/scan/cancel", {}); } catch (error) { elements.scanMessage.textContent = error.message; }
  await loadRfScan();
  await loadRadioStatus();
}
async function loadStatus() {
  elements.refreshStatusButton.disabled = true;
  setConnectionBadge("loading", "Connecting");
  let lastError;
  for (let attempt = 0; attempt < 2; attempt++) {
    try {
      const d = await requestJson("/api/status");
      elements.status.textContent = "Online";
      elements.firmware.textContent = d.version || "-"; if (elements.uiVersion) elements.uiVersion.textContent = `v${String(d.version || "0.6.0a").replace("-alpha","")}`;
      elements.ip.textContent = d.ip || "-";
      elements.wifiMode.textContent = d.wifi_mode || "-";
      elements.mqttStatus.textContent = d.mqtt_state || (d.mqtt_enabled ? "Disconnected" : "Disabled");
      elements.freeHeap.textContent = `${Number(d.free_heap || 0).toLocaleString()} B`;
      elements.heapFragmentation.textContent = `${Number(d.heap_fragmentation_percent || 0)}%`;
      elements.uptime.textContent = formatUptime(d.uptime_seconds);
      setConnectionBadge("online", "Online");
      loadRadioStatus();
      elements.refreshStatusButton.disabled = false;
      return;
    } catch (error) {
      lastError = error;
      if (attempt === 0) await new Promise(resolve => setTimeout(resolve, 350));
    }
  }
  console.error(lastError);
  elements.status.textContent = "Offline";
  setConnectionBadge("error", "Offline");
  elements.refreshStatusButton.disabled = false;
}
async function loadRawFrame() { try { const d = await requestJson("/api/radio/raw"); if (!d.available) return; elements.rawPulseCount.textContent = `${d.pulse_count} pulses`; elements.rawDuration.textContent = `${(Number(d.duration_us) / 1000).toFixed(2)} ms`; elements.rawRssi.textContent = `${Number(d.rssi_dbm).toFixed(1)} dBm`; elements.rawSequence.textContent = `RAW frame #${d.sequence}`; elements.rawAge.textContent = formatAge(Number(d.age_ms)); const raw = Array.isArray(d.raw) ? d.raw : []; const preview = raw.slice(0, 160).join(", "); elements.rawPreview.textContent = raw.length > 160 ? `${preview}\n\n… ${raw.length - 160} more pulses` : preview; } catch (e) { console.error(e); } }


async function loadAnalyzer() {
  if (!elements.analyzerSequence) return;
  try {
    const d = await requestJson("/api/analyzer");
    elements.analyzerCandidates.textContent = d.raw_candidates || 0;
    elements.analyzerAccepted.textContent = d.accepted_frames || 0;
    elements.analyzerRejected.textContent = d.rejected_frames || 0;
    elements.analyzerDecoded.textContent = d.decoded_frames || 0;
    elements.analyzerUnknown.textContent = d.unknown_frames || 0;
    if (!d.available) return;
    elements.analyzerSequence.textContent = `Frame #${d.sequence}`;
    elements.analyzerBadge.textContent = d.status || "Unknown";
    elements.analyzerBadge.className = `badge ${d.accepted ? "badge-online" : "badge-loading"}`;
    elements.analyzerFrequency.textContent = `${Number(d.frequency_mhz).toFixed(3)} MHz`;
    elements.analyzerRssi.textContent = `${Number(d.rssi_dbm).toFixed(1)} dBm`;
    elements.analyzerProtocol.textContent = d.protocol || "Unknown";
    elements.analyzerEncoding.textContent = d.encoding || "Unknown";
    elements.analyzerBits.textContent = d.symbol_count || "-";
    elements.analyzerBasePulse.textContent = d.base_pulse_us ? `${d.base_pulse_us} µs` : (d.shortest_class_us ? `~${d.shortest_class_us} µs` : "-");
    elements.analyzerFrameCount.textContent = d.frame_count || "-";
    elements.analyzerQuality.textContent = d.quality ? `${d.quality}%` : "-";
    elements.analyzerPulseCount.textContent = `${d.pulse_count || 0} pulses`;
    elements.analyzerDuration.textContent = `${(Number(d.duration_us || 0) / 1000).toFixed(2)} ms`;
    elements.analyzerCode.textContent = d.code_hex ? `0x${String(d.code_hex).toUpperCase()}` : "-";
    elements.analyzerClasses.textContent = Array.isArray(d.pulse_classes_us) && d.pulse_classes_us.length ? d.pulse_classes_us.map(v => `${v} µs`).join(", ") : "-";
    elements.analyzerAge.textContent = `${Math.round(Number(d.age_ms || 0) / 1000)} s ago`;
    const reason = d.accepted ? "accepted" : (d.reject_reason || "rejected");
    elements.analyzerDetailTitle.textContent = `${d.protocol || "Unknown"} · ${reason}`;
    const raw = Array.isArray(d.raw_pulses_us) ? d.raw_pulses_us : [];
    const rawText = raw.length ? raw.join(", ") + (d.raw_truncated ? `\n… preview truncated after ${raw.length} pulses` : "") : "No RAW pulse data.";
    const decodedText = d.bitstream ? `Decoded bitstream: ${d.bitstream}\n\n` : "";
    elements.analyzerBitstream.textContent = `${decodedText}Protocol: ${d.protocol || "Unknown"}
Encoding guess: ${d.encoding || "Unknown"}
Status: ${reason}
Frequency: ${Number(d.frequency_mhz).toFixed(3)} MHz
RSSI: ${Number(d.rssi_dbm).toFixed(1)} dBm
Pulse count: ${d.pulse_count || 0}
Duration: ${d.duration_us || 0} µs
Pulse min / avg / max: ${d.min_pulse_us || 0} / ${d.average_pulse_us || 0} / ${d.max_pulse_us || 0} µs
Pulse classes: ${elements.analyzerClasses.textContent}
Class ratio: ${Number(d.class_ratio || 0).toFixed(2)}
Base pulse estimate: ${d.shortest_class_us || 0} µs
RAW signed pulse sequence (µs):
${rawText}`;
  } catch (e) {
    elements.analyzerDetailTitle.textContent = "Analyzer API error";
    elements.analyzerBitstream.textContent = e.message;
  }
}

function renderLearnState(d) {
  const state = d.state || "IDLE";
  elements.learnState.textContent = state; elements.learnBadge.className = "badge badge-loading";
  elements.learnStartButton.disabled = state === "WAITING_FOR_SIGNAL";
  elements.learnAcceptButton.disabled = state !== "PREVIEW_READY";
  elements.learnSaveButton.disabled = !(state === "PREVIEW_READY" || state === "ACCEPTED_RAM");
  elements.learnTestSendButton.disabled = !(state === "PREVIEW_READY" || state === "ACCEPTED_RAM");
  elements.learnDiscardButton.disabled = state === "IDLE";
  if (state === "WAITING_FOR_SIGNAL") { elements.learnBadge.textContent = "Listening"; elements.learnMessage.textContent = "Press the remote button once. The next valid frame becomes the preview."; }
  else if (state === "PREVIEW_READY") { elements.learnBadge.className = "badge badge-online"; elements.learnBadge.textContent = "Preview ready"; elements.learnMessage.textContent = "Test the capture, then save it to a permanent slot."; }
  else if (state === "ACCEPTED_RAM") { elements.learnBadge.className = "badge badge-online"; elements.learnBadge.textContent = "Accepted"; elements.learnMessage.textContent = "Capture accepted in RAM and ready to save."; }
  else { elements.learnBadge.textContent = "Idle"; elements.learnMessage.textContent = "Start learning, then press the remote button once."; }
  elements.learnPulseCount.textContent = d.available ? `${d.pulse_count} pulses` : "-";
  elements.learnDuration.textContent = d.available ? `${(Number(d.duration_us) / 1000).toFixed(2)} ms` : "-";
  elements.learnRssi.textContent = d.available ? `${Number(d.rssi_dbm).toFixed(1)} dBm` : "-";
  elements.learnNoiseFloor.textContent = Number.isFinite(Number(d.noise_floor_dbm)) ? `${Number(d.noise_floor_dbm).toFixed(1)} dBm` : "-";
  elements.learnRejected.textContent = d.rejected_during_learn || 0; elements.learnRejectReason.textContent = d.last_reject_reason || "-";
}
async function loadLearnStatus() { try { const d = await requestJson("/api/radio/learn"); renderLearnState(d); if (d.available) await loadLearnRaw(); else { elements.learnPreviewTitle.textContent = "No preview"; elements.learnRawPreview.textContent = "The captured signal will appear here before it is accepted."; } } catch (e) { elements.learnMessage.textContent = e.message; } }
async function loadLearnRaw() { try { const d = await requestJson("/api/radio/learn/raw"); const raw = Array.isArray(d.raw) ? d.raw : []; const preview = raw.slice(0, 240).join(", "); elements.learnPreviewTitle.textContent = `${d.pulse_count} pulses captured`; elements.learnRawPreview.textContent = raw.length > 240 ? `${preview}\n\n… ${raw.length - 240} more pulses` : preview; } catch (e) { console.error(e); } }
async function learnAction(path) { try { const d = await requestJson(path, { method: "POST" }); elements.learnMessage.textContent = d.message; await loadLearnStatus(); } catch (e) { elements.learnMessage.textContent = e.message; } }
let slotSaveSnapshot = [];

function closeSlotSaveModal() {
  elements.slotSaveModal.classList.remove("open");
  elements.slotSaveModal.setAttribute("aria-hidden", "true");
}

function updateSlotSaveSelection() {
  const slotId = Number(elements.slotSaveSelect.value);
  const slot = slotSaveSnapshot.find(item => Number(item.id) === slotId);
  if (!slot) return;
  elements.slotSaveName.value = slot.used ? (slot.name || `RF Slot ${slotId}`) : `RF Slot ${slotId}`;
  elements.slotSaveWarning.textContent = slot.used
    ? `Slot ${slotId} is occupied. Saving will overwrite “${slot.name || `RF Slot ${slotId}`}”.`
    : `Slot ${slotId} is empty and safe to use.`;
  elements.slotSaveWarning.className = `slot-save-warning ${slot.used ? "warning" : "safe"}`;
  elements.slotSaveConfirm.textContent = slot.used ? "Overwrite slot" : "Save to slot";
}

async function saveLearnToSlot() {
  try {
    const data = await requestJson("/api/slots");
    slotSaveSnapshot = Array.isArray(data.slots) ? data.slots : [];
    elements.slotSaveSelect.replaceChildren();

    const ordered = [
      ...slotSaveSnapshot.filter(slot => !slot.used),
      ...slotSaveSnapshot.filter(slot => slot.used)
    ];

    ordered.forEach(slot => {
      const option = document.createElement("option");
      option.value = String(slot.id);
      option.textContent = slot.used
        ? `Slot ${slot.id} — ${slot.name || `RF Slot ${slot.id}`} (occupied)`
        : `Slot ${slot.id} — Empty`;
      elements.slotSaveSelect.append(option);
    });

    const firstEmpty = ordered.find(slot => !slot.used);
    if (firstEmpty) elements.slotSaveSelect.value = String(firstEmpty.id);
    else if (ordered.length) elements.slotSaveSelect.value = String(ordered[0].id);

    updateSlotSaveSelection();
    elements.slotSaveModal.classList.add("open");
    elements.slotSaveModal.setAttribute("aria-hidden", "false");
  } catch (e) {
    elements.learnMessage.textContent = e.message;
  }
}

async function confirmSlotSave() {
  const slotId = Number(elements.slotSaveSelect.value);
  const slot = slotSaveSnapshot.find(item => Number(item.id) === slotId);
  if (!slot) return;

  if (slot.used && !window.confirm(`Slot ${slotId} already contains “${slot.name || `RF Slot ${slotId}`}”. Overwrite it?`)) return;

  const defaultName = `RF Slot ${slotId}`;
  const name = elements.slotSaveName.value.trim() || defaultName;
  elements.slotSaveConfirm.disabled = true;
  try {
    const d = await postJson("/api/slots/save", { slot: slotId, name });
    closeSlotSaveModal();
    elements.learnMessage.textContent = `${d.message}. Fingerprint: ${fingerprintHex(d.fingerprint)}`;
    await loadSlots();
  } catch (e) {
    elements.learnMessage.textContent = e.message;
  } finally {
    elements.slotSaveConfirm.disabled = false;
  }
}

function slotCard(slot) {
  const card = document.createElement("article"); card.className = `card slot-card${slot.used ? "" : " empty"}`;
  const title = document.createElement("div"); title.className = "slot-title";
  const heading = document.createElement("div"); heading.innerHTML = `<span class="slot-number">Slot ${slot.id}</span><h3></h3>`; heading.querySelector("h3").textContent = slot.name || `RF Slot ${slot.id}`;
  const badge = document.createElement("span"); badge.className = `badge ${slot.used ? "badge-online" : "badge-loading"}`; badge.textContent = slot.used ? "Saved" : "Empty";
  title.append(heading, badge); card.append(title);
  if (slot.used) {
    const meta = document.createElement("div"); meta.className = "slot-meta";
    meta.innerHTML = `<span>Pulses<strong>${slot.pulse_count}</strong></span><span>Duration<strong>${(Number(slot.duration_us) / 1000).toFixed(2)} ms</strong></span><span>Frequency<strong>${Number(slot.frequency_mhz).toFixed(3)} MHz</strong></span><span>Fingerprint<strong>${fingerprintHex(slot.fingerprint)}</strong></span>`;
    card.append(meta);
    const input = document.createElement("input"); input.className = "slot-name-input"; input.maxLength = 32; input.value = slot.name;
    const actions = document.createElement("div"); actions.className = "slot-actions";
    const send = document.createElement("button"); send.className = "button button-primary"; send.textContent = "Send"; send.onclick = () => slotAction("send", slot.id);
    const rename = document.createElement("button"); rename.className = "button button-secondary"; rename.textContent = "Rename"; rename.onclick = () => slotAction("rename", slot.id, input.value);
    const del = document.createElement("button"); del.className = "button button-danger"; del.textContent = "Delete"; del.onclick = () => { if (window.confirm(`Delete slot ${slot.id}?`)) slotAction("delete", slot.id); };
    actions.append(send, rename, del); card.append(input, actions);
  } else {
    const text = document.createElement("p"); text.className = "muted"; text.textContent = "Learn a signal, then use Save to Slot."; card.append(text);
  }
  return card;
}
async function loadSlots() { if (!elements.slotGrid) return; elements.refreshSlotsButton.disabled = true; setSlotMessage("Loading..."); try { const d = await requestJson("/api/slots"); elements.slotUsage.textContent = `${d.used_count || 0} of ${d.count || 30} slots used`; elements.slotGrid.replaceChildren(...(d.slots || []).map(slotCard)); setSlotMessage(""); } catch (e) { setSlotMessage(e.message, "error"); } finally { elements.refreshSlotsButton.disabled = false; } }
async function slotAction(action, slot, name = "") { setSlotMessage(`${action}...`); try { const payload = { slot }; if (action === "rename") payload.name = name.trim(); const d = await postJson(`/api/slots/${action}`, payload); setSlotMessage(d.message, "success"); if (action !== "send") await loadSlots(); } catch (e) { setSlotMessage(e.message, "error"); } }


function setRxSlotMessage(message, type = "") { elements.rxSlotMessage.textContent = message; elements.rxSlotMessage.className = `form-message ${type}`.trim(); }
let rxLearnPollTimer = null;
let rxLearnDeadline = 0;
let rxLearningSlot = 0;

function stopRxLearnPolling() {
  if (rxLearnPollTimer) window.clearTimeout(rxLearnPollTimer);
  rxLearnPollTimer = null;
  rxLearnDeadline = 0;
  rxLearningSlot = 0;
}

function rxSlotCard(slot, learningSlot = 0) {
  const card=document.createElement("article"); card.className=`card slot-card sensor-card${slot.used?"":" empty"}${slot.id===learningSlot?" rx-learning":""}`;
  const title=document.createElement("div"); title.className="slot-title";
  const heading=document.createElement("div"); heading.innerHTML=`<span class="slot-number">345 MHz SENSOR ${slot.id}</span><h3></h3>`; heading.querySelector("h3").textContent=slot.name||`Sensor ${slot.id}`;
  const badge=document.createElement("span"); badge.className=`badge ${slot.id===learningSlot?"badge-loading":(slot.used&&slot.enabled?"badge-online":"badge-loading")}`; badge.textContent=slot.id===learningSlot?"Listening":(slot.used?(slot.enabled?"Registered":"Paused"):"Available"); title.append(heading,badge);card.append(title);
  if(slot.used){
    const state=document.createElement("div"); state.className="sensor-state-row";
    const contact=document.createElement("strong"); contact.className=slot.contact_open?"sensor-open":"sensor-closed"; contact.textContent=slot.contact_open?"OPEN":"CLOSED";
    const flags=document.createElement("span"); flags.className="sensor-flags"; flags.textContent=[slot.alarm?"Alarm":null,slot.tamper?"Tamper":null,slot.battery_low?"Low battery":null].filter(Boolean).join(" · ")||"Normal";
    state.append(contact,flags); card.append(state);
    const meta=document.createElement("div");meta.className="slot-meta";meta.innerHTML=`<span>Device ID<strong>${slot.device_id||"—"}</strong></span><span>Channel<strong>${slot.channel??"—"}</strong></span><span>Events<strong>${slot.match_count||0}</strong></span><span>RSSI<strong>${Number(slot.last_rssi||-127).toFixed(1)} dBm</strong></span><span>Quality<strong>${Number(slot.last_quality||0).toFixed(0)}%</strong></span><span>HA<strong>Auto-discovered</strong></span>`;card.append(meta);
    const input=document.createElement("input");input.className="slot-name-input";input.maxLength=32;input.value=slot.name;
    const actions=document.createElement("div");actions.className="slot-actions";
    const learn=document.createElement("button");learn.className="button button-primary";learn.textContent="Verify with open/close";learn.disabled=Boolean(learningSlot);learn.onclick=()=>rxSlotAction("verify",slot.id,"", false, learn);
    const rename=document.createElement("button");rename.className="button button-secondary";rename.textContent="Rename";rename.disabled=Boolean(learningSlot);rename.onclick=()=>rxSlotAction("rename",slot.id,input.value);
    const enable=document.createElement("button");enable.className="button button-secondary";enable.textContent=slot.enabled?"Pause":"Resume";enable.disabled=Boolean(learningSlot);enable.onclick=()=>rxSlotAction("enable",slot.id,"",!slot.enabled);
    const del=document.createElement("button");del.className="button button-danger";del.textContent="Remove";del.disabled=Boolean(learningSlot);del.onclick=()=>{if(confirm(`Remove ${slot.name||`sensor ${slot.id}`} from OpenRF and Home Assistant?`))rxSlotAction("delete",slot.id);};actions.append(learn,rename,enable,del);card.append(input,actions);
  } else {
    const input=document.createElement("input");input.className="slot-name-input";input.maxLength=32;input.value=slot.id===learningSlot?`Sensor ${slot.id}`:`Door or intrusion bar ${slot.id}`;
    const learn=document.createElement("button");learn.className="button button-primary";learn.textContent=slot.id===learningSlot?"Listening for sensor...":"Register this sensor";learn.disabled=Boolean(learningSlot);learn.onclick=()=>rxSlotAction("learn",slot.id,input.value, false, learn);card.append(input,learn);
  }
  return card;
}

async function loadRxSlots({silent=false}={}) {
  if(!elements.rxSlotGrid)return null;
  if(!silent) elements.refreshRxSlotsButton.disabled=true;
  if(!silent) setRxSlotMessage("Loading...");
  try {
    const d=await requestJson("/api/rxslots");
    const learningSlot=Number(d.learning_slot||0);
    elements.rxSlotUsage.textContent=`${d.used_count||0} of ${d.count||10} security sensors registered${learningSlot?` — listening for sensor ${learningSlot}`:""}`;
    elements.rxSlotGrid.replaceChildren(...(d.slots||[]).map(slot=>rxSlotCard(slot,learningSlot)));
    if(d.learn_state==="waiting_for_signal") setRxSlotMessage("Listening at 345 MHz. Operate the sensor once...");
    else if(d.learn_state==="waiting_for_verification") setRxSlotMessage("Candidate captured. Operate the same sensor again, preferably in the opposite state...");
    else if(d.learn_state==="unsupported_protocol") setRxSlotMessage("Unsupported or ambiguous protocol. No RX slot was saved.","error");
    else if(d.learn_state==="duplicate_code") setRxSlotMessage("This RF code is already assigned to another RX slot.","error");
    else if(d.learn_state==="saved") setRxSlotMessage("Security sensor registered. Home Assistant entities are being published.","success");
    else if(d.learn_state==="verifying") setRxSlotMessage("Open or close the selected sensor once to verify its identity...");
    else if(d.learn_state==="verified") setRxSlotMessage("Verified: this event came from the saved sensor.","success");
    else if(d.learn_state==="verify_mismatch") setRxSlotMessage("Mismatch: the captured event came from a different sensor.","error");
    else if(d.learn_state==="verify_unsupported") setRxSlotMessage("The verification capture could not be decoded as a supported 2GIG event.","error");
    else if(d.learn_state==="timeout") setRxSlotMessage("30-second enrollment window expired without a verified second event.","error");
    else if(d.learn_state==="save_error") setRxSlotMessage("The RF signal was received, but saving failed.","error");
    else if(!silent) setRxSlotMessage("");
    return d;
  } catch(e) { setRxSlotMessage(e.message,"error"); return null; }
  finally { if(!silent) elements.refreshRxSlotsButton.disabled=false; }
}

async function pollRxLearn() {
  const data = await loadRxSlots({silent:true});
  if (!data) { stopRxLearnPolling(); return; }
  if ((data.learn_state === "waiting_for_signal" || data.learn_state === "waiting_for_verification" || data.learn_state === "verifying" || data.learn_state === "verify_mismatch") && Number(data.learning_slot||0) > 0) {
    if (Date.now() >= rxLearnDeadline) { setRxSlotMessage("Capture is still waiting. Press Refresh to check later, or start again after reboot.","error"); stopRxLearnPolling(); return; }
    rxLearnPollTimer = window.setTimeout(pollRxLearn, 650);
    return;
  }
  if (data.learn_state === "saved") {
    setRxSlotMessage(`RX slot ${rxLearningSlot || ""} captured successfully. Home Assistant discovery was republished.`,"success");
    stopRxLearnPolling();
    window.setTimeout(()=>loadRxSlots(),1200);
    return;
  }
  if (data.learn_state === "verified") {
    setRxSlotMessage("Verified: this event came from the saved sensor.","success");
    stopRxLearnPolling();
    window.setTimeout(()=>loadRxSlots(),1200);
    return;
  }
  if (data.learn_state === "verify_unsupported" || data.learn_state === "timeout") {
    stopRxLearnPolling();
    return;
  }
  if (data.learn_state === "save_error") setRxSlotMessage("RX capture failed while saving.","error");
  stopRxLearnPolling();
}

async function rxSlotAction(action,slot,name="",enabled=false,button=null) {
  setRxSlotMessage(action==="learn"?"Starting RX capture...":`${action}...`);
  if(button){button.disabled=true;button.classList.add("busy");}
  try {
    const payload={slot};if(action==="learn"||action==="rename")payload.name=name.trim();if(action==="enable")payload.enabled=enabled;
    const d=await postJson(`/api/rxslots/${action}`,payload);
    if(action==="learn" || action==="verify") {
      rxLearningSlot=slot; rxLearnDeadline=Date.now()+45000;
      setRxSlotMessage(action==="verify" ? "Open or close this sensor once..." : "Waiting for RF signal. Press the remote button once...");
      await loadRxSlots({silent:true});
      rxLearnPollTimer=window.setTimeout(pollRxLearn,500);
    } else {
      setRxSlotMessage(d.message,"success"); await loadRxSlots();
    }
  } catch(e) { setRxSlotMessage(e.message,"error"); stopRxLearnPolling(); }
  finally { if(button){button.classList.remove("busy"); if(action!=="learn")button.disabled=false;} }
}

async function loadConfig() { setSaveMessage("Loading settings..."); elements.saveButton.disabled = true; try { const d = await requestJson("/api/config"); elements.hostname.value = d.hostname || "OpenRF-Platform"; elements.replayCount.value = Number(d.replay_count) >= 1 ? d.replay_count : 1; elements.wifiSsid.value = d.wifi_ssid || ""; elements.wifiPassword.value = ""; elements.wifiPasswordState.textContent = d.wifi_password_set ? "A WiFi password is saved. Leave empty to keep it." : "No WiFi password is saved."; elements.mqttEnabled.checked = Boolean(d.mqtt_enabled); elements.mqttHost.value = d.mqtt_host || ""; elements.mqttPort.value = d.mqtt_port || 1883; elements.mqttUser.value = d.mqtt_user || ""; elements.mqttPassword.value = ""; elements.homeAssistantDiscovery.checked = d.home_assistant_discovery !== false; elements.passwordState.textContent = d.mqtt_password_set ? "A password is saved. Leave empty to keep it." : "No MQTT password is saved."; updateMqttFieldState(); setSaveMessage(""); } catch (e) { setSaveMessage(e.message, "error"); } finally { elements.saveButton.disabled = false; } }
async function saveConfig(event) { event.preventDefault(); if (!elements.settingsForm.reportValidity()) return; const payload = { hostname: elements.hostname.value.trim(), wifi_ssid: elements.wifiSsid.value.trim(), wifi_password: elements.wifiPassword.value, replay_count: Number(elements.replayCount.value), mqtt_enabled: elements.mqttEnabled.checked, mqtt_host: elements.mqttHost.value.trim(), mqtt_port: Number(elements.mqttPort.value || 1883), mqtt_user: elements.mqttUser.value.trim(), mqtt_password: elements.mqttPassword.value, home_assistant_discovery: elements.homeAssistantDiscovery.checked }; elements.saveButton.disabled = true; setSaveMessage("Saving..."); try { const r = await postJson("/api/config", payload); elements.wifiPassword.value = ""; elements.mqttPassword.value = ""; setSaveMessage(r.restart_required ? "Configuration saved. Restarting now; reconnect using the device network IP." : (r.message || "Configuration saved"), "success"); } catch (e) { setSaveMessage(e.message, "error"); } finally { elements.saveButton.disabled = false; } }


function uploadFile(url, file, progressElement, messageElement) {
  return new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    const form = new FormData();
    form.append("file", file, file.name);
    xhr.open("POST", url, true);
    xhr.timeout = 180000;
    xhr.upload.onprogress = event => {
      if (!event.lengthComputable) return;
      const percent = Math.round((event.loaded / event.total) * 100);
      progressElement.style.width = `${percent}%`;
      messageElement.textContent = `Uploading... ${percent}%`;
      messageElement.className = "form-message";
    };
    xhr.onload = () => {
      let data = {};
      try { data = JSON.parse(xhr.responseText || "{}"); } catch { data = { message: xhr.responseText || `HTTP ${xhr.status}` }; }
      if (xhr.status >= 200 && xhr.status < 300) resolve(data);
      else reject(new Error(data.message || `HTTP ${xhr.status}`));
    };
    xhr.onerror = () => reject(new Error("Connection failed during upload."));
    xhr.ontimeout = () => reject(new Error("Upload timed out."));
    xhr.send(form);
  });
}

async function installFirmware() {
  const file = elements.otaFile.files[0];
  if (!file) { elements.otaMessage.textContent = "Select firmware.bin first."; elements.otaMessage.className = "form-message error"; return; }
  if (!file.name.toLowerCase().endsWith(".bin")) { elements.otaMessage.textContent = "Only .bin firmware files are accepted."; elements.otaMessage.className = "form-message error"; return; }
  if (!window.confirm("Install this firmware now? Configuration and RF slots will be preserved.")) return;
  elements.otaUploadButton.disabled = true;
  elements.otaProgress.style.width = "0%";
  try {
    const result = await uploadFile("/api/system/ota", file, elements.otaProgress, elements.otaMessage);
    elements.otaProgress.style.width = "100%";
    elements.otaMessage.textContent = result.message || "Firmware installed. Restarting...";
    elements.otaMessage.className = "form-message success";
  } catch (error) {
    elements.otaMessage.textContent = error.message;
    elements.otaMessage.className = "form-message error";
    elements.otaUploadButton.disabled = false;
  }
}

async function restoreBackup() {
  const file = elements.backupFile.files[0];
  if (!file) { elements.backupMessage.textContent = "Select an .orfbackup file first."; elements.backupMessage.className = "form-message error"; return; }
  if (!window.confirm("Restore this backup? Current configuration and saved TX slots will be replaced.")) return;
  elements.backupRestoreButton.disabled = true;
  elements.backupProgress.style.width = "0%";
  try {
    const result = await uploadFile("/api/system/restore", file, elements.backupProgress, elements.backupMessage);
    elements.backupProgress.style.width = "100%";
    elements.backupMessage.textContent = result.message || "Backup restored. Restarting...";
    elements.backupMessage.className = "form-message success";
  } catch (error) {
    elements.backupMessage.textContent = error.message;
    elements.backupMessage.className = "form-message error";
    elements.backupRestoreButton.disabled = false;
  }
}

document.addEventListener("DOMContentLoaded", () => {
  document.querySelectorAll(".tab-button").forEach(button => button.addEventListener("click", () => { const page = button.dataset.page; if (page !== "rxslots" && rxLearnPollTimer) stopRxLearnPolling(); showPage(page); if (page === "settings") loadConfig(); if (page === "learn") loadLearnStatus(); if (page === "rflab") loadRfLabStatus(); if (page === "scan") loadRfScan(); if (page === "slots") loadSlots(); if (page === "rxslots") loadRxSlots(); if (page === "analyzer") loadAnalyzer(); }));
  elements.refreshStatusButton.addEventListener("click", loadStatus); elements.refreshAnalyzerButton.addEventListener("click", loadAnalyzer); elements.refreshSlotsButton.addEventListener("click", loadSlots); elements.refreshRxSlotsButton.addEventListener("click", loadRxSlots);
  elements.mqttEnabled.addEventListener("change", updateMqttFieldState); elements.settingsForm.addEventListener("submit", saveConfig);
  elements.learnStartButton.addEventListener("click", () => learnAction("/api/radio/learn/start")); elements.learnAcceptButton.addEventListener("click", () => learnAction("/api/radio/learn/accept")); elements.learnSaveButton.addEventListener("click", saveLearnToSlot);
  elements.rfLabStartButton.addEventListener("click", startRfLabCapture); elements.rfLabSaveButton.addEventListener("click", saveRfLabPreview); elements.rfLabCancelButton.addEventListener("click", cancelRfLabCapture);
  elements.scanStartButton.addEventListener("click", startRfScan); elements.scanCancelButton.addEventListener("click", cancelRfScan); elements.scanRefreshButton.addEventListener("click", loadRfScan);
  elements.slotSaveSelect.addEventListener("change", updateSlotSaveSelection); elements.slotSaveCancel.addEventListener("click", closeSlotSaveModal); elements.slotSaveConfirm.addEventListener("click", confirmSlotSave); elements.slotSaveModal.addEventListener("click", event => { if (event.target === elements.slotSaveModal) closeSlotSaveModal(); }); elements.learnTestSendButton.addEventListener("click", () => learnAction("/api/radio/learn/test-send")); elements.learnDiscardButton.addEventListener("click", () => learnAction("/api/radio/learn/discard"));
  elements.otaUploadButton.addEventListener("click", installFirmware); elements.backupRestoreButton.addEventListener("click", restoreBackup);
  updateMqttFieldState(); loadStatus(); loadRawFrame(); loadLearnStatus();
  window.setInterval(loadRadioStatus, 2000); window.setInterval(loadRfLabStatus, 1000); window.setInterval(() => { if (document.getElementById("page-analyzer").classList.contains("active")) loadAnalyzer(); if (document.getElementById("page-scan").classList.contains("active")) loadRfScan(); }, 1000); window.setInterval(loadRawFrame, 1000); elements.copyAnalyzerButton?.addEventListener("click", async () => { try { await navigator.clipboard.writeText(elements.analyzerBitstream.textContent); elements.copyAnalyzerButton.textContent = "Copied"; window.setTimeout(() => { elements.copyAnalyzerButton.textContent = "Copy report"; }, 1200); } catch { elements.copyAnalyzerButton.textContent = "Copy failed"; } });
window.setInterval(loadLearnStatus, 1000);
});
