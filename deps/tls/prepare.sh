#!/bin/bash
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd -P)
work=${1:?fresh TLS workspace required}
seed=${2:?exact P4 dependency seed required}
test ! -e "$work" && test ! -L "$work"
mkdir -- "$work"
work=$(cd "$work" && pwd -P)
mkdir "$work"/{inputs,work,stage,logs,probe,lock}
mkdir "$work/lock/candidate"

# Keep the executed recipe byte-for-byte identical; all generated files live
# in the scratch workspace, never alongside the tracked source files.
cp "$here/build-one.sh" "$here/make-candidate.py" "$work/"
cp "$here/probe/"{build-probe.sh,compare.py,override.cnf,run-probe.sh,run-win-probe.ps1,tls_probe.c} "$work/probe/"
cp "$here/../manifest.p4" "$work/lock/manifest"
cp "$here/../manifest.p4" "$work/lock/candidate/manifest.p4"
cp "$here/bootstrap-p4.py" "$work/lock/bootstrap.py"
cp "$here/bootstrap-candidate.py" "$work/lock/candidate/bootstrap.py"

python3 -B "$work/lock/bootstrap.py" bootstrap --seed "$seed" \
    --prefix "$work/rollback-p4"
cp "$work/rollback-p4/sources/ssl/openssl-3.5.0.tar.bz2" \
    "$work/rollback-p4/sources/ssl/atexit.patch" "$work/inputs/"
printf 'Prepared independent TLS workspace: %s\n' "$work"
