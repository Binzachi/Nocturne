# Direct kernel production recipe

This directory retains 67 fixed-configuration CMake/Ninja text templates. `templates.sha256` binds their current bytes. The original retained template representation used explicit path bindings in place of eight absolute prefixes; the integrated production now changes the module BTF wrapper and its consuming rules to use an explicit content-preserving base-BTF artifact, and makes Modpost symbol-version publication content preserving. The other 66 template bytes remain unchanged. Historical filenames and the original template hashes remain recorded at the preceding source revision.

## Historical materialization interface

The following is retained for provenance of the prior bound template representation. It is not a standalone supported build of the integrated kernel: the current BTF wrapper requires a third argument which the integrated `final-modules.cmake` supplies. Use the integrated producer for actual production. This historical materializer is not independently qualified as a standalone current production entry point.

Run `cmake -P materialize.cmake` with all of the following `-DNAME=/absolute/path` arguments before `-P`:

| Binding | Required input |
| --- | --- |
| `N_OUTPUT` | New private destination for the materialized recipe |
| `N_DIRECT_RECIPE` | Location to which the generated recipe refers (normally its intended source directory) |
| `N_DIRECT_BUILD` | Intended direct kernel build directory |
| `N_KERNEL_SOURCE` | Exact maintained C23 kernel source |
| `N_GENERATED_ROOT` | Exact retained generated/reference build inputs |
| `N_COMPILER_DIR` | Established compiler executable directory |
| `N_GCC_RUNTIME` | Established compiler runtime and headers directory |
| `N_HOST_INCLUDE` | Required host development header directory |
| `N_HOST_BIN` | Required host development tool directory |

The existing recipe contains unquoted shell paths, so the initial binding contract requires canonical, absolute, restricted ASCII path spellings. The owner must verify actual input ownership, identities, directory boundaries, permissions and toolchain closure before using any generated recipe. Materialize into private disk-backed scratch, not into a tracked source directory. The materializer does not configure or execute the generated build.

The earlier authorized native binding reproduced the original 67 recipe files byte-for-byte at its historical source revision. That evidence does not describe the changed BTF wrapper or establish independent execution of materialized historical templates at the current revision. Preserve the original binding and active native graph privately. The integrated consumers provide their own generated inputs and explicit production dependencies; do not supply prior reference intermediates to the integrated workflow.

The canonical module-finalization recipe is separate. Private signing keys, generated objects, host binding values and current production logs do not belong in the tracked repository.

## Integrated production interface

The [integrated producer](../portable/INTEGRATED-PRODUCTION.md) provides the generated inputs from its own declared graph and binds the exact current templates and consumers to reconstructed production tools. Its complete fresh kernel/module production and actual boot have been demonstrated on the current compatible host. Preserve the accepted prior native graph, original sealed archive and historical evidence. Separate-host portability, full change-driven incremental equivalence and comprehensive engineering acceptance remain open. See the [independent production contract](../../README.md#independent-production-and-distribution-contract).
