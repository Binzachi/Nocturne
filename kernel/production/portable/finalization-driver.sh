#!/bin/bash
set -Eeuo pipefail
umask 077
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 3 && ($1 == sign || $1 == index) && $2 =~ ^[0-9a-f]{64}$ && $3 =~ ^[0-9a-f]{64}$ ]] || fail 'Expected sign or index and explicit PEM/DER identities.'
readonly mode=$1 pem_hash=$2 der_hash=$3 release=7.3.9-nocturne-r28-c23-i01
readonly module_root="/work/payload/lib/modules/$release"
phase=mount-contract
finish_guest() { local rc=$?; trap - EXIT; printf 'phase\t%s\nexit_status\t%s\n' "$phase" "$rc" > "/evidence/namespace-status-$mode.tsv"; exit "$rc"; }
trap finish_guest EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
for p in /usr /etc /unsigned /recipe /finalize.sh /public-module-certificate.pem; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected read-only mount: $p"
done
awk '$5=="/work"{n++;if($6!~/(^|,)rw(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail 'Expected private writable output mount.'
[[ ! -e /home && ! -L /home && ! -e /root && ! -L /root ]] || fail 'Unexpected host filesystem exposure.'
actual_work_layout=$(find -P /work -mindepth 1 -maxdepth 1 -printf '%y\t%f\n' | sort) || fail 'Cannot inspect private finalization directory.'
[[ $actual_work_layout == $'d\tempty-depmod.d\nd\tfinalization\nd\thome\nd\tpayload\nd\ttmp' ]] || fail 'Unexpected private finalization directory membership.'
[[ -x /unsigned/scripts/sign-file && $(sha256sum /unsigned/scripts/sign-file | cut -d ' ' -f1) == 0b4f78ad22148a6e583e2e86e96ea4cef3763b8aa88475393722ed9fae459d10 ]] || fail 'Unexpected private signer.'
phase=selected-public-trust
cn=$(/usr/bin/bash /recipe/verify-bound-kernel-trust.sh /public-module-certificate.pem "$pem_hash" "$der_hash" /unsigned/vmlinux /unsigned/certs/signing_key.x509 /work/tmp)
[[ -n $cn ]] || fail 'Missing selected signer identity.'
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
/usr/bin/bash /recipe/configure-finalization.sh "$cn"
[[ ${N_LOAD_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid load-average limit.'
load_args=()
if (( ${N_LOAD_LIMIT:-0}>0 )); then load_args=(-l "$N_LOAD_LIMIT"); fi
phase=representative-module
printf '\n=== SIGN AND CRYPTOGRAPHICALLY VERIFY ONE ACTUAL PRIVATE MODULE ===\n'
/usr/bin/ninja -C /work/finalization -j 1 "${load_args[@]}" "$module_root/kernel/arch/x86/kvm/kvm.ko.zst" 2>&1 | tee /evidence/representative-signing.log || { cat /evidence/representative-signing.log >&2; fail 'Representative signing stopped.'; }
[[ -s "$module_root/kernel/arch/x86/kvm/kvm.ko.zst" ]] || fail 'Representative signed module missing.'
phase=complete-module-finalization
printf '\n=== SIGN, VERIFY AND COMPRESS ALL REMAINING PRIVATE MODULES ===\n'
/usr/bin/ninja -C /work/finalization -j "$N_JOBS" "${load_args[@]}" canonical_modules 2>&1 | tee /evidence/module-finalization.log || { tail -n 100 /evidence/module-finalization.log >&2; fail 'Module finalization stopped.'; }
awk '/^\[[0-9]+\/[0-9]+\]/ {n++}END{print "Observed remaining finalization progress lines:",n+0;exit(n!=5858)}' /evidence/module-finalization.log || fail 'Unexpected remaining finalization operation count.'
awk -v p="$module_root/" '$1=="VERIFIED_MODULE"{if(NF!=2||index($2,p)!=1){bad=1;next}print substr($2,length(p)+1);n++}END{exit(bad||n!=5859)}' /evidence/representative-signing.log /evidence/module-finalization.log | sort > /evidence/verified-module-outputs.txt || fail 'Cryptographic verification record count differs.'
cmp -- /evidence/verified-module-outputs.txt /evidence/expected-staged-modules.txt || fail 'Verified signed module membership differs.'
(cd -- "$module_root" && find -P . -type f -name '*.ko.zst' -printf '%P\n' | sort) > /evidence/actual-staged-modules.txt
cmp -- /evidence/actual-staged-modules.txt /evidence/expected-staged-modules.txt || fail 'Actual compressed module membership differs.'
[[ -z $(find -P "$module_root" -type f \( -name '*.ko' -o -name '*.ko.gz' -o -name '*.ko.xz' \) -print -quit) ]] || fail 'Unexpected differently encoded module.'
/usr/bin/ninja -C /work/finalization -n canonical_modules | tee /evidence/module-finalization-no-op.log
grep -Fxq 'ninja: no work to do.' /evidence/module-finalization-no-op.log || fail 'Finalization graph is not a no-op.'
phase=private-module-signing-complete
