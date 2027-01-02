/* Off-Grid OS Landing Site — Minimal Interactions */
(() => {
  const REPO = "https://github.com/marcho78/offgrid-os";
  let VER = "v0.19.1";

  // Theme toggle
  const root = document.documentElement;
  const themeBtn = document.getElementById("themeToggle");
  const saved = localStorage.getItem("offgrid_theme");
  if (saved === "light" || saved === "dark") root.setAttribute("data-theme", saved);
  const syncTheme = () => {
    const light = root.getAttribute("data-theme") === "light";
    if (themeBtn) themeBtn.setAttribute("aria-label", light ? "Switch to dark mode" : "Switch to light mode");
  };
  syncTheme();
  if (themeBtn) {
    themeBtn.addEventListener("click", () => {
      const next = root.getAttribute("data-theme") === "light" ? "dark" : "light";
      root.setAttribute("data-theme", next);
      localStorage.setItem("offgrid_theme", next);
      syncTheme();
    });
  }

  // Mobile nav
  const menuBtn = document.getElementById("menuBtn");
  const mobileNav = document.getElementById("mobileNav");
  if (menuBtn && mobileNav) {
    menuBtn.addEventListener("click", () => {
      const open = mobileNav.classList.toggle("open");
      menuBtn.setAttribute("aria-expanded", String(open));
    });
    mobileNav.querySelectorAll("a").forEach((a) => {
      a.addEventListener("click", () => {
        mobileNav.classList.remove("open");
        menuBtn.setAttribute("aria-expanded", "false");
      });
    });
  }

  // Keep the direct MP4 link usable without JS. Load the film on demand.
  const watch = document.getElementById("watchFilm");
  const film = document.getElementById("film");
  const player = film?.querySelector("video");
  if (watch && player && film.showModal && player.canPlayType("video/mp4")) {
    const error = film.querySelector(".film-error");
    watch.addEventListener("click", (event) => {
      if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey || event.button !== 0) return;
      event.preventDefault();
      error.hidden = true;
      film.showModal();
      player.poster = "./media/offgrid-os.webp";
      player.src = watch.href;
      // Native controls remain available if the browser requires another tap.
      player.play().catch(() => {});
    });
    player.addEventListener("error", () => { error.hidden = false; });
    film.addEventListener("click", (event) => { if (event.target === film) film.close(); });
    film.addEventListener("close", () => {
      player.pause();
      player.removeAttribute("src");
      player.load();
      watch.focus({ preventScroll: true });
    });
  }

  // Hero stage switcher
  const SHOTS = {
    tdeck: {
      src: "./screenshots/tdeck-screen-showcase.png",
      title: "LILYGO T-Deck Plus — Native LVGL 9 OS",
      cap: "Lossless 320×240 RGB565 capture scaled 2× · Home, Chat, Radio Live, Lua 5.4 Apps."
    },
    console: {
      src: "./screenshots/web-console-overview.png",
      title: "Embedded Web Console & Ctrl+K Command Palette",
      cap: "Served straight from ESP32 flash · Tri-protocol switcher, grouped sidebar, Ctrl+K Command Palette & live RSSI sparkline."
    },
    reticulum: {
      src: "./screenshots/web-console-reticulum.png",
      title: "Reticulum LXMF, RNode & Selective LoRa ↔ TCP Gateway",
      cap: "Standalone LXMF address & offline QR, RNode KISS bridge (:7633 · BLE · USB), TCP Hub failover, and Selective Gateway."
    },
    chat: {
      src: "./screenshots/web-chat-pwa.png",
      title: "Standalone /chat PWA",
      cap: "Direct & multi-hop repeater paths (0xEE → 0x4A) in any mobile or desktop browser."
    },
    heltec: {
      src: "./screenshots/heltec-mobile-showcase.png",
      title: "Heltec WiFi LoRa 32 V3 & V4 — Mobile Console",
      cap: "Adaptive headless navigation, /chat PWA, 28 dBm PA on V4 & 4×PRG Field Hotspot AP."
    },
    trace: {
      src: "./screenshots/web-console-traceroute.png",
      title: "1-Click Traceroute & Path Diagnostics",
      cap: "Per-hop SNR, outbound & return repeater routes, and RTT for both protocols."
    },
    themes: {
      src: "./screenshots/web-appearance-studio.png",
      title: "Appearance Studio",
      cap: "6 built-in themes, custom hex pickers, and photo wallpapers synced live to device."
    }
  };

  const img = document.getElementById("stageImg");
  const cap = document.getElementById("stageCap");
  const zoomBtn = document.getElementById("stageZoom");
  const segBtns = document.querySelectorAll(".seg-btn");

  segBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      const s = SHOTS[btn.dataset.shot];
      if (!s || !img) return;
      img.src = s.src;
      img.alt = s.title;
      if (cap) cap.textContent = s.cap;
      if (zoomBtn) {
        zoomBtn.dataset.lbSrc = s.src;
        zoomBtn.dataset.lbTitle = s.title;
      }
      segBtns.forEach((b) => b.setAttribute("aria-selected", String(b === btn)));
    });
  });

  // Lightbox
  const lb = document.getElementById("lightbox");
  const lbImg = document.getElementById("lbImg");
  const lbTitle = document.getElementById("lbTitle");
  const lbClose = document.getElementById("lbClose");
  let trigger = null;

  document.querySelectorAll("[data-lb-src]").forEach((el) => {
    el.addEventListener("click", () => {
      if (!lb || !lbImg) return;
      trigger = el;
      lbImg.src = el.dataset.lbSrc;
      lbImg.alt = el.dataset.lbTitle || "Off-Grid OS screenshot";
      if (lbTitle) lbTitle.textContent = el.dataset.lbTitle || "Off-Grid OS";
      lb.showModal();
      if (lbClose) lbClose.focus();
    });
  });
  if (lb && lbClose) {
    lbClose.addEventListener("click", () => lb.close());
    lb.addEventListener("click", (e) => { if (e.target === lb) lb.close(); });
    lb.addEventListener("close", () => {
      if (lbImg) lbImg.removeAttribute("src");
      if (trigger) trigger.focus();
    });
  }

  // Install board switcher
  let currentBoard = "tdeck";
  const getBoard = (k) => {
    const map = {
      tdeck: {
        cli: `./tools/flash.sh --board tdeck_plus --release ${VER}`,
        ota: `offgrid-os-${VER}-tdeck-plus-ota.bin`,
        pio: "pio run -e tdeck_plus -t upload",
        boot: "Bootloader: Hold Trackball Click (GPIO 0) + tap left RST.",
        guide: `${REPO}/blob/main/boards/lilygo-tdeck-plus/README.md`,
        guideLbl: "T-Deck Plus Guide ›"
      },
      heltec_v4: {
        cli: `./tools/flash.sh --board heltec_v4 --release ${VER}`,
        ota: `offgrid-os-${VER}-heltec-v4-ota.bin`,
        pio: "pio run -e heltec_v4 -t upload",
        boot: "Bootloader: Hold PRG (GPIO 0) + tap RST (standard V4 / V4.2 / V4.3, not V4-R8).",
        guide: `${REPO}/blob/main/boards/heltec-v4/README.md`,
        guideLbl: "Heltec V4 Guide ›"
      },
      heltec: {
        cli: `./tools/flash.sh --board heltec_v3 --release ${VER}`,
        ota: `offgrid-os-${VER}-heltec-v3-ota.bin`,
        pio: "pio run -e heltec_v3 -t upload",
        boot: "Bootloader: Hold PRG (GPIO 0) + tap RST.",
        guide: `${REPO}/blob/main/boards/heltec-v3/README.md`,
        guideLbl: "Heltec V3 Guide ›"
      }
    };
    return map[k];
  };

  const bBtns = document.querySelectorAll(".board-toggle button");
  const setBoard = (k) => {
    const b = getBoard(k);
    if (!b) return;
    currentBoard = k;
    bBtns.forEach((btn) => btn.setAttribute("aria-selected", String(btn.dataset.board === k)));
    const set = (id, v) => { const el = document.getElementById(id); if (el) el.textContent = v; };
    set("cmdCli", b.cli);
    set("cmdPio", b.pio);
    set("otaFile", b.ota);
    set("bootTip", b.boot);
    const gl = document.getElementById("boardGuideLink");
    if (gl) { gl.href = b.guide; gl.textContent = b.guideLbl; }
  };
  const applyLiveVersion = (tag) => {
    if (!tag || !/^v\d+\.\d+\.\d+/.test(tag)) return;
    VER = tag;
    const pill = document.getElementById("heroVerPill");
    if (pill) pill.textContent = `${VER} · Open Source · GPL-3.0`;
    const dl = document.getElementById("heroDownloadLink");
    if (dl) dl.textContent = `Download ${VER} ›`;
    setBoard(currentBoard);
  };
  bBtns.forEach((btn) => btn.addEventListener("click", () => setBoard(btn.dataset.board)));
  document.querySelectorAll("[data-pick-board]").forEach((el) => {
    el.addEventListener("click", () => setBoard(el.dataset.pickBoard));
  });
  setBoard("tdeck");

  // Live release sync: automatically updates visible version whenever a new release is published
  (async () => {
    const cmp = (a, b) => {
      const pa = String(a || "").replace(/^v/, "").split(".").map((n) => parseInt(n, 10) || 0);
      const pb = String(b || "").replace(/^v/, "").split(".").map((n) => parseInt(n, 10) || 0);
      for (let i = 0; i < 3; i++) { if (pa[i] !== pb[i]) return pa[i] - pb[i]; }
      return 0;
    };
    let best = VER;
    try {
      const r = await fetch("./flasher/latest.json", { cache: "no-store" });
      if (r.ok) {
        const d = await r.json();
        if (d && d.tag && cmp(d.tag, best) >= 0) { best = d.tag; applyLiveVersion(best); }
      }
    } catch (_) {}
    try {
      const r = await fetch("https://api.github.com/repos/marcho78/offgrid-os/releases/latest");
      if (r.ok) {
        const d = await r.json();
        if (d && d.tag_name && cmp(d.tag_name, best) > 0) { best = d.tag_name; applyLiveVersion(best); }
      }
    } catch (_) {}
  })();

  // Copy buttons
  document.querySelectorAll(".copy-btn").forEach((btn) => {
    btn.addEventListener("click", async () => {
      const target = document.getElementById(btn.dataset.copy);
      if (!target) return;
      try {
        await navigator.clipboard.writeText(target.textContent.trim());
        btn.textContent = "Copied";
        setTimeout(() => { btn.textContent = "Copy"; }, 1400);
      } catch (_) {}
    });
  });
})();
