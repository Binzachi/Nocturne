# Historical portable kernel production — Increment 19 checkpoint

This document records the 2026-12-20 checkpoint at source revision `02e93bf982a3664929204f3703f4214678c09a98` and its preceding accepted transport. Its stated source identities, interface, qualifications and outstanding determinations are historical. The current source workflow is documented in [Integrated production](INTEGRATED-PRODUCTION.md). `recipe-mapping.tsv` is the historical mapping to that earlier revision, not a current verification manifest. The current producer uses `contracts/distribution-layout.tsv` and the externally supplied complete source manifest. The original transport, source and private evidence remain preserved; no historical status or hash is silently rewritten.

Status: owner-approved demonstrated scope, 2026-12-20. Formal project-wide
acceptance, deployment, publication and stable-branch promotion are not established.
This is a development checkpoint, not a released or installable operating system.

## Demonstrated production

The private transport archive contains the independently constructed GCC
16.2.1 (20261212), matching libgcc and libatomic, authenticated external
production tools, the private sysroot and the actual CMake/Ninja recipe.
The sealed launcher reconstructed maintained Linux 7.3.9 from verified
pristine source and produced the configured kernel and 5,859 unsigned modules
without prior build outputs or an installed host compiler. All ten production
stages completed, comprising 45,055 operations; 23,493 selected artifacts
matched exactly. All ten incremental no-op checks passed. The fresh run used
17.08 GiB allocated build storage. The transported signing launcher separately
produced 5,879 payload files, including 5,859 signed modules. All 5,859
stripped bodies and CMS non-signature fingerprints matched and all new
signatures verified. The 14 module indexes and 20 non-module payload files
matched. ECDSA signature bytes and dependent lengths differ independently.

The owner operated the permanent validation VM using verified optical delivery.
The console showed the intended release and GNU build ID, original PID 1 and
command environment, signature enforcement enabled, a live signed loop module,
block-device major 7, zero taint, UID/GID 65534, no supplementary groups,
zero permitted/effective capabilities in the inspected command process and
NoNewPrivs enabled. The native launcher returned zero and reported selected
post-preservation and media readback matches. This is selected positive runtime
evidence; it is not comprehensive functional validation or proof of all VM
persistent state being unchanged.

## Exact identities

| Artifact | SHA-256 |
|---|---|
| Transport archive (216451372 bytes) | `25e0ae6ee84c368a76606561c317a9ca77a57d054ac0016fa3235758d8bc990d` |
| Transport file manifest | `b7353d974f61d88510e2c6895fab7fb970c64bb31bae0ca3d10ea723354b2b78` |
| Transport topology manifest | `bee8f276aa6dad777400cba0d5c3b3e68139c889ee5d4990f9f88df2f1c89fb2` |
| 147-file recipe manifest | `d9fe70bd128e9c46604e778e473c04f961086c7be0aba52ec6e19ca70c99c430` |
| Exact selected clean-output manifest | `ec104cba0f2492525962cc0a1f7d85a6175c876fce8b41b2ced17c2b3d48cce6` |
| Kernel image | `9b4dcc6929567758c0b8711a0ea564e6787866a19d48cc9ef05b8c526c37a8b2` |
| Unsigned modules manifest | `18853c2a3dda86d0d1d9f718682d9b47d6c359a5bc984bc2258c6e6f3976f1db` |
| Module metadata-object manifest | `3e8ba95319ac09249c08c8e8022dd4c86769189cb1b1849199b7ae399cc6226c` |
| Transported signed payload manifest | `252135695ff2843ac1b4fa07e8b79472680a09eb53e0155058df3733546da124` |
| Public certificate PEM | `662b912c1545ba8824fe4c0fd5b4aa6695ca3906e99d7ce93667b33171bd0b6e` |
| Public certificate DER | `3865dfdeceb22762efba4e6a0c3068c59e86900b9f7de9237c4b7e4b19e43a70` |
| Signed loop module (compressed) | `4072bf7533033c3c6a261f3dade609234dd2cbfbf69068c159cd98882e49ebde` |
| Validation initial filesystem | `137b22014749fb8552375c6b9d3d5f83398467410243659154a4f010e4aba54f` |
| Validation optical media | `b44357aa0b9611da72f6a946a7b28305b242217309277bb61e57c9cd71b63c4b` |

Kernel release: `7.3.9-nocturne-r28-c23-i01`. GNU build ID:
`3192c8d5ce795a38c23be7d0325bae1aeac64b40`.

The original private evidence remains outside the repository. Exact archive
identities, respectively for assembly, clean reproduction, signed reproduction
and runtime observation:

- `71cb5a6da93ea56e6eb3ecc5d1fd69ddf6f6e4212a1fd5dfb8b07d639c0ddc62` — Nocturne-Portable-Distribution-Evidence.tar.zst
- `2f96947a8779a846fa4151c15f132e7cd8731bc5244c971bb263b677965f5ad1` — Nocturne-Portable-Clean-Reproduction-Evidence.tar.zst
- `5f9c05925c58eeaa64bf016032abca48d769476936fffc3a26ee7d50739281eb` — Nocturne-Portable-Signed-Reproduction-Evidence.tar.zst
- `b6832413a5a4a6268dc4c70ff9fa4770446338898692094b2bfa608f53e0d4c5` — Nocturne-Transported-Module-Observation-Evidence.tar.zst

## Source and transport contract

`recipe-mapping.tsv` binds the exact qualified transport identities to the
proposed canonical source identities. The two operational driver guard
corrections are distinct source candidates with the targeted qualification
recorded below; all other mapped recipe/finalization/launcher identities
remain unchanged. The original sealed
archive is preserved, not silently re-sealed with changed drivers. The four
shell files are operational interfaces to the private toolchain and CMake/Ninja
production graph, not original Nocturne operating-system implementations.
They are used in the extracted distribution layout, not directly from this
repository directory. No duplicate copy of the full recipe is necessary.
The corrected Kconfig overlay is applied after the established five Kconfig
transformations, preserving the original patch series and its recorded inputs.
The approved configuration remains unchanged. The private configuration
metadata has distinct compiler/source-path bindings, already reconciled.

Preserve the exact transport archive privately. Verify its externally recorded
SHA-256 before extracting to a new owner-controlled directory. The proven host
contract is x86-64 Linux, unprivileged non-setuid Bubblewrap with required
namespaces, Bash/basic GNU filesystem and manifest utilities, and a filesystem
supporting the required same-filesystem reflinks. Use a verified pristine Linux
7.3.9 tree and a new empty output destination on the same filesystem. From the
verified extracted archive, use the following separate owner-authorized steps:

```sh
bash produce-unsigned.sh --verify-only /absolute/new-verification-dir
bash produce-unsigned.sh --authorize-clean-unsigned-production /absolute/pristine-linux-7.3.9 /absolute/new-unsigned-run
bash finalize-signed.sh --authorize-signed-production /absolute/new-unsigned-run /absolute/owner-controlled-matching-key /absolute/new-signed-run
```

The matching private key is external and not distributed. The currently
qualified profile pins the established public certificate; producing a kernel
for a different signing identity requires a separately verified trust-input
contract. That generalized signing profile is not established. No previous
kernel artifacts, reference outputs, existing project checkout or installed host compiler are
required by the sealed producer. These claims are demonstrated on the current
compatible physical host only, not an independently tested second host.

## External input provenance and restrictions

The 70 authenticated package archive and detached-signature identities are in
`packages.tsv`. URLs are candidate retrieval locations, not a claim of current
availability. The compiler source is GCC snapshot 16-20261212, revision
`30b302241cd989966b7bfedaa134472552d5b60a`, archive SHA-256
`74c68b3e40e6db58a35e7b595b1814de48aa91fb64225fa50865d344afdb99b3`.
Source URL: https://gcc.gnu.org/pub/gcc/snapshots/16-20261212/gcc-16-20261212.tar.xz.
The source archive and authenticated package inputs are retained privately.
The external tools retain their applicable licensing terms; this record does
not grant rights, satisfy corresponding-source obligations or authorize release.
Original Nocturne software and original production tooling follow the approved
GPL-2.0-only policy, while maintained upstream code retains its exact upstream
terms. See the repository licensing record.

## Proposed source corrections

The original tested drivers used an owner-workspace path in rejection checks.
The proposed corrections replace that literal with the phase-specific private
output-directory membership contract and checks for unexpected `/work` subtree
bindings. The finalization driver compares the complete declared command for
each module against the expected module path, fixed trust bindings and the
selected compression arguments. Existing compiler/key checks are retained;
command-audit failures are fail-closed. The changes are not a claim of complete
command parsing or sandbox security. The original transport's successful build
and VM evidence apply only to its unchanged identities.

## Targeted corrected-driver qualification

The actual corrected drivers passed the normal production verification mode
and normal keyless module-indexing mode on 2026-12-20 local time (2026-12-21 UTC).
The revised guards were replayed against the recorded production stages
(217,970 command rows), 36,961 dependency paths and 5,859 finalization commands.
The subsequent live-graph examination reproduced 44,949 kernel production
commands, 36,961 dependency paths and 5,859 finalization commands exactly.
The kernel graph remained a no-op. Keyless indexing regenerated all 14 index
files with matching hashes and preserved all 5,879 copied signed-payload file
identities. No new signatures, compilation, VM execution or Git mutation occurred.

| Corrected candidate identity | SHA-256 |
|---|---|
| Distribution file manifest | `6d8353fa4494de7590de902b5a22847c15ae310053cdf9d0a5e186b08ff9407f` |
| Distribution topology manifest | `bee8f276aa6dad777400cba0d5c3b3e68139c889ee5d4990f9f88df2f1c89fb2` |
| Production driver | `b5bfb69820dac52ea6884713009b2d4be561cfe131eba2789f3131050015d69d` |
| Finalization driver | `20a666422b02e3bd9393a4bc6096db54526477f4f5583d04161d45e1190ebc0b` |
| Targeted qualification evidence archive | `5a8515cf07b6a7e39a9e67bb706be6e49afbf671d5504ab49af05fd40adc0ddf` |

The corrected distribution manifest was independently reconstructed by
substituting only the two changed driver hashes into the original manifest.
All 24 internal evidence identities were verified, and the 14 regenerated
index hashes were reconciled against the earlier transported payload manifest.
The corrected candidate is not a newly sealed or end-to-end-qualified transport
archive. The revised fresh-build and signing-dispatch paths have not been
executed. Full source examination and the absolute project acceptance gate
remain outstanding. Preserve the original sealed archive as the demonstrated
production method.

## Open determinations

Separate-physical-machine portability, independent external source obtainability
and redistribution/notice compliance, complete compiler and hosted-tool
functional equivalence, actual loop-device I/O, additional negative signature
cases, EFI Secure Boot, persistent storage and broader hardware/runtime
qualification remain open. The historical external-tool construction warnings
and all other unclosed engineering requirements remain subject to disposition.
The retained transport archive and private operational evidence remain private.
Source visibility is a separate owner decision. No transport distribution,
persistent installation, branch promotion or formal project acceptance is
authorized by this record.
