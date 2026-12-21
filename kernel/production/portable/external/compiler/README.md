# Independent Kernel Production 19 — independent compiler root construction candidate

This operational source candidate connects the already qualified external package
projector to the established GCC 16.2.1 (20261212) construction. It is not a new
Nocturne OS implementation or a replacement for the CMake/Ninja production graph.
It consumes the exact previously qualified projection contract directory, an
identity-verified bootstrap root, its separately verified external production root,
and the pinned unmodified external GCC snapshot archive. Neither an earlier GCC
build nor installed host compiler or historical execution logs are required.

## Inputs and operation

Use an unprivileged compatible x86-64 Linux build host with the documented host
utilities and non-setuid root-owned Bubblewrap. Source and output are private,
disk-backed and owner controlled. The full external root and new output parent
must support same-filesystem reflinks. The build admission limit matches the
historical 8 GiB free-space, 4 GiB available-memory minimum and at-most-11-job
policy; it is not a guarantee of sufficient resources on every host or a claim
of optimal parallelism. Obtain and verify the exact GCC source archive:

- `gcc-16-20261212.tar.xz`, 99,565,816 bytes
- SHA-256 `74c68b3e40e6db58a35e7b595b1814de48aa91fb64225fa50865d344afdb99b3`
- Candidate source location: `https://gcc.gnu.org/pub/gcc/snapshots/16-20261212/gcc-16-20261212.tar.xz`

Source obtainability is not established by this record. Verify this recipe
archive's externally supplied hash and internal SHA256SUMS. Provide the exact
external projection contract and roots from the two-phase projection operation.
Use new absolute output storage with no overlap with input trees. For a fresh
output:

```
bash produce-compiler-root.sh --authorize-compiler-root-construction PROJECTION_CONTRACT_DIR BOOTSTRAP_ROOT EXTERNAL_ROOT GCC_SOURCE_ARCHIVE NEW_OUTPUT
```

The two namespace drivers are byte-for-byte the historically executed GCC and
libatomic construction drivers. The initial namespace builds the upstream
compiler and libgcc with the original configure arguments, environment, targets
and staging paths. The subsequent namespace uses the same new GCC build directory
and a separate atomic staging directory, as in the original successful extension.
The exact 800-file GCC installation and four-file libatomic installation are
checked before combination. A reflink copy of the verified external root receives
only the freshly constructed compiler/runtime contribution and the two recorded
transport aliases. All 8,722 regular-file paths, 9,476 total topology entries,
permissions, ownership, link targets and hardlink groups must match the original
sealed root. The output comparison does not imply that the full transport archive
bytes or metadata outside the specified root contract are identical.

Any discrepancy stops the operation; preserve the real source/build/staging/root
and evidence for reconciliation, rather than substituting previous outputs or
re-running blindly. Original and new bootstrap/external roots remain unchanged.
Logs and diagnostics are retained; source-origin licensing, prior compiler
warnings, full tool equivalence, fresh-host obtainability, current installed
compiler runtime qualification, Nocturne runtime and formal acceptance remain open.
No private key, Nocturne kernel/userspace compilation, host package installation,
network acquisition, publication, Git mutation, promotion or VM execution is
part of this operation. New toolchain outputs must undergo actual required
production/execution verification; matching hashes do not waive that obligation.
