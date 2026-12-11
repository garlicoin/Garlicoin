Garlicoin Core release process
==============================

This document describes the maintained release process for the Garlicoin Core 0.18.x line in this repository.

Release principles
------------------

Maintenance releases should remain narrowly scoped. They must not intentionally change Garlicoin consensus, proof of work, network identity, address formats, existing blockchain/datadir compatibility, or the Berkeley DB 4.8 wallet format unless such a change is explicitly planned and reviewed as a separate project.

The repository's maintained release path is GitHub Actions based. Historical Gitian instructions and the old Linux-to-Darwin cross-build are not the current release procedure.

Prepare the release
-------------------

1. Set `configure.ac` to the intended base version `X.Y.Z` and keep `_CLIENT_VERSION_BUILD` at `0`. Release-candidate suffixes are supplied by the Git tag rather than by changing the base package version to `-rcN`.
2. Add or update `doc/release-notes-X.Y.Z.md` with the user-visible changes, compatibility statement, supported platforms, dependency baseline, and any release-candidate testing requests.
3. Update the root `README.md` when the new release becomes the maintained public version.
4. Keep dependency changes, build-system changes, and unrelated code changes out of the release-preparation commit unless they are part of the release itself.
5. For a release candidate, the release label is `vX.Y.Z-rcN`. For the stable release, it is `vX.Y.Z`.

Validation before publication
-----------------------------

All relevant pull-request and branch checks should be green before requesting publication. The maintained release set currently validates at least:

- Linux x86_64 build and tests;
- native Linux ARM64 build and smoke tests;
- Windows x86_64 MinGW build;
- native macOS Intel x86_64 build;
- native macOS Apple Silicon ARM64 build;
- wallet compatibility and smoke coverage, including Intel → ARM64 → Intel BDB 4.8 wallet interchange;
- all six exact-tag Post-Quantum Research CI jobs (Linux x86_64/ARM64, macOS Intel/ARM64, Windows cross-build and native Windows runtime);
- cross-platform release packaging through `.github/workflows/release-validation-ci.yml`.

The release-validation workflow builds the pinned `depends` stack and checks release artifacts for the expected target format. The macOS jobs additionally verify Mach-O architecture, deployment target, dynamic linkage, app packaging, and DMG contents. Apple Silicon validation also covers the dedicated ARM64 package and the wallet interchange checks defined by the current workflow.

A successful run on the final `master` commit is useful pre-publication evidence, but it does not replace the exact-tag release validation and PQ regression publication gates. The publisher dispatches both workflows by default or accepts matching existing workflow_dispatch run IDs through its manual inputs.

Request a release
-----------------

The normal release request is a branch creation event.

Create a branch named exactly:

```text
release/vX.Y.Z-rcN
```

for a release candidate, or:

```text
release/vX.Y.Z
```

for a stable release. The branch must point at the exact commit intended for publication.

For example:

```sh
git fetch origin
git branch release/v0.18.5-rc2 <validated-commit>
git push origin release/v0.18.5-rc2
```

Creating that branch triggers `.github/workflows/tagged-release.yml`. The publisher removes the `release/` prefix, validates the version metadata, and then creates or verifies the corresponding `vX.Y.Z[-rcN]` tag on the same commit.

Do not create a separate release tag manually during the normal branch-triggered path. If a tag of the requested name already exists, the publisher requires it to resolve to the exact same commit and fails rather than silently moving it.

Release tags and build metadata
-------------------------------

The normal publisher creates the release tag directly as a Git ref. This is a lightweight tag.

`share/genbuild.sh` uses `git describe --tags --abbrev=0`, so both lightweight and annotated tags are recognized for build metadata. On an exact tagged and clean commit, an RC binary must therefore report the exact `vX.Y.Z-rcN` release label.

Do not move or recreate a public release tag after artifacts have been distributed. If a publication attempt fails before a GitHub Release exists, diagnose the failure first. Any deliberate tag cleanup or recreation should happen before public artifacts are published and should preserve a clear audit trail.

The `workflow_dispatch` entry point in `tagged-release.yml` is intended for an existing release tag. It still runs the same exact-tag validation and publication checks; it is not a bypass around the release gate.

Exact-tag validation and publication
------------------------------------

After the release request is accepted, `.github/workflows/tagged-release.yml`:

1. validates the requested release label and the `configure.ac` base version;
2. creates or verifies the exact release tag on the requested commit;
3. selects or dispatches `.github/workflows/release-validation-ci.yml` and `.github/workflows/post-quantum-ci.yml` using that exact tag and commit;
4. waits for both runs to complete successfully;
5. downloads the Linux x86_64/ARM64, Windows, macOS Intel and macOS ARM64 artifacts;
6. verifies the ARM64 checksums and assembles the public asset names;
7. generates a combined `SHA256SUMS` manifest;
8. extracts the packaged Linux daemon and verifies its reported version against the requested release label;
9. rechecks the identity, successful conclusions, attempt numbers, all six required PQ jobs and remote tag commit;
10. creates or updates the GitHub Release.

Retrying a failed publication
-----------------------------

When a hosted runner or packaging job fails, retain the exact tag and retry the failed validation jobs after the run has finished, as long as required artifacts are available. The release workflow retains isolated, unfunded regtest wallet fixtures for three days and permits artifact replacement on reruns. ARM64 DMG detach uses five bounded attempts and preserves test failures. A transient DMG creation failure may still require a job retry. If fixtures or required package artifacts expire, rerun their producers and dependent jobs. Ensure the final attempt contains every required successful PQ job; if not, rerun the full PQ workflow.

Once both exact-tag runs pass, use the publisher's **Run workflow** form with `release_tag`, `validation_run_id` and `pq_run_id` rather than rerunning the original branch-create publisher (which would dispatch new validations). Both reused runs must be workflow_dispatch runs for the same repository, tag and SHA. Confirm all eight release jobs and all six PQ jobs passed; skipped required jobs are not acceptable. Do not move a published tag.

For a release candidate, the binary-version check requires an exact match such as:

```text
Garlicoin Core Daemon version v0.18.5-rc2
```

A commit-suffix fallback is not accepted for an RC.

Release artifacts
-----------------

The maintained release workflow currently produces:

- Linux x86_64 archive;
- Linux ARM64 archive;
- source archive;
- Windows x86_64 ZIP;
- Windows x86_64 NSIS installer;
- macOS Intel x86_64 archive;
- macOS Intel x86_64 DMG;
- macOS Apple Silicon ARM64 archive;
- macOS Apple Silicon ARM64 DMG;
- a combined `SHA256SUMS` manifest for the published files.

Before treating publication as complete, verify that every expected file exists, filenames contain the intended release label, checksums are present, and the packaged binaries report the intended version. Do not attach temporary CI logs, dependency caches, or intermediate build products to the public release.

Release candidates
------------------

For a release candidate:

- publish it as a GitHub pre-release;
- keep the stable release designation on the previous stable version;
- use the RC to collect any required real-hardware or community validation before promotion to the final release.

The published `v0.18.5-rc2` release is an example of the maintained path: the `release/v0.18.5-rc2` request targeted the final source commit, the publisher created/verified the exact tag, exact-tag release validation passed, the packaged RC version was verified, and the pre-release assets were published.

Stable releases
---------------

For a stable release:

- create `release/vX.Y.Z` only after the final release commit is ready;
- allow the publisher to create/verify `vX.Y.Z` and run the same exact-tag validation gate;
- use `Garlicoin Core X.Y.Z - GRLC.eu Maintenance Release` as the maintained release title;
- verify the release page, download links, asset names, checksums, and reported binary versions after publication.

The published [v0.18.7 stable release](https://github.com/garlicoin/Garlicoin/releases/tag/v0.18.7) is the current reference example. Commit `5962e4d45a0a53f3c29ed3a7f7457fcde10149b5` passed [Release Validation run 48264880772](https://github.com/garlicoin/Garlicoin/actions/runs/48264880772) (attempt 9, eight jobs) and [PQ run 48264905612](https://github.com/garlicoin/Garlicoin/actions/runs/48264905612) (attempt 2, six jobs). The manual [Tagged Release Publisher run 48721776572](https://github.com/garlicoin/Garlicoin/actions/runs/48721776572) reused both runs and published the stable release on 11 December 2026.

After publication
-----------------

- Confirm `doc/README.md` and the root `README.md` point to the current stable release and correct downloads.
- Keep version-specific release notes in `doc/` as the durable repository record.
- Keep the successful exact-tag validation and publishing runs long enough to provide a clear release audit trail.
- Record any release-specific regression or follow-up work as a separate issue or maintenance change rather than silently altering an already published artifact.
- Regenerate committed command man pages from the release binaries before the final stable release when their embedded version/help text is stale.

Legacy build paths
------------------

The old Gitian release process and Linux-to-Darwin cross-build are not maintained for the current Qt 5.15/OpenSSL 3.5 line. The supported macOS release paths are native Intel x86_64 and native Apple Silicon ARM64 through `.github/workflows/release-validation-ci.yml`.
