/* Off Grid OS Landing Site Interactions (zero external dependencies) */
(() => {
  const REPO_URL = "https://github.com/marcho78/offgrid-os";
  const VERSION = "v0.18.0";

  // ---------- Theme Toggle (Off Grid Cyan Dark / Alpine Light) ----------
  const themeBtn = document.getElementById("themeToggle");
  const root = document.documentElement;
  const savedTheme = localStorage.getItem("offgrid_site_theme");
  if (savedTheme === "light" || savedTheme === "dark") {
    root.setAttribute("data-theme", savedTheme);
  }
  function syncThemeLabel() {
    const isLight = root.getAttribute("data-theme") === "light";
    if (themeBtn) {
      themeBtn.setAttribute("aria-label", isLight ? "Switch to dark theme" : "Switch to light theme");
      themeBtn.title = isLight ? "Switch to dark theme" : "Switch to light theme";
    }
  }
  syncThemeLabel();
  if (themeBtn) {
    themeBtn.addEventListener("click", () => {
      const next = root.getAttribute("data-theme") === "light" ? "dark" : "light";
      root.setAttribute("data-theme", next);
      localStorage.setItem("offgrid_site_theme", next);
      syncThemeLabel();
    });
  }

  // ---------- Mobile Navigation Drawer ----------
  const menuBtn = document.getElementById("mobileMenuBtn");
  const drawer = document.getElementById("mobileDrawer");
  if (menuBtn && drawer) {
    menuBtn.addEventListener("click", () => {
      const open = drawer.classList.toggle("open");
      menuBtn.setAttribute("aria-expanded", String(open));
    });
    drawer.querySelectorAll("a").forEach((link) => {
      link.addEventListener("click", () => {
        drawer.classList.remove("open");
        menuBtn.setAttribute("aria-expanded", "false");
      });
    });
  }

  // ---------- Hero Interactive Screenshot Showcase ----------
  const SHOTS = {
    tdeck: {
      src: "./screenshots/tdeck-screen-showcase.png",
      alt: "LILYGO T-Deck Plus 4-screen lossless LVGL 9 showcase: Home Launcher, LoRa Chat with Noto Emoji and 3 hops, Radio Live Telemetry, and Lua 5.4 MicroSD Apps",
      title: "LILYGO T-Deck Plus — Native LVGL 9 Handheld OS",
      caption: "Pixel-exact lossless 320×240 RGB565 captures scaled 2×: Home Launcher, LoRa Chat w/ hop counts, Live SX1262 Telemetry, and Lua 5.4 MicroSD Apps."
    },
    overview: {
      src: "./screenshots/web-console-overview.png",
      alt: "Off Grid OS Desktop Web Console Overview showing 927.875 MHz active transceiver, 1-tap MeshCore and Meshtastic switcher, live RSSI sparkline, battery, GPS 3D fix, and traffic telemetry",
      title: "Desktop Web Console — Live Radio & Telemetry Overview",
      caption: "Served directly from ESP32 flash with zero external server: 1-tap MeshCore/Meshtastic switching, live RSSI sparkline, companion status, and health metrics."
    },
    chat: {
      src: "./screenshots/web-chat-pwa.png",
      alt: "Off Grid OS standalone /chat PWA showing MeshCore #public conversation with 0 hops (Direct) and 2 hops (0xEE to 0x4A) repeater paths",
      title: "Standalone /chat PWA — Direct & Multi-Hop Repeater Routes",
      caption: "Installable phone/desktop chat app at /chat with per-message RSSI, SNR, Direct/hop counts, MeshCore repeater IDs (0xEE → 0x4A), and quick hop toggle."
    },
    heltec: {
      src: "./screenshots/heltec-mobile-showcase.png",
      alt: "Heltec WiFi LoRa 32 V3 adaptive 3-phone mobile showcase: Overview with 5-tab headless bar, /chat PWA, and Radio controls",
      title: "Heltec WiFi LoRa 32 V3 — Adaptive Mobile Web Console",
      caption: "Headless boards automatically promote Radio & Network into a 5-tab mobile bar (Home · Mesh · Radio · Network · Device) and launch a 4×PRG Field Hotspot AP."
    },
    trace: {
      src: "./screenshots/web-console-traceroute.png",
      alt: "Off Grid OS 1-Click Traceroute UI displaying 342 ms round-trip path You to Ridge-Repeater +11.5 dB to Summit-Relay +6.8 dB",
      title: "1-Click Traceroute & Path Diagnostics",
      caption: "Trigger native Meshtastic Traceroute (Port 70) or MeshCore Trace (0x09) from any node card to inspect exact repeater hops, per-hop SNR, and RTT."
    },
    themes: {
      src: "./screenshots/web-appearance-studio.png",
      alt: "Off Grid OS Appearance Studio showing 6 curated themes, custom hex color pickers, and photo wallpaper dim, blur, and glass opacity controls",
      title: "Appearance Studio — Themes, Color Pickers & Wallpapers",
      caption: "6 curated presets plus custom hex colors and photo wallpapers (auto-converted to Web JPEG + T-Deck 320×240 RGB565), synced live across device, Console, and /chat."
    }
  };

  const stageImg = document.getElementById("showcaseImg");
  const stageCaption = document.getElementById("showcaseCaption");
  const stageZoomBtn = document.getElementById("showcaseZoomBtn");
  const tabBtns = document.querySelectorAll(".showcase-tab");

  function setShot(key) {
    const shot = SHOTS[key];
    if (!shot || !stageImg) return;
    stageImg.src = shot.src;
    stageImg.alt = shot.alt;
    if (stageCaption) {
      stageCaption.innerHTML = `<strong>${shot.title}:</strong> ${shot.caption}`;
    }
    if (stageZoomBtn) {
      stageZoomBtn.dataset.lbSrc = shot.src;
      stageZoomBtn.dataset.lbTitle = shot.title;
      stageZoomBtn.dataset.lbAlt = shot.alt;
    }
    tabBtns.forEach((b) => {
      b.setAttribute("aria-selected", String(b.dataset.shot === key));
    });
  }

  tabBtns.forEach((btn) => {
    btn.addEventListener("click", () => setShot(btn.dataset.shot));
  });

  // ---------- Accessible Image Lightbox ----------
  const lightbox = document.getElementById("lightbox");
  const lbImg = document.getElementById("lbImg");
  const lbTitle = document.getElementById("lbTitle");
  const lbClose = document.getElementById("lbClose");
  let lastTrigger = null;

  function openLightbox(src, title, alt, triggerEl) {
    if (!lightbox || !lbImg) return;
    lastTrigger = triggerEl || null;
    lbImg.src = src;
    lbImg.alt = alt || title || "Screenshot";
    if (lbTitle) lbTitle.textContent = title || "Screenshot";
    lightbox.showModal();
    if (lbClose) lbClose.focus();
  }

  document.querySelectorAll("[data-lb-src]").forEach((el) => {
    el.addEventListener("click", () => {
      openLightbox(el.dataset.lbSrc, el.dataset.lbTitle, el.dataset.lbAlt, el);
    });
  });

  if (lbClose && lightbox) {
    lbClose.addEventListener("click", () => lightbox.close());
    lightbox.addEventListener("click", (e) => {
      if (e.target === lightbox) lightbox.close();
    });
    lightbox.addEventListener("close", () => {
      if (lastTrigger) lastTrigger.focus();
    });
  }

  // ---------- Capability Filter (All / Both Boards / T-Deck Plus / Heltec V3) ----------
  const filterBtns = document.querySelectorAll(".filter-pill");
  const capItems = document.querySelectorAll(".cap-item");
  const capDomains = document.querySelectorAll(".cap-domain");

  filterBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      const f = btn.dataset.filter;
      filterBtns.forEach((b) => b.setAttribute("aria-pressed", String(b === btn)));
      capItems.forEach((item) => {
        const board = item.dataset.board || "all";
        const show =
          f === "all" ||
          (f === "both" && board === "all") ||
          (f === "tdeck" && (board === "all" || board === "tdeck")) ||
          (f === "heltec" && (board === "all" || board === "heltec"));
        item.hidden = !show;
      });
      capDomains.forEach((dom) => {
        const visible = dom.querySelectorAll(".cap-item:not([hidden])").length;
        dom.hidden = visible === 0;
      });
    });
  });

  // ---------- Interactive Install Board Switcher ----------
  const INSTALL_CFG = {
    tdeck: {
      name: "LILYGO T-Deck Plus",
      env: "tdeck_plus",
      slug: "tdeck-plus",
      port: "/dev/ttyACM0",
      bootTip: "Bootloader mode: Hold Trackball Center Click (GPIO 0) while tapping the left-side RST button.",
      cliCmd: `./tools/flash.sh --board tdeck_plus --release ${VERSION}`,
      esptoolCmd: `esptool --chip esp32s3 --port /dev/ttyACM0 --baud 921600 \\\n  write-flash 0x0 offgrid-os-${VERSION}-tdeck-plus-factory.bin`,
      pioCmd: "pio run -e tdeck_plus -t upload",
      factoryFile: `offgrid-os-${VERSION}-tdeck-plus-factory.bin`,
      otaFile: `offgrid-os-${VERSION}-tdeck-plus-ota.bin`,
      otaNote: "Upload via Web Console (System / OTA) or copy to MicroSD /ota/ for offline on-device flashing.",
      guideUrl: `${REPO_URL}/blob/main/boards/lilygo-tdeck-plus/README.md`
    },
    heltec: {
      name: "Heltec WiFi LoRa 32 V3",
      env: "heltec_v3",
      slug: "heltec-v3",
      port: "/dev/ttyUSB0",
      bootTip: "Bootloader mode: Hold PRG (GPIO 0) while tapping RST, then release PRG.",
      cliCmd: `./tools/flash.sh --board heltec_v3 --release ${VERSION}`,
      esptoolCmd: `esptool --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 \\\n  write-flash 0x0 offgrid-os-${VERSION}-heltec-v3-factory.bin`,
      pioCmd: "pio run -e heltec_v3 -t upload",
      factoryFile: `offgrid-os-${VERSION}-heltec-v3-factory.bin`,
      otaFile: `offgrid-os-${VERSION}-heltec-v3-ota.bin`,
      otaNote: "Upload via Web Console (Device → System / OTA). Press 4× PRG in the field to launch the 192.168.4.1 Hotspot AP.",
      guideUrl: `${REPO_URL}/blob/main/boards/heltec-v3/README.md`
    }
  };

  const installTabs = document.querySelectorAll(".board-switch button");
  function setInstallBoard(key) {
    const c = INSTALL_CFG[key];
    if (!c) return;
    installTabs.forEach((b) => b.setAttribute("aria-selected", String(b.dataset.board === key)));
    const setTxt = (id, v) => { const el = document.getElementById(id); if (el) el.textContent = v; };
    setTxt("instBootTip", c.bootTip);
    setTxt("instCliCmd", c.cliCmd);
    setTxt("instEspCmd", c.esptoolCmd);
    setTxt("instPioCmd", c.pioCmd);
    setTxt("instFactoryName", c.factoryFile);
    setTxt("instOtaName", c.otaFile);
    setTxt("instOtaNote", c.otaNote);
    const guideLink = document.getElementById("instGuideLink");
    if (guideLink) {
      guideLink.href = c.guideUrl;
      guideLink.textContent = `Read ${c.name} Guide →`;
    }
  }

  installTabs.forEach((b) => b.addEventListener("click", () => setInstallBoard(b.dataset.board)));
  setInstallBoard("tdeck");

  // ---------- Copy Buttons ----------
  document.querySelectorAll(".copy-btn").forEach((btn) => {
    btn.addEventListener("click", async () => {
      const target = document.getElementById(btn.dataset.copyTarget);
      if (!target) return;
      try {
        await navigator.clipboard.writeText(target.textContent.trim());
        const prev = btn.textContent;
        btn.textContent = "Copied";
        setTimeout(() => { btn.textContent = prev; }, 1600);
      } catch (_) {
        btn.textContent = "Select";
      }
    });
  });
})();
