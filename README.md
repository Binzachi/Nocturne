# Nocturne Vox

**Voice of the Night**

An independently developed Linux-based operating system.

**Founder and Project Lead:** Justin Andrews (Binzachi)

Nocturne Vox (Nocturne) is founded and maintained under the direction of Justin Andrews. It is built from the maintained Linux kernel upward, with original native C23 systems and the established CMake/Ninja production methodology. Its direction is a coherent, modern, low-light environment for gaming, development and general computing. Security, resource discipline, usability and complete engineering verification are mandatory.

**Development-stage source.** No supported operating-system release, persistent installation or formal product acceptance is established.

## Current standing

The maintained Linux 7.3.9 kernel (`7.3.9-nocturne-r28-c23-i01`) and all 5,859 modules were produced using the existing verified portable production environment. Modules were signed and cryptographically verified. The reproduced kernel, original early userspace, console bitmap and optical medium were produced and actual UEFI execution was observed in the permanent validation VM before the signed synchronized checkpoint `355bc29799e75abaf28c5f7d242d001a0a1d1069`. A matching independently signed `loop` module loaded under signature enforcement; a separately observed wrong-certificate case was rejected. The historical integrated run and subsequent configuration-only correction remain accurately distinguished in the [production record](kernel/production/portable/INTEGRATED-PRODUCTION.md).

A subsequent fresh anonymous acquisition and integrated production qualification (Review 06) used the exact existing portable distribution, finalized all 5,859 independently signed modules, produced native userspace and optical media, and booted the exact new kernel in the permanent validation VM. The selected signed loop module was live under enforced module signatures. The production corrections are consolidated in the current source; public delivery and direct acquisition of that new signed checkpoint still require qualification. This is not formal product acceptance.

| System | Current standing |
| --- | --- |
| Maintained kernel | Complete maintained target source, exact configuration and established production definitions |
| Native runtime and init | Freestanding C23 early userspace and PID 1 |
| nsh | Interactive console: editing, history, completion, help, viewing, quoting and bounded streaming pipelines |
| Native utilities | `version`, `cat` and established shell built-ins |
| Typography | Nocturne Hybrid and Nocturne Hybrid Mono; implemented 12×24 Hybrid Mono console derivative, 207 mapped code points |
| VesperBoot | Retained original corrective source and CMake/Ninja recipe; current-form compilation and runtime verification outstanding |
| Cairn | Native recovery contract; native integration outstanding |
| Noche and BortleWM | Planned original systems; not implemented |

There is no implemented graphical desktop or native graphical userspace. Graphical artwork, audio, pointers, icons, themes and integrations created for the existing external workstation are not current Nocturne Vox product assets. Their original records remain private. The existing emblem direction, typography, colors, visual identity and established component names are retained. Future system requirements remain in the [requirements register](docs/REQUIREMENTS.md), not represented as current functionality.

## Source and production

| Location | Contents |
| --- | --- |
| [`kernel/source/`](kernel/source/) | Complete directly browsable maintained Linux target source |
| [`kernel/patches/`](kernel/patches/) | Consolidated exact-upstream diff and established ordered target, hosted and Kconfig transformations |
| [`kernel/configuration/`](kernel/configuration/) | Exact kernel configuration and established configuration differences |
| [`kernel/production/`](kernel/production/) | Established CMake/Ninja production and signing definitions |
| [`userspace/`](userspace/) | Original native implementation and headers |
| [`vesperboot/`](vesperboot/) | Original retained boot-manager source |
| [`cairn/`](cairn/) | Native recovery contract |
| [`assets/typography/`](assets/typography/) | Exact implemented typography input and selected editable source |
| [`docs/`](docs/) | Authoritative documentation |

See [Build](docs/BUILD.md) and the [maintained kernel contract](kernel/README.md). Use the exact existing verified portable production environment, not a reconstruction. The public production interface and authenticated delivery contract are described in Build; the delivery resources are not represented as already published. Redistribution-specific notices, corresponding-source access and independent public acquisition remain separate release gates.

## Governance and licensing

`main` is the owner-approved stable development checkpoint; `development` is the integrated active-development branch. Signed history, DCO certification and separate owner authorization for source application, staging, signing, committing, pushing, promotion, publication and visibility remain binding. A checkpoint is not product acceptance.

Read [Engineering standards](AGENTS.md), [Requirements](docs/REQUIREMENTS.md), [Architecture](docs/ARCHITECTURE.md), [Continuation](docs/CONTINUATION.md), [Contributing](CONTRIBUTING.md), [Security](SECURITY.md), [Licensing](docs/LICENSING.md) and [Branding](TRADEMARKS.md). Original software and tooling are GPL-2.0-only, original public documentation CC-BY-SA-4.0, and original standalone typography OFL-1.1 within the approved rights scope. Maintained Linux and external tools retain their own applicable terms and attribution. See [License scope](LICENSES/README.md). This does not establish redistribution clearance, formal release acceptance or publication authorization.
