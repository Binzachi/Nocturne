# Building Nocturne Vox

Nocturne Vox is a development-stage Linux-based operating system. The maintained Linux 7.3.9 source, exact configuration, ordered transformations, original native implementation and implemented console typography are maintained here. Use the exact existing verified portable production environment; neither reconstruction nor substitution of that environment is required.

## Production and validation status

The independent production interface has completed a fresh anonymous signed-source acquisition, authenticated upstream source extraction, acquisition of the existing portable distribution, independent module-signing identity generation, C23 kernel and module production, cryptographic verification of all 5,859 signed modules, original native userspace and UEFI optical-media production. The resulting kernel was actually booted in the permanent validation VM, where its exact build ID, native init and command environment, enforced module signatures, live independently signed loop module and inspected unprivileged session were observed. This was the Review 06 private qualification using the signed public-source checkpoint and the exact source corrections consolidated here.

The direct acquisition of those consolidated sources from a new signed checkpoint and public obtainability of the delivery resources require their own qualification. The positive module observation is not comprehensive module-runtime or loop-device I/O validation, EFI Secure Boot enforcement, physical-hardware validation, persistent installation or formal product acceptance.

## Inputs

The maintained [kernel contract](../kernel/README.md), [historical integrated production record](../kernel/production/portable/INTEGRATED-PRODUCTION.md) and [portable production record](../kernel/production/portable/README.md) establish the existing production methodology and provenance. The launcher selects exactly 197 authenticated production source paths, rather than checking out the complete maintained tree. The existing producer independently reconstructs the maintained source from the exact pristine upstream Linux source and ordered transformations; it does not use historical kernel binaries or build intermediates.

The intended independently obtainable delivery consists of the bound `nocturne-build.sh` launcher, the unchanged integrated portable production archive, public project and upstream verification certificates, authenticated checksums, and the applicable redistribution notices and corresponding-source access. The filenames and hashes below define the candidate delivery contract, not a statement that the resources have been published.

| Input | SHA-256 |
| --- | --- |
| `Nocturne-Production-7.3.9-x86_64-integrated.tar.zst` (220,297,494 bytes; exact existing extended archive) | `25e066c28c41355ba46fe53579a10e82be4ff0c7af26914502cec01bf170645f` |
| `project-public.gpg` | `9da5f35a4de189a753e9a70a04cc6e90596fded5dc06eb29654936dec341e92e` |
| `linux-release-public.gpg` | `8467aa3e7270895f8d1e27a274ea37cffffaa8d204eb4cf4991f296a8f12fc6f` |
| Upstream `linux-7.3.9.tar.xz` | `0b4e36affa68dcfe85fee4575e1760060fbf5d47b1794d63f9509c1a5dcc34ae` |
| Upstream `linux-7.3.9.tar.sign` | `75906f82aab1d58dc393e9920891758102766c4769d1ecc68e38e1d820b0fd09` |

Independently establish trust in the project signing fingerprint `4C89F5C2A098D1AE381D2714297C352023FD6175` and Linux release primary fingerprint `647F28654894E3BD457199BE38DBBDC86092693E` through authenticated sources. Verify the detached signature over the delivery checksums before executing the bound launcher. A fingerprint supplied by an untrusted download alone does not establish trust. The launcher verifies the signed project commit and annotated tag, exact selected source bytes, exact upstream release signature and exact acquired distribution. It does not modify the system trust store.

The [launcher source template](../kernel/production/portable/nocturne-build.sh.in) is deliberately unbound: its commit, tree, annotated-tag name and tag-object identity must be substituted after the source checkpoint is signed. This avoids a self-referential commit hash. The bound launcher is a separately authenticated delivery artifact, not an unverified script from a moving branch. No publication URL or permission is implied by this preparation.

## Host and resource configuration

Use a compatible unprivileged x86-64 Linux host, non-setuid root-owned Bubblewrap, the existing host utility interfaces, and owner-controlled disk-backed source and build storage supporting same-filesystem reflinks. No host compiler replacement, package installation, or systemd target dependency is required. The launcher validates host capabilities and established admission guards before production. The 30 GiB unsigned-production and 12 GiB signing/finalization free-storage guards are stage-specific; they are not universal hardware minimums.

Once the authorized delivery files and their authenticated checksums are available and verified, place the bound launcher, exact archive and public certificates in one owner-controlled directory. From an existing owner-controlled workspace:

```sh
bash /path/to/delivery/nocturne-build.sh --plan
bash /path/to/delivery/nocturne-build.sh
```

The first invocation only shows resolved settings. The second displays them before interactive authorization. The default delivery directory is the launcher directory; `--delivery-directory` selects another existing directory. The working directory is the default workspace parent, with optional `--work-dir`, `--source-dir`, `--build-dir`, `--out-dir` and `--log-dir` settings. Sources and build storage must support the established reflink contract. Each run uses fresh private children and never overwrites an existing build.

- `--jobs` and `--btf-jobs` accept explicit counts; zero requests automatic selection. Ordinary jobs use the effective CPU and RAM scheduling budget. Automatic BTF links use distinct available physical cores, bounded by effective CPU and ordinary-job budgets, with a reported logical-budget fallback when topology is unavailable. Manual BTF selection may exceed the recommendation but not the selected ordinary Ninja job count. The exact BTF encoder arguments are unchanged.
- `--ram-budget-mib` and `--load-average` are scheduling inputs, not hard resource caps. `--cpu-quota` (percent of one CPU), `--memory-max-mib`, and `--measure` use an existing supported cgroup-v2 host user scope. The optional host systemd scope is not an operating-system component or mandatory production dependency. Unsupported requests fail rather than silently weakening the limits.
- `--signing-mode generate` creates a new independent signing identity; `--signing-mode reuse --signing-cert FILE --signing-key FILE` selects a compatible independent pair. The actual certificate encoding, private-key ownership/mode and public/private identity are verified. No historical private key is required or distributed. No unsigned final-product mode is provided.
- `--progress compact|detailed|verbose` selects live presentation. Complete underlying stage logs are retained. `--accept-defaults` skips customization, not authorization. `--help` lists all options.

## Production output and limitations

The exact acquired archive is verified before extraction. Its original compiler/root identities and layout are preserved, with the established selected recipe and independent public-trust bindings applied only to the acquired copy. The producer uses the exact C23 configuration and arguments and CMake/Ninja graph. Kernel and module production, signing, native userspace, console bitmap production and UEFI optical-media construction retain their distinct receipts. The fresh optical output is `production/media-work/media/boot.iso` within the build operation unless an output parent is selected. Preserve operation receipts on failure; do not hide a failed phase with an unreported resume.

Actual boot must be established separately for a new production candidate. The optical layout has not been qualified as a general USB installer. No physical deployment, persistent installation, repository mutation or publication is performed by the production launcher. Public delivery is subject to separate owner authorization, confidentiality review, exact redistributed-file license and notice coverage, and complete applicable corresponding-source access; ordinary external host tools that are not distributed are not product components. See [licensing](LICENSING.md).
