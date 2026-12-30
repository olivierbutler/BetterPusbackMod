#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd -P)
arch=${1:?architecture required}
side=${2:?oracle or candidate required}
exe="$root/probe/$arch/$side"
case "$arch" in
    mac-arm64) launch=(arch -arm64) ;;
    mac-x64) launch=(arch -x86_64) ;;
    linux-x64) launch=() ;;
    *) exit 2 ;;
esac
test ! -e /__bpb_static_tls__
env -u OPENSSL_CONF -u OPENSSL_CONF_INCLUDE -u OPENSSL_MODULES -u OPENSSL_ENGINES \
    ${launch[@]+"${launch[@]}"} "$exe" default
env -u OPENSSL_CONF_INCLUDE -u OPENSSL_MODULES -u OPENSSL_ENGINES \
    OPENSSL_CONF="$root/probe/override.cnf" \
    ${launch[@]+"${launch[@]}"} "$exe" override
