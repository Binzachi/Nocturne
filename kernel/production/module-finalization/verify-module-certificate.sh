#!/bin/bash
# Public trust selection. The caller supplies the two explicit identities.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 4 && $2 =~ ^[0-9a-f]{64}$ && $3 =~ ^[0-9a-f]{64}$ && -f $1 && ! -L $1 && -d $4 && ! -L $4 ]] || fail 'Expected public PEM, PEM hash, DER hash and private scratch directory.'
readonly pem=$1 pem_hash=$2 der_hash=$3
work=$(mktemp -d -- "$4/certificate-check.XXXXXXXX")
trap 'rc=$?; rm -f -- "$work/public.pem" "$work/public.der" "$work/spki.der" "$work/asn1.txt" "$work/profile.tsv"; rmdir -- "$work" || rc=1; exit "$rc"' EXIT
printf '%s  %s\n' "$pem_hash" "$pem" | sha256sum --check --strict --quiet
openssl x509 -in "$pem" -outform PEM -out "$work/public.pem"
cmp -- "$pem" "$work/public.pem" || fail 'Expected exactly one canonical PEM certificate.'
openssl x509 -in "$pem" -outform DER -out "$work/public.der"
printf '%s  %s\n' "$der_hash" "$work/public.der" | sha256sum --check --strict --quiet
openssl verify -check_ss_sig -purpose any -no-CApath -no-CAstore -CAfile "$pem" "$pem" >&2
openssl x509 -in "$pem" -checkend 0 -noout >&2
openssl x509 -in "$pem" -pubkey -noout | openssl pkey -pubin -outform DER > "$work/spki.der"
[[ $(stat -c %s -- "$work/spki.der") == 120 && $(od -An -v -tx1 -N24 -- "$work/spki.der" | tr -d '[:space:]') == 3076301006072a8648ce3d020106052b8104002203620004 ]] || fail 'Expected uncompressed named P-384 key.'
ski=$(dd if="$work/spki.der" bs=1 skip=23 count=97 status=none | sha1sum); ski=${ski%% *}
openssl asn1parse -inform DER -in "$work/public.der" -i > "$work/asn1.txt"
profile() {
    local input=$1 der_file=$2 ski=$3 output=$4 hex
    hex=$(od -An -v -tx1 -- "$der_file" | tr -d '[:space:]')
    [[ $hex =~ ^[0-9a-f]+$ ]] || fail 'Cannot read encoded certificate bytes.'
    awk -v ski="${ski,,}" -v hex="$hex" '
    function reject(msg) { print "ASN.1 profile rejection at line " NR ": " msg > "/dev/stderr"; bad=1; exit 1 }
    {
        # Use the established OpenSSL parser only to establish tag offsets,
        # header lengths, content lengths and nesting. Interpret the actual
        # DER bytes, not the localized or version-dependent object names.
        if(!match($0,/^[[:space:]]*[0-9]+:d=[0-9]+[[:space:]]+hl=[[:space:]]*[0-9]+[[:space:]]+l=[[:space:]]*[0-9]+[[:space:]]+(cons|prim):/)) reject("unrecognized parser record")
        h=substr($0,1,RLENGTH); sub(/^[[:space:]]*/,"",h)
        sub(/:d=/,"\t",h); sub(/[[:space:]]+hl=[[:space:]]*/,"\t",h); sub(/[[:space:]]+l=[[:space:]]*/,"\t",h)
        sub(/[[:space:]]+(cons|prim):$/,"",h)
        if(split(h,a,"\t")!=4) reject("invalid parser dimensions")
        for(i=1;i<=4;++i) if(a[i]!~/^[0-9]+$/) reject("invalid numeric dimension")
        off=a[1]+0; depth=a[2]+0; hl=a[3]+0; len=a[4]+0
        if(hl<2 || off+hl+len>length(hex)/2 || (NR==1&&(off!=0||off+hl+len!=length(hex)/2))) reject("encoded extent differs")
        tag=substr(hex,2*off+1,2); v=substr(hex,2*(off+hl)+1,2*len)
        if(tag=="06") { if(len==0) reject("empty object identifier"); b="OID:" v; ++oids }
        else if(tag=="01") { if(v!="ff") reject("encoded criticality"); b="BOOLEAN:" v; ++bools }
        else if(tag=="02") {
            if(depth==3) { if(v!="02") reject("X.509 version"); b="INTEGER:02" }
            else if(depth==2 && len>=1 && len<=20 && v~/^[0-7][0-9a-f]*$/ && v!~/^0+$/) b="INTEGER:serial"
            else reject("unexpected integer")
            ++ints
        } else if(tag=="0c") { if(len==0) reject("empty name"); b="UTF8STRING:name"; ++names }
        else if(tag=="17"||tag=="18") { b="TIME:" tag; ++times }
        else if(tag=="04") {
            ++octets
            if(octets==1 && v=="3000") b="basicConstraints:CA-FALSE"
            else if(octets==2 && v=="03020780") b="keyUsage:digitalSignature"
            else if(octets==3 && v=="0414" ski) b="subjectKeyIdentifier:derived"
            else if(octets==4 && v=="30168014" ski) b="authorityKeyIdentifier:derived"
            else reject("unexpected encoded extension bytes")
        } else if(tag=="03") { if(len<2||substr(v,1,2)!="00") reject("unexpected BIT STRING encoding"); b="BIT STRING"; ++bits }
        else if(tag=="30"||tag=="31"||tag=="a0"||tag=="a3") b="CONSTRUCTED:" tag
        else reject("unexpected encoded ASN.1 tag: " tag)
        print depth "\t" b
    }
    END { if(bad || NR!=43 || oids!=10 || bools!=1 || ints!=2 || names!=2 || times!=2 || octets!=4 || bits!=2) exit 1 }
    ' "$input" > "$output" || fail "Cannot reconcile $input against the complete expected certificate profile."
}
profile "$work/asn1.txt" "$work/public.der" "$ski" "$work/profile.tsv"
cmp -- "$work/profile.tsv" - <<'PROFILE' || fail 'Encoded certificate profile differs from the established profile.'
0	CONSTRUCTED:30
1	CONSTRUCTED:30
2	CONSTRUCTED:a0
3	INTEGER:02
2	INTEGER:serial
2	CONSTRUCTED:30
3	OID:2a8648ce3d040304
2	CONSTRUCTED:30
3	CONSTRUCTED:31
4	CONSTRUCTED:30
5	OID:550403
5	UTF8STRING:name
2	CONSTRUCTED:30
3	TIME:17
3	TIME:18
2	CONSTRUCTED:30
3	CONSTRUCTED:31
4	CONSTRUCTED:30
5	OID:550403
5	UTF8STRING:name
2	CONSTRUCTED:30
3	CONSTRUCTED:30
4	OID:2a8648ce3d0201
4	OID:2b81040022
3	BIT STRING
2	CONSTRUCTED:a3
3	CONSTRUCTED:30
4	CONSTRUCTED:30
5	OID:551d13
5	BOOLEAN:ff
5	basicConstraints:CA-FALSE
4	CONSTRUCTED:30
5	OID:551d0f
5	keyUsage:digitalSignature
4	CONSTRUCTED:30
5	OID:551d0e
5	subjectKeyIdentifier:derived
4	CONSTRUCTED:30
5	OID:551d23
5	authorityKeyIdentifier:derived
1	CONSTRUCTED:30
2	OID:2a8648ce3d040304
1	BIT STRING
PROFILE
subject=$(openssl x509 -in "$pem" -noout -subject -nameopt RFC2253)
issuer=$(openssl x509 -in "$pem" -noout -issuer -nameopt RFC2253)
[[ $subject == subject=CN=* && $issuer == "issuer=${subject#subject=}" ]] || fail 'Expected single self-issued CN.'
cn=${subject#subject=CN=}
[[ $cn =~ ^[A-Za-z0-9][A-Za-z0-9._+\ -]*$ && $cn != *' ' && ${#cn} -le 64 ]] || fail 'Unsupported common-name representation.'
validity=$(openssl x509 -in "$pem" -noout -startdate -enddate)
mapfile -t dates <<< "$validity"
[[ ${#dates[@]} == 2 && ${dates[0]} == notBefore=* && ${dates[1]} == notAfter=* ]] || fail 'Unexpected validity fields.'
from=$(date -u -d "${dates[0]#notBefore=}" +%s); to=$(date -u -d "${dates[1]#notAfter=}" +%s)
(( to-from==36500*86400 )) || fail 'Unexpected certificate lifetime for the established profile.'
printf '%s\n' "$cn"
