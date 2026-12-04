#!/usr/bin/env python3
"""Extract ML-DSA-65 key generation cases from the pinned NIST ACVP corpus."""
import hashlib
import json
import sys

with open(sys.argv[1], encoding="utf-8") as source:
    data = json.load(source)
assert (data["algorithm"], data["mode"], data["revision"]) == ("ML-DSA", "keyGen", "FIPS204")
groups = [g for g in data["testGroups"] if g["parameterSet"] == "ML-DSA-65"]
assert groups
count = 0
with open(sys.argv[2], "w", encoding="ascii") as output:
    for group in groups:
        for case in group["tests"]:
            seed, pk, sk = (bytes.fromhex(case[k]) for k in ("seed", "pk", "sk"))
            assert (len(seed), len(pk), len(sk)) == (32, 1952, 4032)
            print(case["tcId"], seed.hex(), pk.hex(), sk.hex(),
                  hashlib.sha256(pk).hexdigest(), file=output)
            count += 1
assert count > 0
print("Prepared", count, "NIST ML-DSA-65 vectors")
