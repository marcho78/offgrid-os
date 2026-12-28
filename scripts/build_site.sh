#!/usr/bin/env bash
# Assemble the complete static site for offgrid.devsecai.sh into _site/
# Works on Vercel, GitHub Pages, Cloudflare Pages, and local previews.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/_site"
REPO="${OFFGRID_REPO:-marcho78/offgrid-os}"
TOKEN="${GH_TOKEN:-${GITHUB_TOKEN:-}}"

rm -rf "${OUT_DIR}"
mkdir -p "${OUT_DIR}/screenshots" "${OUT_DIR}/flasher/firmware"

cp -r "${ROOT_DIR}/site/." "${OUT_DIR}/"
cp -r "${ROOT_DIR}/docs/screenshots/." "${OUT_DIR}/screenshots/"
cp -r "${ROOT_DIR}/flasher/." "${OUT_DIR}/flasher/"

# Optional: bundle latest GitHub Release firmware binaries for the Browser Web Flasher.
# Works automatically once the repo is public, or while private if GH_TOKEN is set.
if command -v curl >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1; then
  AUTH_ARGS=()
  if [[ -n "${TOKEN}" ]]; then
    AUTH_ARGS=(-H "Authorization: Bearer ${TOKEN}")
  fi

  RELEASE_JSON="$(curl -fsSL --max-time 15 \
    -H "Accept: application/vnd.github+json" \
    "${AUTH_ARGS[@]}" \
    "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null || true)"

  if [[ -n "${RELEASE_JSON}" ]]; then
    python3 - "${RELEASE_JSON}" "${OUT_DIR}" "${TOKEN}" <<'PY'
import json, os, sys, urllib.request

rel = json.loads(sys.argv[1])
out_dir = sys.argv[2]
token = sys.argv[3]
tag = rel.get("tag_name", "")
ver = tag.lstrip("v")
assets = {a["name"]: a for a in rel.get("assets", [])}

mapping = {
    f"offgrid-os-{tag}-tdeck-plus-factory.bin": "offgrid-os-tdeck-plus-factory.bin",
    f"offgrid-os-{tag}-tdeck-plus-ota.bin":     "offgrid-os-tdeck-plus-ota.bin",
    f"offgrid-os-{tag}-heltec-v3-factory.bin":  "offgrid-os-heltec-v3-factory.bin",
    f"offgrid-os-{tag}-heltec-v3-ota.bin":      "offgrid-os-heltec-v3-ota.bin",
}

fw_dir = os.path.join(out_dir, "flasher", "firmware")
downloaded = 0
for src_name, dst_name in mapping.items():
    asset = assets.get(src_name)
    if not asset:
        continue
    url = asset["url"] if token else asset["browser_download_url"]
    headers = {"User-Agent": "offgrid-os-site-builder"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
        headers["Accept"] = "application/octet-stream"
    req = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(req, timeout=30) as resp:
        data = resp.read()
    with open(os.path.join(fw_dir, dst_name), "wb") as f:
        f.write(data)
    downloaded += 1
    print(f"[build_site] Bundled {dst_name} ({len(data)} bytes) from {tag}")

if downloaded == 4 and ver:
    for mf in ("manifest-tdeck-plus.json", "manifest-heltec-v3.json"):
        p = os.path.join(out_dir, "flasher", mf)
        d = json.load(open(p, encoding="utf-8"))
        d["version"] = ver
        json.dump(d, open(p, "w", encoding="utf-8"), indent=2)
    print(f"[build_site] Updated Web Flasher manifests to v{ver}")
PY
  else
    echo "[build_site] Skipping firmware binary download (repo private without GH_TOKEN or offline)."
  fi
fi

echo "[build_site] Assembled static site in ${OUT_DIR}"
