/* Shared helpers: clipboard, dwell tooltips, Windows 98 error sound, Win95/98 confirmation dialog. */
    const pairingCode = document.getElementById("pairing-code");
    const copyTip = document.getElementById("copy-tip");
    const bcManual = document.getElementById("barcode-manual");
    let copyTipTimer = null;

    async function writeClipboard(text) {
      try {
        await navigator.clipboard.writeText(text);
        return true;
      } catch (_) {}
      try {
        const ta = document.createElement("textarea");
        ta.value = text;
        ta.setAttribute("readonly", "");
        ta.style.cssText = "position:fixed;opacity:0;left:-9999px";
        document.body.appendChild(ta);
        ta.select();
        const ok = document.execCommand("copy");
        ta.remove();
        return ok;
      } catch (_) { return false; }
    }

    // YouTube-style dwell tooltip: appears where the mouse stops, stays frozen, hides on leave
    const TIP_DWELL_MS = 450;
    const TIP_OFFSET_Y = 16;
    let tipDwellTimer = null;
    let tipHideTimer = null;
    let tipVisible = false;
    let tipStop = { x: 0, y: 0 };
    document.body.appendChild(copyTip); // fixed positioning independent of transformed ancestors

    function tipPlace(x, y) {
      const w = copyTip.offsetWidth;
      const h = copyTip.offsetHeight;
      const left = Math.max(0, Math.min(x, window.innerWidth - w - 2));
      const top = Math.max(0, Math.min(y, window.innerHeight - h - 2));
      copyTip.style.left = Math.round(left) + "px";
      copyTip.style.top = Math.round(top) + "px";
    }

    function tipShow(copied, x, y, linkKind) {
      const kind = typeof linkKind === "function" ? linkKind() : linkKind;
      copyTip.classList.toggle("link", !!kind);
      copyTip.classList.toggle("link-gh", kind === "gh");
      copyTip.classList.toggle("link-rel", kind === "rel");
      copyTip.classList.toggle("link-read", kind === "read");
      copyTip.classList.toggle("link-regen", kind === "regen");
      copyTip.classList.toggle("copied", copied);
      copyTip.classList.add("show");
      tipVisible = true;
      tipPlace(x, y);
    }

    function tipHide() {
      clearTimeout(tipDwellTimer);
      clearTimeout(tipHideTimer);
      tipDwellTimer = null;
      copyTip.classList.remove("show"); // keep "copied" text until hidden; next show sets the text
      tipVisible = false;
    }

    function tipAbove(el) {
      const r = el.getBoundingClientRect();
      copyTip.classList.add("show");
      const w = copyTip.offsetWidth;
      const h = copyTip.offsetHeight;
      if (!tipVisible) copyTip.classList.remove("show");
      return { x: r.left + r.width / 2 - w / 2, y: r.top - h - 6 };
    }

    function bindDwellTip(el, linkKind) {
      el.removeAttribute("title");
      el.addEventListener("mousemove", e => {
        if (tipVisible) return; // frozen where it appeared
        tipStop = { x: e.clientX, y: e.clientY };
        clearTimeout(tipDwellTimer);
        tipDwellTimer = setTimeout(() => {
          tipDwellTimer = null;
          tipShow(false, tipStop.x, tipStop.y + TIP_OFFSET_Y, linkKind);
        }, TIP_DWELL_MS);
      });
      el.addEventListener("mouseleave", tipHide);
    }

    let currentManualCode = "";
    let currentQrPayload = "";
    let matterBusy = false;

    async function copyFromDigits(el, e, forceAnchor) {
      if (!currentManualCode) return;
      if (!(await writeClipboard(currentManualCode))) return;
      clearTimeout(tipDwellTimer);
      tipDwellTimer = null;
      if (!tipVisible || forceAnchor) {
        let x, y;
        if (e && (e.clientX || e.clientY)) {
          x = e.clientX;
          y = e.clientY + TIP_OFFSET_Y;
        } else {
          ({ x, y } = tipAbove(el));
        }
        tipShow(true, x, y);
      } else {
        copyTip.classList.add("copied"); // update text in place, no jump
      }
      clearTimeout(tipHideTimer);
      tipHideTimer = setTimeout(tipHide, 1800);
    }

    bindDwellTip(pairingCode, () => (currentManualCode ? null : "read"));

    // Top menu links: same native dwell tooltip, explaining that they are links
    document.querySelectorAll(".menubar-links a").forEach(a => {
      bindDwellTip(a, a.getAttribute("href").includes("/releases") ? "rel" : "gh");
    });

    // Windows 98 "Chord" error sound, synthesized (medium volume, no audio files).
    // Measured from the reference Chord clip: Gsus2 voicing G3-D4-G4-A4-D5 with a
    // strong B5 partial, ~10 ms attack, body decay over ~0.25 s, B5 ringing in the
    // reverberant tail up to ~1.05 s; bright hammer attack that quickly turns mellow.
    let _errAudio = null;
    let _pageInteracted = false;
    const _markInteracted = () => { _pageInteracted = true; };
    document.addEventListener("pointerdown", _markInteracted, { once: true, capture: true });
    document.addEventListener("keydown", _markInteracted, { once: true, capture: true });
    function playWinErrorSound() {
      if (!_pageInteracted) return;
      try {
        if (!_errAudio) {
          _errAudio = new Audio("./error.mp3");
          _errAudio.preload = "auto";
        }
        _errAudio.volume = 0.45;
        _errAudio.currentTime = 0;
        const p = _errAudio.play();
        if (p && typeof p.catch === "function") p.catch(() => {});
      } catch (_) {}
    }


    // ---- Win95/98 confirmation dialog ----
    const psConfirmWin = document.getElementById("ps-confirm-win");
    const psConfirmShield = document.getElementById("ps-confirm-shield");
    let psConfirmAction = null;
    let psConfirmText = null;
    let psConfirmFlashTimer = null;
    let psConfirmReturnFocus = null;
    function psConfirmOpen() { return !psConfirmWin.classList.contains("hidden"); }
    function psRenderConfirm() {
      if (!psConfirmText) return;
      const t = psConfirmText;
      document.getElementById("ps-confirm-title").textContent = psRu() ? t.titleRu : t.titleEn;
      document.getElementById("ps-confirm-msg").textContent = psRu() ? t.msgRu : t.msgEn;
      psConfirmOk.textContent = psRu() ? t.okRu : t.okEn;
    }
    const psConfirmOk = document.getElementById("ps-confirm-ok");
    const psConfirmCancel = document.getElementById("ps-confirm-cancel");
    function psConfirmCenter() {
      psConfirmWin.style.transform = "none";
      const w = psConfirmWin.offsetWidth, h = psConfirmWin.offsetHeight;
      psConfirmWin.style.left = Math.max(8, Math.round((window.innerWidth - w) / 2)) + "px";
      psConfirmWin.style.top = Math.max(8, Math.round((window.innerHeight - h) / 2)) + "px";
    }
    function psConfirm(text, action) {
      psConfirmText = text;
      psConfirmAction = action;
      psConfirmReturnFocus = document.activeElement;
      psRenderConfirm();
      psConfirmShield.classList.remove("hidden");
      psConfirmWin.classList.remove("hidden");
      psConfirmCenter();
      psConfirmCancel.focus({ preventScroll: true });
    }
    function psConfirmClose() {
      if (!psConfirmOpen()) return;
      psConfirmWin.classList.add("hidden");
      psConfirmShield.classList.add("hidden");
      psConfirmWin.classList.remove("ps-attn");
      clearTimeout(psConfirmFlashTimer);
      psConfirmAction = null;
      const back = psConfirmReturnFocus;
      psConfirmReturnFocus = null;
      if (back && back.focus && psIsOpen()) back.focus({ preventScroll: true });
    }
    function psConfirmAttention() {
      playWinErrorSound();
      psConfirmWin.classList.remove("ps-attn");
      void psConfirmWin.offsetWidth;
      psConfirmWin.classList.add("ps-attn");
      clearTimeout(psConfirmFlashTimer);
      psConfirmFlashTimer = setTimeout(() => psConfirmWin.classList.remove("ps-attn"), 650);
    }
    psConfirmOk.addEventListener("click", () => {
      const action = psConfirmAction;
      psConfirmClose();
      if (action) action();
    });
    psConfirmCancel.addEventListener("click", psConfirmClose);
    document.getElementById("ps-confirm-x").addEventListener("click", psConfirmClose);
    psConfirmShield.addEventListener("pointerdown", e => { e.preventDefault(); });
    psConfirmShield.addEventListener("click", psConfirmAttention);
    document.addEventListener("keydown", e => {
      if (!psConfirmOpen()) return;
      if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); psConfirmClose(); return; }
      if (e.key !== "Tab") return;
      const f = [...psConfirmWin.querySelectorAll("button")].filter(el => !el.disabled && el.offsetParent !== null);
      if (!f.length) return;
      const i = f.indexOf(document.activeElement);
      e.preventDefault();
      f[(i + (e.shiftKey ? -1 : 1) + f.length) % f.length].focus({ preventScroll: true });
    }, true);
    window.addEventListener("resize", () => { if (psConfirmOpen()) psConfirmCenter(); });
