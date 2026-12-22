# Integrated Nocturne production

Historical development checkpoint, 2026-12-21. This records the demonstrated integrated
source interface and production results, not a supported product release, installer, or complete
engineering acceptance. The owner-authorized local source integration preserves
the earlier canonical native kernel, sealed transport, approved font and
historical evidence. Separate authorization is required for staging, signing a
commit, pushing, promotion, distribution, installation or a visibility change.

## Demonstrated scope

The actual integrated native production run began with the exact reviewed
273-file source snapshot and retained, authenticated raw inputs. It constructed
its own private toolchain and all required kernel and userspace intermediates;
no previous compiler installation, kernel object, reference output, historical
build directory or original signing key was supplied as a production input.

| Stage | Demonstrated result |
| --- | --- |
| Raw package inputs | 78 archive/signature pairs verified against trusted public material |
| Pristine maintained-kernel input | 96,006 source file identities and exact layout |
| External projection | 4,124 bootstrap and 7,917 combined external regular-file paths |
| GCC construction | 800 GCC/libgcc and four libatomic identities |
| Extended private toolchain | 8,745 regular files, 9,509 topology entries, 8,745 hardlink records |
| Kernel production | Ten stages, 45,056 planned operations, ten no-op checks |
| Unsigned module and metadata outputs | 5,859 and 5,860 exact identities, respectively |
| Module finalization | All 5,859 signed, individually cryptographically verified and compressed; 5,879 payload files |
| Native userspace | 62 operations, exact selected C23 executable and console bitmap identities, 16-entry initial filesystem |
| Optical delivery | UEFI El Torito no-emulation FAT image, four exact member readbacks and exact embedded extent |
| Actual execution | The newly produced medium booted in the permanent validation VM |

The production entry point returned zero after approximately 30 minutes of
production and qualification. The enclosing qualification wrapper returned one
at its initial-configuration diagnostic gate, after successful optical output.
The first configuration stage received eleven downstream bindings before their
consumers were enabled. The later one-file correction supplies the bindings at
their active stages and adds an immediate configuration diagnostic gate. Its
five-stage configuration replay had zero diagnostics, ten exact ordered command
inventories (217,971 rows), byte-identical final Ninja graph and rule definitions,
and a settled original graph. The original failed receipt is preserved. The
corrected full fresh dispatch was not repeated. The demonstrated full production
used the preceding driver; its actual commands and final graph match the corrected
replay. This distinction must remain in any checkpoint or release claim.

The corrected Modpost and explicit base-BTF rules executed during the complete
fresh production. All module metadata and unsigned module identities matched the
established manifests. Earlier bounded qualification also proved equal old/new
base BTF bytes and unchanged publication inode/timestamps, and exact module
outputs for the regular and BTF-ID-patched paths. The full fresh graph's no-op
checks do not establish every future incremental change behavior.

## Exact demonstrated identities

These comparison values describe the retained validation run. They are not
fixed signing identities or expected signature/ISO bytes for another user's build.

| Artifact | SHA-256 |
| --- | --- |
| Original integrated source manifest | `f7ecbe6231222073427095b55e4ae38a7733f6f44dd8916fe4b631589a84705a` |
| Configuration-corrected source manifest, before worktree documentation reconciliation | `37e76b05ee2177450b34fc93b1dec9e9cb1c95ce6d72346a041de3e7bee2caaf` |
| Corrected production driver | `f30a71d2e05ecc862f4358aadc701564a8f7de09563368f762840d573ef1e728` |
| Kernel configuration | `dea0d12fb1cf7314257f80e213a43b96bef8a5682f6bf61c5e8897611334a0c9` |
| Kernel boot image | `edccb141831651d6dff755c6b34c61c953d302d655dfe8d193304e5f3c8b2743` |
| Linked kernel ELF | `ad3a2b99e7eb226f178eca5d28bfe340ffdcc57a761fa69c6f9208034c0dcaac` |
| Base BTF | `8632c8947ab076e936f36f40b10af4b8b1cadc48398cb3f22d558ed1163b243a` |
| Unsigned module manifest | `18853c2a3dda86d0d1d9f718682d9b47d6c359a5bc984bc2258c6e6f3976f1db` |
| Module metadata object manifest | `3e8ba95319ac09249c08c8e8022dd4c86769189cb1b1849199b7ae399cc6226c` |
| Validation public certificate PEM | `6fe9a99f1fd518da7e61f16442d763d11926586097ad1472015d27c96b01ae10` |
| Validation public certificate DER | `c7dca4e6d8fd8defa4fd946423fcc4475fb35eee98060aa6e340b6dbed490dca` |
| Newly signed payload manifest | `bf66c21a2385eab293523a99c9f8aa4ead30470c39f2a138219040e01d7c6c4d` |
| Newly signed compressed loop module | `45bf5af42afd7dca55e6934f96abf418cd5318ffd62bc14280cb65ae2b4b38d5` |
| Native init | `0ebe26ea7cbbad89acb49f47968ad61efa6af5f5b6de7092f0cbf8cecb567bf9` |
| Native nsh | `2e973272fb62948717d27c15500f5a6e40355135715b3298b4f8cdbc0f986e8d` |
| Native version | `68090b255d5c01451685eef3278a662820c76f7d6de37c1f7bdfb6ed708b5a63` |
| Native cat | `24a19cf8342b90818aa278f1074f31dbdb822e64941cc1c29c9913747a6e6af2` |
| Console bitmap header | `e984887d8bd7bbba6fdc897b5f58e5a2955909e18d04cb720c05b3ebf8acbfe7` |
| Initial filesystem | `b3c9d3992206a54018c01635797cb4a3d8f4acb925825888f62213ae4b98f17d` |
| UEFI optical medium | `3d3e4f932f63ca68c203672328bb2ebb946cbc97f36ece01e1e64c964f21e7ec` |

Kernel release: `7.3.9-nocturne-r28-c23-i01`. GNU build ID:
`8443380205c6f959ab8fe8df2c572b4d551c0480`. ISO size: 25,542,656 bytes.
Base BTF size: 6,510,181 bytes. Signed-module identity includes its actual
signature; signature-dependent bytes and lengths must be verified rather than
forced to match old signatures. The current source-integration manifest is a
separate review output, not the historical source manifest in the table.

## Runtime and trust evidence

The fresh integrated medium booted through genuine UEFI on the permanent
owner-controlled VM. The console displayed the intended build ID, original
PID 1, operational `nsh`, module signature enforcement `Y`, live `loop`, block
major 7, zero kernel taint, real/effective UID and GID 65534, no supplementary
groups, zero inspected permitted/effective capabilities and NoNewPrivs 1.
Controlled shutdown completed. The thirteen guest queries and fourteen actual
display captures used the established owner-controlled host-side QMP automation;
370 virtual key requests, fourteen captures and one capability negotiation were
acknowledged. This automation is separate from production, not a guest agent or
build dependency. No persistent installation or all-module functional coverage
is established. The persistent virtual disk compared identically after shutdown;
firmware-variable and TPM content differences remain unresolved.

Independent trust was separately qualified with an incremental kernel bound to a
new P-384/SHA-512 certificate: the matching signed module loaded with enforcement
on; the same kernel rejected the original signed module with EKEYREJECTED (129)
and stopped before `nsh`. Both cross-certificate cryptographic checks rejected the
wrong certificate. The negative case was not repeated with the fresh integrated
medium. Module signature enforcement does not establish PE/UEFI Secure Boot.

The following are identities of retained private evidence archives, not files
required for production or distributed with source:

| Evidence | SHA-256 |
| --- | --- |
| Private integrated source assembly | `acfd20e3ff250db90d24a626689f62ff0d253f16e4d107a9ea4603a349e99508` |
| Full production and stopped diagnostic receipt | `454a48c23f9a9300cc292bb3a8c4340d05ec321a5c2cbf94030e67b85203dddb` |
| Configuration replay and retained artifact examination | `48af4eaaf9e7ec02282935400c7914c70bcb302cf9b9ca64dca48278b132344f` |
| Fresh integrated VM observation | `bc22e23dcdeb9f591823826ff79ea589fad26ddd47608a4ca1facb21730c0703` |
| Independent trust positive observation | `8f19e62458e3e4c069c32467570d8455722aef238bd9c960975d277dad43c770` |
| Independent trust wrong-certificate observation | `cf39e58445f0e54a060fdeb4d355f35bba61991d0ccf10e5762fa4393586261d` |

## Historical clean-production inputs

- Verified source snapshot and its externally supplied complete SHA-256 manifest.
  Use the exact authorized revision, with all tracked source files and no `.git`,
  ignored artifacts, host state or generated output in the snapshot. Do not run
  the producer directly against a working checkout containing those resources.
- A headerless TSV containing 78 distinct package locations: package name,
  absolute canonical archive path, absolute detached signature path (archive
  plus `.sig`). The 70 base inputs are in `external/projection/packages.tsv` and
  the eight supplements in `contracts/supplement-packages.tsv`. Obtain the
  declared exact archives and authenticate signatures independently. Candidate
  URLs do not establish current availability. The historical projection
  subdirectory's supplement inventories and README describe earlier boundaries;
  the integrated supplement contract and producer govern this full workflow.
- Public package-verification directory only, mode 0700, with a public keyring
  and trust database, both mode 0600. Supply independently trusted public
  material in a private operational copy, not a live system trust directory.
  No automatic key acquisition, private package-signing keys or trust changes.
- Exact GCC 16-20261212 snapshot archive, SHA-256
  `74c68b3e40e6db58a35e7b595b1814de48aa91fb64225fa50865d344afdb99b3`.
- Verified pristine Linux 7.3.9 tree on the same reflink-capable filesystem as
  the new build output. The [maintained-source contract](../../README.md)
  explains the exact upstream identity and ordered transformations. The source
  producer checks all required upstream bytes and layout before transformation.
- Explicit public PEM certificate and PEM/DER SHA-256 identities, with matching
  independently controlled 0600 private key outside source and build trees.
  The demonstrated encoded profile is a self-issued single CN, P-384 named EC
  key, SHA-512 signature, CA:FALSE, digital-signature usage, derived SKI and AKI,
  and the established 36,500-day validity. The exact encoded-profile verifier
  governs acceptance. `contracts/module-signing-x509.cnf` documents the profile
  with a caller-selected CN; generic certificate generation using that template
  still needs qualification. No original owner's certificate or key is a
  required input. Keep independently selected keys private.
- Compatible unprivileged x86-64 Linux host, the documented GNU/Bash/GnuPG/tar/
  compression utilities and root-owned non-setuid Bubblewrap with the required
  namespace support; private disk-backed reflink-capable storage. The observed
  qualification imposed a 50 GiB initial storage admission threshold and used
  the existing resource-aware parallelism. This is not a universal minimum or
  proof of optimal resource use. The external GCC source uses its own required
  upstream build system; original Nocturne implementation remains C23 and the
  kernel/userspace graph remains CMake/Ninja.

## Historical source and build interface

After a specific source revision is authorized and available, verify its
identity and signature using independently trusted verification material. A
tracked-source snapshot and complete manifest can be materialized without
including repository metadata or ignored outputs. For example, set `CLONE`,
`REVISION`, `SNAPSHOT` and `SOURCE_MANIFEST` to the explicitly selected verified
revision and fresh absolute locations (manifest outside the snapshot):

```bash
set -euo pipefail
umask 077
mkdir -m 700 -- "$SNAPSHOT"
git -C "$CLONE" archive --format=tar "$REVISION" | tar -xf - -C "$SNAPSHOT"
(cd -- "$SNAPSHOT" && find -P . -type f -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum --) > "$SOURCE_MANIFEST"
```

Use a shell with pipeline failure propagation enabled. Compare the actual
snapshot against the authorized revision and its expected source manifest when
available. A newly calculated local manifest binds bytes but is not independent
proof of source authenticity. The exact CRLF startup script must remain unchanged
through source control; the tracked attributes preserve that input. This
materialization example is a documented interface, not a claim of a completed
second-host repository-to-build run.

With all ten explicit inputs verified, the source snapshot's entry point is:

```sh
bash "$SNAPSHOT/kernel/production/portable/produce-clean.sh" \
  --authorize-clean-integrated-production \
  "$SOURCE_MANIFEST" "$PACKAGE_LOCATIONS" "$PUBLIC_PACKAGE_TRUST" "$GCC_ARCHIVE" \
  "$PRISTINE_LINUX_TREE" "$PUBLIC_PEM" "$PEM_SHA256" "$DER_SHA256" "$PRIVATE_KEY" "$NEW_OUTPUT"
```

Output must be a new separate absolute private directory. The producer projects
its bootstrap and external roots, constructs GCC/libgcc/libatomic, projects the
verified supplements, materializes the current distribution from the 159-entry
layout, produces the configured kernel and all unsigned modules, signs and
verifies modules under the selected trust, generates indexes, and builds native
userspace/initial filesystem and verified optical media. The final extended root
contract is derived from the base and supplemental definitions. The old
`recipe-mapping.tsv` is a historical Increment 19 identity mapping; do not use
it to assert current recipe hashes or require the original transport.

The userspace contract retains the exact 22-file source membership, including
its historical README; the current integrated module-enabled init checks the
signature-enforcement state, loads the selected signed loop module and starts
the existing unprivileged session only after successful initialization. The
producer uses the exact tracked approved Hybrid Mono outline font and generates
the console bitmap; it does not regenerate the scalable font masters. No font,
compiled artifact, private key, VM state, raw package archive or private evidence
is added by the source integration. Use the current integrated producer rather
than running the historical materialized direct-template graph independently.

Read actual phase receipts, diagnostics and artifact identities. A failed stage
preserves its outputs; do not rerun over an existing operation or discard valid
work. Review the precise failure boundary and authorize a necessary correction.
The entry point performs no VM launch, installation, host package installation,
network acquisition, firmware trust change, Git mutation or publication.
Authentic boot of each newly produced candidate is a separate required
owner-authorized operation; byte identity does not waive it.

## Outstanding determinations

- Independent acquisition and authentication of all declared raw inputs on a
  fresh compatible separate host, exact host admission/resource contract and
  complete corresponding-source, provenance and license/notice closure.
- Complete scalable original typography master generation and repertoire,
  shaping, metadata and rights reconciliation. Preserve approved artwork.
- Disposition of 26 GCC/libatomic construction diagnostic lines and complete
  external tool correctness/equivalence. The optical xorriso USB-layout warning
  is reconciled specifically for the demonstrated El Torito optical contract;
  it does not establish USB installation behavior.
- Actual full dispatch of the configuration-corrected driver, broader
  change-driven incremental behavior, comprehensive module I/O/functionality,
  further required trust/security cases and EFI Secure Boot.
- AMD-Vi missing southbridge IOAPIC/interrupt-remapping and Intel TDX startup
  diagnostics, changed persistent UEFI variables and virtual TPM contents,
  independent physical recovery protection, complete VM-state and hardware
  qualification, native installation and broader original-system development.
- Exhaustive source, provenance, requirements and engineering acceptance review.
  No owner sign-off, release acceptance or additional operation authority is
  inferred from an artifact match or this document.

Follow the controlling [engineering standards](../../../AGENTS.md),
[continuation record](../../../docs/CONTINUATION.md) and
[licensing policy](../../../docs/LICENSING.md). Preserve the original sealed
transport and earlier evidence as historical records, not production inputs.
