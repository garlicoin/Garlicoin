Dependencies
============

Garlicoin Core can be built against suitable system libraries or with the repository's deterministic `depends` system. For maintained CI and release builds, the recipes under `depends/packages/` are the source of truth.

Current maintenance baseline
----------------------------

The dependencies most important to the current 0.18.x maintenance line are:

| Dependency | Pinned version | Purpose |
| --- | ---: | --- |
| Qt | 5.15.19 | GUI toolkit |
| OpenSSL | 3.5.10 | Cryptographic/TLS support |
| Berkeley DB | 4.8.30.NC | Existing wallet compatibility |

The exact package set is assembled by `depends/packages/packages.mk`. Individual versions, source URLs, hashes, patches, and platform-specific configuration live in the corresponding package recipes, for example:

- `depends/packages/qt.mk`
- `depends/packages/openssl.mk`
- `depends/packages/bdb.mk`
- `depends/packages/boost.mk`
- `depends/packages/libevent.mk`
- `depends/packages/zeromq.mk`

Why this document does not duplicate every pin
----------------------------------------------

The dependency tree contains many transitive and GUI-specific packages. A copied table of every version quickly becomes stale after maintenance work. Check the package recipe when an exact version matters.

Compatibility notes
-------------------

- Berkeley DB 4.8 is intentionally retained for compatibility with existing Garlicoin wallet databases.
- Qt 5.15.19 is the maintained Qt 5 GUI baseline for this fork.
- OpenSSL 3.5.10 replaces the historical OpenSSL 1.0.1k dependency in maintained builds.
- OpenSSL 3.5 or later is required even with PQ activation disabled. The library must implement the Garlicoin ML-DSA-65 negative-verdict contract (see `depends/patches/openssl/mldsa-negative-verdict.patch`). Stock OpenSSL 3.5 alone is not sufficient. The pinned `depends` build supplies both the version and the patch.
- `configure` checks the selected OpenSSL headers and links the production ML-DSA implementation. Native builds also run its known-answer verification self-test. Cross-builds cannot run this target executable during configuration; use the pinned dependencies and run the ML-DSA tests on the target before deployment. The existing activation-gated node startup self-test remains in place.
- Dependency modernization must not be assumed to permit consensus, network, address-format, or wallet-format changes.
- A successful build against an arbitrary system library version does not make that version part of the supported release baseline.

Optional package groups
-----------------------

The `depends` system conditionally adds package groups for features such as:

- Qt GUI support;
- wallet support;
- UPnP;
- ZeroMQ;
- platform-specific packaging and GUI dependencies.

See `depends/packages/packages.mk` for the current grouping rather than relying on historical Bitcoin/Litecoin dependency lists.

Building
--------

For platform-specific commands, see:

- [Unix](build-unix.md)
- [Windows x86_64](build-windows.md)
- [macOS Intel x86_64 and Apple Silicon ARM64](build-osx.md)
- [Ubuntu toolchain validation](ubuntu-toolchain.md)

For deterministic build-system details, see [`depends/README.md`](../depends/README.md).
