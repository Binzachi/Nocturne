# Licensing and source provenance

## Approved licensing architecture

The project owner has approved the following licensing model for the original distribution. This is the governing selection for rights-cleared original material. It is not a representation that every existing file is already rights-cleared, an assignment of copyright, a claim of trademark registration, authority to distribute third-party material, or permission to make the repository public.

| Material | License or policy |
| --- | --- |
| Maintained Linux source and Nocturne changes to that source | Preserve applicable upstream licenses, notices and exceptions; Linux kernel GPL version 2 only with the Linux syscall note and its individual file licensing arrangements. |
| Original VesperBoot, Cairn, native initialization/runtime, nsh, Noche, BortleWM, and other original Nocturne software | GPL-2.0-only by default, subject to verified rights and accurate file-specific scope. |
| Original build tools, production automation and implementation recipes | GPL-2.0-only by default; retain separate upstream/derived portions under their actual terms. |
| Original public manuals and documentation | CC-BY-SA-4.0; preserve required attribution and distinguish code samples and mixed-license material. |
| Original standalone typography and its designated font-software sources | OFL-1.1, after exact rights-holder, source and font metadata reconciliation. |
| Official name, logos, wordmarks and release identity | Separate [branding governance](../TRADEMARKS.md). |
| Other original visual and audio assets | Component-specific license decision and rights review remain necessary; no blanket assignment by this table. |
| Independently used external tools, standards, libraries and dependencies | Their applicable original licenses, notices and source obligations; only authorized necessary inputs. |

[LICENSE](../LICENSE) contains the GPLv2 text for the default original-software license. [LICENSES](../LICENSES/README.md) identifies the other authoritative legal texts and retained Linux licensing records. GPL-2.0-only, not GPL-2.0-or-later, is the selected default. The Linux syscall exception is an upstream boundary; do not extend it to original libraries or invent additional exceptions. Applications are not made derivative works merely by executing on the operating system. Determine linking and combined-work boundaries accurately, especially for libraries intended for third-party applications. Any different library license (including LGPL or a permissive license) requires an explicit necessity, compatibility and owner decision.

## Original ownership and file-level accounting

Maintain the actual copyright holders, years where supportable, origin, license expression, modification history, applicable exceptions, notices, required source and redistribution terms for every tracked and distributed file or precisely identified group. SPDX expressions must describe the actual rights and terms, not a filename-based guess. The default selection is established, but the existing implementation and asset attribution review is outstanding; this increment does not manufacture copyright notices or relabel upstream or mixed-origin files. The owner must verify applicable rights, including human-authored and AI-assisted material, before granting or representing copyright permissions. Do not infer corporate ownership, work-for-hire, contributor assignments, or rights in preexisting content. Keep the root license scope, file-specific declarations and package metadata consistent, and do not limit preexisting applicable open-source permissions through project governance.

For Nocturne Hybrid and Hybrid Mono, preserve the exact approved design and derivative identities. Determine the authoritative font-software set, source artwork, embedded metadata, verified copyright notice, and whether any Reserved Font Names are selected. Include the OFL text and required notices with each distributed font copy and account for embedded/derived bitmap font resources separately from program code. Do not modify the approved font or select Reserved Font Names solely to install licensing metadata. Full typography source closure remains outstanding.

## Distribution and independent reproduction

Every official release requires complete license and notice accounting, compatibility analysis of combined and separately distributed works, source provenance, an accurate software bill of materials, and the applicable corresponding source including necessary build/installation scripts, exact kernel configuration, ordered transformations and declared production inputs. Provide recipients the source access and license notices required by each applicable license. Select the exact legally compliant release delivery mechanism before distributing any binary. Independent reproduction is a separate mandatory engineering requirement: users must not need our workspace, earlier build outputs, reference intermediates or signing secrets. Provide obtainable, identity-verified tools, their necessary construction inputs and obligations, clean-input producers, independently verified instructions and integrity evidence. Distinguish user signing from official signing without weakening artifact verification.

## Contributions and official releases

Follow [CONTRIBUTING.md](../CONTRIBUTING.md): DCO 1.1 certification and cryptographic commit signing are distinct, as are licensing authority and technical acceptance. Private development access, publication, contributor access, component license exceptions and formal release are separate owner-authorized operations. No agent, automated process or repository privilege may certify a contribution on behalf of another person. Review intellectual-property and distribution compliance before any public release, including an appropriate legal review. The approved policy does not imply completed rights reconciliation or current distribution authorization.
