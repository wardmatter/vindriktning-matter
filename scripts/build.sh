#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd "$(dirname "$0")/.." && pwd)"
: "${IDF_PATH:?Set IDF_PATH to the ESP-IDF v6.1.1 checkout}"
: "${ESP_MATTER_PATH:?Set ESP_MATTER_PATH to the release/v1.6.1 checkout}"
source "$IDF_PATH/export.sh"
source "$ESP_MATTER_PATH/export.sh"
idf.py -C "$project_dir" build
