#!/usr/bin/env bash
set -euo pipefail
out="$1"
mkdir -p "$out"
key_rev=65370b861b96efd30dfe0daae607bde26a78a5c8
sig_rev=c719d09ba78c58c8a2083f0967c23fafb2e088bc
root=https://raw.githubusercontent.com/usnistgov/ACVP-Server
for mode in keyGen sigGen sigVer; do
    rev="$sig_rev"
    if [[ "$mode" == keyGen ]]; then rev="$key_rev"; fi
    curl --fail --location --retry 3 "$root/$rev/gen-val/json-files/ML-DSA-$mode-FIPS204/internalProjection.json" -o "$out/$mode.json"
done
python3 test/pq/prepare_keygen_vectors.py "$out/keyGen.json" "$out/keygen.txt"
python3 test/pq/prepare_signature_vectors.py "$out/sigGen.json" "$out/sigVer.json" "$out/siggen.txt" "$out/sigver.txt"
