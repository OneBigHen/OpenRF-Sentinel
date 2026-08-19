"""Validate the checked-in OpenRF JSON contracts with the Python stdlib."""

from __future__ import annotations

import json
import math
import sys
from pathlib import Path
from typing import Any, Mapping


ROOT = Path(__file__).resolve().parents[1]
SCHEMA_DIR = ROOT / "schemas"


class SchemaError(ValueError):
    pass


def _type_matches(value: Any, expected: str) -> bool:
    if expected == "null":
        return value is None
    if expected == "boolean":
        return isinstance(value, bool)
    if expected == "integer":
        return isinstance(value, int) and not isinstance(value, bool)
    if expected == "number":
        return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(float(value))
    if expected == "string":
        return isinstance(value, str)
    if expected == "array":
        return isinstance(value, list)
    if expected == "object":
        return isinstance(value, dict)
    raise SchemaError(f"unsupported JSON schema type: {expected}")


def validate(value: Any, schema: Mapping[str, Any], path: str = "$") -> None:
    expected = schema.get("type")
    if expected is not None:
        types = expected if isinstance(expected, list) else [expected]
        if not any(_type_matches(value, item) for item in types):
            raise SchemaError(f"{path}: expected {types}")
    if "const" in schema and value != schema["const"]:
        raise SchemaError(f"{path}: expected const {schema['const']!r}")
    if "enum" in schema and value not in schema["enum"]:
        raise SchemaError(f"{path}: value is outside enum")
    if isinstance(value, str):
        if len(value) < schema.get("minLength", 0):
            raise SchemaError(f"{path}: string is too short")
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        if "minimum" in schema and value < schema["minimum"]:
            raise SchemaError(f"{path}: value is below minimum")
        if "maximum" in schema and value > schema["maximum"]:
            raise SchemaError(f"{path}: value is above maximum")
    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            raise SchemaError(f"{path}: array is too short")
        item_schema = schema.get("items")
        if item_schema is not None:
            for index, item in enumerate(value):
                validate(item, item_schema, f"{path}[{index}]")
    if isinstance(value, dict):
        for key in schema.get("required", []):
            if key not in value:
                raise SchemaError(f"{path}: missing required field {key}")
        properties = schema.get("properties", {})
        if schema.get("additionalProperties") is False:
            unknown = set(value) - set(properties)
            if unknown:
                raise SchemaError(f"{path}: unsupported fields {sorted(unknown)}")
        for key, item in value.items():
            if key in properties:
                validate(item, properties[key], f"{path}.{key}")


def _load(name: str) -> dict[str, Any]:
    path = SCHEMA_DIR / name
    value = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(value, dict) or value.get("type") != "object":
        raise SchemaError(f"{path}: schema must be an object schema")
    return value


def main() -> int:
    schemas = {
        name: _load(name)
        for name in (
            "ai_explanation.schema.json",
            "explorer_observation.schema.json",
            "security_observation.schema.json",
        )
    }
    samples = {
        "ai_explanation.schema.json": {
            "schema_version": 1,
            "summary": "Passive evidence warrants manual review.",
            "confidence": 0.5,
            "evidence_ids": ["1"],
            "recommended_action": "manual_review",
            "authoritative": False,
        },
        "explorer_observation.schema.json": {
            "schema_version": 1,
            "source": "rtl_433",
            "observed_at": "2026-08-11T00:00:00Z",
            "frequency_hz": 345000000,
            "classification": "unknown",
            "evidence_ids": ["1"],
        },
        "security_observation.schema.json": {
            "schema_version": 1,
            "source": "sentinel",
            "protocol": "2gig",
            "device_id": "1A2B3",
            "observed_at": "2026-08-11T00:00:00Z",
            "integrity_valid": True,
            "contact_state": "unknown",
        },
    }
    for name, schema in schemas.items():
        validate(samples[name], schema, name)

    sys.path.insert(0, str(ROOT / "host"))
    from sdr_companion.ai import validate_explanation  # noqa: PLC0415

    normalized = validate_explanation(samples["ai_explanation.schema.json"], [1])
    validate(normalized, schemas["ai_explanation.schema.json"], "ai implementation")
    print(f"validated {len(schemas)} OpenRF schemas and AI implementation contract")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
