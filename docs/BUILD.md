# Building Nocturne Vox

The current repository represents the maintained Linux 7.3.9 source, exact configuration, original native implementation, implemented console typography and established production definitions. The exact verified portable environment used to reproduce and validate Nocturne before checkpoint `355bc29799e75abaf28c5f7d242d001a0a1d1069` is the authoritative production environment. Do not replace or reconstruct it.

## Established production contract

- Source: exact maintained Linux target source in `../kernel/source/`, the verified pristine upstream baseline and the existing ordered target, hosted and Kconfig transformations. The consolidated delta is `../kernel/patches/maintained-linux-7.3.9.diff`; it does not replace the established transformation order.
- Configuration: `../kernel/configuration/kernel.config`, with the existing configuration differences. Kernel release: `7.3.9-nocturne-r28-c23-i01`.
- Production: existing C23 and CMake/Ninja commands, configurations, arguments, dependencies and signing contract. The exact retained portable environment includes its necessary distribution layout, toolchain, recipes, metadata and external inputs.
- Native userspace: `../userspace/`, with the existing ABI checks and exact approved Hybrid Mono input in `../assets/typography/`. Use the existing bitmap producer; no font regeneration is needed.
- Host: the established compatible unprivileged x86-64 Linux build host, non-setuid root-owned Bubblewrap, required host utilities and private disk-backed reflink-capable storage. Preserve the established resource admission and job-selection contracts.
- Signing: independently controlled private key and matching public certificate under the existing certificate contract. Never require or distribute the owner's private key. Unsigned and signature-dependent artifact comparisons remain distinct.

The [maintained kernel contract](../kernel/README.md), [historical integrated production record](../kernel/production/portable/INTEGRATED-PRODUCTION.md) and [earlier portable transport record](../kernel/production/portable/README.md) preserve the exact demonstrated methods, identities and limitations. The historical raw-input construction procedure is not a requirement to rebuild the already-existing portable toolchain. The complete integrated run produced the kernel, all 5,859 modules, native userspace, console bitmap and optical medium; actual UEFI boot was observed. The later configuration-only correction preserved the command inventories and final graph, but a full corrected fresh dispatch has not been repeated.

## Independent acquisition status

Repository source and existing production inputs are distinct. The definitive download/acquisition interface, exact corresponding-source access and applicable redistribution clearance are not yet established for a fresh repository reader. Determine those requirements against the complete accurate current repository, using the original verified production environment unchanged. Do not invent download URLs, require historical private workspaces, reconstruct external tools or represent a private production artifact as a published release asset. A new delivery mechanism requires its own appropriate verification, not redundant toolchain qualification. No distribution, publication, signing, installation or validation operation is authorized by this document.
