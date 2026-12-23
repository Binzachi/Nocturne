#!/bin/bash
# Private operational driver; CMake/Ninja own the actual production graph.
set -Eeuo pipefail
umask 077
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 3 && ($1 == verify || $1 == source || $1 == build) && $2 =~ ^[0-9a-f]{64}$ && $3 =~ ^[0-9a-f]{64}$ ]] || fail 'Invalid namespace phase or selected trust identities.'
readonly mode=$1 pem_hash=$2 der_hash=$3
phase=mount-contract
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\n" "$phase" "$rc" > "/evidence/namespace-status-$mode.tsv"; exit "$rc"' EXIT
readonly prefix=/opt/nocturne/compiler cc=/opt/nocturne/compiler/bin/gcc target_cc=/opt/nocturne/compiler/bin/xgcc
readonly frontend="$prefix/libexec/gcc/x86_64-pc-linux-gnu/16.2.1" runtime_dir="$prefix/lib/gcc/x86_64-pc-linux-gnu/16.2.1"
for p in /usr /opt/nocturne/compiler /etc /recipe /produce.sh /public-module-certificate.pem /trust-verifier; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected read-only mount: $p"
done
[[ $PATH == "$prefix/bin:/usr/bin:/bin" && ! -e /home && ! -L /home && ! -e /root && ! -L /root && ! -e /signing-key.pem && ! -L /signing-key.pem ]] || fail 'Unexpected filesystem exposure.'
# Validate the phase-specific writable mount and its initial directory inventory.
awk '$5=="/work"{n++;if($6!~/(^|,)rw(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail 'Expected private writable operation mount.'
case $mode in
    source) expected_work_layout=$'d\thome\nd\ttmp' ;;
    verify|build) expected_work_layout=$'d\tbuild\nd\thome\nd\ttmp' ;;
esac
actual_work_layout=$(find -P /work -mindepth 1 -maxdepth 1 -printf '%y\t%f\n' | sort) || fail 'Cannot inspect private operation directory.'
[[ $actual_work_layout == "$expected_work_layout" ]] || fail 'Unexpected private operation directory membership.'
# The fixed build namespace is the only /work subtree selected by Ninja rules.
readonly unexpected_work_path='/work/(?!build(?:/|[[:space:]"\x27;|&)=]|$))|/work/build(?:/[^/[:space:]"\x27;|&)=]+)*/\.\.(?:/|[[:space:]"\x27;|&)=]|$)'
phase=compiler-interface
printf '\n=== VERIFY THE ACTUAL PRIVATE DRIVER, FRONTEND AND ASSEMBLER BINDINGS ===\n'
[[ -f $target_cc && ! -L $target_cc && $(realpath -e -- "$target_cc") == "$target_cc" && "$target_cc" -ef "$cc" && $("$target_cc" --version | head -n1) == 'xgcc (GCC) 16.2.1 20261212' ]] || fail 'Private canonical target driver differs.'
[[ $(realpath -e -- "$frontend/as") == /usr/bin/as ]] || fail 'Prefix assembler does not resolve to authenticated private Binutils.'
printf '%s  %s\n' c9be279dc6605836312e15cd9c905f2e92b549c2706e02dce31e87daedd48630 "$target_cc" 764c412410bed11adf0c9653f2a4d53b8af1258b4c492a10763d433f9fac2043 "$frontend/cc1" 3dfdf6007545ea36176c350eef201d1ece55c347a182697bb5f9bac815a1f34b /usr/bin/as 4d83828f709f0eade25bcae2f4a2508c47db2f01b58daaca5c1c4cefce897847 /usr/bin/ld | sha256sum --check --strict
for order in configuration producers; do
    case $order in configuration) opts=("-B$runtime_dir/" "-B$frontend/");; producers) opts=("-B$frontend/" "-B$runtime_dir/");; esac
    for tool in cc1 as ld; do
        actual=$("$target_cc" "${opts[@]}" "-print-prog-name=$tool")
        [[ $actual == /* ]] || actual=$(command -v "$actual") || fail "Unresolved compiler program: $tool"
        case $tool in cc1) expected="$frontend/cc1";; *) expected="/usr/bin/$tool";; esac
        [[ $(realpath -e -- "$actual") == "$expected" ]] || fail "Incorrect $order program: $tool -> $actual"
        printf '%s\t%s\t%s\t%s\n' "$order" "$tool" "$actual" "$expected"
    done
    actual=$("$target_cc" "${opts[@]}" -print-libgcc-file-name)
    [[ $(realpath -e -- "$actual") == "$runtime_dir/libgcc.a" ]] || fail 'Incorrect compiler runtime selection.'
    printf '%s\tlibgcc.a\t%s\t%s\n' "$order" "$actual" "$runtime_dir/libgcc.a"
done | tee "/evidence/compiler-programs-${mode}.tsv"
[[ $("$target_cc" "-B$runtime_dir/" "-B$frontend/" -print-file-name=plugin) == "$runtime_dir/plugin" ]] || fail 'Corrected configuration plugin precedence lost.'
printf '%s  %s\n' 2219d7e38935f008cf11db6eb54d36762503fd31c137a9813a7ce5989a42018d "$runtime_dir/plugin/include/plugin-version.h" | sha256sum --check --strict
# Verify the explicit selected public certificate; no private key is exposed.
printf '%s  %s\n' "$pem_hash" /public-module-certificate.pem | sha256sum --check --strict
/usr/bin/openssl x509 -in /public-module-certificate.pem -outform DER | sha256sum > "/evidence/public-certificate-der-${mode}.sha256"
[[ $(cat "/evidence/public-certificate-der-${mode}.sha256") == "$der_hash  -" ]] || fail 'Public DER identity differs.'
cn=$(/usr/bin/bash /trust-verifier/verify-module-certificate.sh /public-module-certificate.pem "$pem_hash" "$der_hash" /tmp)
[[ -n $cn ]] || fail 'Selected certificate profile not established.'

if [[ $mode == verify ]]; then
    phase=verify-tools
    /usr/bin/cmake --version
    /usr/bin/ninja --version
    /usr/bin/pahole --version
    /usr/bin/openssl version
    "$cc" --version
    phase=verified-private-tool-invocation
    exit 0
fi
for p in /evidence /tmp; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)rw(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected writable operation mount: $p"
done
if [[ $mode == source ]]; then
    phase=source-production
    awk '$5=="/upstream"{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail 'Pristine source not read-only.'
    [[ ! -e /work/inputs ]] || fail 'Source output already exists.'
    /usr/bin/cmake -DN_UPSTREAM=/upstream -DN_OUTPUT=/work/inputs -DN_TOOL_BIN=/usr/bin -DN_REFLINK=always -P /recipe/kernel/production/source/prepare.cmake
    cp -- /work/inputs/source-production.tsv /work/inputs/source-transformations.log /evidence/
    for line in $'upstream_source\t96006-match' $'maintained_source\t96006-match' $'target_transformations\t13' $'host_overlay\t5-match' $'kconfig_overlay\t22-match'; do grep -Fxq "$line" /evidence/source-production.tsv || fail "Source receipt differs: $line"; done
    cd /work/inputs/kconfig-source-c23
    printf '%s  %s\n' 7be9f0ea0d625af25c9796586cc001c17187019a0b499461baf9e333a4b81d28 scripts/kconfig/CMakeLists.txt | sha256sum --check --strict
    cp -- /recipe/Kconfig-corrected.CMakeLists.txt scripts/kconfig/CMakeLists.txt
    find -P . -type f -print0 | sort -z | xargs -0 -r sha256sum -- > /evidence/corrected-overlay.sha256
    printf '%s  %s\n' 0948a94924b8169e56a85d07e4c165a5820bab157df437592d025cd7c7027ee7 /evidence/corrected-overlay.sha256 | sha256sum --check --strict
    phase=source-production-complete
    exit 0
fi
awk '$5=="/inputs"{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail 'Produced source not read-only.'
[[ -d /work/build && -z $(find -P /work/build -mindepth 1 -print -quit) ]] || fail 'Expected empty fresh build directory.'
[[ ${N_JOBS:-} =~ ^[1-9][0-9]{0,5}$ ]] && ((N_JOBS>=1)) || fail 'Invalid job limit.'
[[ ${N_BTF_JOBS:-} =~ ^[1-9][0-9]{0,5}$ ]] && ((N_BTF_JOBS<=N_JOBS)) || fail 'Invalid BTF concurrency.'
[[ ${N_LOAD_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid load-average limit.'
load_args=()
if (( ${N_LOAD_LIMIT:-0}>0 )); then load_args=(-l "$N_LOAD_LIMIT"); fi
cd /work/build
readonly -a prerequisites=(kernel_generated_inputs kernel_bootstrap_inputs kernel_architecture_inputs kernel_data_inputs kernel_nested_host_inputs kernel_target_preparation)
readonly -a initial=(kernel_initial_consumers kernel_specialized_consumers kernel_module_membership)
completed=()
configure_stage() {
    local stage=$1 consumers=$2 premod=$3 final=$4 modules=$5
    phase="configure-$stage"
    # Supply only bindings consumed by the selected graph extension. Earlier
    # phases must not seed unused later-stage CLI variables into CMake's cache.
    local -a stage_bindings=(-DKERNEL_ENABLE_DIRECT_CONSUMERS="$consumers")
    if [[ $consumers == ON ]]; then
        stage_bindings+=(
            -DKERNEL_ENABLE_SPECIALIZED_CONSUMERS="$consumers"
            -DKERNEL_ENABLE_MODULE_METADATA="$consumers"
            -DKERNEL_ENABLE_ARCHIVE_CERT_INPUTS="$premod")
        if [[ $premod == ON ]]; then
            stage_bindings+=(
                -DKERNEL_ENABLE_PRE_MODPOST="$premod"
                -DKERNEL_ENABLE_FINAL_LINK="$final"
                -DKERNEL_PUBLIC_CERTIFICATE=/public-module-certificate.pem
                -DKERNEL_PUBLIC_CERTIFICATE_SHA256="$pem_hash"
                -DKERNEL_PUBLIC_CERTIFICATE_DER_SHA256="$der_hash")
            if [[ $final == ON ]]; then
                stage_bindings+=(
                    -DKERNEL_ENABLE_BOOT_IMAGE="$final"
                    -DKERNEL_ENABLE_FINAL_MODULES="$modules")
                if [[ $modules == ON ]]; then
                    stage_bindings+=(-DKERNEL_MODULE_BTF_JOBS="$N_BTF_JOBS")
                fi
            fi
        fi
    fi
/usr/bin/cmake -S /recipe/kernel/production/configuration -B /work/build -G Ninja \
    -DCMAKE_MAKE_PROGRAM=/usr/bin/ninja -DCMAKE_C_COMPILER="$cc" \
    -DBISON_EXECUTABLE=/usr/bin/bison -DFLEX_EXECUTABLE=/usr/bin/flex \
    -DKERNEL_SOURCE=/inputs/source -DKCONFIG_SOURCE=/inputs/kconfig-source-c23 \
    -DKERNEL_CC="$target_cc" -DKERNEL_CC_PREFIX="$frontend" -DKERNEL_RUNTIME_PREFIX="$runtime_dir" \
    -DKERNEL_HOST_CC="$cc" -DKERNEL_PAHOLE=/usr/bin/pahole -DKERNEL_TOOL_PATH="$PATH" \
    -DKERNEL_HOST_PRODUCER_BIN=/usr/bin -DKERNEL_HOST_OVERLAY=/inputs/host-source-c23 \
    -DKERNEL_HOST_INCLUDE=/usr/include -DKERNEL_HOST_LIBELF=/usr/lib/libelf-0.197.so \
    -DKERNEL_HOST_LIBXXHASH=/usr/lib/libxxhash.so.0.8.4 -DKERNEL_HOST_LIBOPCODES=/usr/lib/libopcodes.so \
    -DKERNEL_HOST_LIBZ=/usr/lib/libz.so.1.4 \
    "${stage_bindings[@]}" > "/evidence/configure-$stage.log" 2>&1 || { cat "/evidence/configure-$stage.log" >&2; fail 'Final module graph configuration failed.'; }
    cat "/evidence/configure-$stage.log"
    # Fail at the configuration boundary rather than after a completed build.
    # Do not suppress or filter out unused-CLI or other configuration warnings.
    if grep -inE '(^|[[:space:]])(warning:|error:|fatal error:)|^CMake (Deprecation )?(Warning|Error)' "/evidence/configure-$stage.log" > "/evidence/configure-$stage.diagnostics"; then
        cat "/evidence/configure-$stage.diagnostics" >&2
        fail "Unreconciled configuration diagnostic: $stage"
    else
        [[ $? == 1 ]] || fail "Configuration diagnostic examination failed: $stage"
    fi
    if ((${#completed[@]})); then
        ninja -C /work/build -n "${completed[@]}" > "/evidence/preserved-$stage.log"
        grep -Fxq 'ninja: no work to do.' "/evidence/preserved-$stage.log" || fail 'Completed production would rebuild after graph extension.'
    fi
}
produce() {
    local stage=$1 maximum=$2; shift 2
    phase="produce-$stage"
    ninja -C /work/build -t commands "$@" > "/evidence/commands-$stage.txt"
    if grep -nP "$unexpected_work_path"'|/usr/bin/(gcc|g\+\+)([[:space:]]|$)|/usr/lib/gcc/x86_64-pc-linux-gnu/16/|/opt/nocturne/compiler/libexec/gcc/x86_64-pc-linux-gnu/16\.2\.1/xgcc|(^|[[:space:]"])-std=(c2x|gnu2x|gnu23|gnu11)([[:space:]"]|$)' "/evidence/commands-$stage.txt" > "/evidence/rejected-$stage.txt"; then
        fail 'Unexpected command binding or language mode.'
    else
        [[ $? == 1 ]] || fail 'Command binding examination failed.'
    fi
    ninja -C /work/build -n "$@" > "/evidence/plan-$stage.log"
    local planned; planned=$(grep -Ec '^\[[0-9]+/[0-9]+\] ' "/evidence/plan-$stage.log" || true)
    ((planned>0 && planned<=maximum)) || fail "Unexpected production plan for $stage: $planned"
    printf '\n=== %s: %s operations ===\n' "$stage" "$planned"
    ninja -C /work/build -j "$N_JOBS" "${load_args[@]}" "$@" 2>&1 | tee "/evidence/build-$stage.log" || { tail -n 100 "/evidence/build-$stage.log" >&2; fail "Production stopped: $stage"; }
    awk '/^\[[0-9]+\/[0-9]+\] /{n++}END{print "Observed progress lines:",n+0}' "/evidence/build-$stage.log"
    completed+=("$@")
    ninja -C /work/build -n "${completed[@]}" > "/evidence/no-op-$stage.log"
    grep -Fxq 'ninja: no work to do.' "/evidence/no-op-$stage.log" || fail "Incremental no-op failed: $stage"
}
configure_stage configuration OFF OFF OFF OFF
produce configuration 13 kernel_configuration
sha256sum --check --strict /recipe/kernel/production/configuration/expected-generated.sha256
printf '%s  %s\n' f6d4e9c6cbc6543f737ad0138036e79d62f64349be5dbb497435938655d097e3 include/config/auto.conf.cmd | sha256sum --check --strict
produce prerequisites 512 "${prerequisites[@]}"
configure_stage consumers ON OFF OFF OFF
produce consumers 512 "${initial[@]}"
configure_stage premodpost ON ON OFF OFF
produce archive-certificates 32 kernel_archive_certificate_inputs
produce premodpost 34000 kernel_independent_pre_modpost
produce modpost 1 kernel_independent_modpost
configure_stage final ON ON ON OFF
produce final-elf 5 kernel_independent_final_elf
produce boot-image 36 kernel_independent_boot_image
configure_stage modules ON ON ON ON
produce metadata-objects 5860 kernel_independent_module_objects
produce unsigned-modules 5860 kernel_independent_modules
find -P . -type f -name '*.ko' -printf '%P\n' | sort > /evidence/actual-modules.txt
[[ $(wc -l < /evidence/actual-modules.txt) == 5859 ]] || fail 'Unexpected module inventory.'
find -P . -type f \( -name '*.mod.o' -o -name '.module-common.o' \) -printf '%P\n' | sort > /evidence/actual-metadata-objects.txt
[[ $(wc -l < /evidence/actual-metadata-objects.txt) == 5860 ]] || fail 'Unexpected module metadata inventory.'
xargs -r -d '\n' sha256sum -- < /evidence/actual-modules.txt > /evidence/modules.sha256
xargs -r -d '\n' sha256sum -- < /evidence/actual-metadata-objects.txt > /evidence/metadata-objects.sha256
sha256sum -- .vmlinux.export.o vmlinux.unstripped vmlinux modules.builtin.modinfo modules.builtin System.map arch/x86/boot/bzImage Module.symvers > /evidence/kernel-products.sha256
ninja -C /work/build -t deps | awk '/^    /{sub(/^    /, "");print}' | sort -u > /evidence/recorded-dependency-paths.txt
if grep -nP "$unexpected_work_path"'|/usr/lib/gcc/x86_64-pc-linux-gnu/16/' /evidence/recorded-dependency-paths.txt > /evidence/rejected-dependencies.txt; then
    fail 'Unexpected dependency binding.'
else
    [[ $? == 1 ]] || fail 'Dependency binding examination failed.'
fi
[[ ! -e certs/signing_key.pem && ! -L certs/signing_key.pem ]] || fail 'Unexpected private key in build.'
phase=unsigned-production-complete
cat /evidence/kernel-products.sha256
