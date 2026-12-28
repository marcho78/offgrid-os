# Off Grid OS Website (`offgrid.devsecai.sh`)

Static, zero-dependency product landing page + integrated browser Web Flasher (`flasher/`) for **Off Grid OS**.

## Local Preview
From the repository root, stage a local preview directory (copying `docs/screenshots/` and `flasher/`) and serve it:

```bash
rm -rf /tmp/offgrid-site-preview && mkdir -p /tmp/offgrid-site-preview
cp -r site/* /tmp/offgrid-site-preview/
cp -r docs/screenshots /tmp/offgrid-site-preview/screenshots
cp -r flasher /tmp/offgrid-site-preview/flasher
python3 -m http.server -d /tmp/offgrid-site-preview 8080
```

Then open **`http://localhost:8080`**.

## Deploying to `offgrid.devsecai.sh` (GitHub Pages or Cloudflare Pages)
1. **GitHub Pages (Automated via `.github/workflows/pages.yml`):**
   - Once you flip the repository public (or enable Pages on a GitHub Pro plan), set **Settings → Pages → Source: GitHub Actions**.
   - Point DNS `CNAME` record for `offgrid.devsecai.sh` → `marcho78.github.io` (matching `site/CNAME`).
   - Every push to `site/` or published GitHub Release automatically builds `_site/` with `site/`, `docs/screenshots/`, and `flasher/` + the latest release `.bin` binaries for 1-click Chrome USB flashing!
2. **Cloudflare Pages / Netlify / Any Static Host:**
   - Build command:
     ```bash
     mkdir -p _site && cp -r site/* _site/ && cp -r docs/screenshots _site/screenshots && cp -r flasher _site/flasher
     ```
   - Publish directory: `_site`
   - Custom domain: `offgrid.devsecai.sh`
