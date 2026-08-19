"""Bounded local chaos checks for Explorer recovery and trust boundaries."""

from __future__ import annotations

import json
import sys
import tempfile
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "host"))

from sdr_companion.ai import AIValidationError, validate_explanation  # noqa: E402
from sdr_companion.db import ExplorerDatabase  # noqa: E402
from sdr_companion.evidence import EvidenceRecord  # noqa: E402
from sdr_companion.scheduler import DiscoveryScheduler  # noqa: E402


def main() -> int:
    with tempfile.TemporaryDirectory(prefix="openrf-chaos-") as temporary:
        database = ExplorerDatabase(Path(temporary) / "catalog.sqlite3")
        errors: list[Exception] = []

        def writer(worker: int) -> None:
            try:
                for index in range(20):
                    database.add_observation(EvidenceRecord(
                        session_id=f"chaos-{worker}",
                        observed_at="2026-08-11T00:00:00Z",
                        source="chaos",
                        kind="spectrum_sample",
                        data={"worker": worker, "index": index},
                        frequency_hz=345000000,
                    ))
            except Exception as exc:  # pragma: no cover - command failure detail
                errors.append(exc)

        threads = [threading.Thread(target=writer, args=(worker,)) for worker in range(5)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        assert not errors, errors
        assert database.health()["observations"] == 100

        unsafe = {
            "authoritative": True,
            "evidence_ids": [1],
            "summary": "unsafe",
            "confidence": 1,
            "recommended_action": "transmit",
        }
        try:
            validate_explanation(unsafe, [1])
        except AIValidationError:
            pass
        else:
            raise AssertionError("unsafe AI output crossed the validation boundary")

        calls = []
        scheduler = DiscoveryScheduler(
            lambda payload: (_ for _ in ()).throw(RuntimeError("backend reset")),
            database.health,
            (345000000,),
            interval_seconds=60,
        )
        scheduler.start()
        for _ in range(3):
            scheduler.run_once()
        scheduler.stop()
        calls.append(scheduler.status())
        assert calls[0]["skipped"] >= 3
        assert calls[0]["sentinel_calls"] == 0
        database.close()

    print(json.dumps({
        "concurrent_observations": 100,
        "unsafe_ai_responses_rejected": True,
        "scheduler_failures_recovered": calls[0]["skipped"],
        "sentinel_calls": 0,
    }, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
