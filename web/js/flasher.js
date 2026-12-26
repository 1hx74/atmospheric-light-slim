/* Retro flasher window (esptool-js) and the board firmware status LED. */
    // ===== Custom retro flashing window powered by esptool-js (replaces esp-web-tools) =====
    const ESPTOOL_JS_URL = "https://cdn.jsdelivr.net/npm/esptool-js@0.7.1/bundle.js";
    const FLASH_MANIFEST_URL = "./manifest.json";
    const CFG_GET_RE = /^CFG LEDS=(\d+) AUTO_OTA=([01])(?: DITHER=([01]))?(?: VER=(\S+))?(?: MAT=([\d-]+) QR=(\S+))?$/;

    const flashOpenBtn = document.getElementById("flash-open-btn");
    const boardStatus = document.getElementById("board-status");
    const boardStatusText = document.getElementById("board-status-text");
    const flWin = document.getElementById("flash-modal");
    const flBar = document.getElementById("flash-titlebar");
    const flShield = document.getElementById("flash-shield");
    const flX = document.getElementById("flash-x");
    const flScreen1 = document.getElementById("flash-screen-1");
    const flScreen2 = document.getElementById("flash-screen-2");
    const flCombo = document.getElementById("flash-combo");
    const flDevField = document.getElementById("flash-dev-field");
    const flDevBtn = document.getElementById("flash-dev-btn");
    const flInfo = document.getElementById("flash-info");
    const flErase = document.getElementById("flash-erase");
    const flStart = document.getElementById("flash-start");
    const flCancel = document.getElementById("flash-cancel");
    const flStage = document.getElementById("flash-stage");
    const flPct = document.getElementById("flash-pct");
    const flProg = document.getElementById("flash-bar");
    const flLog = document.getElementById("flash-log");
    const flActions2 = document.getElementById("flash-actions-2");

    let flashManifest = null;
    let flashManifestPromise = null;
    let boardResponding = false;
    let boardRespondingVer = "";
    let boardRespondingPort = null;

    let flPort = null;
    let flState = "setup"; // setup | running | error | done
    let flDrag = null;
    let flFlashTimer = null;
    let flLogLines = [];
    let flStageState = { ru: "", en: "" };
    let flPercent = 0;
    let flBrickCount = 0;
    const flBricks = [];

    function loadFlashManifest() {
      if (flashManifest) return Promise.resolve(flashManifest);
      if (!flashManifestPromise) {
        flashManifestPromise = fetch(FLASH_MANIFEST_URL, { cache: "no-cache" })
          .then(r => { if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); })
          .then(m => { flashManifest = m; return m; })
          .catch(e => { flashManifestPromise = null; throw e; });
      }
      return flashManifestPromise;
    }

    function manifestBuildFor(m, chipName) {
      const builds = (m && Array.isArray(m.builds)) ? m.builds : [];
      return builds.find(b => b.chipFamily === chipName) || builds.find(b => b.chipFamily === "ESP32-C3") || builds[0] || null;
    }

    // ----- Board status LED on the main page -----
    // boardState: "idle" (grey) | "ok" (green) | "outdated" (yellow) | "nofw" (red)
    let boardState = "idle";

    function compareSemver(a, b) {
      const pa = String(a || "").replace(/^v/i, "").split(".").map(n => parseInt(n, 10) || 0);
      const pb = String(b || "").replace(/^v/i, "").split(".").map(n => parseInt(n, 10) || 0);
      const len = Math.max(pa.length, pb.length, 3);
      for (let i = 0; i < len; i++) {
        const da = pa[i] || 0, db = pb[i] || 0;
        if (da !== db) return da - db;
      }
      return 0;
    }

    let boardVerChecked = false;

    function computeBoardState() {
      if (boardState === "idle" || boardState === "nofw") return boardState;
      const cur = String(boardRespondingVer || "").replace(/^v/i, "");
      const latest = String(flashManifestVersion || "").replace(/^v/i, "");
      if (latest && boardVerChecked) {
        if (!cur || compareSemver(cur, latest) < 0) return "outdated";
      }
      return "ok";
    }

    let boardChecking = false;

    function renderBoardStatus() {
      const st = computeBoardState();
      const cur = String(boardRespondingVer || "").replace(/^v/i, "");
      const latest = String(flashManifestVersion || "").replace(/^v/i, "");
      boardStatus.classList.remove("ok", "outdated", "nofw", "idle-click", "checking");
      if (boardChecking) boardStatus.classList.add("checking");
      if (st !== "idle") boardStatus.classList.add(st);

      const canClickIdle = st === "idle" && hasWebSerial && !boardChecking;
      boardStatus.classList.toggle("idle-click", canClickIdle);
      boardStatus.disabled = boardChecking || (st !== "idle") || !hasWebSerial;

      boardStatus.removeAttribute("data-tip-ru");
      boardStatus.removeAttribute("data-tip-en");

      if (boardChecking) {
        boardStatusText.textContent = lang === "ru" ? "Проверка…" : "Checking…";
      } else if (st === "ok") {
        const vs = cur ? " v" + cur : (latest ? " v" + latest : "");
        boardStatusText.textContent = (lang === "ru" ? "Актуальная прошивка" : "Up-to-date firmware") + vs;
      } else if (st === "outdated") {
        const vs = cur ? " v" + cur : "";
        boardStatusText.textContent = (lang === "ru" ? "Прошивка устарела" : "Firmware outdated") + vs;
      } else if (st === "nofw") {
        boardStatusText.textContent = lang === "ru" ? "Прошивка не обнаружена!" : "No firmware detected!";
      } else {
        boardStatusText.textContent = lang === "ru" ? "Проверить прошивку" : "Check firmware";
      }
    }

    boardStatus.addEventListener("click", async () => {
      if (!hasWebSerial || boardChecking || computeBoardState() !== "idle") return;
      tipHide();
      boardChecking = true;
      renderBoardStatus();
      try {
        const res = await sendBoardCommand("CFG GET", CFG_GET_RE);
        if (!res) return;
        if (res.match) {
          applyCfgGetMatch(res.match, rememberedPort);
        } else if (res.err === "timeout") {
          markBoardNoFirmware(rememberedPort);
        } else {
          markBoardNoFirmware(rememberedPort);
        }
      } catch (e) {
        handleSerialError(e);
      } finally {
        boardChecking = false;
        renderBoardStatus();
      }
    });

    function markBoardResponding(ver, port) {
      boardResponding = true;
      boardState = "ok";
      if (ver !== null && ver !== undefined) {
        boardVerChecked = true;
        boardRespondingVer = ver ? String(ver).replace(/^v/i, "") : "";
      }
      if (port) boardRespondingPort = port;
      renderBoardStatus();
    }

    function markBoardNoFirmware(port) {
      boardResponding = false;
      boardState = "nofw";
      boardVerChecked = false;
      boardRespondingVer = "";
      if (port) boardRespondingPort = port;
      renderBoardStatus();
    }

    function markBoardIdle() {
      boardResponding = false;
      boardState = "idle";
      boardVerChecked = false;
      boardRespondingVer = "";
      boardRespondingPort = null;
      renderBoardStatus();
    }

    // Apply a successful CFG GET reply everywhere on the main page
    function applyCfgGetMatch(m, port) {
      ledsInput.value = String(parseInt(m[1], 10));
      autoOtaCheckbox.checked = m[2] === "1";
      applyDitherFromGet(m);
      const mat = m[5] || "";
      const qr = m[6] || "";
      if (mat && qr) {
        setMatterCode(mat, qr);
        setMatterStatus("", "", "");
      }
      markBoardResponding(m[4] || "", port || rememberedPort);
      return !!(mat && qr);
    }

    if (hasWebSerial) {
      try {
        navigator.serial.addEventListener("disconnect", e => {
          const p = e.target || e.port;
          if (boardState === "idle") return;
          if (!boardRespondingPort || p === boardRespondingPort || p === rememberedPort) markBoardIdle();
        });
      } catch (_) {}
    }

    // ----- Modal helpers -----
    function flIsOpen() { return !flWin.classList.contains("hidden"); }

    function flCenter() {
      flWin.style.left = "50%";
      flWin.style.top = "50%";
      flWin.style.transform = "translate(-50%, -50%)";
    }

    function flPlace(left, top) {
      const w = flWin.offsetWidth;
      const barH = flBar.offsetHeight + 6;
      const keep = Math.min(80, w);
      left = Math.min(Math.max(left, keep - w), window.innerWidth - keep);
      top = Math.min(Math.max(top, 0), window.innerHeight - barH);
      flWin.style.transform = "none";
      flWin.style.left = left + "px";
      flWin.style.top = top + "px";
    }

    function portLabel(port) {
      let vid, pid;
      try { const i = port.getInfo(); vid = i.usbVendorId; pid = i.usbProductId; } catch (_) {}
      const hex = n => n.toString(16).toUpperCase().padStart(4, "0");
      if (vid === 0x303A) {
        if (pid === 0x1001) return "ESP32-C3 (USB-JTAG/Serial)";
        return "Espressif USB Serial (" + hex(vid) + ":" + (pid !== undefined ? hex(pid) : "????") + ")";
      }
      if (vid !== undefined) return "USB Serial (" + hex(vid) + ":" + (pid !== undefined ? hex(pid) : "????") + ")";
      return lang === "ru" ? "Последовательный порт" : "Serial port";
    }

    function renderFlashDevice() {
      if (flPort) {
        flDevField.textContent = portLabel(flPort);
        flDevField.classList.add("picked");
      } else {
        flDevField.textContent = lang === "ru" ? "Не выбрано…" : "Not selected…";
        flDevField.classList.remove("picked");
      }
      flStart.disabled = !flPort || flState === "running";
    }

    function renderFlashInfo() {
      const v = (flashManifest && flashManifest.version) || flashManifestVersion;
      const clean = v ? String(v).replace(/^v/i, "") : "";
      flInfo.textContent = clean ? "Atmospheric Light Slim · v" + clean : "Atmospheric Light Slim";
    }

    function flRenderLog() {
      flLog.innerHTML = "";
      for (const l of flLogLines) {
        const d = document.createElement("div");
        d.className = "lg-" + l.cls;
        d.textContent = lang === "ru" ? l.ru : l.en;
        flLog.appendChild(d);
      }
      flLog.scrollTop = flLog.scrollHeight;
    }

    function flLogAdd(cls, ru, en) {
      // a finished step turns the previous "current" line into a done line
      for (const l of flLogLines) {
        if (l.cls !== "cur") continue;
        if (cls === "err") { l.cls = "ok"; continue; } // keep the failed step's text as it was
        l.cls = "ok";
        l.ru = l.ru.replace(/^▸ /, "✓ ").replace("…", "");
        l.en = l.en.replace(/^▸ /, "✓ ").replace("…", "");
      }
      flLogLines.push({ cls, ru, en });
      flRenderLog();
    }

    function flSetStage(ru, en) {
      flStageState = { ru, en };
      flStage.textContent = lang === "ru" ? ru : en;
    }

    function flLayoutBricks() {
      const inner = flProg.clientWidth - 6;
      const n = Math.max(8, Math.floor((inner + 2) / 10));
      if (n === flBrickCount) return;
      flBrickCount = n;
      flProg.innerHTML = "";
      flBricks.length = 0;
      for (let i = 0; i < n; i++) {
        const b = document.createElement("span");
        b.className = "flash-brick";
        flProg.appendChild(b);
        flBricks.push(b);
      }
      flPaintBricks();
    }

    function flPaintBricks() {
      const on = flPercent >= 100 ? flBricks.length : Math.floor(flBricks.length * flPercent / 100);
      flBricks.forEach((b, i) => b.classList.toggle("on", i < on));
    }

    function flSetPercent(p) {
      flPercent = Math.max(0, Math.min(100, Math.floor(p)));
      flPct.textContent = flPercent + "%";
      flProg.setAttribute("aria-valuenow", String(flPercent));
      if (!flBricks.length) flLayoutBricks();
      flPaintBricks();
    }

    function flMakeBtn(id, cls, ru, en, disabled) {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "btn-90s" + (cls ? " " + cls : "");
      b.id = id;
      b.disabled = !!disabled;
      const s1 = document.createElement("span"); s1.setAttribute("data-lang", "ru"); s1.textContent = ru;
      const s2 = document.createElement("span"); s2.setAttribute("data-lang", "en"); s2.textContent = en;
      if (lang !== "ru") s1.classList.add("hidden"); else s2.classList.add("hidden");
      b.append(s1, s2);
      return b;
    }

    function flRenderActions2() {
      flActions2.innerHTML = "";
      if (flState === "running") {
        flActions2.appendChild(flMakeBtn("flash-wait", "", "Не отключайте кабель", "Do not disconnect USB", true));
      } else if (flState === "done") {
        const done = flMakeBtn("flash-done", "btn-primary", "Готово", "Done", false);
        done.addEventListener("click", closeFlashModal);
        flActions2.appendChild(done);
      } else if (flState === "error") {
        const back = flMakeBtn("flash-back", "", "Назад", "Back", false);
        back.addEventListener("click", () => flShowScreen(1));
        const close = flMakeBtn("flash-close", "", "Закрыть", "Close", false);
        close.addEventListener("click", closeFlashModal);
        flActions2.append(back, close);
      }
    }

    function flShowScreen(n) {
      if (n === 1) {
        flState = "setup";
        flScreen1.classList.remove("hidden");
        flScreen2.classList.add("hidden");
        renderFlashDevice();
        flDevField.focus({ preventScroll: true });
      } else {
        flScreen1.classList.add("hidden");
        flScreen2.classList.remove("hidden");
        flLayoutBricks();
        flRenderActions2();
      }
      if (flWin.style.transform === "none") {
        const r = flWin.getBoundingClientRect();
        flPlace(r.left, r.top);
      }
    }

    function flSetRunningLock(running) {
      flX.disabled = running;
      flashOpenBtn.disabled = running || !hasWebSerial;
      setCfgBusy(running);
      pairingCode.disabled = running || matterBusy || !hasWebSerial;
      matterRefreshBtn.disabled = running || matterBusy || !hasWebSerial;
    }

    async function openFlashModal() {
      if (!hasWebSerial) return;
      if (!bcWin.classList.contains("hidden")) closeBarcodeWin();
      flErase.checked = true;
      flLogLines = [];
      flRenderLog();
      flProg.classList.remove("done");
      flPct.classList.remove("done");
      flSetPercent(0);
      flWin.classList.remove("hidden");
      flShield.classList.remove("hidden");
      flCenter();
      flShowScreen(1);

      // Pre-fill an already known board so the user need not pick it again
      if (!flPort && rememberedPort) flPort = rememberedPort;
      renderFlashDevice();
      if (!flPort) {
        try {
          const ports = await navigator.serial.getPorts();
          const esp = ports.find(p => { try { return p.getInfo().usbVendorId === 0x303A; } catch (_) { return false; } });
          if (esp && flIsOpen() && !flPort) { flPort = esp; renderFlashDevice(); }
        } catch (_) {}
      }
      loadFlashManifest().then(m => {
        if (m && m.version) flashManifestVersion = String(m.version).replace(/^v/i, "");
        renderFlashInfo();
        renderBoardStatus();
      }).catch(() => renderFlashInfo());
    }

    function closeFlashModal() {
      if (!flIsOpen() || flState === "running") return;
      flWin.classList.add("hidden");
      flShield.classList.add("hidden");
      flWin.classList.remove("bc-flash");
      clearTimeout(flFlashTimer);
      flDrag = null;
      tipHide();
      flashOpenBtn.focus({ preventScroll: true });
    }

    function flAttentionTarget() {
      if (flState === "setup") return !flStart.disabled ? flStart : flCancel;
      const btns = [...flActions2.querySelectorAll("button")];
      return btns.find(b => !b.disabled && b.classList.contains("btn-primary")) || btns.find(b => !b.disabled) || btns[0] || null;
    }

    function flAttention() {
      playWinErrorSound();
      const target = flAttentionTarget();
      const flashTargets = [flWin, target].filter(Boolean);
      flashTargets.forEach(t => t.classList.remove("fl-attn"));
      void flWin.offsetWidth;
      flashTargets.forEach(t => t.classList.add("fl-attn"));
      clearTimeout(flFlashTimer);
      flFlashTimer = setTimeout(() => flashTargets.forEach(t => t.classList.remove("fl-attn")), 650);
      if (target) target.focus({ preventScroll: true });
    }

    async function flPickDevice() {
      if (flState === "running") return;
      flCombo.classList.add("pressed");
      try {
        const p = await navigator.serial.requestPort();
        if (p) {
          flPort = p;
          rememberedPort = p;
          renderFlashDevice();
        }
      } catch (_) {
        // picker cancelled: keep the current selection
      } finally {
        flCombo.classList.remove("pressed");
      }
    }

    flDevField.addEventListener("click", flPickDevice);
    flDevBtn.addEventListener("click", flPickDevice);
    flashOpenBtn.addEventListener("click", openFlashModal);
    flCancel.addEventListener("click", closeFlashModal);
    flX.addEventListener("click", closeFlashModal);
    flShield.addEventListener("pointerdown", e => { e.preventDefault(); });
    flShield.addEventListener("click", flAttention);

    document.addEventListener("keydown", e => {
      if (!flIsOpen()) return;
      if (e.key === "Escape") { e.preventDefault(); closeFlashModal(); return; }
      if (e.key !== "Tab") return;
      const f = [...flWin.querySelectorAll("button, input")].filter(el => !el.disabled && el.offsetParent !== null);
      if (!f.length) return;
      const i = f.indexOf(document.activeElement);
      e.preventDefault();
      f[(i + (e.shiftKey ? -1 : 1) + f.length) % f.length].focus({ preventScroll: true });
    });

    flBar.addEventListener("pointerdown", e => {
      if (e.target.closest(".bc-x")) return;
      if (e.pointerType !== "mouse" || e.button !== 0 || !bcDesktopDrag()) return;
      const r = flWin.getBoundingClientRect();
      flPlace(r.left, r.top);
      flDrag = { id: e.pointerId, dx: e.clientX - r.left, dy: e.clientY - r.top };
      flBar.setPointerCapture(e.pointerId);
      e.preventDefault();
    });
    flBar.addEventListener("pointermove", e => {
      if (!flDrag || e.pointerId !== flDrag.id) return;
      if (!bcDesktopDrag()) { flDrag = null; flCenter(); return; }
      flPlace(e.clientX - flDrag.dx, e.clientY - flDrag.dy);
    });
    const flEndDrag = e => { if (flDrag && e.pointerId === flDrag.id) flDrag = null; };
    flBar.addEventListener("pointerup", flEndDrag);
    flBar.addEventListener("pointercancel", flEndDrag);

    window.addEventListener("resize", () => {
      if (!flIsOpen()) return;
      if (!flScreen2.classList.contains("hidden")) { flBrickCount = 0; flLayoutBricks(); }
      if (!bcDesktopDrag() || flWin.style.transform !== "none") { flCenter(); return; }
      const r = flWin.getBoundingClientRect();
      flPlace(r.left, r.top);
    });

    // ----- Flashing -----
    let esptoolModule = null;
    async function loadEsptool() {
      if (!esptoolModule) esptoolModule = await import(ESPTOOL_JS_URL);
      return esptoolModule;
    }

    function ui8ToBstr(u8) {
      let s = "";
      for (let i = 0; i < u8.length; i += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000));
      return s;
    }

    function flashErrorText(e) {
      const name = (e && e.name) || "";
      const msg = (e && e.message) || String(e || "");
      if (name === "NetworkError" || /Failed to open|already open|busy/i.test(msg)) {
        return { ru: "Порт занят или недоступен. Закройте Serial Monitor или другую вкладку с платой.", en: "Port is busy or unavailable. Close Serial Monitor or another tab using the board." };
      }
      if (/Failed to connect/i.test(msg)) {
        return { ru: "Не удалось подключиться к плате. Переподключите USB или зажмите BOOT и попробуйте снова.", en: "Failed to connect to the board. Replug USB or hold BOOT and try again." };
      }
      return { ru: msg || name || "неизвестная ошибка", en: msg || name || "unknown error" };
    }

    async function flProbeBoardAfterFlash(port) {
      await new Promise(r => setTimeout(r, 1500));
      const candidates = [];
      if (port) candidates.push(port);
      try {
        const ports = await navigator.serial.getPorts();
        for (const p of ports) if (!candidates.includes(p)) candidates.push(p);
      } catch (_) {}
      for (let attempt = 0; attempt < 5; attempt++) {
        for (const p of candidates) {
          try {
            const res = await talkToPort(p, "CFG GET", CFG_GET_RE);
            if (res && res.match) {
              rememberedPort = p;
              const hasCode = applyCfgGetMatch(res.match, p);
              return { ok: true, hasCode };
            }
          } catch (_) {}
        }
        await new Promise(r => setTimeout(r, 1100));
      }
      return { ok: false, hasCode: false };
    }

    async function startFlashing() {
      if (!flPort || flState === "running") return;
      const port = flPort;
      const erase = flErase.checked;
      flState = "running";
      flLogLines = [];
      flRenderLog();
      flProg.classList.remove("done");
      flPct.classList.remove("done");
      flSetPercent(0);
      flSetStage("Подключение…", "Connecting…");
      flShowScreen(2);
      flSetRunningLock(true);
      markBoardIdle();
      // the code belongs to the board being (re)flashed: show "Read" again until re-read
      currentManualCode = "";
      currentQrPayload = "";
      renderPairingBox();

      let transport = null;
      let esploader = null;
      try {
        let mod;
        try { mod = await loadEsptool(); }
        catch (_) { throw new Error(lang === "ru" ? "Не удалось загрузить модуль прошивки esptool-js. Проверьте интернет." : "Failed to load the esptool-js flashing module. Check your internet connection."); }

        flSetStage("Загрузка прошивки…", "Loading firmware…");
        const manifest = await loadFlashManifest().catch(() => {
          throw new Error(lang === "ru" ? "Не удалось загрузить manifest.json." : "Failed to load manifest.json.");
        });
        if (manifest.version) flashManifestVersion = String(manifest.version).replace(/^v/i, "");
        const manifestUrl = new URL(FLASH_MANIFEST_URL, location.href).toString();

        flSetStage("Подключение…", "Connecting…");
        transport = new mod.Transport(port, false);
        esploader = new mod.ESPLoader({ transport, baudrate: 115200, terminal: { clean() {}, writeLine() {}, write() {} } });
        let chipDesc = "";
        try {
          chipDesc = await esploader.main();
        } catch (e) {
          throw new Error(/connect/i.test((e && e.message) || "") ? "Failed to connect" : ((e && e.message) || "Failed to connect"));
        }
        const chipName = (esploader.chip && esploader.chip.CHIP_NAME) || chipDesc || "";
        if (!/ESP32-C3/i.test(chipName)) {
          throw new Error(lang === "ru" ? "Подключена плата " + chipName + ", а нужна ESP32-C3." : "Connected board is " + chipName + ", but ESP32-C3 is required.");
        }
        flLogAdd("ok", "✓ Подключено: ESP32-C3", "✓ Connected: ESP32-C3");
        try { await esploader.flashId(); } catch (_) {}

        const build = manifestBuildFor(manifest, "ESP32-C3");
        if (!build || !Array.isArray(build.parts) || !build.parts.length) {
          throw new Error(lang === "ru" ? "В manifest.json нет сборки для ESP32-C3." : "manifest.json has no ESP32-C3 build.");
        }

        const fileArray = [];
        const sizes = [];
        let totalSize = 0;
        for (const part of build.parts) {
          const url = new URL(part.path, manifestUrl).toString();
          const resp = await fetch(url, { cache: "no-cache" });
          if (!resp.ok) throw new Error((lang === "ru" ? "Не удалось скачать " : "Failed to download ") + part.path + " (HTTP " + resp.status + ")");
          const data = new Uint8Array(await resp.arrayBuffer());
          fileArray.push({ data, address: part.offset });
          sizes.push(data.length);
          totalSize += data.length;
        }
        flLogAdd("ok", "✓ Загружены файлы прошивки (" + fileArray.length + ")", "✓ Firmware files loaded (" + fileArray.length + ")");

        if (erase) {
          flSetStage("Очистка памяти…", "Erasing memory…");
          await esploader.eraseFlash();
          flLogAdd("ok", "✓ Память очищена (Erase)", "✓ Memory erased (Erase)");
        }

        flSetStage("Запись прошивки", "Writing firmware");
        flLogAdd("cur", "▸ Запись прошивки… 0%", "▸ Writing firmware… 0%");
        let shownPct = 0;
        await esploader.writeFlash({
          fileArray,
          flashSize: "keep",
          flashMode: "keep",
          flashFreq: "keep",
          eraseAll: false,
          compress: true,
          reportProgress: (fileIndex, written, total) => {
            let done = 0;
            for (let i = 0; i < fileIndex && i < sizes.length; i++) done += sizes[i];
            const frac = total > 0 ? Math.min(1, written / total) : 0;
            done += frac * (sizes[fileIndex] || 0);
            // keep 100% for the moment the board is reset and the port released
            const pct = Math.min(99, Math.floor((done / Math.max(1, totalSize)) * 100));
            if (pct < shownPct) return;
            shownPct = pct;
            flSetPercent(pct);
            const last = flLogLines[flLogLines.length - 1];
            if (last && last.cls === "cur") {
              last.ru = "▸ Запись прошивки… " + pct + "%";
              last.en = "▸ Writing firmware… " + pct + "%";
              flRenderLog();
            }
          },
        });
        flLogAdd("ok", "✓ Запись завершена", "✓ Writing finished");

        flSetStage("Перезагрузка платы…", "Rebooting board…");
        // Same reset as esp-web-tools: assert RTS, then chip-specific release via after("hard_reset")
        try {
          await transport.setRTS(true);
          await new Promise(r => setTimeout(r, 100));
          await esploader.after("hard_reset");
        } catch (_) {}
        try { await transport.disconnect(); } catch (_) {}
        transport = null;

        flSetPercent(100);
        flProg.classList.add("done");
        flPct.classList.add("done");
        flSetStage("Готово", "Done");
        flLogAdd("ok", "✓ Прошивка завершена! Плата перезагрузилась.", "✓ Flashing complete! The board has rebooted.");

        flLogAdd("cur", "▸ Проверка ответа платы (CFG GET)…", "▸ Checking board response (CFG GET)…");
        rememberedPort = null;
        const probe = await flProbeBoardAfterFlash(port);
        if (probe.ok) {
          rememberedPort = port;
          flLogAdd("ok", probe.hasCode ? "✓ Плата отвечает, код Matter считан" : "✓ Плата отвечает", probe.hasCode ? "✓ Board responding, Matter code read" : "✓ Board responding");
          if (probe.hasCode) setMatterStatus("ok", "Код Matter считан с платы после прошивки.", "Matter code read from board after flashing.");
        } else {
          flLogAdd("cur", "▸ Плата пока не ответила. Нажмите «Считать» на главной странице.", "▸ The board has not replied yet. Click Read on the main page.");
          setMatterStatus("", "Прошивка завершена. Нажмите «Считать», чтобы получить код Matter.", "Flashing finished. Click Read to fetch the Matter code.");
        }
        flState = "done";
      } catch (e) {
        const t = flashErrorText(e);
        flLogAdd("err", "✗ Ошибка: " + t.ru, "✗ Error: " + t.en);
        flSetStage("Ошибка прошивки", "Flashing failed");
        if (transport) {
          try {
            if (esploader) {
              await transport.setRTS(true);
              await new Promise(r => setTimeout(r, 100));
              await esploader.after("hard_reset");
            }
          } catch (_) {}
          try { await transport.disconnect(); } catch (_) {}
        }
        flState = "error";
        playWinErrorSound();
      } finally {
        flSetRunningLock(false);
        flRenderActions2();
        const focusBtn = flActions2.querySelector("button:not(:disabled)");
        if (focusBtn && flIsOpen()) focusBtn.focus({ preventScroll: true });
      }
    }

    flStart.addEventListener("click", startFlashing);

    if (!hasWebSerial) flashOpenBtn.disabled = true;
    renderBoardStatus();
    renderFlashDevice();
    renderFlashInfo();
    loadFlashManifest().then(m => {
      if (m && m.version) flashManifestVersion = String(m.version).replace(/^v/i, "");
      renderFlashInfo();
      renderBoardStatus();
    }).catch(() => {});

