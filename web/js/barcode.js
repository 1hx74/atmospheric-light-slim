/* Code 128B barcode encoder, Matter pairing readout and the barcode modal window. */
    // Code 128 (subset B) barcode as crisp SVG
    const CODE128 = (
      "212222 222122 222221 121223 121322 131222 122213 122312 132212 221213 " +
      "221312 231212 112232 122132 122231 113222 123122 123221 223211 221132 " +
      "221231 213212 223112 312131 311222 321122 321221 312212 322112 322211 " +
      "212123 212321 232121 111323 131123 131321 112313 132113 132311 211313 " +
      "231113 231311 112133 112331 132131 113123 113321 133121 313121 211331 " +
      "231131 213113 213311 213131 311123 311321 331121 312113 312311 332111 " +
      "314111 221411 431111 111224 111422 121124 121421 141122 141221 112214 " +
      "112412 122114 122411 142112 142211 241211 221114 413111 241112 134111 " +
      "111242 121142 121241 114212 124112 124211 411212 421112 421211 212141 " +
      "214121 412121 111143 111341 131141 114113 114311 411113 411311 113141 " +
      "114131 311141 411131 211412 211214 211232 2331112"
    ).split(" ");

    function renderCode128Svg(payload) {
      const codes = [104]; // Start B
      for (const ch of payload) codes.push(ch.charCodeAt(0) - 32);
      let sum = codes[0];
      for (let i = 1; i < codes.length; i++) sum += codes[i] * i;
      codes.push(sum % 103, 106); // checksum + Stop
      const quiet = 10;
      let x = quiet;
      let rects = "";
      for (const c of codes) {
        const pat = CODE128[c];
        for (let i = 0; i < pat.length; i++) {
          const w = +pat[i];
          if (i % 2 === 0) rects += '<rect x="' + x + '" y="0" width="' + w + '" height="40"/>';
          x += w;
        }
      }
      const total = x + quiet;
      return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ' + total + ' 40" preserveAspectRatio="none" ' +
        'shape-rendering="crispEdges" fill="#2b241d" role="img" aria-label="Code 128: ' + payload + '">' +
        '<rect x="0" y="0" width="' + total + '" height="40" fill="#f7f2e7"/>' + rects + "</svg>";
    }

    // Floating barcode window: draggable by titlebar on desktop only
    const bcWin = document.getElementById("barcode-win");
    const bcBar = document.getElementById("barcode-titlebar");
    const bcBtn = document.getElementById("barcode-btn");
    const bcSvg = document.getElementById("barcode-svg");
    const bcCopyBtn = document.getElementById("barcode-copy");
    const bcShield = document.getElementById("barcode-shield");
    const bcCloseBtn = document.getElementById("barcode-close");
    let bcDrag = null;
    let bcFlashTimer = null;

    function bcDesktopDrag() {
      return window.matchMedia("(hover: hover) and (pointer: fine)").matches && window.innerWidth > 640;
    }

    function bcCenter() {
      bcWin.style.left = "50%";
      bcWin.style.top = "50%";
      bcWin.style.transform = "translate(-50%, -50%)";
    }

    function bcPlace(left, top) {
      const w = bcWin.offsetWidth;
      const barH = bcBar.offsetHeight + 6;
      const keep = Math.min(80, w);
      left = Math.min(Math.max(left, keep - w), window.innerWidth - keep);
      top = Math.min(Math.max(top, 0), window.innerHeight - barH);
      bcWin.style.transform = "none";
      bcWin.style.left = left + "px";
      bcWin.style.top = top + "px";
    }

    const bcPayloadEl = document.getElementById("barcode-payload");
    const matterRefreshBtn = document.getElementById("matter-refresh-btn");
    const matterStatusEl = document.getElementById("matter-status");
    let matterStatusState = { kind: "", ru: "", en: "" };

    function renderMatterStatus() {
      matterStatusEl.textContent = lang === "ru" ? matterStatusState.ru : matterStatusState.en;
      matterStatusEl.className = "matter-status" + (matterStatusState.kind ? " " + matterStatusState.kind : "");
    }

    function setMatterStatus(kind, ru, en) {
      matterStatusState = { kind, ru, en };
      renderMatterStatus();
    }

    function renderPairingBox() {
      if (matterBusy) {
        pairingCode.textContent = lang === "ru" ? "Считываю..." : "Reading...";
        pairingCode.classList.add("unread");
      } else if (currentManualCode) {
        pairingCode.textContent = currentManualCode;
        pairingCode.classList.remove("unread");
        pairingCode.setAttribute("aria-label", (lang === "ru" ? "Скопировать код " : "Copy code ") + currentManualCode);
      } else {
        pairingCode.textContent = lang === "ru" ? "Считать" : "Read";
        pairingCode.classList.add("unread");
        pairingCode.setAttribute("aria-label", lang === "ru" ? "Считать код с платы" : "Read code from board");
      }
      matterRefreshBtn.setAttribute("aria-label", lang === "ru" ? "Создать новый код" : "Generate new code");
      bcBtn.disabled = !currentManualCode || !currentQrPayload || matterBusy;
    }

    function setMatterCode(manual, qr) {
      if (!manual || !qr) return;
      currentManualCode = manual;
      currentQrPayload = qr;
      bcManual.textContent = manual;
      bcPayloadEl.textContent = qr;
      bcSvg.innerHTML = renderCode128Svg(qr);
      renderPairingBox();
    }

    bindDwellTip(matterRefreshBtn, "regen");

    function openBarcodeWin() {
      if (!currentManualCode || !currentQrPayload) return;
      bcManual.textContent = currentManualCode;
      bcPayloadEl.textContent = currentQrPayload;
      bcSvg.innerHTML = renderCode128Svg(currentQrPayload);
      bcWin.classList.remove("hidden");
      bcShield.classList.remove("hidden");
      bcCenter();
      document.getElementById("barcode-x").focus({ preventScroll: true });
    }

    function closeBarcodeWin() {
      if (bcWin.classList.contains("hidden")) return;
      bcWin.classList.add("hidden");
      bcShield.classList.add("hidden");
      bcWin.classList.remove("bc-flash");
      tipHide();
      clearTimeout(bcFlashTimer);
      bcDrag = null;
      bcBtn.focus({ preventScroll: true });
    }

    bcBtn.addEventListener("click", openBarcodeWin);

    // Click outside the modal: Windows-style ding + attention flash, keep it open
    function bcAttention() {
      playWinErrorSound();
      bcWin.classList.remove("bc-flash");
      void bcWin.offsetWidth; // restart animation on repeated clicks
      bcWin.classList.add("bc-flash");
      clearTimeout(bcFlashTimer);
      bcFlashTimer = setTimeout(() => bcWin.classList.remove("bc-flash"), 650);
      bcCloseBtn.focus({ preventScroll: true });
    }
    bcShield.addEventListener("pointerdown", e => { e.preventDefault(); });
    bcShield.addEventListener("click", bcAttention);

    // Keep keyboard focus inside the modal while it is open
    document.addEventListener("keydown", e => {
      if (e.key !== "Tab" || bcWin.classList.contains("hidden")) return;
      const f = [...bcWin.querySelectorAll("button")];
      const i = f.indexOf(document.activeElement);
      e.preventDefault();
      f[(i + (e.shiftKey ? -1 : 1) + f.length) % f.length].focus({ preventScroll: true });
    });
    document.getElementById("barcode-x").addEventListener("click", closeBarcodeWin);
    document.getElementById("barcode-close").addEventListener("click", closeBarcodeWin);
    document.addEventListener("keydown", e => {
      if (e.key === "Escape") closeBarcodeWin();
    });

    bcBar.addEventListener("pointerdown", e => {
      if (e.target.closest(".bc-x")) return;
      if (e.pointerType !== "mouse" || e.button !== 0 || !bcDesktopDrag()) return;
      const r = bcWin.getBoundingClientRect();
      bcPlace(r.left, r.top);
      bcDrag = { id: e.pointerId, dx: e.clientX - r.left, dy: e.clientY - r.top };
      bcBar.setPointerCapture(e.pointerId);
      e.preventDefault();
    });
    bcBar.addEventListener("pointermove", e => {
      if (!bcDrag || e.pointerId !== bcDrag.id) return;
      if (!bcDesktopDrag()) { bcDrag = null; bcCenter(); return; }
      bcPlace(e.clientX - bcDrag.dx, e.clientY - bcDrag.dy);
    });
    const bcEndDrag = e => {
      if (bcDrag && e.pointerId === bcDrag.id) bcDrag = null;
    };
    bcBar.addEventListener("pointerup", bcEndDrag);
    bcBar.addEventListener("pointercancel", bcEndDrag);

    window.addEventListener("resize", () => {
      if (bcWin.classList.contains("hidden")) return;
      if (!bcDesktopDrag() || bcWin.style.transform !== "none") { bcCenter(); return; }
      const r = bcWin.getBoundingClientRect();
      bcPlace(r.left, r.top);
    });
    // Digits inside the sticker: same dwell tooltip behavior
    bindDwellTip(bcManual);
    bcManual.addEventListener("click", e => copyFromDigits(bcManual, e));
    bcManual.addEventListener("keydown", e => {
      if (e.key === "Enter" || e.key === " ") { e.preventDefault(); copyFromDigits(bcManual, null); }
    });
    bcCopyBtn.addEventListener("click", e => copyFromDigits(bcCopyBtn, e, true));

    let flashManifestVersion = "";
    fetch("./manifest.json")
      .then(r => r.ok ? r.json() : null)
      .then(m => {
        if (m && m.version) {
          flashManifestVersion = String(m.version).replace(/^v/i, "");
          document.getElementById("ver-status").textContent = "v" + flashManifestVersion + " • ESP32-C3 • Matter";
          if (typeof renderBoardStatus === "function") renderBoardStatus();
          if (typeof renderFlashInfo === "function") renderFlashInfo();
        }
      })
      .catch(() => {});

