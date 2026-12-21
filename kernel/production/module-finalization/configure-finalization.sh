#!/bin/bash
set -Eeuo pipefail
umask 077
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 1 && $1 =~ ^[A-Za-z0-9][A-Za-z0-9._+\ -]*$ && $1 != *' ' ]] || fail 'Missing selected signer CN.'
readonly cn=$1 release=7.3.9-nocturne-r28-c23-i01
readonly module_root="/work/payload/lib/modules/$release"
/usr/bin/cmake -S /recipe -B /work/finalization -G Ninja -DCMAKE_MAKE_PROGRAM=/usr/bin/ninja -DDIRECT_BUILD=/unsigned "-DMODULE_ROOT=$module_root" -DSIGNER=/unsigned/scripts/sign-file -DSIGNING_KEY=/signing-key.pem -DSIGNING_CERT=/unsigned/certs/signing_key.x509 -DPUBLIC_CERT=/public-module-certificate.pem "-DKERNEL_RELEASE=$release" -DSCRATCH=/work/tmp -DMODINFO=/usr/bin/modinfo "-DSIGNER_CN=$cn" > /evidence/finalization-configure.log 2>&1 || { cat /evidence/finalization-configure.log >&2; fail 'Private finalization configuration failed.'; }
/usr/bin/ninja -C /work/finalization -t commands canonical_modules > /evidence/finalization-commands.txt
# Audit the actual full command list, not just the selected dispatch target.
awk -v p="$module_root/kernel/" -v release="$release" -v cn="$cn" '
    FILENAME==ARGV[1] {if(NF!=1||$0!~/^[-a-zA-Z0-9]+$/)bad=1; flags=flags " " $0; next}
    FILENAME==ARGV[2] {if($0!~/^[A-Za-z0-9_.+\/-]+\.ko$/||$0~/^\/|(^|\/)\.\.(\/|$)/||expected[$0]++)bad=1; n++; next}
    {
        r=substr($6,11)
        subject=(cn~/ / ? "\"" cn "\"" : cn)
        line="cd /work/finalization && /usr/bin/bash /recipe/stage-module.sh /unsigned/" r " " p r ".zst /unsigned/scripts/sign-file /signing-key.pem /unsigned/certs/signing_key.x509 /public-module-certificate.pem " release " /work/tmp /usr/bin/modinfo " subject flags
        if(!(r in expected)||seen[r]++||$0!=line)bad=1
        m++
    }
    END {exit(bad||flags==""||n!=5859||m!=5859)}
' /recipe/zstd-arguments.txt /recipe/modules.txt /evidence/finalization-commands.txt || fail 'Unexpected finalization command membership or binding.'
printf 'actual_finalization_commands\t5859\nselected_signer_CN\t%s\n' "$cn" > /evidence/finalization-command-audit.tsv
