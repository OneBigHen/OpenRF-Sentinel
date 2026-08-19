"""Console entrypoint for ``python3 -m sdr_companion``."""

from __future__ import annotations

import signal

try:
    from .config import AppConfig
    from .http_api import create_server
    from .service import ScanService
except ImportError:  # pragma: no cover - package execution uses relative imports.
    from config import AppConfig  # type: ignore
    from http_api import create_server  # type: ignore
    from service import ScanService  # type: ignore


def main() -> int:
    service = ScanService(AppConfig.from_env())
    server = create_server(service)

    def stop(_signum: int, _frame: object) -> None:
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    try:
        server.serve_forever(poll_interval=0.5)
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
        service.stop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
