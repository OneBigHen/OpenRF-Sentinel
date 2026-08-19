CREATE TABLE IF NOT EXISTS sessions (
  session_id TEXT PRIMARY KEY,
  kind TEXT NOT NULL,
  state TEXT NOT NULL,
  created_at TEXT NOT NULL,
  started_at TEXT,
  finished_at TEXT,
  backend TEXT,
  error TEXT,
  metadata_json TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS observations (
  observation_id INTEGER PRIMARY KEY AUTOINCREMENT,
  session_id TEXT NOT NULL,
  observed_at TEXT NOT NULL,
  source TEXT NOT NULL,
  kind TEXT NOT NULL,
  frequency_hz INTEGER,
  decoder TEXT,
  device_id TEXT,
  raw_json TEXT NOT NULL,
  normalized_json TEXT NOT NULL,
  created_at TEXT NOT NULL,
  FOREIGN KEY (session_id) REFERENCES sessions(session_id)
);

CREATE TABLE IF NOT EXISTS known_devices (
  device_id TEXT PRIMARY KEY,
  label TEXT NOT NULL,
  identity_json TEXT NOT NULL,
  expected_behavior TEXT,
  confirmed_at TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS fingerprints (
  fingerprint_hash TEXT PRIMARY KEY,
  features_json TEXT NOT NULL,
  first_seen TEXT NOT NULL,
  last_seen TEXT NOT NULL,
  observation_count INTEGER NOT NULL DEFAULT 0,
  known_device_id TEXT,
  FOREIGN KEY (known_device_id) REFERENCES known_devices(device_id)
);

CREATE TABLE IF NOT EXISTS evidence_artifacts (
  artifact_id TEXT PRIMARY KEY,
  session_id TEXT,
  path TEXT NOT NULL UNIQUE,
  artifact_type TEXT NOT NULL,
  size_bytes INTEGER NOT NULL,
  sha256 TEXT NOT NULL,
  capture_parameters_json TEXT NOT NULL,
  retention_class TEXT NOT NULL DEFAULT 'normal',
  created_at TEXT NOT NULL,
  FOREIGN KEY (session_id) REFERENCES sessions(session_id)
);

CREATE TABLE IF NOT EXISTS clusters (
  cluster_id TEXT PRIMARY KEY,
  fingerprint_hash TEXT NOT NULL,
  similarity REAL NOT NULL,
  evidence_ids_json TEXT NOT NULL,
  first_seen TEXT NOT NULL,
  last_seen TEXT NOT NULL,
  FOREIGN KEY (fingerprint_hash) REFERENCES fingerprints(fingerprint_hash)
);

CREATE TABLE IF NOT EXISTS interest_events (
  interest_id INTEGER PRIMARY KEY AUTOINCREMENT,
  cluster_id TEXT NOT NULL,
  score REAL NOT NULL,
  components_json TEXT NOT NULL,
  reasons_json TEXT NOT NULL,
  created_at TEXT NOT NULL,
  FOREIGN KEY (cluster_id) REFERENCES clusters(cluster_id)
);

CREATE TABLE IF NOT EXISTS ai_explanations (
  cache_key TEXT PRIMARY KEY,
  fingerprint_hash TEXT NOT NULL,
  response_json TEXT NOT NULL,
  authoritative INTEGER NOT NULL CHECK (authoritative = 0),
  created_at TEXT NOT NULL,
  FOREIGN KEY (fingerprint_hash) REFERENCES fingerprints(fingerprint_hash)
);

CREATE INDEX IF NOT EXISTS observations_session_idx ON observations(session_id, observed_at);
CREATE INDEX IF NOT EXISTS observations_frequency_idx ON observations(frequency_hz, observed_at);
CREATE INDEX IF NOT EXISTS artifacts_retention_idx ON evidence_artifacts(retention_class, created_at);
CREATE INDEX IF NOT EXISTS interest_created_idx ON interest_events(created_at);
