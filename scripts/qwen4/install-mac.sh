#!/usr/bin/env bash
set -euo pipefail

pc_ip=${1:?Pass the Ethernet IPv4 address of the Windows PC}
http_port=18765
rpc_port=50053
version=b13024
archive="llama-${version}-bin-macos-arm64.tar.gz"
archive_hash=275b536fe986487c7f69520e4f1e7296069da98a462576ff74ea340c4ab42ad1
base_dir="$HOME/.local/share/visualrea/qwen4"
install_dir="$base_dir/llama-${version}-macos-arm64"
launcher="$base_dir/install-mac.sh"

if [[ $(uname -s) != Darwin || $(uname -m) != arm64 ]]; then
    printf '%s\n' 'Run this in a native Apple Silicon Terminal.' >&2
    exit 1
fi

if [[ ! -d "$install_dir" ]]; then
    mkdir -p "$base_dir"
    staging_dir=$(mktemp -d "${install_dir}.XXXXXX")
    trap 'rm -rf -- "$staging_dir"' EXIT
    curl --noproxy '*' --fail --silent --show-error --connect-timeout 10 \
        --retry 2 --max-time 120 --output "$staging_dir/$archive" \
        "http://$pc_ip:$http_port/$archive"
    (
        cd "$staging_dir"
        printf '%s  %s\n' "$archive_hash" "$archive" | shasum -a 256 -c -
        mkdir runtime
        tar -xzf "$archive" -C runtime
    )
    if [[ -z $(find "$staging_dir/runtime" -type f -name ggml-rpc-server -perm -u+x -print -quit) ]]; then
        printf '%s\n' 'The verified package does not contain ggml-rpc-server.' >&2
        exit 1
    fi
    mv -n "$staging_dir/runtime" "$install_dir"
    rm -rf -- "$staging_dir"
    trap - EXIT
fi

rpc_server=$(find "$install_dir" -type f -name ggml-rpc-server -perm -u+x -print -quit)
if [[ -z "$rpc_server" ]]; then
    printf '%s\n' "Cannot find ggml-rpc-server in $install_dir" >&2
    exit 1
fi
if [[ ! "$0" -ef "$launcher" ]]; then
    install -m 700 "$0" "$launcher"
fi

interface=$(route -n get "$pc_ip" | awk '$1 == "interface:" { print $2; exit }')
mac_ip=$(ipconfig getifaddr "$interface")
if [[ -z "$mac_ip" ]]; then
    printf '%s\n' "No local IPv4 address for the route to $pc_ip." >&2
    exit 1
fi

printf 'Mac RAM: %s bytes. Starting Metal RPC on %s:%s. Keep this Terminal open.\n' \
    "$(sysctl -n hw.memsize)" "$mac_ip" "$rpc_port"
mkdir -p "$HOME/Library/Caches/visualrea-qwen4"
export LLAMA_CACHE="$HOME/Library/Caches/visualrea-qwen4"
exec "$rpc_server" --host "$mac_ip" --port "$rpc_port" --cache
