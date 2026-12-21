# Nocturne Linux

**Founder and Project Lead:** Justin Andrews (Binzachi)

Nocturne Linux is an independently developed Linux distribution founded and maintained under the direction of Justin Andrews.

Nocturne is an owner-directed operating-system project built from a maintained Linux kernel foundation and original native systems. Its direction is a coherent, modern, low-light operating environment for gaming, development and general computing, with security, resource discipline, usability and complete engineering verification as mandatory requirements.

**Development-stage source.** No supported operating-system release, installation image or production acceptance is established.

## Development foundation

The current kernel is derived from Linux 7.3.9, using the established C23 migration and CMake/Ninja production methodology. The canonical kernel and 5,859 module artifacts have been compiled, the modules signed and cryptographically verified, and the kernel booted through native UEFI in the permanent validation VM.

Original C23 initialization, a freestanding runtime, native utilities and `nsh` now run interactively on that kernel. The current environment includes original console typography, semantic color presentation, command editing, history, completion, contextual help, file viewing, quoting and streaming pipelines. The transported kernel has also booted with enforced module signatures and a newly signed `loop` module. Persistent installation, broader module functionality, separate-machine portability and full operating-system functionality are not established.

## Systems

| System | Responsibility | Current state |
| --- | --- | --- |
| Maintained kernel | Kernel and device foundation | Functional canonical development checkpoint |
| Native runtime and initialization | Executable startup, system interfaces and PID 1 | Functional early userspace |
| nsh | Native command interpreter | Interactive development checkpoint |
| VesperBoot | UEFI boot manager | Corrective source candidate; verification outstanding |
| Cairn | Local recovery | Incomplete; native integration outstanding |
| Noche | Terminal presentation and sessions | Planned original system |
| BortleWM | Graphical workspace | Planned original system |

No existing distribution userspace, desktop or service manager is the architectural basis of Nocturne. The maintained kernel and necessary build inputs have distinct provenance; original Nocturne systems remain original.

## Development and governance

`main` is reserved for owner-approved stable development checkpoints. [`development`](https://github.com/Binzachi/Nocturne/tree/development) is the integrated branch for active work across all systems. A checkpoint is not a production release or proof of comprehensive compliance. The signed Increment 19 checkpoint `fbff721c9226b0b3a052f4191384114dca68902e` records the demonstrated portable kernel-production milestone; the current branch may contain later documentation or engineering changes.

## Building from source

The tracked [kernel foundation](kernel/README.md) contains the exact current configuration, maintained-source identity, ordered source transformations and production recipe. The [portable production checkpoint](kernel/production/portable/README.md) records the exact private transport archive and demonstrated clean-input production on the current compatible host: 45,055 operations, 23,493 exact selected artifact matches, all 5,859 modules signed and verified, and actual VM boot of the transported candidate. The [direct production recipe](kernel/production/direct/README.md) retains the established templates used by the producer. The corrected operational drivers passed their normal verification and keyless indexing modes, and their revised guards passed against the live production graphs. Fresh-build and signing-dispatch execution of the revised drivers remains unverified; the original fully demonstrated transport is preserved. A public distribution and independently verified second-host build are not established.

Independent source production is a project requirement. The intended supported build begins with verified upstream source, the selected Nocturne revision and its documented, identity-verified production toolchain; it must generate its own required intermediates and permit independent user-controlled signing. Neither this project nor its eventual users should need the owner's historical workspace or compiled outputs.

## Development status and licensing

Nocturne is an owner-directed development project. Source visibility is separate from a supported product release and does not establish independent public build availability, comprehensive runtime verification or installation readiness. The owner has authorized GPL-2.0-only for original software and tooling, CC BY-SA 4.0 for original documentation, and OFL-1.1 for the identified original font, to the extent of rights held. See [license texts and scope](LICENSES/README.md), [source provenance](docs/LICENSING.md) and [branding governance](TRADEMARKS.md). Upstream and dependency-specific terms are preserved; the remaining rights, provenance, corresponding-source and release requirements are not declared complete. The [requirements register](docs/REQUIREMENTS.md#release-and-continuation-gates) defines the engineering acceptance boundary. No public binary release, support window or release date has been established.

Read [AGENTS.md](AGENTS.md) before project work, [Continuation](docs/CONTINUATION.md) for the exact current milestone and outstanding work, and [Requirements and design](docs/REQUIREMENTS.md) for the detailed register. Generated objects, private keys, host configuration, VM state, local operational evidence and retired implementations are excluded from tracked source. Read [Contributing](CONTRIBUTING.md) for the approved contribution process and [Security](SECURITY.md) for the security-reporting requirements. The licenses grant their respective copyright permissions. Official project contribution, maintainer access, disclosure of private operational material and product release remain separately controlled. License permissions are not restricted by project governance. Preserve all applicable upstream notices and license terms.
