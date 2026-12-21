#!/bin/bash
set -Eeuo pipefail
umask 077
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 1 && ($1 == sign || $1 == index) ]] || fail 'Invalid private finalization mode.'
readonly mode=$1 release=7.3.9-nocturne-r28-c23-i01
readonly module_root="/work/payload/lib/modules/$release"
phase=mount-contract
finish_guest() { local rc=$?; trap - EXIT; printf 'phase\t%s\nexit_status\t%s\n' "$phase" "$rc" > "/evidence/namespace-status-$mode.tsv"; exit "$rc"; }
trap finish_guest EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
# Validate actual mounted boundaries before any key use.
for p in /usr /unsigned /recipe; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)ro(,|$)/)bad=1} END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected read-only mount: $p"
done
awk '$5=="/work" {n++;if($6!~/(^|,)rw(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail 'Expected private writable output mount.'
[[ ! -e /home && ! -L /home && ! -e /root && ! -L /root ]] || fail 'Unexpected host filesystem exposure.'
actual_work_layout=$(find -P /work -mindepth 1 -maxdepth 1 -printf '%y\t%f\n' | sort) || fail 'Cannot inspect private finalization directory.'
[[ $actual_work_layout == $'d\tempty-depmod.d\nd\tfinalization\nd\thome\nd\tpayload\nd\ttmp' ]] || fail 'Unexpected private finalization directory membership.'
[[ -x /unsigned/scripts/sign-file && $(/usr/bin/sha256sum /unsigned/scripts/sign-file | cut -d ' ' -f1) == 0b4f78ad22148a6e583e2e86e96ea4cef3763b8aa88475393722ed9fae459d10 ]] || fail 'Unexpected private signer.'
[[ $(/usr/bin/openssl x509 -in /public-module-certificate.pem -outform DER | sha256sum) == '3865dfdeceb22762efba4e6a0c3068c59e86900b9f7de9237c4b7e4b19e43a70  -' ]] || fail 'Public certificate differs from embedded trust.'
if [[ $mode == index ]]; then
    [[ ! -e /signing-key.pem && ! -L /signing-key.pem ]] || fail 'Key unexpectedly present during index generation.'
    phase=module-index
    [[ -z $(find -P /work/empty-depmod.d -mindepth 1 -print -quit) ]] || fail 'Unexpected depmod overrides.'
    /usr/bin/depmod -C /work/empty-depmod.d -ae -F "/work/payload/boot/System.map-$release" -b /work/payload "$release" > /evidence/depmod.log 2>&1 || { cat /evidence/depmod.log >&2; fail 'Private depmod failed.'; }
    [[ ! -s /evidence/depmod.log ]] || { cat /evidence/depmod.log >&2; fail 'Private depmod emitted diagnostics.'; }
    phase=private-module-index-produced
    exit 0
fi
awk '$5=="/signing-key.pem"{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail 'Signing key must be a read-only file mount.'
phase=public-key-match
keypub=$(/usr/bin/openssl pkey -in /signing-key.pem -passin pass: -pubout -outform DER | sha256sum)
certpub=$(/usr/bin/openssl x509 -inform DER -in /unsigned/certs/signing_key.x509 -pubkey -noout | /usr/bin/openssl pkey -pubin -outform DER | sha256sum)
[[ "$keypub" == "$certpub" ]] || fail 'Selected key does not match current kernel public certificate.'
printf 'selected_key_public_identity\tmatch-embedded-certificate\n' | tee /evidence/key-public-match.tsv
phase=configure-finalization
/usr/bin/cmake -S /recipe -B /work/finalization -G Ninja -DCMAKE_MAKE_PROGRAM=/usr/bin/ninja -DDIRECT_BUILD=/unsigned "-DMODULE_ROOT=$module_root" -DSIGNER=/unsigned/scripts/sign-file -DSIGNING_KEY=/signing-key.pem -DSIGNING_CERT=/unsigned/certs/signing_key.x509 -DPUBLIC_CERT=/public-module-certificate.pem "-DKERNEL_RELEASE=$release" -DSCRATCH=/work/tmp -DMODINFO=/usr/bin/modinfo > /evidence/finalization-configure.log 2>&1 || { cat /evidence/finalization-configure.log >&2; fail 'Private finalization configuration failed.'; }
/usr/bin/ninja -C /work/finalization -t commands canonical_modules > /evidence/finalization-commands.txt
# Inspect actual commands before dispatch. Exact per-module membership and selected key/signing interface required.
awk -v p="$module_root/kernel/" -v release="$release" '
    FILENAME==ARGV[1] {if(NF!=1||$0!~/^[-a-zA-Z0-9]+$/)bad=1; flags=flags " " $0; next}
    FILENAME==ARGV[2] {if($0!~/^[A-Za-z0-9_.+\/-]+\.ko$/||$0~/^\/|(^|\/)\.\.(\/|$)/||expected[$0]++)bad=1; n++; next}
    {
        r=substr($6,11)
        line="cd /work/finalization && /usr/bin/bash /recipe/stage-module.sh /unsigned/" r " " p r ".zst /unsigned/scripts/sign-file /signing-key.pem /unsigned/certs/signing_key.x509 /public-module-certificate.pem " release " /work/tmp /usr/bin/modinfo" flags
        if(!(r in expected)||seen[r]++||$0!=line)bad=1
        m++
    }
    END {exit(bad||flags==""||n!=5859||m!=5859)}
' /recipe/zstd-arguments.txt /recipe/modules.txt /evidence/finalization-commands.txt || fail 'Unexpected finalization command membership or binding.'
phase=representative-module
printf '\n=== SIGN AND CRYPTOGRAPHICALLY VERIFY ONE ACTUAL PRIVATE MODULE ===\n'
/usr/bin/ninja -C /work/finalization -j 1 "$module_root/kernel/arch/x86/kvm/kvm.ko.zst" > /evidence/representative-signing.log 2>&1 || { cat /evidence/representative-signing.log >&2; fail 'Representative signing stopped.'; }
cat /evidence/representative-signing.log
[[ -s "$module_root/kernel/arch/x86/kvm/kvm.ko.zst" ]] || fail 'Representative signed module missing.'
phase=complete-module-finalization
printf '\n=== SIGN, VERIFY AND COMPRESS ALL REMAINING PRIVATE MODULES ===\n'
/usr/bin/ninja -C /work/finalization -j "$N_JOBS" canonical_modules > /evidence/module-finalization.log 2>&1 || { tail -n 100 /evidence/module-finalization.log >&2; fail 'Module finalization stopped.'; }
awk '/^\[[0-9]+\/[0-9]+\]/ {n++;if(n<=7||n%500==0)print;last=$0}END{if(n)print last;print "Observed remaining finalization progress lines:",n;exit(n!=5858)}' /evidence/module-finalization.log || fail 'Unexpected remaining finalization operation count.'
awk -v p="$module_root/" '$1=="VERIFIED_MODULE"{if(NF!=2||index($2,p)!=1){bad=1;next}print substr($2,length(p)+1);n++}END{exit(bad||n!=5859)}' /evidence/representative-signing.log /evidence/module-finalization.log | sort > /evidence/verified-module-outputs.txt || fail 'Cryptographic verification record count differs.'
cmp -- /evidence/verified-module-outputs.txt /evidence/expected-staged-modules.txt || fail 'Verified signed module membership differs.'
(cd -- "$module_root" && find -P . -type f -name '*.ko.zst' -printf '%P\n' | sort) > /evidence/actual-staged-modules.txt
cmp -- /evidence/actual-staged-modules.txt /evidence/expected-staged-modules.txt || fail 'Actual compressed module membership differs.'
[[ -z $(find -P "$module_root" -type f \( -name '*.ko' -o -name '*.ko.gz' -o -name '*.ko.xz' \) -print -quit) ]] || fail 'Unexpected differently encoded module.'
/usr/bin/ninja -C /work/finalization -n canonical_modules | tee /evidence/module-finalization-no-op.log
grep -Fxq 'ninja: no work to do.' /evidence/module-finalization-no-op.log || fail 'Finalization graph is not a no-op.'
phase=private-module-signing-complete
