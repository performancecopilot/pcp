#!/bin/sh
#
# Sign the PCP release artifacts with the published PCP maintainers key.
#
# Runs inside the signing container (build/ci/signing.Dockerfile) against
# the artifacts directory and a read-only directory holding the private
# key to import:
#
#   docker run --rm \
#	-e GNUPGHOME=/tmp/gnupg \
#	-e PCP_SIGNING_KEY=D87805D281D85A13539CB4BFA51D3ADCDEA2C114 \
#	-v "$PWD:/src:ro" -v "$PWD/artifacts:/artifacts" -v "$keys:/keys:ro" \
#	pcp-signing /src/build/ci/sign-release.sh
#
# Environment:
#   GNUPGHOME	  gpg home that receives the imported secret key (required)
#   PCP_SIGNING_KEY  expected primary key fingerprint (required)
#   SIGN_KEYS_DIR    holds key.asc and an optional pass file (default /keys)
#   SIGN_ARTIFACTS   directory holding the packages to sign (default /artifacts)
#
# Nothing is signed unless the imported secret key is exactly
# $PCP_SIGNING_KEY.  A secret bundle carrying extra keys would otherwise
# be signed with whichever key gpg happens to list first.
#
set -eu

prog=`basename "$0"`
here=`dirname "$0"`
case "$here"
in
/*) ;;
*) here=`pwd`/$here ;;
esac

die()
{
    echo >&2 "$prog: $*"
    exit 1
}

[ -n "${GNUPGHOME:-}" ] || die "GNUPGHOME must be set"
[ -n "${PCP_SIGNING_KEY:-}" ] || die "PCP_SIGNING_KEY must be set"
keys=${SIGN_KEYS_DIR:-/keys}
artifacts=${SIGN_ARTIFACTS:-/artifacts}

[ -f "$keys/key.asc" ] || die "$keys/key.asc: no such file"
[ -d "$artifacts" ] || die "$artifacts: no such directory"

mkdir -m 700 -p "$GNUPGHOME"
gpg --batch --import "$keys/key.asc" >/dev/null 2>&1 \
    || die "cannot import $keys/key.asc"

# Exactly one secret key, and it must be the published PCP key.
#
nsec=`gpg --batch --with-colons --list-secret-keys \
    | awk -F: '$1 == "sec" { n++ } END { print n + 0 }'`
fpr=`gpg --batch --with-colons --list-secret-keys \
    | awk -F: '$1 == "fpr" { print $10; exit }'`
if [ "$nsec" -ne 1 ] || [ "$fpr" != "$PCP_SIGNING_KEY" ]
then
    die "expected $PCP_SIGNING_KEY to be the only secret key, found $nsec key(s), first is $fpr"
fi

pass=
if [ -f "$keys/pass" ]
then
    pass="-p $keys/pass"
fi

rpms=`find "$artifacts" -type f -name '*.rpm'`
debs=`find "$artifacts" -type f -name '*.deb'`
if [ -z "$rpms" ] && [ -z "$debs" ]
then
    die "no release packages found in $artifacts"
fi

if [ -n "$rpms" ]
then
    "$here/sign-rpms.sh" -k "$PCP_SIGNING_KEY" $pass $rpms
fi
if [ -n "$debs" ]
then
    "$here/sign-debs.sh" -k "$PCP_SIGNING_KEY" $pass $debs
fi

echo "$prog: signed release artifacts with $PCP_SIGNING_KEY"
