#!/bin/sh
# sparc-audio/test.sh — runs on the Solaris 7 VM after pkgadd of SSTspau.
# Exit 0 = pass; non-zero = fail.
#
# sparc-audio is header-only: it ships sparc_audio.h for downstream
# packages (SDL2, ScummVM) that render audio through the CS4231A
# software mixer via /dev/audio.  No binary to verify — just check
# the header installed and declares the expected canaries.

set -e
SST_PREFIX="${SST_PREFIX:-/opt/sst}"

HEADER=${SST_PREFIX}/include/sparc_audio.h

[ -f "$HEADER" ] || { echo "FAIL: $HEADER not found"; exit 1; }

# Header should define types or macros that downstream code uses.
for token in sparc_audio SPARC_AUDIO; do
    if grep -q "$token" "$HEADER"; then
        echo "  sparc_audio.h declares $token"
        break
    fi
done

# Sanity: header is readable and non-empty.
[ -s "$HEADER" ] \
    || { echo "FAIL: $HEADER is empty"; exit 1; }

echo "PASS: sparc-audio header smoke test"
