# Nocturne Linux

**Founder and Project Lead:** Justin Andrews (Binzachi)

Nocturne Linux is an independently developed Linux distribution founded and maintained under the direction of Justin Andrews.

Nocturne is an owner-directed operating-system project built from a maintained Linux kernel foundation and original native systems. Its direction is a coherent, modern, low-light operating environment for gaming, development and general computing, with security, resource discipline, usability and complete engineering verification as mandatory requirements.

**Development-stage source.** No supported operating-system release, installation image or production acceptance is established.

## Development foundation

The current kernel is derived from Linux 7.3.9, using the established C23 migration and CMake/Ninja production methodology. The canonical kernel and 5,859 module artifacts have been compiled, the modules signed and cryptographically verified, and the kernel booted through native UEFI in the permanent validation VM.

Original C23 initialization, a freestanding runtime, native utilities and `nsh` now run interactively on the maintained kernel. The current environment includes original console typography, semantic color presentation, command editing, history, completion, contextual help, file viewing, quoting and streaming pipelines. Integrated clean production on 2026-12-21 also reconstructed the complete production toolchain, produced the kernel and all 5,859 modules with an independent validation signing identity, reproduced the native userspace and console bitmap, and booted the resulting optical medium. Actual signature enforcement accepted a matching independently signed `loop` module and rejected a module signed by the previous identity in separate controlled observations. Persistent installation, broader module functionality, separate-host portability and full operating-system functionality are not established.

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

The tracked [kernel foundation](kernel/README.md) contains the exact configuration, maintained-source identity, ordered source transformations and production recipe. The [integrated production workflow](kernel/production/portable/INTEGRATED-PRODUCTION.md) connects authenticated external package inputs, independent compiler construction, configured C23 kernel production, generalized module signing, native userspace, the console bitmap and UEFI optical delivery. A full raw-input production run and authentic VM execution were demonstrated on the current compatible host. The subsequent configuration-only correction reproduced all ten command inventories and the final Ninja graph exactly; the corrected full dispatcher has not been run again. The [Increment 19 transport record](kernel/production/portable/README.md) is retained as historical provenance, not the current source interface. The [direct production recipe](kernel/production/direct/README.md) explains the retained templates and their integrated consumers.

Independent source production is a project requirement. The integrated procedure takes the selected verified source snapshot, explicit external archive and signature locations, public package-verification material, exact upstream source and an independently controlled signing identity. No prior compiled kernel, installed host compiler, historical build directory or original signing key is a required input. The demonstrated run used retained authenticated raw archives and the existing approved outline-font input. Independent external acquisition, separate-host qualification, scalable typography generation, broader validation, source/notice obligations and formal acceptance remain outstanding. The integrated source is not yet an independently qualified public build distribution or installer.

## Development status and licensing

Nocturne is an owner-directed development project. Source visibility is separate from a supported product release and does not establish independent public build availability, comprehensive runtime verification or installation readiness. The owner has authorized GPL-2.0-only for original software and tooling, CC BY-SA 4.0 for original documentation, and OFL-1.1 for the identified original font, to the extent of rights held. See [license texts and scope](LICENSES/README.md), [source provenance](docs/LICENSING.md) and [branding governance](TRADEMARKS.md). Upstream and dependency-specific terms are preserved; the remaining rights, provenance, corresponding-source and release requirements are not declared complete. The [requirements register](docs/REQUIREMENTS.md#release-and-continuation-gates) defines the engineering acceptance boundary. No public binary release, support window or release date has been established.

Read [AGENTS.md](AGENTS.md) before project work, [Continuation](docs/CONTINUATION.md) for the exact current milestone and outstanding work, and [Requirements and design](docs/REQUIREMENTS.md) for the detailed register. Generated objects, private keys, host configuration, VM state, local operational evidence and retired implementations are excluded from tracked source. Read [Contributing](CONTRIBUTING.md) for the approved contribution process and [Security](SECURITY.md) for the security-reporting requirements. The licenses grant their respective copyright permissions. Official project contribution, maintainer access, disclosure of private operational material and product release remain separately controlled. License permissions are not restricted by project governance. Preserve all applicable upstream notices and license terms.
