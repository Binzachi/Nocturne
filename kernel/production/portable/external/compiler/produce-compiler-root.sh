#!/usr/bin/env bash
# Independent Kernel Production 19: reconstruct GCC and matching runtimes,
# then combine only verified outputs with the separately projected packages.
# Operational interface to the upstream external compiler build system.
# No Nocturne kernel or userspace compilation, host installation, or VM execution.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 6 && $1 == --authorize-compiler-root-construction ]] || fail 'Usage: produce-compiler-root.sh --authorize-compiler-root-construction PROJECTION_CONTRACT_DIR BOOTSTRAP_ROOT EXTERNAL_ROOT GCC_SOURCE_ARCHIVE NEW_OUTPUT'
((EUID != 0)) || fail 'Run unprivileged, without sudo.'
for tool in realpath stat sha256sum awk sort cmp find tar xz bwrap mkdir ln cp xargs flock grep wc dirname cut df nproc tail tr uname tee diff date readlink; do
    command -v "$tool" >/dev/null || fail "Missing required construction utility: $tool"
done
[[ $(uname -m) == x86_64 && $(uname -s) == Linux ]] || fail 'Expected compatible x86-64 Linux build host.'
canonical_dir() { [[ $1 == /* && -d $1 && ! -L $1 && -O $1 && $(realpath -e -- "$1") == "$1" ]]; }
verify() {
    [[ $1 =~ ^[0-9a-f]{64}$ && -f $2 && ! -L $2 && $(realpath -e -- "$2") == "$2" ]] || fail "Unexpected identity input: $2"
    printf '%s  %s\n' "$1" "$2" | sha256sum --check --strict --quiet || fail "Identity differs: $2"
}
recipe=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")") || fail 'Cannot resolve producer source.'
readonly recipe projection=$2 bootstrap=$3 external=$4 source_archive=$5 run=$6
for dir in "$recipe" "$projection" "$bootstrap" "$external"; do canonical_dir "$dir" || fail "Unexpected source directory: $dir"; done
[[ -f $source_archive && ! -L $source_archive && -r $source_archive && $(realpath -e -- "$source_archive") == "$source_archive" ]] || fail 'Unexpected GCC source archive.'
[[ $run == /* && $run != */ && ! -e $run && ! -L $run && ${run##*/} =~ ^[A-Za-z0-9_.+-]+$ && ${run##*/} != . && ${run##*/} != .. ]] && canonical_dir "${run%/*}" || fail 'Output must be a new owner-controlled directory.'
for p in "$recipe" "$projection" "$bootstrap" "$external" "$source_archive"; do
    [[ $p != "$run" && $p != "$run/"* && $run != "$p/"* ]] || fail 'Output overlaps an input.'
done
for p in "$recipe" "$projection" "$source_archive"; do
    [[ $p != "$bootstrap" && $p != "$bootstrap/"* && $bootstrap != "$p/"* && $p != "$external" && $p != "$external/"* && $external != "$p/"* ]] || fail 'A producer input overlaps a root.'
done
[[ $bootstrap != "$external" && $bootstrap != "$external/"* && $external != "$bootstrap/"* ]] || fail 'Projection roots overlap.'
external_device=$(stat -c %d -- "$external") || fail 'Cannot establish external-root filesystem identity.'
output_device=$(stat -c %d -- "${run%/*}") || fail 'Cannot establish output filesystem identity.'
[[ $external_device == "$output_device" ]] || fail 'Combined root requires same-filesystem reflinks.'
for p in "$bootstrap" "$external"; do
    [[ $(stat -c %a -- "$p") == 700 ]] || fail 'Unexpected root permissions.'
    exec {lock}<"$p"
    flock -n "$lock" || fail "Input root in use: $p"
done
exec {source_lock}<"$source_archive"
flock -sn "$source_lock" || fail 'GCC source archive in use.'
verify 06c805fd18cfe900509d1fdfebb682f2b11d5e07c086f5b4677d3184ff30ecbd "$projection/SHA256SUMS"
verify 6ef9aff9e76f11d49472deff93724642b9a6f666eb8cab45340e08127cdff351 "$projection/projection.tsv"
verify f102ef3fd6f13a6eec928c5c034bf94b3aaa302cd9c388fbcc4143ea2ab73599 "$projection/compiler-contract.tsv"
(cd -- "$projection" && sha256sum --check --strict --quiet SHA256SUMS) || fail 'Projection source bundle differs.'
verify b98bfb5b3697059c4da599c7f4c68b00e0cd0b5fe44f1a3c345f9545bf753f85 "$recipe/construct-gcc-namespace.sh"
verify 472ef6d8200bd5f22c1296b289a8abe94738eea12645af2cc9d85382be4dd2ad "$recipe/construct-libatomic-namespace.sh"
verify_source() {
    verify 74c68b3e40e6db58a35e7b595b1814de48aa91fb64225fa50865d344afdb99b3 "$source_archive"
    [[ $(stat -c %s -- "$source_archive") == 99565816 ]] || fail 'Unexpected GCC snapshot size.'
}
verify_source
isolator=$(command -v bwrap) || fail 'Bubblewrap unavailable.'
readonly isolator
[[ $isolator == /* && -f $isolator && -x $isolator && ! -u $isolator && ! -g $isolator && $(stat -Lc %u -- "$isolator") == 0 ]] || fail 'Expected root-owned non-setuid Bubblewrap.'
mode=$(stat -Lc %a -- "$isolator") || fail 'Cannot determine isolator permissions.'
[[ $mode =~ ^[0-7]{3,4}$ ]] && (( (8#$mode & 0022)==0 )) || fail 'Unexpected isolator permissions.'
free=$(df -P -B1 -- "${run%/*}" | awk 'NR==2{print $4}') || fail 'Cannot determine storage headroom.'
mem=$(awk '$1=="MemAvailable:" {print $2;n++}END{exit(n!=1)}' /proc/meminfo) || fail 'Cannot determine available memory.'
cpus=$(nproc) || fail 'Cannot determine available CPUs.'
[[ $free =~ ^[0-9]+$ && $mem =~ ^[0-9]+$ && $cpus =~ ^[0-9]+$ ]] && (( free>=8589934592 && mem>=4194304 && cpus>0 )) || fail 'Insufficient storage, memory or CPU headroom.'
jobs=$(((mem-2097152)/1572864)); ((jobs>=1)) || fail 'Insufficient available memory.'
if ((jobs>cpus)); then jobs=$cpus; fi
if ((jobs>11)); then jobs=11; fi
readonly jobs
mkdir -m 700 -- "$run"
readonly evidence="$run/evidence" expected="$run/expected" source_parent="$run/source" work="$run/work" atomic_work="$run/atomic-work" combined="$run/root"
mkdir -m 700 -- "$evidence" "$expected" "$source_parent" "$work" "$work/build" "$work/stage" "$work/tmp" "$work/home" "$atomic_work" "$atomic_work/build" "$atomic_work/atomic-stage" "$atomic_work/tmp" "$atomic_work/home" "$evidence/gcc" "$evidence/libatomic"
export TMPDIR="$work/tmp"
phase=contracts; baseline=not-established; gcc_state=not-executed; atomic_state=not-executed; combined_state=not-executed; preservation=not-established
start=$(date -u +%FT%TZ)
# Expected membership is derived from the two exact existing source contracts.
# No copied reference executable, historical build intermediate, or old compiler
# is an input. Stage-specific root directories are from the demonstrated upstream
# install targets. The atomic-stage lib directory is created by libtool.
make_contract() {
    local scope=$1
    {
        case $scope in
            bootstrap|external|full)
                awk -F '\t' -v s="$scope" 'BEGIN{OFS="\t"} NR>1&&(s!="bootstrap"||$1=="bootstrap"){print $2,$3,$4,$5,$6,$7}' "$projection/projection.tsv";;
            gcc) printf 'd\t700\t.\t-\t-\t-\n';;
            atomic) for d in . opt opt/nocturne opt/nocturne/compiler opt/nocturne/compiler/lib opt/nocturne/compiler/lib64; do printf 'd\t700\t%s\t-\t-\t-\n' "$d"; done;;
            *) fail 'Unknown expected stage.';;
        esac
        if [[ $scope == gcc || $scope == atomic || $scope == full ]]; then
            awk -F '\t' -v s="$scope" 'BEGIN{OFS="\t"} NR>1&&(s=="full"||(s=="gcc"&&$1=="gcc-construction")||(s=="atomic"&&$1=="gcc-libatomic-extension")){p=$4;sub(/^\.\//,"",p);h=$7;sub(/^\.\//,"",h);print $2,$3,p,($5==""?"-":$5),($6==""?"-":$6),(h==""?"-":h)}' "$projection/compiler-contract.tsv"
        fi
    } > "$expected/$scope.tsv"
    awk -F '\t' 'NF!=6||seen[$3]++{bad=1}END{exit bad}' "$expected/$scope.tsv" || fail "Duplicate or invalid expected path: $scope"
    awk -F '\t' '$1=="f"{print $4 "  ./" $3}' "$expected/$scope.tsv" | sort -k2,2 > "$expected/$scope-files.sha256"
    awk -F '\t' 'BEGIN{OFS="\t"}{print $1,$2,($3=="."?".":"./"$3),($5=="-"?"":$5)}' "$expected/$scope.tsv" | sort > "$expected/$scope-layout.tsv"
}
# Verify topology before reading file bytes; reject unexpected aliases, types,
# ownership or external hardlink relationships. Capture actual newly produced
# file identities so any divergence can be investigated without blind rebuilds.
verify_tree() {
    local scope=$1 dir=$2 label=$3 record=$4 resolved path kind mode target unexpected_owner
    canonical_dir "$dir" || fail "Unexpected tree: $dir"
    (cd -- "$dir" && find -P . -printf '%y\t%m\t%p\t%l\n' | sort) > "$evidence/$label-layout.tsv" || fail "Cannot inspect topology: $label"
    if ! cmp -s -- "$expected/$scope-layout.tsv" "$evidence/$label-layout.tsv"; then
        diff -u -- "$expected/$scope-layout.tsv" "$evidence/$label-layout.tsv" > "$evidence/$label-layout.diff" || true
        fail "Root topology differs: $label"
    fi
    unexpected_owner=$(find -P "$dir" ! -uid "$EUID" -print -quit) || fail "Cannot inspect tree ownership: $label"
    [[ -z $unexpected_owner ]] || fail "Unexpected tree ownership: $label"
    if [[ $record == actual ]]; then
        (cd -- "$dir" && find -P . -type f -print0 | sort -z | xargs -0 -r sha256sum --) > "$evidence/$label-files.sha256" || fail "Cannot hash produced files: $label"
        if ! cmp -s -- "$expected/$scope-files.sha256" "$evidence/$label-files.sha256"; then
            diff -u -- "$expected/$scope-files.sha256" "$evidence/$label-files.sha256" > "$evidence/$label-files.diff" || true
            fail "Produced file identities differ: $label"
        fi
    else
        (cd -- "$dir" && sha256sum --check --strict --quiet "$expected/$scope-files.sha256") || fail "Input tree bytes differ: $label"
    fi
    (cd -- "$dir" && find -P . -type f -printf '%i\t%n\t%P\n') > "$evidence/$label-inodes.tsv" || fail "Cannot inspect hardlinks: $label"
    awk -F '\t' 'FNR==NR{if($1=="f"){g[$3]=($6=="-"?$3:$6);members[g[$3]]++}next}{p=$3;k=g[p];if(!(p in g)||seen[p]++||$2!=members[k]||(k in ino&&ino[k]!=$1)||($1 in group&&group[$1]!=k))bad=1;ino[k]=$1;group[$1]=k}END{for(p in g)if(!seen[p])bad=1;exit bad}' "$expected/$scope.tsv" "$evidence/$label-inodes.tsv" || fail "Hardlink relationships differ: $label"
    while IFS=$'\t' read -r kind mode path target; do
        [[ $kind == l ]] || continue
        resolved=$(realpath -e -- "$dir/$path") || fail "Unresolved recorded alias: $label / $path"
        [[ $resolved == "$dir" || $resolved == "$dir/"* ]] || fail "Alias leaves private root: $label / $path"
    done < "$expected/$scope-layout.tsv"
    printf '%s\t%s\n' "$label" match >> "$evidence/tree-verification.tsv" || fail 'Cannot record tree verification.'
    printf '%s: exact file identities, modes, aliases and hardlinks match.\n' "$label"
}
finish() {
    local rc=$? end
    trap - EXIT ERR INT TERM
    set +e
    if [[ $baseline == verified ]]; then
        if (set -Eeuo pipefail; verify_source; verify 6ef9aff9e76f11d49472deff93724642b9a6f666eb8cab45340e08127cdff351 "$projection/projection.tsv"; verify f102ef3fd6f13a6eec928c5c034bf94b3aaa302cd9c388fbcc4143ea2ab73599 "$projection/compiler-contract.tsv"; verify_tree bootstrap "$bootstrap" bootstrap-preserved check; verify_tree external "$external" external-preserved check); then preservation=match; else preservation=failed-or-unverified; rc=1; fi
    fi
    end=$(date -u +%FT%TZ) || { end=unavailable; rc=1; }
    printf 'phase\t%s\nexit_status\t%s\nstart_utc\t%s\nend_utc\t%s\nbootstrap_and_external_inputs\t%s\nGCC_and_libgcc\t%s\nmatching_libatomic\t%s\ncomplete_root\t%s\ninput_preservation\t%s\ninstalled_compiler_runtime_qualification\tnot-executed\nexternal_obtainability\tnot-established\nNocturne_compilation\tnot-executed\ninstallation_into_host\tnot-executed\nnetwork_acquisition\tnot-executed\nprivate_key_access\tnot-performed\nmodule_signing\tnot-executed\nVM_execution\tnot-executed\nformal_acceptance\tnot-established\n' "$phase" "$rc" "$start" "$end" "$baseline" "$gcc_state" "$atomic_state" "$combined_state" "$preservation" > "$evidence/status.tsv" || rc=1
    cat -- "$evidence/status.tsv" || rc=1
    exit "$rc"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'rc=$?; printf "ERROR: phase=%s line=%s exit=%s\n" "$phase" "$LINENO" "$rc" >&2; exit "$rc"' ERR
printf 'available_bytes\t%s\navailable_memory_kib\t%s\navailable_CPUs\t%s\nparallel_jobs\t%s\n' "$free" "$mem" "$cpus" "$jobs" > "$evidence/resources.tsv"
for scope in bootstrap external gcc atomic full; do make_contract "$scope"; done
# The derived expected manifests must reproduce the recorded historical identities.
(cd -- "$expected" && sha256sum --check --strict <<'MANIFESTS'
b994cf0afcbc745f3ecc22ba8ac230f8a9dea7dd3060c86cd46a35efe4d89f72  bootstrap-files.sha256
ea0f8fc14562c4ab550383ef272f68f7a8c8fdcd47a50b47194aba2d8e245a77  bootstrap-layout.tsv
cf434048b9403d8f33aaf34253d92f5b760232a7a136d51d7113f7954f36e820  external-files.sha256
3c7ab54a92616959e14db4351ec1655b1ae285525410c5f36a51f6d84eb68419  external-layout.tsv
44910423317d17faae7e47880fc002720ae1e3b37a5423d461e86f4698e3aee6  gcc-files.sha256
1e593deca78d35aabe1043a39eebd5bb0fe00b2f29690441a841c963df1a1d2e  gcc-layout.tsv
700214714ad87402921894e3a7fb4e81a3a55e5572fadb4d5889b31ce0f48aa0  atomic-files.sha256
91bdec214018d7aba6c71b9ba8d7ae6b56383ce42f212c16d6b52a99184bae83  atomic-layout.tsv
5d90c35f489a6a04cd956396f922cd783b48d9f2229049ada082226d38f4756d  full-files.sha256
b7528331d2fb1c521370caf6524f88c97eea380e3fe1e9f3899e709c85b8aa4c  full-layout.tsv
MANIFESTS
) || fail 'Derived expected root/stage identities differ.'
(cd -- "$expected" && sha256sum -- *-files.sha256 *-layout.tsv) > "$evidence/expected-manifest-identities.sha256"
phase=verify-fresh-projection
printf '\n=== VERIFY THE NEWLY PROJECTED BOOTSTRAP AND EXTERNAL ROOTS ===\n'
verify_tree bootstrap "$bootstrap" bootstrap-before check
verify_tree external "$external" external-before check
baseline=verified
phase=extract-gcc-source
printf '\n=== EXTRACT THE EXACT GCC SNAPSHOT INTO NEW PRIVATE SOURCE STORAGE ===\n'
tar -tJf "$source_archive" | awk '$0 !~ /^gcc-16-20261212(\/|$)/ || $0 ~ /(^|\/)\.\.(\/|$)/ {bad=1} {n++} END{if(n!=165469||bad)exit 1;print "archive_members\t" n}' > "$evidence/source-archive-members.tsv" || fail 'Unexpected GCC source archive membership.'
tar --no-same-owner --no-same-permissions -xJf "$source_archive" -C "$source_parent"
source_dir="$source_parent/gcc-16-20261212"
readonly source_dir
canonical_dir "$source_dir" && [[ -f "$source_dir/configure" && ! -L "$source_dir/configure" && -x "$source_dir/configure" ]] || fail 'Unexpected extracted source root.'
(cd -- "$source_dir" && sha256sum --check --strict <<'SOURCE_HASHES'
2a25de761e608567c7a6a804e9ceeaea557fcf59449088b19ab04241a4f7c786  gcc/c/ChangeLog
ac284b347c81ee79a351202bbb863e5cfe12e70ce59ff41d346678baed5e296c  gcc/c/c-typeck.cc
e865251f5afcfcb037086f99d6b673a7780cbb8cd0926a65c2f23ccb669a5ea6  gcc/testsuite/gcc.target/i386/addr-space-7.c
SOURCE_HASHES
) > "$evidence/source-correction-verification.log" || fail 'Selected GCC source corrections differ.'
# Preserve the exact successful upstream construction environment. Only the new
# work/evidence trees are writable; the bootstrap and freshly extracted source
# are read-only, and there is no host compiler, host home or network exposure.
common=("$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv
    --ro-bind "$bootstrap/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64
    --ro-bind "$source_dir" /source --dir /var --symlink ../tmp /var/tmp --dir /etc --dir /opt --proc /proc --dev /dev
    --setenv PATH /usr/bin:/bin --setenv HOME /work/home --setenv TMPDIR /tmp --setenv LC_ALL C --setenv TZ UTC
    --setenv CONFIG_SHELL /bin/bash --setenv SHELL /bin/bash --setenv CC /usr/bin/gcc --setenv CXX /usr/bin/g++
    --setenv CFLAGS '-O2 -g0' --setenv CXXFLAGS '-O2 -g0' --setenv NOCTURNE_BUILD_JOBS "$jobs")
run_namespace() {
    local label=$1; shift
    local -a rc
    printf '%q ' "$@" > "$evidence/$label/isolation-command.txt"; printf '\n' >> "$evidence/$label/isolation-command.txt"
    if "$@" 2>&1 | tee "$evidence/$label/namespace-console.log"; then rc=("${PIPESTATUS[@]}"); else rc=("${PIPESTATUS[@]}"); fi
    printf 'namespace_exit\t%s\nconsole_log_exit\t%s\n' "${rc[0]}" "${rc[1]}" > "$evidence/$label/outer-status.tsv"
    ((rc[0]==0 && rc[1]==0)) || fail "$label construction stopped; retain actual build and logs."
}
phase=construct-gcc-and-libgcc
printf '\n=== CONSTRUCT GCC AND LIBGCC FROM THE FRESH BOOTSTRAP ROOT ===\n'
run_namespace gcc "${common[@]}" --bind "$work" /work --bind "$evidence/gcc" /evidence --ro-bind "$recipe/construct-gcc-namespace.sh" /construct.sh --bind "$work/tmp" /tmp --chdir /work/build -- /bin/bash /construct.sh
grep -Fxq $'phase\tcompiler-and-libgcc-staged' "$evidence/gcc/namespace-status.tsv" && grep -Fxq $'exit_status\t0' "$evidence/gcc/namespace-status.tsv" || fail 'Incomplete GCC construction receipt.'
gcc_state=built-staged-comparison-pending
phase=compare-gcc-stage
verify_tree gcc "$work/stage" constructed-gcc actual
gcc_state=800-exact-regular-file-identities-and-topology
phase=construct-libatomic
printf '\n=== CONSTRUCT THE MATCHING LIBATOMIC IN THE SAME GCC BUILD ===\n'
run_namespace libatomic "${common[@]}" --bind "$atomic_work" /work --bind "$work/build" /work/build --bind "$evidence/libatomic" /evidence --ro-bind "$recipe/construct-libatomic-namespace.sh" /construct.sh --bind "$atomic_work/tmp" /tmp --chdir /work/build -- /bin/bash /construct.sh
grep -Fxq $'phase\tmatching-libatomic-staged' "$evidence/libatomic/namespace-status.tsv" && grep -Fxq $'exit_status\t0' "$evidence/libatomic/namespace-status.tsv" || fail 'Incomplete libatomic construction receipt.'
atomic_state=built-staged-comparison-pending
phase=compare-libatomic-stage
verify_tree atomic "$atomic_work/atomic-stage" constructed-libatomic actual
atomic_state=4-exact-regular-file-identities-and-topology
# No probe executable is run. Preserve compiler diagnostics for reconciliation;
# exact output matches do not close upstream compiler findings.
for log in "$evidence/gcc/"{configure,all-gcc,all-target-libgcc,install-gcc,install-target-libgcc}.log "$evidence/libatomic/"{all-target-libatomic,install-target-libatomic}.log; do
    diag_rc=0
    grep -inE '(^|[[:space:]])(warning:|error:|fatal error:)|configure: WARNING:' "$log" > "$log.diagnostics" || diag_rc=$?
    ((diag_rc<=1)) || fail 'Cannot retain compiler diagnostics.'
done
phase=combine-root
printf '\n=== INTEGRATE ONLY THE NEWLY PRODUCED COMPILER AND RUNTIMES ===\n'
[[ ! -e $combined && ! -L $combined && ! -e "$external/opt" && ! -L "$external/opt" ]] || fail 'Unexpected combined root collision.'
cp -a --reflink=always -- "$external" "$combined"
cp -a --reflink=always -- "$work/stage/opt" "$combined/"
readonly lib64="$combined/opt/nocturne/compiler/lib64" bin="$combined/opt/nocturne/compiler/bin" frontend="$combined/opt/nocturne/compiler/libexec/gcc/x86_64-pc-linux-gnu/16.2.1"
for p in "$lib64" "$bin" "$frontend"; do canonical_dir "$p" || fail 'Unexpected compiler integration directory.'; done
while IFS= read -r p; do
    [[ ! -e "$combined/$p" && ! -L "$combined/$p" ]] || fail "Compiler runtime collision: $p"
    cp -a --reflink=always -- "$atomic_work/atomic-stage/$p" "$combined/$p"
done < <(awk -F '\t' '$1=="f"||$1=="l"{print $3}' "$expected/atomic.tsv")
[[ ! -e "$bin/xgcc" && ! -L "$bin/xgcc" && ! -e "$frontend/as" && ! -L "$frontend/as" ]] || fail 'Unexpected transport alias collision.'
ln -- "$bin/gcc" "$bin/xgcc"
ln -s -- ../../../../../../../usr/bin/as "$frontend/as"
[[ "$bin/xgcc" -ef "$bin/gcc" && $(realpath -e -- "$frontend/as") == "$combined/usr/bin/as" ]] || fail 'Transport alias identity differs.'
phase=compare-complete-root
verify_tree full "$combined" reconstructed-production-root actual
combined_state=8722-exact-regular-file-identities-and-9476-topology-entries
phase=compiler-root-construction-complete
printf '\nReconstructed production root: %s\nNew GCC build retained: %s\nNo Nocturne compilation, signing, or VM execution.\n' "$combined" "$work/build"
