#!/usr/bin/env bash
set -eo pipefail

sdk_dir=${1:?Pass a directory for the Matter SDK and build tools}
mkdir -p "$sdk_dir"
sdk_dir="$(cd "$sdk_dir" && pwd)"
project_dir="$(cd "$(dirname "$0")/.." && pwd)"
matter_commit=$(python -c 'import json,sys; print(json.load(open(sys.argv[1]))["esp_matter"]["commit"])' "$project_dir/versions.json")
chip_commit=$(python -c 'import json,sys; print(json.load(open(sys.argv[1]))["connectedhomeip"]["commit"])' "$project_dir/versions.json")
matter_dir="$sdk_dir/esp-matter"
chip_dir="$matter_dir/connectedhomeip/connectedhomeip"

retry() {
    local attempt
    for attempt in 1 2 3; do
        if "$@"; then return 0; fi
        if [[ $attempt == 3 ]]; then return 1; fi
        sleep "$((attempt * 5))"
    done
}

git init -q "$matter_dir"
retry git -C "$matter_dir" fetch --depth=1 https://github.com/espressif/esp-matter.git "$matter_commit"
git -C "$matter_dir" checkout -q --detach FETCH_HEAD
retry git -C "$matter_dir" submodule update --init --depth 1
test "$(git -C "$chip_dir" rev-parse HEAD)" = "$chip_commit"
retry python "$chip_dir/scripts/checkout_submodules.py" --platform esp32 --shallow --force --jobs 4

# Use the GN version pinned by this CHIP checkout's Pigweed dependency.
gn_revision=97b68a0bb62b7528bc3491c7949d6804223c2b82
gn_archive="$sdk_dir/gn.zip"
retry curl -fsSL "https://chrome-infra-packages.appspot.com/dl/gn/gn/linux-amd64/+/git_revision:$gn_revision" -o "$gn_archive"
echo "344ffc1be0bed50491dc5ced875d4acd1ca790618aef52d2423882050683ea1a  $gn_archive" | sha256sum -c -
mkdir -p "$sdk_dir/bin"
unzip -oq "$gn_archive" gn -d "$sdk_dir/bin"
chmod +x "$sdk_dir/bin/gn"
"$sdk_dir/bin/gn" --version
# A standalone GN has no Pigweed environment, as in CHIP's scripts/configure.
touch "$chip_dir/build_overrides/pigweed_environment.gni"
python -m pip install 'lark==1.1.2' 'stringcase==1.2.0' 'jinja2==3.1.6'
