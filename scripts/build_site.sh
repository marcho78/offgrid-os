#!/usr/bin/env bash
# Assemble the complete static site for offgrid.devsecai.sh into _site/
# Automatically stamps the latest stable firmware version across the landing page,
# Web Flasher manifests, llms-full.txt, flasher/latest.json (Stable channel), and
# flasher/beta.json (Beta / pre-release channel for local Web Console 1-click OTA).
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
  RELEASES_FILE="$(mktemp)"
  trap 'rm -f "${RELEASES_FILE}"' EXIT
  if command -v curl >/dev/null 2>&1; then
    AUTH_ARGS=()
    if [[ -n "${TOKEN}" ]]; then
      AUTH_ARGS=(-H "Authorization: Bearer ${TOKEN}")
    fi
    curl -fsSL --max-time 15 \
      -H "Accept: application/vnd.github+json" \
      "${AUTH_ARGS[@]}" \
      "https://api.github.com/repos/${REPO}/releases?per_page=20" \
      -o "${RELEASES_FILE}" 2>/dev/null || : > "${RELEASES_FILE}"
  fi

  python3 - "${ROOT_DIR}" "${OUT_DIR}" "${REPO}" "${SITE_ORIGIN}" "${TOKEN}" "${RELEASES_FILE}" <<'PY'
import datetime, hashlib, json, os, re, shutil, sys, urllib.request

root_dir, out_dir, repo, site_origin, token, releases_file = sys.argv[1:7]
try:
    releases_raw = open(releases_file, encoding="utf-8").read()
except OSError:
    releases_raw = ""

def parse_ver(s):
    m = re.match(r"^\s*v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?", s or "")
    if not m:
        return ((0, 0, 0), 0, ())
    core = (int(m.group(1)), int(m.group(2)), int(m.group(3)))
    pre = m.group(4)
    if not pre:
        return (core, 1, ())
    parts = tuple((0, int(p)) if p.isdigit() else (1, p.lower()) for p in pre.split("."))
    return (core, 0, parts)

def read_source_version():
    vp = os.path.join(root_dir, "lib", "core", "include", "lily", "core", "version.hpp")
    try:
        txt = open(vp, encoding="utf-8").read()
        m = re.search(r'kOsVersion\s*=\s*"([^"]+)"', txt)
        if m:
            return m.group(1).lstrip("v")
    except OSError:
        pass
    return "0.18.1"

def extract_notes(rel, fallback_tag):
    notes = (rel.get("name") or "").strip()
    body_text = rel.get("body") or ""
    whats_changed = re.search(r"##\s+What's Changed\s*\n+(.+)", body_text)
    if whats_changed:
        first_change = re.sub(r"^\*\s*", "", whats_changed.group(1).strip())
        first_change = re.sub(r"\s+by\s+@\S+\s+in\s+\S+$", "", first_change).strip()
        if first_change:
            notes = first_change[:180]
    return notes or f"Off-Grid OS {fallback_tag}"

def download_release_assets(rel, dest_dir):
    rel_tag = rel.get("tag_name", "")
    if not rel_tag:
        return
    os.makedirs(dest_dir, exist_ok=True)
    assets = {a["name"]: a for a in rel.get("assets", [])}
    mapping = {
        f"offgrid-os-{rel_tag}-tdeck-plus-factory.bin": "offgrid-os-tdeck-plus-factory.bin",
        f"offgrid-os-{rel_tag}-tdeck-plus-ota.bin":     "offgrid-os-tdeck-plus-ota.bin",
        f"offgrid-os-{rel_tag}-heltec-v3-factory.bin":  "offgrid-os-heltec-v3-factory.bin",
        f"offgrid-os-{rel_tag}-heltec-v3-ota.bin":      "offgrid-os-heltec-v3-ota.bin",
        f"offgrid-os-{rel_tag}-heltec-v4-factory.bin":  "offgrid-os-heltec-v4-factory.bin",
        f"offgrid-os-{rel_tag}-heltec-v4-ota.bin":      "offgrid-os-heltec-v4-ota.bin",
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
        with open(os.path.join(dest_dir, dst_name), "wb") as f:
            f.write(data)
        print(f"[build_site] Bundled {dst_name} ({len(data)} bytes) from {rel_tag}")

def board_info(board_slug, active_tag, fw_dir_path, url_prefix):
    ota_file = f"offgrid-os-{board_slug}-ota.bin"
    fac_file = f"offgrid-os-{board_slug}-factory.bin"
    ota_path = os.path.join(fw_dir_path, ota_file)
    info = {
        "filename": f"offgrid-os-{active_tag}-{board_slug}-ota.bin",
        "otaUrl": f"{url_prefix}/{ota_file}",
        "factoryUrl": f"{url_prefix}/{fac_file}",
        "sha256": "",
        "size": 0,
    }
    if os.path.isfile(ota_path):
        data = open(ota_path, "rb").read()
        info["sha256"] = hashlib.sha256(data).hexdigest()
        info["size"] = len(data)
    return info

def write_manifest(path, ver, tag, channel, prerelease, published, rel_url, notes, fw_dir_path, url_prefix):
    all_boards = {
        "tdeck_plus": board_info("tdeck-plus", tag, fw_dir_path, url_prefix),
        "heltec_v3": board_info("heltec-v3", tag, fw_dir_path, url_prefix),
        "heltec_v4": board_info("heltec-v4", tag, fw_dir_path, url_prefix),
    }
    present_boards = {k: v for k, v in all_boards.items() if v["size"] > 0}
    manifest = {
        "version": ver,
        "tag": tag,
        "channel": channel,
        "prerelease": bool(prerelease),
        "publishedAt": published,
        "releaseUrl": rel_url,
        "notes": notes,
        "boards": present_boards if present_boards else all_boards,
    }
    with open(path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")

now_iso = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
src_ver = read_source_version()

try:
    parsed = json.loads(releases_raw) if releases_raw.strip() else []
    releases = parsed if isinstance(parsed, list) else []
except json.JSONDecodeError:
    releases = []

published_rels = [r for r in releases if isinstance(r, dict) and not r.get("draft")]
stable_rels = [r for r in published_rels if not r.get("prerelease")]

stable_rel = max(stable_rels, key=lambda r: parse_ver(r.get("tag_name", ""))) if stable_rels else {}
beta_rel = max(published_rels, key=lambda r: parse_ver(r.get("tag_name", ""))) if published_rels else {}

rel_tag = stable_rel.get("tag_name", "")
rel_ver = rel_tag.lstrip("v")
rel_url = stable_rel.get("html_url") or f"https://github.com/{repo}/releases/latest"
rel_published = stable_rel.get("published_at") or now_iso
rel_notes = extract_notes(stable_rel, rel_tag or f"v{src_ver}")

fw_dir = os.path.join(out_dir, "flasher", "firmware")
stable_url_prefix = f"{site_origin}/flasher/firmware"

# Prefer GitHub Release binaries when release >= source version; fall back to local .pio builds
use_local = ("-" not in src_ver) and parse_ver(src_ver) > parse_ver(rel_ver) and os.path.isfile(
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
        os.path.join(root_dir, ".pio", "build", "heltec_v4",  "firmware.factory.bin"): "offgrid-os-heltec-v4-factory.bin",
        os.path.join(root_dir, ".pio", "build", "heltec_v4",  "firmware.bin"):         "offgrid-os-heltec-v4-ota.bin",
    }
    for src_path, dst_name in local_map.items():
        if os.path.isfile(src_path):
            shutil.copy2(src_path, os.path.join(fw_dir, dst_name))
            print(f"[build_site] Bundled local {dst_name} ({os.path.getsize(src_path)} bytes) for {active_tag}")
    rel_url = f"https://github.com/{repo}/releases/tag/{active_tag}"
    rel_published = now_iso
    rel_notes = f"Off-Grid OS {active_tag}"
elif rel_tag:
    download_release_assets(stable_rel, fw_dir)

# Stamp active stable version across site files and Web Flasher manifests safely
# (targeted patterns so protocol versions like MeshCore v1.19.0 / Meshtastic v2.7.26 /
# Reticulum v1.6.2 are NEVER clobbered by Off-Grid OS release tags).
stamp_targets = [
    os.path.join(out_dir, "index.html"),
    os.path.join(out_dir, "app.js"),
    os.path.join(out_dir, "llms-full.txt"),
    os.path.join(out_dir, "flasher", "index.html"),
]
ver_re = r"v\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?"
for path in stamp_targets:
    if not os.path.isfile(path):
        continue
    txt = open(path, encoding="utf-8").read()
    updated = txt
    updated = re.sub(rf'("softwareVersion"\s*:\s*")\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?(")', rf"\g<1>{active_ver}\2", updated)
    updated = re.sub(rf'(let VER\s*=\s*"){ver_re}(")', rf"\g<1>{active_tag}\2", updated)
    updated = re.sub(rf'(id="heroVerPill">){ver_re}', rf"\g<1>{active_tag}", updated)
    updated = re.sub(rf'(Download ){ver_re}', rf"\g<1>{active_tag}", updated)
    updated = re.sub(rf'(--release ){ver_re}', rf"\g<1>{active_tag}", updated)
    updated = re.sub(rf'(offgrid-os-){ver_re}', rf"\g<1>{active_tag}", updated)
    updated = re.sub(rf'({ver_re})( Releases)', rf"{active_tag}\2", updated)
    updated = re.sub(rf'(Current Release:\*\*\s*`){ver_re}(`)', rf"\g<1>{active_tag}\2", updated)
    if updated != txt:
        open(path, "w", encoding="utf-8").write(updated)

for mf in ("manifest-tdeck-plus.json", "manifest-heltec-v3.json", "manifest-heltec-v4.json"):
    p = os.path.join(out_dir, "flasher", mf)
    if os.path.isfile(p):
        d = json.load(open(p, encoding="utf-8"))
        d["version"] = active_ver
        json.dump(d, open(p, "w", encoding="utf-8"), indent=2)

# Write Stable channel manifest (flasher/latest.json)
write_manifest(
    os.path.join(out_dir, "flasher", "latest.json"),
    active_ver, active_tag, "stable", False,
    rel_published, rel_url, rel_notes, fw_dir, stable_url_prefix,
)

# Write Beta channel manifest (flasher/beta.json):
# Uses newest pre-release if newer than stable; otherwise mirrors stable cleanly (no 404s).
beta_tag = beta_rel.get("tag_name", "")
beta_ver = beta_tag.lstrip("v")
if beta_tag and parse_ver(beta_ver) > parse_ver(active_ver):
    beta_fw_dir = os.path.join(fw_dir, "beta")
    download_release_assets(beta_rel, beta_fw_dir)
    write_manifest(
        os.path.join(out_dir, "flasher", "beta.json"),
        beta_ver, beta_tag, "beta", bool(beta_rel.get("prerelease", True)),
        beta_rel.get("published_at") or now_iso,
        beta_rel.get("html_url") or f"https://github.com/{repo}/releases/tag/{beta_tag}",
        extract_notes(beta_rel, beta_tag),
        beta_fw_dir, f"{stable_url_prefix}/beta",
    )
    print(f"[build_site] Stamped site & flasher/latest.json to {active_tag}; flasher/beta.json to {beta_tag}")
else:
    write_manifest(
        os.path.join(out_dir, "flasher", "beta.json"),
        active_ver, active_tag, "beta", False,
        rel_published, rel_url, rel_notes, fw_dir, stable_url_prefix,
    )
    print(f"[build_site] Stamped site, flasher/latest.json, & flasher/beta.json to {active_tag}")
PY
fi

echo "[build_site] Assembled static site in ${OUT_DIR}"
