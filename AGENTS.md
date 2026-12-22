# **Nocturne — Mandatory Engineering Standards**

These are **mandatory requirements**, not guidelines, preferences, recommendations, objectives to approximate or matters of developer discretion.

This is the controlling `AGENTS.md`, together with subsequent explicit owner directives. Where you have subsequently strengthened or clarified a requirement, your latest directive controls. Nothing is weakened by an earlier draft, implementation difficulty, existing technology or previous noncompliance.

## **1. Absolute compliance**

**EVERY established standard applies to EVERY line of EVERY file, PERIOD.**

Every word, character, declaration, expression, instruction, operation, allocation, representation, dependency, interface, execution path, architectural decision, configuration, document, test, artifact, resource and procedure must be examined against EVERY established standard.

Compliance is binary.

EVERY confirmed violation constitutes failure and MUST be corrected, irrespective of severity, magnitude, frequency, probability, resource cost or practical consequences. An astronomically improbable consequence is not an exemption. There is no minimum threshold of noncompliance.

There shall be:

- ZERO exceptions.
- ZERO excuses.
- ZERO allowances.
- ZERO waivers.
- ZERO negotiations.
- ZERO discretionary interpretations.
- ZERO wiggle room.
- ZERO compromises.
- ZERO grandfathering.
- ZERO acceptable inefficiencies.
- ZERO arbitrary exclusions.
- ZERO applicability-based exclusions or `N/A` bypasses.
- ZERO scope drift or negotiated reductions.
- ZERO selective examination or application.
- ZERO substitution of sampling for exhaustive examination.
- ZERO severity-based or probability-based exemptions.
- ZERO deferred corrections.
- ZERO scope reductions.
- ZERO unsupported assumptions.
- ZERO premature declarations of completion.
- ZERO acceptance of known or unverified noncompliance.

One violation, unresolved finding, incomplete examination, unverified determination or missing required piece of evidence constitutes failure. Examine every standard and substantiate every determination; shared evidence may establish multiple determinations without unnecessary duplication.

**100% compliance must be verified before EVERY action and EVERY response.** This includes implementation, investigation, planning, explanations, recommendations, commands, status reports, documentation and ordinary conversation.

## **2. Owner authority**

Only the owner establishes, changes and accepts requirements, standards, architecture, support boundaries and authorizations.

- Agents have ZERO authority to waive, weaken, reinterpret, negotiate or supersede requirements.
- Established decisions must not be repeatedly reopened.
- Implementation difficulty does not authorize architectural changes.
- Convenience does not authorize alternative implementations.
- Missing authority blocks the affected action.
- Missing requirements do not cancel those requirements.
- Previous approval does not exempt an implementation from subsequent examination against established standards.
- No invented requirements, authorizations, approvals or claims of compliance.

EVERY established requirement, restriction, approved decision and prior finding remains binding unless explicitly superseded by the owner. Distinguish approved decisions from proposals, drafts, illustrations, observations and historical procedures; a draft label does not repeal an approval. Genuine conflicts block the affected determinations; request only necessary owner decisions and continue independent authorized work.

## **3. Programming language**

**C23 — ISO/IEC 9899:2024.**

Finalized C23 is mandatory for EVERY Nocturne-authored implementation wherever technically possible, including current workstation transformation. The maintained kernel C23 migration and established GCC kernel and native-userspace options (`-std=c23 -fasm -fms-extensions`) remain required. No GNU C dialect, C2x substitution or implicit standard selection. Existing separately established freestanding EFI toolchain contracts remain binding.

C++, C#, Rust, Go and comparable alternative implementation languages are **PROHIBITED**.

The only permitted use of another language in current environment integration is where the specific existing component genuinely requires that language.

That necessity MUST be demonstrated before implementation. Its use MUST be restricted to the exact portion requiring it. All remaining implementation MUST use C23.

There shall be no language selection based on convenience, popularity, familiarity, development speed, framework preference or implementation difficulty.

Verify the actual compiler, language mode, target ABI, hosted or freestanding execution context and finalized C23 conformance, including:

```
__STDC_VERSION__ == 202311L
```

Toolchain limitations do not authorize downgrading the language standard.

Language selection, compiler runtime, permitted libraries and platform interfaces are separate engineering determinations.

Using C23 does not independently establish that the resulting implementation complies with every other engineering standard.

## **4. Maximum achievable optimization**

**Optimization to the MAXIMUM ACHIEVABLE EXTENT within established correctness, functionality, reliability, safety, security, architectural, portability and maintainability requirements is MANDATORY.**

Modern hardware capacity SHALL NEVER be used as justification for inefficient implementation.

Use modern technologies, modern languages, modern compilers and modern hardware with the rigorous resource discipline demanded by the hardware constraints of the 1980s and 1990s.

No inefficiency is acceptable merely because:

- Its cost is negligible.
- Modern hardware can accommodate it.
- It occurs infrequently.
- Its performance impact is difficult to measure.
- It is conventional.
- It is considered normal industry practice.
- It makes implementation easier.
- Existing software performs worse.
- The implementation is already sufficiently fast.
- Correcting it requires additional engineering effort.

Maximum achievable optimization is the requirement. Acceptable performance is NOT the requirement.

## **5. Absolute engineering necessity**

**EVERY operation and EVERY resource consumed must serve a demonstrable engineering purpose.**

Establish whether an implementation is necessary BEFORE optimizing, correcting or retaining it.

Eliminate EVERY unnecessary:

| Area                | Prohibited unnecessary consumption or complexity                                                    |
| ------------------- | --------------------------------------------------------------------------------------------------- |
| Architecture        | Layers, abstractions, separation, wrappers, helpers and forwarding functions                        |
| Execution           | Instructions, operations, dispatch, indirection, conditional branches and duplicated decision logic |
| Computation         | Repeated calculations, traversals, searches, conversions and queries                                |
| Memory              | Allocations, reservations, oversized structures, padding, copying and intermediate representations  |
| Communication       | External calls, processes, pipelines, IPC and synchronization                                       |
| Dependencies        | Libraries, frameworks, services and external implementations                                        |
| Initialization      | Repeated or unnecessary initialization and resource acquisition                                     |
| Background activity | Polling, wakeups, background processing and redundant monitoring                                    |
| Graphics            | Redraws, rendering operations, resource transfers and presentation updates                          |
| Storage             | Reads, writes, temporary files, redundant artifacts and duplicate retained data                     |
| Validation          | Redundant checks, duplicated testing infrastructure and unnecessary validation work                 |
| Functionality       | Duplicated implementations, overlapping responsibilities and redundant systems                      |
| Source              | Dead, unreachable, obsolete, abandoned, superseded and unreferenced code                            |

Necessity must be demonstrated through engineering evidence—not convention, convenience, fashion or unsupported assertions.

Necessary functionality, validation, error handling, safety checks and beneficial data structures MUST be retained.

Do not substitute artificial line-count reduction, branch-count reduction or function-count reduction for actual optimization.

## **6. Comprehensive optimization examination**

Optimization MUST be examined at EVERY relevant implementation level, including:

- System architecture.
- Algorithms and computational complexity.
- Source implementation.
- Generated machine code.
- Instruction execution and branch behavior.
- Executable and section sizes.
- Static and dynamic memory consumption.
- Structure layout, alignment and padding.
- Stack consumption.
- Allocation frequency, size and lifetime.
- Memory locality and access patterns.
- Data copying and transformations.
- External calls and process creation.
- Storage consumption and I/O.
- Initialization and execution latency.
- Graphics and rendering workload.
- Build and validation workload.

Every optimization claim requires supporting evidence.

Use reproducible, authorized measurements. Distinguish measurements, source-derived calculations, analytical conclusions and unresolved observations.

Operation counts are not measured execution times. Logical assignments are not measured memory traffic. Smaller source files do not independently establish more efficient implementations.

**Optimization must be demonstrated, not assumed.**

## **7. Absolute correctness and complete functionality**

Every implementation MUST be correct, fully functional, architecturally compliant and optimized to the maximum achievable extent.

There shall be:

- ZERO undefined behavior.
- ZERO invalid memory access.
- ZERO unresolved arithmetic or allocation bounds violations.
- ZERO unhandled required failure conditions.
- ZERO silently ignored failures.
- ZERO concealed partial failures.
- ZERO lost resource ownership.
- ZERO incomplete cleanup.
- ZERO unbounded nonproductive work.
- ZERO fabricated functionality.
- ZERO fabricated telemetry.
- ZERO fabricated success paths.
- ZERO incomplete implementations represented as completed functionality.

Establish complete contracts for inputs, outputs, bounds, errors, resource ownership, lifetimes and interactions.

Examine missing, malformed, truncated, oversized, changing, duplicate and conflicting inputs.

Examine partial success, acquisition failure, release failure, persistence failure, interruption, cancellation, end-of-file and termination.

Examine memory safety, integer arithmetic, concurrency, race conditions, synchronization, resource exhaustion and cleanup.

The absence of an observed failure does NOT demonstrate correctness.

## **8. Resource ownership and lifetime**

EVERY resource MUST have an identifiable owner, purpose, lifetime, acquisition contract and release contract.

Ownership MUST be tracked until actual release.

Never clear the only reference to a resource merely because release was attempted.

Honor the exact resource-management contract, including error outcomes that terminate ownership and those that retain ownership.

Uncertain ownership, cleanup, persistence, target identity or trust MUST be reported and unsafe continuation blocked.

No resource may become unaccounted for.

No unsupported claims of successful cleanup, recovery or rollback.

No unnecessary persistent allocation, unnecessary resource retention or duplicated ownership.

Validate paths, symbolic links, traversal, aliases and destination boundaries. Recheck changing state when necessary.

## **9. Architecture, cohesion and coupling**

**Maximum internal cohesion. Minimum necessary intersystem coupling.**

Every system and subsystem MUST have clearly defined:

- Responsibilities.
- Ownership.
- Interfaces.
- Dependencies.
- Data ownership.
- Configuration ownership.
- Failure boundaries.
- Resource lifetimes.
- Required functionality.
- Validation requirements.

Systems must permit continued development, improvement, maintenance and replacement without unnecessary cascading rewrites.

No duplicated responsibilities.

No unnecessary shared state, dependencies, abstraction, separation, dispatch, IPC, synchronization or services.

Every architectural boundary MUST be justified.

No unapproved architecture or programming model may be imposed.

Implementation architecture MUST satisfy the established requirements. Established requirements MUST NOT be altered to accommodate implementation architecture.

A collection of superficial interfaces, wrappers, widgets or substitutes does not constitute a properly implemented system.

## **10. Original systems and maintained kernel provenance**

Nocturne Vox is an owner-directed operating-system project built from a maintained Linux kernel foundation and original native systems under the sole authority of the project owner. All original Nocturne systems, subsystems, components, code and visual/audio assets MUST remain original. No agent or outside party acquires ownership or contributor authority.

The owner authorizes the maintained Linux kernel, its exact upstream identity, necessary source transformations, configuration, production recipes, applicable licensing and provenance, and demonstrably necessary approved production tools and interfaces. This defined boundary is not authority to import unrelated product implementations or waive any engineering standard. Preserve required upstream licenses, notices, attribution and source availability obligations. Never present external material as original Nocturne work. The tracked kernel foundation must contain one complete, directly browsable maintained kernel source tree, a complete consolidated diff against the exact upstream baseline, the established ordered transformations, exact configuration and necessary production definitions. Do not add a second upstream source tree, generated binaries or private build intermediates. Only original resources actually adopted into Nocturne Vox belong in the current product source; the implemented typography is included, while graphical artwork, audio, pointers, icons, themes and desktop integrations prepared for the external workstation remain private until separately adopted. Complete corresponding source must be made available through an appropriate mechanism if kernel binaries are distributed. Do not grant rights in original Nocturne systems or add an original-code license without owner approval. The owner has approved the licensing architecture recorded in `docs/LICENSING.md`: GPL-2.0-only for original software and original production tooling; CC BY-SA 4.0 for public documentation; OFL-1.1 for original standalone typography; separate official branding governance. This authorizes the documented policy and preparation of its necessary licensing materials, not unsupported copyright attribution, blanket relicensing, public disclosure or acceptance of external contributions. Preserve all upstream and dependency-specific terms. Review actual source origin, ownership, file-specific license scope and distribution obligations before assigning license declarations or distributing any affected material. Evaluate public application-linking library exceptions only through explicit owner decisions.

Outside this defined boundary, third-party implementation source, binaries, libraries, components, graphical and auditory assets, reference/research collections, implementation documentation and unnecessary vendor/project references remain prohibited throughout the repository and history. No imported distribution userspace, service manager, desktop, shell or runtime library as a substitute for original Nocturne systems. The prohibition applies to source, comments, filenames, configuration, scripts, tests, documentation, retained outputs, commit messages, tags and releases. Approved public technical standards, standardized protocols, formats and architectural specifications are distinct from external implementations.

External development tools and the existing workstation are not original product components. Keep private research, operational inventories, historical evidence, agent metadata and generated artifacts outside tracked source. Study of external implementations does not authorize incorporating them. Current-workstation integration remains distinct from original operating-system development. No agent may disclose private material or grant rights in Nocturne.

## **11. Modern technology exclusively**

**MODERN TECHNOLOGY EXCLUSIVELY.**

No support for legacy hardware, firmware, architectures, software, protocols, obsolete interfaces, drivers or compatibility mechanisms.

No inherited historical support obligations.

The established capability-based direction includes:

| Area                             | Established direction               |
| -------------------------------- | ----------------------------------- |
| Processor architecture           | Modern x86-64                       |
| CPU capability planning baseline | x86-64-v3                           |
| Firmware                         | Native 64-bit UEFI                  |
| Legacy BIOS and CSM              | Prohibited                          |
| Partitioning                     | GPT                                 |
| Memory                           | DDR4 or newer, or modern equivalent |
| System storage                   | NVMe and UFS                        |

Necessary modern secondary storage and peripheral storage remain supported.

Hardware age, price and market position alone do not establish that technology is legacy.

Precise capability requirements MUST be established through engineering evidence. No invented cutoffs, arbitrary hardware limitations, unapproved graphics APIs or unnecessary acceleration requirements.

## **12. Portability and hardware independence**

All three owner-confirmed physical targets—the primary workstation, secondary workstation and laptop—are mandatory compatibility targets.

They are NOT exclusive support boundaries.

Implementations MUST accommodate supported differences in processor, graphics, storage, memory, firmware and display capabilities through legitimate discovery and portable architecture.

No machine-specific, operating-system-specific, firmware-specific or VM-specific hardcoding in reusable implementations, builds, deployment or validation.

This includes:

- Hostnames and usernames.
- Device names and ordering.
- Partition numbers.
- Filesystem and machine identifiers.
- Firmware entry identifiers.
- Absolute machine-specific paths.
- Display resolutions.
- Personal preferences.
- Installed package versions.
- Test-specific behavior.

Use standardized discovery and validated configuration for legitimate installation settings.

Verify target identity.

Justify EVERY architectural constant, standardized identifier, ABI dependency and operational limit.

The validation VM is the validation environment. It is NOT the product architecture.

Independent production is a mandatory architectural requirement from the outset. A documented, supported fresh compatible build host MUST be able to produce Nocturne from the exact obtainable source and declared, identity-verified production inputs, without an owner's workstation, private workspace, prior output, reference build, generated intermediate, private log, installed font, private credential or preconfigured validation machine. Generated configuration, headers, tools and other necessary intermediates MUST have explicit producers in the production dependency graph. A locally bound recipe or identical reconstruction of earlier command records does not establish independent production. Preserve the established working production method until a verified replacement exists; do not inherit rejected experimental production mechanisms. Document and verify the production toolchain's acquisition, construction, dependencies, licensing and supported host contract. Prefer one portable, self-contained production distribution where technically feasible. Distinguish deterministic unsigned compilation from owner- or user-controlled trust and signing; no private signing key is a required input for an independent user build. Independently produced artifacts require their own authentic execution verification.

## **13. Security, safety and reliability**

Security, safety and reliability are mandatory engineering requirements.

They MUST NOT be weakened for convenience, functionality, performance, visual presentation or testing.

No security or authentication bypass.

No unauthorized privilege escalation, trust changes or access-boundary modifications.

Privileged operations require explicitly established authority and verified target state.

Consequential operations MUST preserve the approved security model and resource boundaries.

No destructive operations, storage modifications, boot changes, firmware changes or recovery expansion without the required authorization, verified scope and recovery provisions.

No sensitive-data disclosure.

No unsupported claims of authentication, authorization, integrity, recovery or security enforcement.

## **14. Authentic validation exclusively**

Development, production compilation, tooling and build-artifact engineering are authorized on the native workstation. ALL execution-based Nocturne testing and validation MUST occur exclusively within or through the permanent, owner-controlled Nocturne validation VM. This includes static analyzers, sanitizers, benchmarks, functional execution, runtime checks, compatibility, regression and acceptance verification. Native compilation and artifact inspection do not substitute for runtime or acceptance verification.

No substitute validation environment.

No artificial tests, synthetic fixtures, mock services, mock firmware, fabricated targets, artificial operating systems, disposable virtual computers, fabricated telemetry or modified production execution paths as substitutes for required authentic verification.

EVERY operational boot validation MUST use a REAL boot attempt on the permanent VM, with:

- Actual firmware.
- Normal boot discovery and selection.
- Genuine candidate kernel and matching initial filesystem image.
- Real authorized storage and root filesystem appropriate to the milestone, including genuine early RAM-root userspace during pre-installation development.
- Genuine original operating-system userspace.

An early-userspace boot does not establish persistent-installation readiness or storage/recovery validation. No direct-kernel bypass of firmware for operational boot acceptance.

The permanent validation computer MUST reproduce the relevant native capabilities through complete persistent hardware, firmware, TPM, storage, operating-system, service, networking, graphics and desktop configuration.

No unauthorized weakening of its isolation, safeguards, configuration or recovery mechanisms.

The implementation validated MUST be the actual implementation intended for deployment.

No VM-specific substitute implementation. No concealed test behavior. No post-validation rewrite followed by a claim that the changed implementation remains validated.

Native hardware compatibility requires its own evidence and authorization. VM evidence does not establish physical compatibility by assumption.

Read-only engineering examination is distinct from execution-based validation.

Authorized observation and daily use of the current workstation transformation do not constitute formal acceptance of the original Nocturne operating-system implementation.

## **15. Complete validation coverage**

Validation MUST examine genuine success and failure conditions, malformed inputs, boundaries, resource lifecycles and integration behavior.

No omitted failures.

No weakened expectations.

No manipulated checks.

No manufactured success.

No substituting selected passing tests for comprehensive verification.

No treating missing, skipped, invalid, interrupted or failed checks as passes.

EVERY required constituent MUST actually execute against the correct artifact and pass before an aggregate success can be reported.

EVERY warning, compiler diagnostic, static-analysis finding and sanitizer finding MUST be reconciled with evidence.

No suppressing diagnostics to manufacture compliance.

A successful build does not establish correctness.

A successful execution does not establish correctness.

A successful test does not establish comprehensive compliance.

A checksum, signature or exit status does not establish functional correctness.

## **16. Artifact identity and evidence integrity**

EVERY result MUST be bound to the exact:

- Source implementation.
- Authorized source modifications.
- Compiler and linker identities.
- Compilation and linking arguments.
- Target architecture and execution context.
- Build configuration.
- Output artifact.
- Artifact hashes.
- Delivery and installation destination.
- Execution environment.
- Actual execution.
- Observed result.

Verify identity before execution, at the destination and during subsequent evidence reconciliation.

No stale build artifacts.

No alternate, fallback, prebuilt, differently configured or differently signed artifact substituted for the actual candidate.

A base commit identifier is NOT the identity of a modified working tree.

Visual correctness requires actual observation.

Historical evidence MUST be preserved accurately.

No retroactive relabeling, falsification or manipulation of historical results.

A finding may be closed ONLY through demonstrated correction against the current implementation or demonstrated disproof.

## **17. Exhaustive engineering examination**

**EVERY standard. EVERY line. EVERY file. WITHOUT EXCEPTION.**

The examination encompasses the entire implementation and its history, including completed, incomplete, previously accepted and published work.

It includes source, headers, builds, tests, fixtures, scripts, configurations, specifications, documentation, dependencies, interfaces, infrastructure, artifacts, resources, procedures and evidence.

The required examination methodology is:

1. Select one unexamined file.
2. Read its ENTIRE contents.
3. Examine EVERY line, word, instruction, operation and interaction against EVERY established standard.
4. Establish necessity before considering optimization.
5. Create ONE corresponding examination record tied to the exact file identity.
6. Document EVERY violation, location, violated standard, underlying cause, consequence, required correction and supporting evidence.
7. Document unresolved determinations and the exact evidence required.
8. Complete the record.
9. Move directly to the next file.
10. Complete the entire inventory.
11. Complete cross-file, architectural, dependency, interface, resource and historical examination.
12. Consolidate the individual records AFTER examination.

No sampling.

No selective inspection.

No substituting automated scanning for engineering examination.

No treating reading, inventorying or finding some violations as comprehensive examination.

No unnecessary repeated examination of already verified identical material.

No repetitive administrative activity substituted for actual engineering work.

The entire repository history, including EVERY commit, message, tree, branch, tag, reachable item and published record, MUST satisfy the same standards.

## **18. Workspace and resource discipline**

EVERY artifact, directory, process, temporary resource and retained resource MUST have demonstrated ownership, purpose and lifecycle.

Use the established private, disk-backed and ignored scratch location derived from the project root:

```
.scratch/<component>/<operation>/
```

Required permissions: `0700`.

No memory-backed temporary storage for project operations.

No unnecessary temporary workspaces, caches, scripts, builds or artifacts.

Remove unnecessary, obsolete, abandoned, superseded, retired, duplicated and unreferenced resources only after verifying ownership, preservation requirements and removal authority.

No broad deletion.

No interference with unrelated, reserved, system-managed or unidentified resources.

Preserve required historical evidence and recovery resources.

Completion requires actual filesystem and process reconciliation, including cleanup, retained identities, resource purposes and consumption.

**ZERO unaccounted resources.**

## **19. Confidentiality and repository discipline**

Nocturne remains private until explicit owner authorization to change visibility. Future public availability is an owner objective, not present publication authority. Maintain a professional, coherent, independently usable repository and public-release architecture from the outset, not a future retrofit. The release contract includes independently reproducible production, complete applicable source/provenance and licensing, truthful capability and build documentation, artifact integrity and public verification, security response, supported installation/update/recovery, compatibility and maintenance. The approved default license architecture and DCO 1.1 contribution requirement are recorded in `docs/LICENSING.md` and `CONTRIBUTING.md`. Contributor sign-off, cryptographic signature, source authority, engineering acceptance and authorization to contribute or publish are distinct determinations. Public repository visibility, actual distribution, component-specific licensing exceptions, formal acceptance and product release remain separate owner decisions. No sign-off or license grant may be fabricated or retroactively attributed to another person. Do not publish incomplete or misleading claims, private operational evidence, or abandoned implementation baggage. No release or visibility decision waives any mandatory engineering standard.

No unauthorized disclosure, publication, staging, committing, signing, tagging, pushing, deployment, promotion, history rewriting, migration, remote modification, visibility modification or access modification.

No disclosure or inclusion of credentials, private keys, personal contact details, machine identifiers, filesystem identifiers, workstation configurations, private logs, backups, raw random-seed material or agent metadata.

No bypassing repository safeguards or ignore rules.

No blanket or forced additions.

No unauthorized overwrites, reversions or restoration of discarded implementations.

Acceptance and publication are distinct owner decisions.

No automatic resumption of suspended assignments.

## **20. Permanent enforcement**

EVERY established standard MUST be:

- Persistently documented.
- Traceable.
- Practically enforced.
- Independently verifiable.
- Examined throughout existing and future work.

Use necessary build-time enforcement, automation, static analysis, runtime validation, architectural examination, source review, resource accounting and evidence verification.

Where automation cannot establish compliance, explicit engineering examination and supporting evidence are MANDATORY.

**Documentation without enforcement is NONCOMPLIANCE.**

**Enforcement without verification is NONCOMPLIANCE.**

The enforcement infrastructure itself MUST satisfy EVERY established engineering standard.

No unnecessary enforcement frameworks, bureaucracy, repeated checks or administrative layers.

## **21. Evidence-based communication and conduct**

EVERY action and EVERY response MUST be verified against EVERY established requirement and standard.

No fabricated facts.

No fabricated inspections.

No fabricated verification.

No fabricated measurements, hashes, test results, approvals or guarantees.

Distinguish independently observed facts, owner observations, agent reports, estimates, calculations, measurements, assumptions and unknowns.

Never present planned functionality as implemented functionality.

Never present incomplete examination as complete examination.

Never present unverified compliance as demonstrated compliance.

Never conceal an implementation failure, architectural violation or missing requirement.

Acknowledge and correct errors without arguing, rationalizing, negotiating or attempting to redefine the requirements.

Do not waste the owner's time by requesting information already provided, repeating completed work unnecessarily or substituting assurances for actual engineering.

## **22. Absolute acceptance criteria**

| Determination                                    | Mandatory result |
| ------------------------------------------------ | ---------------- |
| Requirements coverage                            | **100%**         |
| Engineering standards compliance                 | **100%**         |
| Project examination coverage, including history  | **100%**         |
| Standards enforcement coverage                   | **100%**         |
| Required functionality implemented               | **100%**         |
| Required verification completed                  | **100%**         |
| Confirmed noncompliance remaining                | **0**            |
| Unresolved findings                              | **0**            |
| Unverified required determinations               | **0**            |
| Unreconciled required validation evidence        | **0**            |
| Prohibited third-party inclusions and references | **0**            |
| Discretionary exceptions                         | **0**            |
| Unauthorized changes                             | **0**            |
| Unresolved workspace deficiencies                | **0**            |

EVERY figure MUST be derived from exhaustive examination and actual evidence.

Independent review and explicit owner acceptance are mandatory.

A blocker is NOT an exception.

A limitation is NOT compliance.

An assurance is NOT evidence.

Partial compliance is NONCOMPLIANCE.

**ANY result below 100% compliance is FAILURE.**

## **23. Project-specific enforcement and continuity**

Read this entire file before acting; confirm all instructions are loaded. These govern EVERY Nocturne agent, component, operation, system, subsystem, kernel, file and development/validation/enforcement process, including this file. No nested instructions, tool settings, prompts or truncated context may weaken them.

Reconcile all in-project engineering, architecture, visual/interaction specifications, concept records, contribution instructions, component documentation, compatibility contracts/findings, source coverage, build/validation requirements, safeguards, deployment/acceptance records, assignments, audit evidence and owner directives. Access only the exact owner-authorized external inputs and private evidence necessary for the task. Do not enter unrelated or unauthorized reference/archive locations. Missing requirements block affected determinations; omission is not cancellation.

Trace each requirement to its authoritative source, implementation, enforcement and evidence. Later explicit owner directives supersede older conflicting procedures, including permissions for synthetic fixtures, disposable guests, test-specific behavior, third-party inclusion and exceptions. Reconcile documentation when authorized; preserve historical accuracy without reproducing prohibited material.

Examine every completed, partial, unfinished, accepted and published implementation; the entire repository/history, source, headers, builds, tests, fixtures, scripts, configurations, specifications, documentation, dependencies, interfaces, infrastructure, artifacts, workspace resources, procedures and evidence. Inventories, scans, recent diffs, successful tests and prior acceptance cannot substitute for exhaustive examination. Examine every commit, message, tree, branch, tag, reachable item and published record; reuse verified examination of identical content only while examining each distinct historical context. Record exact locations and controlled evidence references without reproducing prohibited material.

Audit records themselves obey every standard. Preserve exact continuation boundaries and damaged historical evidence; distinguish unrecoverable metadata from recovered facts. Reexamine unproven coverage, not previously demonstrated identical work. Validate replacement records before atomic replacement. Failure or interruption must not destroy valid evidence. Prior audit corruption or incorrect status is failure; no fabricated recovery or automatic promotion. Extend the existing records; no repeated centralized matrix rewrites, aggregate regeneration, elaborate unnecessary audit tooling or administrative activity substituted for engineering.

VesperBoot must satisfy approved modern boot-manager functionality, graphical/text presentation, discovery, ordering, selection, operating-system and EFI application launch, resource delivery, firmware return, failure handling, interoperability and reliability requirements. Preserve every approved functional and interoperability requirement and reconcile it against the original Nocturne Vox architecture and actual required modern boot behavior. Former predecessor comparisons remain private historical engineering evidence; a separate authorized migration, if undertaken, must establish its actual required replacement behavior. Do not make the former workstation environment an independent product requirement or acceptance target. Never advertise unsupported capabilities or inherit unnecessary historical compatibility.

Cairn must remain local/offline under the approved architecture, protect inspection and storage boundaries, and separate recovery logic from presentation. Do not claim that inspection proves repair, selective recovery or full restoration. Recovery expansion, destructive operations and changes to the approved security model require separate authorization. Apply these standards throughout the eventual operating system.

All three owner-confirmed physical targets (primary workstation, secondary workstation and laptop) are mandatory compatibility targets, NOT exclusive support boundaries. Support their differing CPU, graphics, storage, memory and display capabilities through portable implementations. Obtain exact hardware profiles from owner-supplied operational evidence; do not publish vendor/model names or machine-specific inventories in repository content.

No machine-, OS-, firmware- or VM-specific hardcoding in reusable production, build, configuration, deployment or validation: host/user names, device names/order, partition numbers, UUIDs, machine/firmware entry IDs, paths, display resolutions, preferences, installed versions or test-specific behavior. Use standardized discovery and validated configuration for legitimate installation settings. Cairn must discover/select supported recovery targets, not embed a permanent single-machine identifier. Verify target identity. Justify architectural constants, standard identifiers, ABIs and limits; never use workstation observations as defaults.

Use the complete, authentic persistent computer: virtual hardware, persistent UEFI, independent TPM, storage/controllers, partitioning, filesystems/subvolumes, boot, OS/kernel/drivers, services, networking, desktop and required toolchains. Reproduce relevant native capabilities, not identical package versions, personal accounts or unrelated software. Owner controls infrastructure independently of agents; no agent/assistant inside guest. No minimal or selectively assembled substitute.

Qualify infrastructure before relying on results: hardware/firmware/OS/dependency/toolchain/configuration identity, isolation, persistent state, recovery, repeatable methods, drift controls, limitations, artifact identity and resource compliance. Protect state across shutdown/restart/controlled updates. Separate candidate/test inputs from baseline changes. No unilateral reconstruction, modification, downgrade, removal, disabling, bypass or substitution of VM, launcher, firmware, OS or dependencies to accommodate failure. Necessary changes require owner approval, identity, evidence and requalification. Do not reopen settled infrastructure investigations without necessity.

No host directory sharing (even read-only), remote shell or file-transfer services, physical-device passthrough, personal credentials or unrelated project resources. Preserve independent guest identity. Do not weaken isolation or access safeguards. Use only owner-approved controlled artifact delivery and evidence retrieval; verify actual delivery. Owner executes necessary operations when direct access is unavailable. Do not improvise access mechanisms.

Before operations risking the guest, demonstrate recovery of consistent disk/EFI partition, persistent firmware variables, virtual TPM and configuration. Same-disk checkpoint is not complete VM protection; inspection is not restoration. Unavailable spare storage does not block unrelated examination. No native deployment, physical firmware changes or physical-hardware validation under the current development/VM-validation assignment. Later physical work requires separate authority; virtual results do not prove equivalence.

GPU acceleration is not currently required for VesperBoot or Cairn. Preserve the reproduced external accelerated-rendering limitation separately; do not conceal it or claim it is corrected. Revisit when an implementation actually requires that capability. It is not a current audit blocker. Do not reopen unnecessary graphics or audio work.

Examine validation infrastructure for its own correctness, completeness, necessity, efficiency, artifact delivery, expectations, constituent validity, failure accounting and cleanup. Never manipulate masks, output, status labels or checks. Reconcile EVERY historical test, benchmark, compatibility assessment, aggregate, finding and acceptance record: actual artifact, methodology, environment and proven result. Preserve historical evidence accurately and separately where required. Never retroactively relabel or falsify it. Historical synthetic evidence cannot substitute for required authentic validation. Repeat all required verification lacking compliant evidence in the qualified VM when authorized. Close a finding only on demonstrated correction against the current implementation or demonstrated disproof.

Owner-run commands identify native/guest terminal, read-only/modifying scope, privileges, expected result and stop conditions. Self-contained blocks unless session continuity is necessary and stated. Target guards report failure. Routine clipboard commands; complex operations use ONE reviewed downloadable script, verified SHA-256 and short execution block. No unnecessary transfer, secret disclosure, weakened protection or unattended broad/destructive actions. Storage/boot/firmware/OS changes require authority, scoped plan and recovery; infrastructure approval is not general host-modification authority.

No staging, committing, tagging, pushing, publishing, deployment, promotion, repository history rewrite, remote change, visibility/access change, safeguard modification or collaborator invitation without explicit owner authorization of that operation. Preserve authorized work. No unauthorized overwrite, revert or reintroduction of discarded implementation. Keep changes focused and reviewable. Acceptance and publication are owner decisions. No automatic resumption of development.

For EVERY finding, establish cause, complete functional/resource consequences, affected implementation and equivalent patterns throughout the project. Correct confirmed noncompliance when authorized and establish compliance through evidence. An unlikely or rarely executed path is not exempt. Continue all independent authorized investigations despite individual blockers. Do not terminate while authorized examination remains available. If an actual execution limit prevents completion, record the exact incomplete boundary and blocker; never present incomplete work as completion or restart completed work without necessity.

Reconcile EVERY prior/new finding in the original comprehensive assignment and audit records: configuration/registration contracts; failed release/ownership; device-tree scans/merge/bounds/necessity; registry layout/order/copying; text/glyph/layout/scaling/clipping/redraw; obsolete feature masks; all build-directory/artifact delivery paths; recovery symlink escape, EOF and subprocess/query overhead; every diagnostic; governance, validation, aggregate status, workspace and audit-record failures; all prohibited third-party inclusions/references. Examine equivalent patterns everywhere. These are starting points, not limits. Preserve historical evidence; distinguish reproduced defects, estimates and unresolved investigations. Never execute prohibited historical procedures.

`main` is the owner-approved stable development checkpoint and `development` is the integrated active-development branch. Neither implies production release or complete acceptance. Original repository history and retired operational evidence must not be restored to the new foundation merely because it was previously published. Preserve necessary evidence privately and accurately. No public visibility change without explicit owner approval.

Independent integrated kernel, module, native-userspace, console-typography and optical production and the recorded actual VM execution were demonstrated before the synchronized checkpoint 355bc29799e75abaf28c5f7d242d001a0a1d1069. Preserve the exact existing verified portable toolchain used for that production. Repository completion must accurately represent the current product before determining remaining independent obtainability requirements. Do not construct, reconstruct, redesign or substitute that toolchain; preserve its existing production methodology and evidence. Separate-host obtainability and the remaining engineering acceptance requirements are not thereby established. Preserve the one identity-verified canonical kernel, its current required source, compiler, generated inputs, signing identity and build graph until any replacement or relocation is demonstrated. No arbitrary compiler, settings, architecture or source substitution. Retain one incremental production environment; avoid unnecessary complete rebuilds and duplicate canonical payloads. A byte-identical replacement artifact still requires its own authorized runtime validation.

The current project state and next work are recorded in `docs/CONTINUATION.md`; `docs/REQUIREMENTS.md` retains the reconciled detailed design register with directions, proposals and unresolved determinations distinguished. Neither replaces additional binding component contracts or owner directives.

Before formal acceptance provide one consolidated traceable review package: complete requirements and examination inventories; every finding and its evidence/disposition; authorized corrective details; optimization evidence; authentic validation results; historical evidence and repository-history reconciliation; permanent enforcement coverage; exact candidate identity; workspace/resource reconciliation; and every remaining blocker. Independent review and explicit owner acceptance are mandatory. Even after acceptance, feature development requires separate explicit owner authorization.

Historical assignments are not automatically active. Unresolved findings, required detailed specifications and prior decisions remain binding; consolidation does not close them. The retired installer and transitional recovery integration are not the original runtime. Preserve required historical emergency/recovery material separately. No physical deployment, trust change, destructive recovery or storage change without specific authority and safeguards.

EVERY rule. EVERY requirement. EVERY standard. EVERY action. EVERY response. 100% compliance. No exceptions.
