# Direct kernel production recipe

This is the retained fixed-configuration CMake/Ninja recipe, represented as 67 text templates. `templates.sha256` binds every template. The only transformation of the previously executed recipe is replacement of eight absolute location prefixes by explicit path bindings. No compiler flags, command order, dependency lists, link membership or output rules were changed. Historical internal filenames are retained because the recipe refers to them.

## Materialization contract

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

The authorized current native binding must reproduce all 67 original recipe files byte-for-byte. This establishes preservation of the established recipe for that binding, not validity for other bindings, complete build independence, equivalent compilation on another machine, optimization compliance or runtime acceptance. The current direct production recipe still requires retained generated inputs, reference command records, hosted tools and other recorded dependencies. Do not remove those dependencies or replace the active graph until their necessity and replacement are established. Further source relocation, configuration and runtime verification require their own authorized evidence.

The canonical module-finalization recipe is separate. Private signing keys, generated objects, host binding values and current production logs do not belong in the tracked repository.

## Required transition to independent production

This retained representation is an intermediate source contract, not the final public build interface. The future documented clean-input producer must supply `N_GENERATED_ROOT` from its own declared graph, and all other bindings from verified obtainable inputs and selected output locations. It must not require the original reference build, historical command captures, workstation-specific state or failed experimental launchers. See the [independent production contract](../../README.md#independent-production-and-distribution-contract). Preserve the active native graph and necessary inputs until the independently produced candidate has passed the authorized equivalence and execution gates.
