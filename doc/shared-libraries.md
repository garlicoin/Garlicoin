Shared libraries
================

bitcoinconsensus
----------------

Garlicoin Core retains the historical `bitcoinconsensus` library and symbol names inherited from upstream. The names are kept for source/API compatibility; in this repository the library verifies scripts using the Garlicoin Core consensus implementation.

The public C interface is defined in:

`src/script/bitcoinconsensus.h`

API version
-----------

`bitcoinconsensus_version()` returns the API version. The current header defines `BITCOINCONSENSUS_API_VER` as `2` in 0.18.7. The existing verification function signatures and legacy `VERIFY_ALL` mask are unchanged. Consumers requiring exactly API version 1 may need updating.

Script verification
-------------------

The library exposes two verification entry points:

- `bitcoinconsensus_verify_script(...)`
- `bitcoinconsensus_verify_script_with_amount(...)`

They return `1` when the selected transaction input correctly spends the supplied `scriptPubKey` under the requested verification flags, and `0` otherwise.

The amount-aware function is required when witness verification needs the previous output amount.

Verification flags
------------------

The current public header defines flags for:

- P2SH;
- strict DER signatures;
- NULLDUMMY;
- CHECKLOCKTIMEVERIFY;
- CHECKSEQUENCEVERIFY;
- witness validation;
- the combined legacy `VERIFY_ALL` set (pre-PQ semantics);
- experimental `VERIFY_MLDSA65` and `VERIFY_MLDSA65_MAINNET` flags and the corresponding combined `VERIFY_ALL_MLDSA65` and `VERIFY_ALL_MLDSA65_MAINNET` masks.

ML-DSA-65 requires P2SH, witness verification and the amount-aware entry point. The MAINNET flag selects the distinct signature domain and requires MLDSA65. These flags do not activate network rules. Callers must supply the actual previous-output script and amount and select flags from the chain's activation state. Mainnet and testnet PQ rules are disabled in 0.18.7.

Errors
------

The error enum distinguishes successful parameter handling from transaction-index, transaction-size, deserialization, missing-amount, invalid-flag, internal backend and invalid-argument errors. A return value of zero can indicate an invalid script or an API/backend error; inspect the error output to distinguish them. Input-script verification is not full transaction or block validation.

Source of truth
---------------

Do not rely on a copied list of numeric flag values or API details from older Bitcoin/Litecoin documentation. For integrations, use the current `src/script/bitcoinconsensus.h` in the exact Garlicoin Core release being linked.
