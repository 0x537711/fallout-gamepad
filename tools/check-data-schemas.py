#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Validate data files against the JSON Schemas in data/schema/.

Usage: check-data-schemas.py DATA_DIR SCHEMA_NAME:GLOB [SCHEMA_NAME:GLOB ...]
  e.g. check-data-schemas.py data tunables:tunables.json preset:presets/*.json

Every glob must match at least one file. Exits 77 (ctest SKIP) when the jsonschema module is
not installed, 1 on any validation error.
"""
import glob
import json
import os
import sys

try:
    import jsonschema
except ImportError:
    print("jsonschema not installed; skipping")
    sys.exit(77)


def make_validator(schemas, schema):
    cls = jsonschema.validators.validator_for(schema)
    try:
        from referencing import Registry, Resource

        registry = Registry().with_resources(
            (s["$id"], Resource.from_contents(s)) for s in schemas.values() if "$id" in s
        )
        return cls(schema, registry=registry)
    except ImportError:  # jsonschema < 4.18
        store = {s["$id"]: s for s in schemas.values() if "$id" in s}
        resolver = jsonschema.RefResolver.from_schema(schema, store=store)
        return cls(schema, resolver=resolver)


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    data = argv[1]
    schemas = {}
    for path in glob.glob(os.path.join(data, "schema", "*.schema.json")):
        with open(path, encoding="utf-8") as f:
            schemas[os.path.basename(path)[: -len(".schema.json")]] = json.load(f)
    errors = 0
    for spec in argv[2:]:
        name, pattern = spec.split(":", 1)
        if name not in schemas:
            print(f"no schema data/schema/{name}.schema.json")
            errors += 1
            continue
        jsonschema.validators.validator_for(schemas[name]).check_schema(schemas[name])
        validator = make_validator(schemas, schemas[name])
        files = sorted(glob.glob(os.path.join(data, pattern)))
        if not files:
            print(f"{spec}: no files match")
            errors += 1
        for path in files:
            with open(path, encoding="utf-8") as f:
                doc = json.load(f)
            for err in sorted(validator.iter_errors(doc), key=lambda e: list(e.absolute_path)):
                where = "$" + "".join(
                    f"[{p}]" if isinstance(p, int) else f'["{p}"]' for p in err.absolute_path
                )
                print(f"{path}: {where}: {err.message}")
                errors += 1
            if name == "preset":
                stem = os.path.basename(path)[: -len(".json")]
                if doc.get("name") != stem:
                    print(f"{path}: $.name: must be the file name '{stem}'")
                    errors += 1
    print(f"check-data-schemas: {errors} error(s)")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
