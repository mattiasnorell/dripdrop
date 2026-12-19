#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

# Make loads the environment and builds once for all target devices.
if [[ ${1:-} != --built ]]; then
  exec make ota
fi

target=${2:?missing deployment target}
build=${BUILD_DIR:-build}
request=(curl --fail --show-error --silent --connect-timeout 10 --max-time 180)
if [[ -n ${API_KEY:-} ]]; then
  request+=(-H "X-API-Key: $API_KEY")
fi

wait_online() {
  local attempt
  sleep 5
  for ((attempt=0; attempt<60; attempt++)); do
    if curl -fs --max-time 2 "$base/system/ping" >/dev/null; then return; fi
    sleep 2
  done
  echo "$ip did not return after reboot" >&2
  return 1
}

for ip in ${DEVICE_IPS:?missing device addresses}; do
  base="http://$ip/api/v1"
  echo "$target on $ip"
  case "$target" in
    ota|ota-firmware) "${request[@]}" "$base/ota/upload" -F "firmware=@$build/firmware.bin" ;;
    ota-fs) "${request[@]}" "$base/ota/upload-fs" -F "fs=@$build/littlefs.bin" ;;
    ota-webapp|wait-online) ;;
    *) exit 2 ;;
  esac
  if [[ $target == ota || $target == wait-online ]]; then
    wait_online
  fi
  if [[ $target == ota || $target == ota-webapp ]]; then
    root="$build/webapp"
    [[ -s "$root/index.html.gz" || -s "$root/index.html" ]] || exit 1
    "${request[@]}" -X DELETE "$base/fs/dir?path=/webapp"
    find "$root" -type f -print0 | while IFS= read -r -d '' file; do
      "${request[@]}" "$base/fs/upload?path=/webapp/${file#"$root"/}" -F "file=@$file"
    done
  fi
  echo "Done $ip"
done
