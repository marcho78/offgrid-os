#!/usr/bin/env bash
# Assemble the complete static site for offgrid.devsecai.sh into _site/
# Automatically stamps the latest firmware version across the landing page,
# Web Flasher manifests, llms-full.txt, and flasher/latest.json (for local
# Web Console update notifications & 1-click browser OTA).
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${ROOT_DIR}/_site"
REPO="${OFFGRID_REPO:-marcho78/offgrid-os}"
SITE_ORIGIN="${OFFGRID_SITE_ORIGIN:-https://offgrid.devsecai.sh}"
TOKEN="${GH_TOKEN:-${GITHUB_TOKEN:-}}"

rm -rf "${OUT_DIR}"
mkdir -p "${OUT_DIR}/screenshots" "${OUT_DIR}/flasher/firmware"

cp -r "${ROOT_DIR}/site/." "${OUT_DIR}/"
cp -r "${ROOT_DIR}/docs/screenshots/." "${OUT_DIR}/screenshots/"
cp -r "${ROOT_DIR}/flasher/." "${OUT_DIR}/flasher/"

if command -v python3 >/dev/null 2>&1; then
  RELEASE_JSON=""
  if command -v curl >/dev/null 2>&1; then
    AUTH_ARGS=()
    if [[ -n "${TOKEN}" ]]; then
      AUTH_ARGS=(-H "Authorization: Bearer ${TOKEN}")
    fi
    RELEASE_JSON="$(curl -fsSL --max-time 15 \
      -H "Accept: application/vnd.github+json" \
      "${AUTH_ARGS[@]}" \
      "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null || true)"
  fi

  python3 - "${ROOT_DIR}" "${OUT_DIR}" "${REPO}" "${SITE_ORIGIN}" "${TOKEN}" "${RELEASE_JSON}" <<'PY'
import datetime, hashlib, json, os, re, shutil, sys, urllib.request

root_dir, out_dir, repo, site_origin, token, release_raw = sys.argv[1:7]

def parse_ver(s):
    m = re.search(r"(\d+)\.(\d+)\.(\d+)", s or "")
    return tuple(int(x) for x in m.groups()) if m else (0, 0, 0)

def read_source_version():
    vp = os.path.join(root_dir, "lib", "core", "include", "lily", "core", "version.hpp")
    try:
        txt = open(vp, encoding="utf-8").read()
        m = re.search(r'kOsVersion\s*=\s*"([^"]+)"', txt)
        if m:
            return m.group(1).lstrip("v")
    except OSError:
        pass
    return "0.18.0"

src_ver = read_source_version()
rel = json.loads(release_raw) if release_raw.strip() else {}
rel_tag = rel.get("tag_name", "")
rel_ver = rel_tag.lstrip("v")
rel_url = rel.get("html_url") or f"https://github.com/{repo}/releases/latest"
rel_published = rel.get("published_at") or datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
rel_notes = (rel.get("name") or "").strip()
body_text = rel.get("body") or ""
whats_changed = re.search(r"##\s+What's Changed\s*\n+(.+)", body_text)
if whats_changed:
    first_change = re.sub(r"^\*\s*", "", whats_changed.group(1).strip())
    first_change = re.sub(r"\s+by\s+@\S+\s+in\s+\S+$", "", first_change).strip()
    if first_change:
        rel_notes = first_change[:180]

fw_dir = os.path.join(out_dir, "flasher", "firmware")

# Prefer GitHub Release binaries when release >= source version; fall back to local .pio builds
use_local = parse_ver(src_ver) > parse_ver(rel_ver) and os.path.isfile(
    os.path.join(root_dir, ".pio", "build", "tdeck_plus", "firmware.bin")
) and os.path.isfile(
    os.path.join(root_dir, ".pio", "build", "heltec_v3", "firmware.bin")
)

active_ver = src_ver if (use_local or not rel_ver) else rel_ver
active_tag = f"v{active_ver}"

if use_local:
    local_map = {
        os.path.join(root_dir, ".pio", "build", "tdeck_plus", "firmware.factory.bin"): "offgrid-os-tdeck-plus-factory.bin",
        os.path.join(root_dir, ".pio", "build", "tdeck_plus", "firmware.bin"):         "offgrid-os-tdeck-plus-ota.bin",
        os.path.join(root_dir, ".pio", "build", "heltec_v3",  "firmware.factory.bin"): "offgrid-os-heltec-v3-factory.bin",
        os.path.join(root_dir, ".pio", "build", "heltec_v3",  "firmware.bin"):         "offgrid-os-heltec-v3-ota.bin",
    }
    for src_path, dst_name in local_map.items():
        if os.path.isfile(src_path):
            shutil.copy2(src_path, os.path.join(fw_dir, dst_name))
            print(f"[build_site] Bundled local {dst_name} ({os.path.getsize(src_path)} bytes) for {active_tag}")
    rel_url = f"https://github.com/{repo}/releases/tag/{active_tag}"
    rel_published = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    rel_notes = f"Off-Grid OS {active_tag}"
elif rel_tag:
    assets = {a["name"]: a for a in rel.get("assets", [])}
    mapping = {
        f"offgrid-os-{rel_tag}-tdeck-plus-factory.bin": "offgrid-os-tdeck-plus-factory.bin",
        f"offgrid-os-{rel_tag}-tdeck-plus-ota.bin":     "offgrid-os-tdeck-plus-ota.bin",
        f"offgrid-os-{rel_tag}-heltec-v3-factory.bin":  "offgrid-os-heltec-v3-factory.bin",
        f"offgrid-os-{rel_tag}-heltec-v3-ota.bin":      "offgrid-os-heltec-v3-ota.bin",
    }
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
        print(f"[build_site] Bundled {dst_name} ({len(data)} bytes) from {rel_tag}")

# Stamp active_ver across site files and Web Flasher manifests automatically
stamp_targets = [
    os.path.join(out_dir, "index.html"),
    os.path.join(out_dir, "app.js"),
    os.path.join(out_dir, "llms-full.txt"),
    os.path.join(out_dir, "flasher", "index.html"),
]
for path in stamp_targets:
    if not os.path.isfile(path):
        continue
    txt = open(path, encoding="utf-8").read()
    updated = re.sub(r"v\d+\.\d+\.\d+", active_tag, txt)
    updated = re.sub(r'("softwareVersion"\s*:\s*")\d+\.\d+\.\d+(")', rf"\g<1>{active_ver}\2", updated)
    if updated != txt:
        open(path, "w", encoding="utf-8").write(updated)

for mf in ("manifest-tdeck-plus.json", "manifest-heltec-v3.json"):
    p = os.path.join(out_dir, "flasher", mf)
    if os.path.isfile(p):
        d = json.load(open(p, encoding="utf-8"))
        d["version"] = active_ver
        json.dump(d, open(p, "w", encoding="utf-8"), indent=2)

# Build flasher/latest.json with exact SHA-256 checksums for browser OTA checks
def board_info(board_slug):
    ota_file = f"offgrid-os-{board_slug}-ota.bin"
    fac_file = f"offgrid-os-{board_slug}-factory.bin"
    ota_path = os.path.join(fw_dir, ota_file)
    info = {
        "filename": f"offgrid-os-{active_tag}-{board_slug}-ota.bin",
        "otaUrl": f"{site_origin}/flasher/firmware/{ota_file}",
        "factoryUrl": f"{site_origin}/flasher/firmware/{fac_file}",
        "sha256": "",
        "size": 0,
    }
    if os.path.isfile(ota_path):
        data = open(ota_path, "rb").read()
        info["sha256"] = hashlib.sha256(data).hexdigest()
        info["size"] = len(data)
    return info

latest_manifest = {
    "version": active_ver,
    "tag": active_tag,
    "publishedAt": rel_published,
    "releaseUrl": rel_url,
    "notes": rel_notes or f"Off-Grid OS {active_tag}",
    "boards": {
        "tdeck_plus": board_info("tdeck-plus"),
        "heltec_v3": board_info("heltec-v3"),
    },
}
latest_path = os.path.join(out_dir, "flasher", "latest.json")
with open(latest_path, "w", encoding="utf-8") as f:
    json.dump(latest_manifest, f, indent=2)
    f.write("\n")

print(f"[build_site] Stamped site & flasher/latest.json to {active_tag}")
PY
fi

echo "[build_site] Assembled static site in ${OUT_DIR}"
