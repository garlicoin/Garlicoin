#!/usr/bin/env python3
"""Select external pure ML-DSA-65 ACVP deterministic sigGen and sigVer cases."""
import json
import sys
from pathlib import Path

def read(path, mode):
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    assert (data["algorithm"], data["mode"], data["revision"]) == ("ML-DSA", mode, "FIPS204")
    for group in data["testGroups"]:
        if (group["parameterSet"] != "ML-DSA-65"
                or group.get("signatureInterface") != "external"
                or group.get("preHash") != "pure"
                or group.get("externalMu", False)):
            continue
        if mode == "sigGen" and not group.get("deterministic"):
            continue
        for case in group["tests"]:
            assert not case.get("deferred", False)
            yield case

def hx(case, field, size=None):
    value = bytes.fromhex(case[field])
    if size is not None:
        assert len(value) == size, (field, len(value))
    return value.hex() or "-"

gen = list(read(sys.argv[1], "sigGen"))
ver = list(read(sys.argv[2], "sigVer"))
assert gen and ver and any(c["testPassed"] for c in ver) and any(not c["testPassed"] for c in ver)
with open(sys.argv[3], "w", encoding="ascii") as out:
    for c in gen:
        ctx = hx(c, "context")
        assert len(bytes.fromhex(c["context"])) <= 255
        print(c["tcId"], hx(c, "pk", 1952), hx(c, "sk", 4032),
              hx(c, "message"), ctx, hx(c, "signature", 3309), file=out)
with open(sys.argv[4], "w", encoding="ascii") as out:
    for c in ver:
        print(c["tcId"], int(c["testPassed"]), hx(c, "pk"),
              hx(c, "message"), hx(c, "context"), hx(c, "signature"), file=out)
print("Prepared", len(gen), "deterministic sigGen and", len(ver), "sigVer cases")
