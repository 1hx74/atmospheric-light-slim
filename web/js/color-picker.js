/* Win95/98-style color picker dialog (#ps-color-win): basic swatches, hue x saturation field, brightness bar, hex input. */
    const cpWin = document.getElementById("ps-color-win");
    const cpShield = document.getElementById("ps-color-shield");
    const cpBar = document.getElementById("ps-color-titlebar");
    const cpSwatches = document.getElementById("ps-cp-swatches");
    const cpField = document.getElementById("ps-cp-field");
    const cpBright = document.getElementById("ps-cp-bright");
    const cpArrow = document.getElementById("ps-cp-arrow");
    const cpPreview = document.getElementById("ps-cp-preview");
    const cpHex = document.getElementById("ps-cp-hex");
    const cpOk = document.getElementById("ps-color-ok");
    const cpCancel = document.getElementById("ps-color-cancel");
    const cpX = document.getElementById("ps-color-x");

    // 24 vivid, LED-friendly basic colors (6 x 4)
    const CP_BASIC = [
      "#FF0000", "#FF3C00", "#FF7800", "#FFB400", "#FFFF00", "#B4FF00",
      "#5AFF00", "#00FF00", "#00FF78", "#00FFC8", "#00FFFF", "#00B4FF",
      "#0078FF", "#003CFF", "#0000FF", "#3C00FF", "#7800FF", "#B400FF",
      "#FF00FF", "#FF00B4", "#FF0078", "#FF8CB4", "#FFC896", "#FFF0D2",
      "#FFFFFF", "#C8DCFF"
    ].slice(0, 24);

    let cpH = 0, cpS = 1, cpV = 1;       // HSV: h 0..360, s/v 0..1
    let cpResolve = null;
    let cpLive = null;          // optional onLiveChange(rgb) while the dialog is open
    let cpLiveLast = "";
    let cpReturnFocus = null;
    let cpFlashTimer = null;

    function cpHsvToRgb(h, s, v) {
      h = ((h % 360) + 360) % 360;
      const c = v * s, x = c * (1 - Math.abs(((h / 60) % 2) - 1)), m = v - c;
      let r = 0, g = 0, b = 0;
      if (h < 60) { r = c; g = x; } else if (h < 120) { r = x; g = c; } else if (h < 180) { g = c; b = x; }
      else if (h < 240) { g = x; b = c; } else if (h < 300) { r = x; b = c; } else { r = c; b = x; }
      return [r + m, g + m, b + m].map(t => Math.round(t * 255));
    }
    function cpRgbToHsv(r, g, b) {
      r /= 255; g /= 255; b /= 255;
      const mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn;
      let h = 0;
      if (d) {
        if (mx === r) h = 60 * (((g - b) / d) % 6);
        else if (mx === g) h = 60 * ((b - r) / d + 2);
        else h = 60 * ((r - g) / d + 4);
      }
      if (h < 0) h += 360;
      return [h, mx ? d / mx : 0, mx];
    }
    const cpHexOf = rgb => "#" + rgb.map(x => x.toString(16).toUpperCase().padStart(2, "0")).join("");
    function cpParseHex(s) {
      const m = String(s || "").trim().replace(/^#/, "").match(/^([0-9a-f]{6})$/i);
      if (!m) return null;
      const n = parseInt(m[1], 16);
      return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
    }
    const cpCurrentRgb = () => cpHsvToRgb(cpH, cpS, cpV);

    function cpBuildSwatches() {
      cpSwatches.innerHTML = "";
      CP_BASIC.forEach(hex => {
        const b = document.createElement("button");
        b.type = "button";
        b.className = "ps-cp-swatch";
        b.dataset.color = hex;
        b.title = hex;
        b.setAttribute("role", "option");
        const i = document.createElement("i");
        i.style.background = hex;
        b.appendChild(i);
        b.addEventListener("click", () => cpSetRgb(cpParseHex(hex), true));
        cpSwatches.appendChild(b);
      });
    }

    function cpDrawField() {
      const ctx = cpField.getContext("2d");
      const w = cpField.width, h = cpField.height;
      const img = ctx.createImageData(w, h);
      for (let y = 0; y < h; y++) {
        const s = 1 - y / (h - 1);
        for (let x = 0; x < w; x++) {
          const rgb = cpHsvToRgb(x / (w - 1) * 360, s, 1);
          const o = (y * w + x) * 4;
          img.data[o] = rgb[0]; img.data[o + 1] = rgb[1]; img.data[o + 2] = rgb[2]; img.data[o + 3] = 255;
        }
      }
      ctx.putImageData(img, 0, 0);
      // crosshair at hue / saturation
      const cx = Math.round(cpH / 360 * (w - 1)), cy = Math.round((1 - cpS) * (h - 1));
      ctx.fillStyle = "#000";
      ctx.fillRect(cx - 6, cy, 4, 1); ctx.fillRect(cx + 3, cy, 4, 1);
      ctx.fillRect(cx, cy - 6, 1, 4); ctx.fillRect(cx, cy + 3, 1, 4);
      ctx.fillStyle = "#fff";
      ctx.fillRect(cx - 6, cy - 1, 4, 1); ctx.fillRect(cx + 3, cy - 1, 4, 1);
      ctx.fillRect(cx - 1, cy - 6, 1, 4); ctx.fillRect(cx - 1, cy + 3, 1, 4);
    }
    function cpDrawBright() {
      const ctx = cpBright.getContext("2d");
      const w = cpBright.width, h = cpBright.height;
      for (let y = 0; y < h; y++) {
        const rgb = cpHsvToRgb(cpH, cpS, 1 - y / (h - 1));
        ctx.fillStyle = "rgb(" + rgb.join(",") + ")";
        ctx.fillRect(0, y, w, 1);
      }
      const ay = Math.round((1 - cpV) * (h - 1));
      cpArrow.style.top = (ay + cpBright.offsetTop + cpBright.clientTop) + "px";
    }
    function cpRender(updateHex) {
      cpDrawField();
      cpDrawBright();
      const hex = cpHexOf(cpCurrentRgb());
      cpPreview.style.background = hex;
      if (updateHex !== false && document.activeElement !== cpHex) cpHex.value = hex;
      const cur = hex.toUpperCase();
      [...cpSwatches.children].forEach(b => {
        const on = b.dataset.color === cur;
        b.classList.toggle("on", on);
        b.setAttribute("aria-selected", on ? "true" : "false");
      });
      if (cpLive && cur !== cpLiveLast) { cpLiveLast = cur; cpLive(cpCurrentRgb()); }
    }
    function cpSetRgb(rgb, keepHue) {
      if (!rgb) return;
      const [h, s, v] = cpRgbToHsv(rgb[0], rgb[1], rgb[2]);
      // keep the hue when the color is gray, so the crosshair does not jump to 0
      if (!(keepHue === false && false) && (s === 0 || v === 0)) cpH = s === 0 && v === 0 ? cpH : (s === 0 ? cpH : h);
      else cpH = h;
      cpS = s; cpV = v;
      cpRender();
    }

    // pointer drag helpers for the canvases
    function cpBindDrag(canvas, fn) {
      let active = null;
      const at = e => {
        const r = canvas.getBoundingClientRect();
        const x = Math.min(1, Math.max(0, (e.clientX - r.left) * canvas.width / r.width / (canvas.width - 1) * (canvas.width - 1) / canvas.width));
        const y = Math.min(1, Math.max(0, (e.clientY - r.top) / r.height));
        fn(x, y);
      };
      canvas.addEventListener("pointerdown", e => {
        if (e.button !== 0) return;
        active = e.pointerId;
        canvas.setPointerCapture(e.pointerId);
        at(e);
        e.preventDefault();
      });
      canvas.addEventListener("pointermove", e => { if (active === e.pointerId) at(e); });
      const end = e => { if (active === e.pointerId) active = null; };
      canvas.addEventListener("pointerup", end);
      canvas.addEventListener("pointercancel", end);
    }
    cpBindDrag(cpField, (x, y) => { cpH = x * 360; cpS = 1 - y; cpRender(); });
    cpBindDrag(cpBright, (x, y) => { cpV = 1 - y; cpRender(); });
    cpField.addEventListener("keydown", e => {
      const step = e.shiftKey ? 15 : 3;
      if (e.key === "ArrowLeft") cpH = Math.max(0, cpH - step);
      else if (e.key === "ArrowRight") cpH = Math.min(360, cpH + step);
      else if (e.key === "ArrowUp") cpS = Math.min(1, cpS + 0.02 * (e.shiftKey ? 5 : 1));
      else if (e.key === "ArrowDown") cpS = Math.max(0, cpS - 0.02 * (e.shiftKey ? 5 : 1));
      else return;
      e.preventDefault(); cpRender();
    });
    cpBright.addEventListener("keydown", e => {
      const step = e.shiftKey ? 0.1 : 0.02;
      if (e.key === "ArrowUp") cpV = Math.min(1, cpV + step);
      else if (e.key === "ArrowDown") cpV = Math.max(0, cpV - step);
      else return;
      e.preventDefault(); cpRender();
    });
    cpHex.addEventListener("input", () => {
      const rgb = cpParseHex(cpHex.value);
      cpHex.classList.toggle("bad", !rgb && cpHex.value.trim() !== "");
      if (rgb) { cpSetRgb(rgb); cpHex.value = cpHex.value; }
    });
    cpHex.addEventListener("change", () => { cpHex.value = cpHexOf(cpCurrentRgb()); cpHex.classList.remove("bad"); });

    function cpIsOpen() { return !cpWin.classList.contains("hidden"); }
    function cpCenter() {
      cpWin.style.transform = "none";
      const w = cpWin.offsetWidth, h = cpWin.offsetHeight;
      cpWin.style.left = Math.max(8, Math.round((window.innerWidth - w) / 2)) + "px";
      cpWin.style.top = Math.max(8, Math.round((window.innerHeight - h) / 2)) + "px";
    }
    function cpAttention() {
      playWinErrorSound();
      cpWin.classList.remove("ps-attn");
      void cpWin.offsetWidth;
      cpWin.classList.add("ps-attn");
      clearTimeout(cpFlashTimer);
      cpFlashTimer = setTimeout(() => cpWin.classList.remove("ps-attn"), 650);
    }
    function cpClose(result) {
      if (!cpIsOpen()) return;
      cpWin.classList.add("hidden");
      cpShield.classList.add("hidden");
      cpWin.classList.remove("ps-attn");
      clearTimeout(cpFlashTimer);
      const back = cpReturnFocus;
      cpReturnFocus = null;
      if (back && back.isConnected && back.focus) back.focus({ preventScroll: true });
      const res = cpResolve;
      cpResolve = null;
      cpLive = null;
      if (res) res(result || null);
    }
    // Opens the dialog with the given #RRGGBB color; resolves to the chosen #RRGGBB or null if cancelled.
    // Optional onLiveChange(rgb) fires whenever the color changes while the dialog is open
    // (SV field, brightness bar, basic swatches, hex input, arrow keys).
    function psPickColor(initial, from, onLiveChange) {
      return new Promise(resolve => {
        if (cpIsOpen()) cpClose(null);
        cpResolve = resolve;
        cpReturnFocus = from || document.activeElement;
        const rgb = cpParseHex(initial) || [255, 0, 0];
        cpLive = null;
        cpLiveLast = cpHexOf(rgb);
        const [h, s, v] = cpRgbToHsv(rgb[0], rgb[1], rgb[2]);
        cpH = h; cpS = s; cpV = v;
        cpShield.classList.remove("hidden");
        cpWin.classList.remove("hidden");
        cpHex.value = cpHexOf(rgb);
        cpRender();
        cpLive = typeof onLiveChange === "function" ? onLiveChange : null;   // not for the initial render
        cpCenter();
        cpOk.focus({ preventScroll: true });
      });
    }
    cpOk.addEventListener("click", () => cpClose(cpHexOf(cpCurrentRgb())));
    cpCancel.addEventListener("click", () => cpClose(null));
    cpX.addEventListener("click", () => cpClose(null));
    cpShield.addEventListener("pointerdown", e => { e.preventDefault(); });
    cpShield.addEventListener("click", cpAttention);
    cpHex.addEventListener("keydown", e => { if (e.key === "Enter") { e.preventDefault(); cpClose(cpHexOf(cpCurrentRgb())); } });

    // draggable by its titlebar on desktop, same as the other windows
    let cpDrag = null;
    function cpPlace(left, top) {
      const w = cpWin.offsetWidth;
      const barH = cpBar.offsetHeight + 6;
      const keep = Math.min(80, w);
      left = Math.min(Math.max(left, keep - w), window.innerWidth - keep);
      top = Math.min(Math.max(top, 0), window.innerHeight - barH);
      cpWin.style.transform = "none";
      cpWin.style.left = Math.round(left) + "px";
      cpWin.style.top = Math.round(top) + "px";
    }
    cpBar.addEventListener("pointerdown", e => {
      if (e.target.closest(".bc-x")) return;
      if (e.pointerType !== "mouse" || e.button !== 0 || !bcDesktopDrag()) return;
      const r = cpWin.getBoundingClientRect();
      cpPlace(r.left, r.top);
      cpDrag = { id: e.pointerId, dx: e.clientX - r.left, dy: e.clientY - r.top };
      cpBar.setPointerCapture(e.pointerId);
      e.preventDefault();
    });
    cpBar.addEventListener("pointermove", e => {
      if (!cpDrag || e.pointerId !== cpDrag.id) return;
      if (!bcDesktopDrag()) { cpDrag = null; cpCenter(); return; }
      cpPlace(e.clientX - cpDrag.dx, e.clientY - cpDrag.dy);
    });
    const cpEndDrag = e => { if (cpDrag && e.pointerId === cpDrag.id) cpDrag = null; };
    cpBar.addEventListener("pointerup", cpEndDrag);
    cpBar.addEventListener("pointercancel", cpEndDrag);
    window.addEventListener("resize", () => {
      if (!cpIsOpen()) return;
      if (!bcDesktopDrag() || cpWin.style.transform !== "none") { cpCenter(); return; }
      const r = cpWin.getBoundingClientRect();
      cpPlace(r.left, r.top);
    });
    document.addEventListener("keydown", e => {
      if (!cpIsOpen()) return;
      if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); cpClose(null); return; }
      if (e.key !== "Tab") return;
      const f = [...cpWin.querySelectorAll("button, input, canvas")].filter(el => !el.disabled && el.offsetParent !== null && !el.classList.contains("ps-cp-swatch"));
      if (!f.length) return;
      const i = f.indexOf(document.activeElement);
      e.preventDefault();
      f[(i + (e.shiftKey ? -1 : 1) + f.length) % f.length].focus({ preventScroll: true });
    }, true);
    cpBuildSwatches();
