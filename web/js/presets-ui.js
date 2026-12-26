/* Presets modal controller and Alice slot popup window. */
    const psWin = document.getElementById("presets-win");
    const psShield = document.getElementById("presets-shield");
    const psBar = document.getElementById("presets-titlebar");
    const psOpenBtn = document.getElementById("presets-open-btn");
    const psEffectName = document.getElementById("ps-effect");
    let psEffect = 0;          // effect of the row loaded into the editor (0..6), not chosen directly
    const psRange = document.getElementById("ps-value");
    const psNum = document.getElementById("ps-value-num");
    const psSwatch = document.getElementById("ps-swatch");
    const psHint = document.getElementById("ps-hint");
    const psLiveBtn = document.getElementById("ps-live-btn");
    const psAddBtns = [...document.querySelectorAll("[data-add-list]")];
    const psNeo = document.getElementById("ps-neo");
    const psNeoPairs = document.getElementById("ps-neo-pairs");
    const psNeoAll = document.getElementById("ps-neo-all");
    const psListEl = document.getElementById("ps-list");
    const psAlice = document.getElementById("ps-alice");
    const psAliceWin = document.getElementById("ps-alice-win");
    const psAliceShield = document.getElementById("ps-alice-shield");
    const psAliceTitle = document.getElementById("ps-alice-title");
    const psNeoAddBtn = document.getElementById("ps-neo-add-btn");
    const psNeoC1 = document.getElementById("ps-neo-c1");
    const psNeoC2 = document.getElementById("ps-neo-c2");
    const psStatusEl = document.getElementById("ps-status");
    const psReadBtn = document.getElementById("ps-read-btn");
    const psSaveBtn = document.getElementById("ps-save-btn");
    const psResetBtn = document.getElementById("ps-reset-btn");
    const psUpdateBtn = document.getElementById("ps-update-btn");
    const psSyncState = document.getElementById("ps-sync-state");
    const psSyncText = document.getElementById("ps-sync-text");
    const psTabs = [...document.querySelectorAll(".ps-tab")];

    let psTab = "MAIN";
    let psMask = 0;            // Neo palette mask of the tuner (0 = all)
    let psAliceSlot = -1;      // shown Alice slot card, -1 = hidden
    let psStatusState = { kind: "", ru: "", en: "" };
    let psBusy = false;
    let psDrag = null;
    let psFlashTimer = null;
    let psLoadedFromBoard = false;   // true after a successful read (or reset) from the board
    let psAutoReadFailed = false;    // true when the silent auto-read on open could not read the board
    let psAutoReadSeq = 0;           // invalidates a stale auto-read result
    let psSelected = null;           // { list, index } of the row loaded into the tuner, or null

    function psIsOpen() { return !psWin.classList.contains("hidden"); }
    function psRenderStatus() {
      psStatusEl.textContent = psRu() ? psStatusState.ru : psStatusState.en;
      psStatusEl.className = "ps-status" + (psStatusState.kind ? " " + psStatusState.kind : "");
    }
    function psSetStatus(kind, ru, en, silent = false) {
      psStatusState = { kind, ru, en };
      psRenderStatus();
      if (kind === "err" && !silent) playWinErrorSound();
    }

    // ---- live preview serial session (port stays open while preview is on) ----
    const pv = { neoPairsSent: false, on: false, port: null, reader: null, buf: "", waiters: [], chain: Promise.resolve(), timer: null, lastSent: 0, pending: false };

    function pvOnLine(line) {
      for (let i = 0; i < pv.waiters.length; i++) {
        const w = pv.waiters[i];
        if (w.re.test(line)) { pv.waiters.splice(i, 1); w.resolve(line); return; }
      }
    }
    async function pvReadLoop(port) {
      const reader = port.readable.getReader();
      pv.reader = reader;
      const dec = new TextDecoder();
      try {
        while (true) {
          const { value, done } = await reader.read();
          if (done) break;
          if (!value) continue;
          pv.buf += dec.decode(value, { stream: true });
          const lines = pv.buf.split(/\r?\n/);
          pv.buf = lines.pop() || "";
          for (const l of lines) pvOnLine(l.trim());
        }
      } catch (_) {}
      finally {
        try { reader.releaseLock(); } catch (_) {}
        if (pv.reader === reader) pv.reader = null;
        if (pv.on && pv.port === port) {
          pv.on = false;
          pvClosePort();
          psRenderLive();
          psSetStatus("err", "Связь с платой потеряна, предпросмотр выключен.", "Lost connection to the board, live preview stopped.");
        }
      }
    }
    async function pvClosePort() {
      const port = pv.port;
      pv.port = null;
      if (pv.reader) { try { await pv.reader.cancel(); } catch (_) {} }
      if (port) { try { await port.close(); } catch (_) {} }
    }
    function pvWrite(text) {
      const port = pv.port;
      if (!port || !port.writable) return Promise.resolve();
      const w = port.writable.getWriter();
      return w.write(new TextEncoder().encode(text)).catch(() => {}).finally(() => { try { w.releaseLock(); } catch (_) {} });
    }
    function pvCommand(cmd, re, timeout = 2500) {
      const run = async () => {
        if (!pv.port) return null;
        const got = new Promise(resolve => {
          const w = { re, resolve };
          pv.waiters.push(w);
          setTimeout(() => { const i = pv.waiters.indexOf(w); if (i >= 0) { pv.waiters.splice(i, 1); resolve(null); } }, timeout);
        });
        await pvWrite("\n" + cmd + "\n");
        return got;
      };
      const res = pv.chain.then(run, run);
      pv.chain = res.catch(() => {});
      return res;
    }
    async function pvOpenPort() {
      let port = await findAuthorizedPort();
      if (!port) port = await askUserPort();
      if (!port) return false;
      try {
        if (!port.readable || !port.writable) {
          await port.open({ baudRate: 115200 });
          await port.setSignals({ dataTerminalReady: true, requestToSend: false }).catch(() => {});
          await new Promise(r => setTimeout(r, 150));
        }
      } catch (e) {
        rememberedPort = null;
        throw e;
      }
      rememberedPort = port;
      pv.port = port;
      pv.buf = "";
      pvReadLoop(port);
      return true;
    }
    function psPreviewCmd() {
      const e = psEffect, v = +psRange.value;
      let cmd = "CFG PREVIEW " + e + " " + v + (e === 4 && psMask ? " " + psMask.toString(16).toUpperCase() : "");
      if (e === 5 && psAuroraMask === 1) cmd += " 1 " + psAuroraColorsNow.map(psRgbToHex).join("-");
      if (e === 6 && psGarlandMask === 1) cmd += " 1 " + psRgbToHex(psGarlandColorNow);
      return cmd;
    }
    // Custom pairs live in RAM on the board during preview; send them before a Neo preview
    function pvSendNeoPairs() {
      const list = psEncodeNeoPairs();
      return pvCommand("CFG PREVIEW NEOPAIRS" + (list ? " " + list : ""), /^CFG (PREVIEW OK|ERR)/, 1500);
    }
    async function pvSendPreviewNow() {
      if (psEffect === 4 && (psCustomPairs.length || pv.neoPairsSent)) {
        await pvSendNeoPairs();
        pv.neoPairsSent = psCustomPairs.length > 0;
      }
      if (!pv.on) return;
      await pvCommand(psPreviewCmd(), /^CFG (PREVIEW OK|ERR)/, 1500);
    }
    function psSchedulePreview() {
      if (!pv.on) return;
      const wait = Math.max(0, 90 - (Date.now() - pv.lastSent));
      if (pv.timer) return;
      pv.timer = setTimeout(() => {
        pv.timer = null;
        if (!pv.on) return;
        pv.lastSent = Date.now();
        pvSendPreviewNow();
      }, wait);
    }
    async function psStartLive() {
      if (pv.on || psBusy) return;
      psSetBusy(true);
      psSetStatus("", "Подключение к плате...", "Connecting to the board...");
      try {
        if (!(await pvOpenPort())) { psSetStatus("", "Выбор порта отменён.", "Port selection cancelled."); return; }
        pv.on = true;
        pv.neoPairsSent = false;
        if (psEffect === 4 && psCustomPairs.length) { await pvSendNeoPairs(); pv.neoPairsSent = true; }
        let reply = await pvCommand(psPreviewCmd(), /^CFG (PREVIEW OK|ERR)/, 1800);
        if (!reply) reply = await pvCommand(psPreviewCmd(), /^CFG (PREVIEW OK|ERR)/, 2500);   // плата могла перезагрузиться при открытии
        if (!reply || /ERR/.test(reply)) {
          pv.on = false;
          await pvClosePort();
          psSetStatus("err", "Плата не ответила на предпросмотр. Прошейте свежую прошивку.", "The board did not accept live preview. Flash the latest firmware.");
        } else {
          psSetStatus("ok", "Предпросмотр включён: лента показывает выбранный эффект.", "Live preview on: the strip shows the selected effect.");
        }
      } catch (e) {
        pv.on = false;
        await pvClosePort();
        psSerialError(e);
      } finally {
        psSetBusy(false);
        psRenderLive();
      }
    }
    // Stops preview (CFG PREVIEW OFF) and releases the port so other USB actions can use it
    async function psStopLive(silent = false) {
      clearTimeout(pv.timer);
      pv.timer = null;
      if (!pv.port) { pv.on = false; psRenderLive(); return; }
      const wasOn = pv.on;
      if (wasOn) await pvCommand("CFG PREVIEW OFF", /^CFG PREVIEW OFF/, 1200);
      pv.on = false;
      await pv.chain.catch(() => {});
      await pvClosePort();
      psRenderLive();
      if (wasOn && !silent) psSetStatus("", "Предпросмотр выключен, плата вернулась в прежний режим.", "Live preview off, the board returned to its previous mode.");
    }
    function psSerialError(e) {
      const name = (e && e.name) || "";
      const msg = (e && e.message) || "";
      if (name === "NetworkError" || name === "InvalidStateError" || /busy|open|in use|locked/i.test(msg)) {
        psSetStatus("err", "Порт занят. Закройте Serial Monitor или другую вкладку с платой.", "Port is busy. Close Serial Monitor or another tab using the board.");
      } else {
        psSetStatus("err", "Ошибка USB: " + (msg || name || "нет связи"), "USB error: " + (msg || name || "connection failed"));
      }
    }
    function psSetBusy(b) {
      psBusy = b;
      for (const btn of [psReadBtn, psSaveBtn, psResetBtn, psLiveBtn]) btn.disabled = b || !hasWebSerial;
    }
    function psRenderLive() {
      psLiveBtn.setAttribute("aria-pressed", pv.on ? "true" : "false");
      psLiveBtn.classList.toggle("btn-primary", !pv.on);
      const ru = psLiveBtn.querySelector('[data-lang="ru"]');
      const en = psLiveBtn.querySelector('[data-lang="en"]');
      if (ru) ru.textContent = pv.on ? "Остановить предпросмотр" : "Предпросмотр на ленте";
      if (en) en.textContent = pv.on ? "Stop preview" : "Live preview";
    }

    // One-shot command that collects lines until "CFG PRESETS OK" (or an error)
    async function psTalkPresets(port, cmd) {
      let reader = null, timer = null, retry = null;
      try {
        if (!port.readable || !port.writable) {
          await port.open({ baudRate: 115200 });
          await port.setSignals({ dataTerminalReady: true, requestToSend: false }).catch(() => {});
          await new Promise(r => setTimeout(r, 150));
        }
        const send = async () => {
          const w = port.writable.getWriter();
          try { await w.write(new TextEncoder().encode("\n" + cmd + "\n")); } finally { w.releaseLock(); }
        };
        await send();
        reader = port.readable.getReader();
        const dec = new TextDecoder();
        let buffer = "";
        const lines = [];
        let timedOut = false;
        retry = setTimeout(() => { send().catch(() => {}); }, 1200);
        timer = setTimeout(() => { timedOut = true; clearTimeout(retry); if (reader) reader.cancel().catch(() => {}); }, 4500);
        while (true) {
          const { value, done } = await reader.read();
          if (done) break;
          if (!value) continue;
          buffer += dec.decode(value, { stream: true });
          const parts = buffer.split(/\r?\n/);
          buffer = parts.pop() || "";
          for (const raw of parts) {
            const line = raw.trim();
            if (/^CFG ERR/.test(line)) return { err: "board" };
            if (line === "CFG PRESETS OK") return { lines };
            if (line.startsWith("CFG PRESETS ")) lines.push(line);
          }
        }
        return { err: timedOut ? "timeout" : "closed" };
      } finally {
        if (timer) clearTimeout(timer);
        if (retry) clearTimeout(retry);
        if (reader) {
          try { await reader.cancel(); } catch (_) {}
          try { reader.releaseLock(); } catch (_) {}
        }
        try { await port.close(); } catch (_) {}
      }
    }
    async function psSendPresets(cmd) {
      await psStopLive(true);
      const candidate = await findAuthorizedPort();
      if (candidate) {
        let res = null;
        try { res = await psTalkPresets(candidate, cmd); } catch (_) { res = null; }
        if (res && (res.lines || res.err === "board")) { rememberedPort = candidate; return res; }
        rememberedPort = null;
      }
      const chosen = await askUserPort();
      if (!chosen) return null;
      const res = await psTalkPresets(chosen, cmd);
      if (res && (res.lines || res.err === "board")) rememberedPort = chosen;
      return res;
    }
    function psApplyLines(lines, skipFav = false, skipNeo = false) {
      let got = 0;
      let neoSeen = false;
      for (const line of lines) {
        const nm = line.match(/^CFG PRESETS NEOPAIRS=(.*)$/);
        if (nm) {
          const pairs = psParseNeoPairs(nm[1]);
          neoSeen = true;
          if (pairs && !skipNeo) { psCustomPairs = pairs; psDirty.NEOPAIRS = false; psRebuildNeoPairs(); }
          continue;
        }
        const m = line.match(/^CFG PRESETS (MAIN|NY|HW|FAV)=(.*)$/);
        if (!m) continue;
        const list = psParseList(m[2].trim());
        if (!list) continue;
        if (m[1] === "FAV" && skipFav) continue;
        psLists[m[1]] = list;
        psDirty[m[1]] = false;
        got++;
      }
      // older firmware without custom pairs: none stored
      if (!neoSeen && !skipNeo) { psCustomPairs = []; psDirty.NEOPAIRS = false; psRebuildNeoPairs(); }
      return got;
    }

    // ---- rendering ----
    const PS_STAR_SVG = '<svg viewBox="0 0 16 16" shape-rendering="crispEdges" aria-hidden="true" focusable="false"><rect class="st-o" x="7" y="0" width="2" height="1"/><rect class="st-o" x="6" y="1" width="1" height="1"/><rect class="st-f" x="7" y="1" width="2" height="1"/><rect class="st-o" x="9" y="1" width="1" height="1"/><rect class="st-o" x="6" y="2" width="1" height="1"/><rect class="st-f" x="7" y="2" width="2" height="1"/><rect class="st-o" x="9" y="2" width="1" height="1"/><rect class="st-o" x="5" y="3" width="1" height="1"/><rect class="st-f" x="6" y="3" width="4" height="1"/><rect class="st-o" x="10" y="3" width="1" height="1"/><rect class="st-o" x="0" y="4" width="6" height="1"/><rect class="st-f" x="6" y="4" width="4" height="1"/><rect class="st-o" x="10" y="4" width="6" height="1"/><rect class="st-o" x="0" y="5" width="1" height="1"/><rect class="st-f" x="1" y="5" width="14" height="1"/><rect class="st-o" x="15" y="5" width="1" height="1"/><rect class="st-o" x="1" y="6" width="1" height="1"/><rect class="st-f" x="2" y="6" width="12" height="1"/><rect class="st-o" x="14" y="6" width="1" height="1"/><rect class="st-o" x="2" y="7" width="1" height="1"/><rect class="st-f" x="3" y="7" width="10" height="1"/><rect class="st-o" x="13" y="7" width="1" height="1"/><rect class="st-o" x="3" y="8" width="1" height="1"/><rect class="st-f" x="4" y="8" width="8" height="1"/><rect class="st-o" x="12" y="8" width="1" height="1"/><rect class="st-o" x="2" y="9" width="1" height="1"/><rect class="st-f" x="3" y="9" width="10" height="1"/><rect class="st-o" x="13" y="9" width="1" height="1"/><rect class="st-o" x="2" y="10" width="1" height="1"/><rect class="st-f" x="3" y="10" width="10" height="1"/><rect class="st-o" x="13" y="10" width="1" height="1"/><rect class="st-o" x="1" y="11" width="1" height="1"/><rect class="st-f" x="2" y="11" width="5" height="1"/><rect class="st-o" x="7" y="11" width="2" height="1"/><rect class="st-f" x="9" y="11" width="5" height="1"/><rect class="st-o" x="14" y="11" width="1" height="1"/><rect class="st-o" x="1" y="12" width="1" height="1"/><rect class="st-f" x="2" y="12" width="3" height="1"/><rect class="st-o" x="5" y="12" width="2" height="1"/><rect class="st-o" x="9" y="12" width="2" height="1"/><rect class="st-f" x="11" y="12" width="3" height="1"/><rect class="st-o" x="14" y="12" width="1" height="1"/><rect class="st-o" x="1" y="13" width="1" height="1"/><rect class="st-f" x="2" y="13" width="2" height="1"/><rect class="st-o" x="4" y="13" width="1" height="1"/><rect class="st-o" x="11" y="13" width="1" height="1"/><rect class="st-f" x="12" y="13" width="2" height="1"/><rect class="st-o" x="14" y="13" width="1" height="1"/><rect class="st-o" x="1" y="14" width="3" height="1"/><rect class="st-o" x="12" y="14" width="3" height="1"/></svg>';
    function psFavControls(p) {
      const wrap = document.createElement("span");
      wrap.className = "ps-fav";
      const idx = psFavIndex(p);
      if (idx >= 0) {
        const slot = document.createElement("button");
        slot.type = "button";
        slot.className = "btn-90s ps-slot" + (psAliceSlot === idx ? " active" : "");
        slot.textContent = "#" + (idx + 1);
        slot.title = psRu() ? "Цвет Алисы для этого избранного" : "Alice color for this favorite";
        slot.addEventListener("click", () => psAliceOpen(idx, slot));
        wrap.appendChild(slot);
      }
      const star = document.createElement("button");
      star.type = "button";
      star.className = "btn-90s ps-star" + (idx >= 0 ? " on" : "");
      star.innerHTML = PS_STAR_SVG;
      star.title = idx >= 0 ? (psRu() ? "Убрать из избранного" : "Remove from favorites") : (psRu() ? "В избранное" : "Add to favorites");
      star.addEventListener("click", () => psToggleFav(p));
      wrap.appendChild(star);
      return wrap;
    }
    function psToggleFav(p) {
      const idx = psFavIndex(p);
      if (idx >= 0) { psLists.FAV.splice(idx, 1); psSelectionRemoved("FAV", idx); }
      else {
        if (psLists.FAV.length >= 24) { psSetStatus("err", "В избранном уже 24 пресета.", "Favorites already has 24 presets."); return; }
        psLists.FAV.push(psClone(p));
      }
      psDirty.FAV = true;
      if (psAliceSlot >= psLists.FAV.length) psAliceClose();
      psRenderList();
      psRenderTuner();
      psRenderTabs();
    }
    function psTunerPreset() {
      const e = psEffect;
      if (e === 5 && psAuroraMask === 1) return { e, v: +psRange.value, m: 1, c: psAuroraColorsNow.map(c => c.slice()) };
      if (e === 6 && psGarlandMask === 1) return { e, v: +psRange.value, m: 1, c: [psGarlandColorNow.slice()] };
      return { e, v: +psRange.value, m: e === 4 ? psMask : 0 };
    }
    function psRenderTuner() {
      const p = psTunerPreset();
      psEffectName.textContent = PS_NAMES[p.e] || "";
      psNum.textContent = String(p.v);
      psPaintSwatch(psSwatch, p);
      if (p.e === 4) { const n = psNeoActiveCount(psMask); psHint.textContent = n + " " + psPairsWord(n); }
      else psHint.textContent = "";
      psNeo.classList.toggle("hidden", p.e !== 4);
      psRenderAurora();
      psRenderGarland();
      [...psNeoPairs.querySelectorAll(".ps-pair")].forEach((lab, i) => {
        const on = !psMask || !!((psMask >> i) & 1);
        lab.classList.toggle("on", on);
        lab.classList.toggle("off", !on);
        lab.querySelector("input").checked = on;
      });
      psNeoAddBtn.disabled = psCustomPairs.length >= PS_NEO_MAX_CUSTOM;
      psNeoAddBtn.title = psCustomPairs.length >= PS_NEO_MAX_CUSTOM
        ? (psRu() ? "Уже добавлено 6 своих пар" : "6 custom pairs already added")
        : (psRu() ? "Добавить свою пару цветов" : "Add a custom color pair");
      psRenderUpdate();
    }
    function psSelectedPreset() {
      if (!psSelected) return null;
      const l = psLists[psSelected.list];
      return l && psSelected.index >= 0 && psSelected.index < l.length ? l[psSelected.index] : null;
    }
    // Load row i of list k into the editor and mark it as the selected row
    function psLoadRow(k, i) {
      const l = psLists[k];
      if (!l || i < 0 || i >= l.length) { psSelected = null; return false; }
      const p = l[i];
      psSelected = { list: k, index: i };
      psEffect = p.e;
      psRange.value = String(p.v);
      psMask = p.e === 4 ? (p.m || 0) : psMask;
      if (p.e === 5) psAuroraLoad(p);
      if (p.e === 6) psGarlandLoad(p);
      return true;
    }
    // Make sure the editor reflects a real row of the active tab
    function psSelectDefaultRow() {
      const l = psLists[psTab];
      if (l && l.length) psLoadRow(psTab, 0);
      else psSelected = null;
    }
    // A row at index i of list k was removed: drop or shift the selection accordingly
    function psSelectionRemoved(k, i) {
      if (!psSelected || psSelected.list !== k) return;
      if (psSelected.index === i) {
        const l = psLists[k];
        if (l.length) psLoadRow(k, Math.min(i, l.length - 1));
        else psSelected = null;
      } else if (psSelected.index > i) psSelected.index--;
    }
    function psRenderSync() {
      const autoErr = psAutoReadFailed && !psLoadedFromBoard;
      psSyncState.classList.toggle("loaded", psLoadedFromBoard);
      psSyncState.classList.toggle("is-error", autoErr);
      psSyncText.textContent = psLoadedFromBoard
        ? (psRu() ? "Считано с платы" : "Read from board")
        : autoErr
          ? (psRu() ? "Не удалось считать с платы · показаны стандартные списки" : "Couldn't read from board · showing defaults")
          : (psRu() ? "Показаны стандартные списки" : "Showing default lists");
      const dirty = PS_LISTS.some(k => psDirty[k]) || psDirty.NEOPAIRS;
      psSaveBtn.classList.toggle("btn-primary", dirty);
    }
    function psRenderUpdate() {
      const sel = psSelectedPreset();
      const editable = !!sel && PS_EDITABLE.includes(psSelected.list);
      const changed = editable && !psSame(sel, psTunerPreset());
      psUpdateBtn.disabled = !changed;
      let ru, en;
      if (!sel) {
        ru = "Выберите пресет в списке"; en = "Select a preset in the list";
      } else if (!editable) {
        ru = "Эффекты «Основного» нельзя изменить — добавьте эффект в подборку или избранное";
        en = "Main effects cannot be changed — add the effect to a playlist or favorites";
      } else if (!changed) {
        ru = "Нет изменений для сохранения в «" + psTabName(psSelected.list, true) + "»";
        en = "No changes to save in “" + psTabName(psSelected.list, false) + "”";
      } else {
        ru = "Сохранить изменения в «" + psTabName(psSelected.list, true) + "»";
        en = "Save changes to “" + psTabName(psSelected.list, false) + "”";
      }
      psUpdateBtn.title = psRu() ? ru : en;
      psUpdateBtn.setAttribute("aria-label", ru + " / " + en);
    }
    function psRenderTabs() {
      for (const t of psTabs) {
        const k = t.getAttribute("data-list");
        t.classList.toggle("active", k === psTab);
        t.setAttribute("aria-selected", k === psTab ? "true" : "false");
      }
      psRenderSync();
    }
    function psRenderList() {
      const list = psLists[psTab];
      psListEl.innerHTML = "";
      if (!list.length) {
        const empty = document.createElement("div");
        empty.className = "ps-empty";
        empty.textContent = psTab === "FAV"
          ? (psRu() ? "Избранное пусто. Нажмите ★ рядом с нужным эффектом." : "No favorites yet. Click ★ next to an effect.")
          : (psRu() ? "Список пуст." : "The list is empty.");
        psListEl.appendChild(empty);
      }
      list.forEach((p, i) => {
        const row = document.createElement("div");
        row.className = "ps-row";
        row.setAttribute("role", "listitem");
        const sw = document.createElement("span");
        sw.className = "ps-swatch";
        psPaintSwatch(sw, p);
        const name = document.createElement("span");
        name.className = "ps-name";
        name.innerHTML = "<b></b>";
        name.querySelector("b").textContent = psRowText(p);
        if (p.e === 5) name.appendChild(psTriLamps(psAuroraColors(p)));
        if (p.e === 6) name.appendChild(psTriLamps([psGarlandColor(p)]));
        const fav = psFavControls(p);
        const btns = document.createElement("span");
        btns.className = "ps-row-btns";
        const mk = (txt, title, fn, disabled, extraCls) => {
          const b = document.createElement("button");
          b.type = "button";
          b.className = "btn-90s" + (extraCls ? " " + extraCls : "");
          b.textContent = txt;
          b.title = title;
          b.disabled = !!disabled;
          b.addEventListener("click", fn);
          btns.appendChild(b);
        };
        const deletable = psTab === "NY" || psTab === "HW";
        if (deletable) {
          mk("×", psRu() ? "Удалить из списка" : "Delete", () => psDelete(i), list.length <= 1, "ps-del-btn");
        }
        if (psSelected && psSelected.list === psTab && psSelected.index === i) {
          row.classList.add("ps-selected");
          row.setAttribute("aria-current", "true");
        }
        // A click anywhere on the row (except its buttons) only selects it; live preview is never started here
        row.addEventListener("click", e => {
          if (e.target.closest("button")) return;
          psSelectRow(p, i);
        });
        row.append(sw, name, fav);
        if (deletable) row.appendChild(btns);
        psListEl.appendChild(row);
      });
      psRenderAlice();
    }
    function psAliceOpen(slot, from) {
      psAliceReturnFocus = from || document.activeElement;
      psAliceSlot = slot;
      psRenderList();
      psRenderTuner();
      document.getElementById("ps-alice-close").focus({ preventScroll: true });
    }
    function psAliceIsOpen() { return !psAliceWin.classList.contains("hidden"); }
    function psAliceClose() {
      const wasOpen = psAliceIsOpen();
      psAliceSlot = -1;
      psAliceWin.classList.add("hidden");
      psAliceShield.classList.add("hidden");
      psAliceWin.classList.remove("ps-attn");
      clearTimeout(psAliceFlashTimer);
      if (wasOpen) {
        const back = psAliceReturnFocus;
        psAliceReturnFocus = null;
        psRenderList();
        if (back && back.isConnected && back.focus && psIsOpen()) back.focus({ preventScroll: true });
      }
    }
    function psAliceCenter() {
      psAliceWin.style.transform = "none";
      const w = psAliceWin.offsetWidth, h = psAliceWin.offsetHeight;
      psAliceWin.style.left = Math.max(8, Math.round((window.innerWidth - w) / 2)) + "px";
      psAliceWin.style.top = Math.max(8, Math.round((window.innerHeight - h) / 2)) + "px";
    }
    function psAliceAttention() {
      playWinErrorSound();
      psAliceWin.classList.remove("ps-attn");
      void psAliceWin.offsetWidth;
      psAliceWin.classList.add("ps-attn");
      clearTimeout(psAliceFlashTimer);
      psAliceFlashTimer = setTimeout(() => psAliceWin.classList.remove("ps-attn"), 650);
    }
    // Fills the Alice slot popup; shows it while psAliceSlot points to an existing favorite
    function psRenderAlice() {
      const slot = psAliceSlot;
      if (slot < 0 || slot >= psLists.FAV.length) {
        if (psAliceIsOpen()) psAliceClose();
        return;
      }
      const wasOpen = psAliceIsOpen();
      const n = slot + 1;
      psAliceTitle.textContent = (psRu() ? "Слот Алисы #" : "Alice slot #") + n;
      psAlice.innerHTML = "";
      if (slot >= 18) {
        const note = document.createElement("div");
        note.className = "ps-alice-note";
        note.textContent = psRu()
          ? "У Алисы только 18 слотов цвета (#1–#18). Этот пресет доступен кнопкой в режиме «Избранное»."
          : "Alice has only 18 color slots (#1–#18). This preset is still reachable with the button in Favorites mode.";
        psAlice.appendChild(note);
      } else {
        const h = slot % 6, row = Math.floor(slot / 6);
        const hueDeg = h * 60, sat = PS_SATS[row][0];
        const pure = "hsl(" + hueDeg + ",100%,50%)";
        const color = "hsl(" + hueDeg + "," + sat + "%,50%)";
        const head = document.createElement("div");
        head.className = "ps-alice-head";
        const square = document.createElement("span");
        square.className = "ps-alice-square";
        square.style.background = color;
        const caption = document.createElement("div");
        caption.className = "ps-alice-caption";
        const name = document.createElement("b");
        name.textContent = psRu() ? PS_HUES[h][0] : PS_HUES[h][1];
        const satLabel = document.createElement("span");
        satLabel.textContent = psRu() ? PS_SATS[row][1] : PS_SATS[row][2];
        caption.append(name, satLabel);
        head.append(square, caption);
        psAlice.appendChild(head);
        const mkBar = (captionText, gradient, pos) => {
          const c = document.createElement("small");
          c.className = "ps-alice-bar-label";
          c.textContent = captionText;
          const bar = document.createElement("div");
          bar.className = "ps-bar";
          bar.style.background = gradient;
          const mk = document.createElement("i");
          mk.style.left = pos + "%";
          bar.appendChild(mk);
          psAlice.append(c, bar);
        };
        mkBar(psRu() ? "Оттенок" : "Hue", "linear-gradient(to right, #f00, #ff0, #0f0, #0ff, #00f, #f0f, #f00)", hueDeg / 360 * 100);
        mkBar(psRu() ? "Насыщенность" : "Saturation", "linear-gradient(to right, #fff, " + pure + ")", sat);
        const hint = document.createElement("small");
        hint.className = "ps-alice-hint";
        hint.textContent = psRu() ? "Выберите этот цвет в «Доме с Алисой», чтобы включить эффект." : "Pick this color in “Home with Alice” to call up the effect.";
        psAlice.appendChild(hint);
      }
      psAliceShield.classList.remove("hidden");
      psAliceWin.classList.remove("hidden");
      if (!wasOpen) psAliceCenter();
    }
    let psAliceReturnFocus = null;
    let psAliceFlashTimer = null;
    document.getElementById("ps-alice-close").addEventListener("click", psAliceClose);
    document.getElementById("ps-alice-x").addEventListener("click", psAliceClose);
    psAliceShield.addEventListener("pointerdown", e => { e.preventDefault(); });
    psAliceShield.addEventListener("click", psAliceAttention);
    // Alice slot popup: draggable by its titlebar on desktop, same as the other windows
    const psAliceBar = psAliceWin.querySelector(".bc-titlebar");
    let psAliceDrag = null;
    function psAlicePlace(left, top) {
      const w = psAliceWin.offsetWidth;
      const barH = psAliceBar.offsetHeight + 6;
      const keep = Math.min(80, w);
      left = Math.min(Math.max(left, keep - w), window.innerWidth - keep);
      top = Math.min(Math.max(top, 0), window.innerHeight - barH);
      psAliceWin.style.transform = "none";
      psAliceWin.style.left = Math.round(left) + "px";
      psAliceWin.style.top = Math.round(top) + "px";
    }
    psAliceBar.addEventListener("pointerdown", e => {
      if (e.target.closest(".bc-x")) return;
      if (e.pointerType !== "mouse" || e.button !== 0 || !bcDesktopDrag()) return;
      const r = psAliceWin.getBoundingClientRect();
      psAlicePlace(r.left, r.top);
      psAliceDrag = { id: e.pointerId, dx: e.clientX - r.left, dy: e.clientY - r.top };
      psAliceBar.setPointerCapture(e.pointerId);
      e.preventDefault();
    });
    psAliceBar.addEventListener("pointermove", e => {
      if (!psAliceDrag || e.pointerId !== psAliceDrag.id) return;
      if (!bcDesktopDrag()) { psAliceDrag = null; psAliceCenter(); return; }
      psAlicePlace(e.clientX - psAliceDrag.dx, e.clientY - psAliceDrag.dy);
    });
    const psAliceEndDrag = e => { if (psAliceDrag && e.pointerId === psAliceDrag.id) psAliceDrag = null; };
    psAliceBar.addEventListener("pointerup", psAliceEndDrag);
    psAliceBar.addEventListener("pointercancel", psAliceEndDrag);
    window.addEventListener("resize", () => {
      if (!psAliceIsOpen()) return;
      if (!bcDesktopDrag() || psAliceWin.style.transform !== "none") { psAliceCenter(); return; }
      const r = psAliceWin.getBoundingClientRect();
      psAlicePlace(r.left, r.top);
    });
    document.addEventListener("keydown", e => {
      if (!psAliceIsOpen() || psConfirmOpen() || cpIsOpen()) return;
      if (e.key === "Escape") { e.preventDefault(); e.stopPropagation(); psAliceClose(); return; }
      if (e.key !== "Tab") return;
      const f = [...psAliceWin.querySelectorAll("button")].filter(el => !el.disabled && el.offsetParent !== null);
      if (!f.length) return;
      const i = f.indexOf(document.activeElement);
      e.preventDefault();
      f[(i + (e.shiftKey ? -1 : 1) + f.length) % f.length].focus({ preventScroll: true });
    }, true);
    window.addEventListener("resize", () => { if (psAliceIsOpen()) psAliceCenter(); });

    function psMarkDirty() { psDirty[psTab] = true; psRenderTabs(); }
    function psMove(i, dir) {
      const l = psLists[psTab], j = i + dir;
      if (j < 0 || j >= l.length) return;
      [l[i], l[j]] = [l[j], l[i]];
      if (psTab === "FAV") psAliceClose();
      psMarkDirty();
      psRenderList();
      psRenderTuner();
    }
    function psDelete(i) {
      const l = psLists[psTab];
      if (psTab !== "FAV" && l.length <= 1) return;
      l.splice(i, 1);
      psSelectionRemoved(psTab, i);
      if (psTab === "FAV") psAliceClose();
      psMarkDirty();
      psRenderList();
      psRenderTuner();
    }
    // Select a row and load it into the editor. Never starts live preview:
    // the strip follows only if preview is already on (started by #ps-live-btn).
    function psSelectRow(p, i) {
      if (typeof i === "number") psSelected = { list: psTab, index: i };
      psEffect = p.e;
      psRange.value = String(p.v);
      psMask = p.e === 4 ? (p.m || 0) : psMask;
      if (p.e === 5) psAuroraLoad(p);
      if (p.e === 6) psGarlandLoad(p);
      psRenderTuner();
      psRenderList();
      if (pv.on) psSchedulePreview();
    }

    // ---- Neo pairs ----
    function psRebuildNeoPairs() {
      psNeoPairs.innerHTML = "";
      psNeoPairsAll().forEach((pair, i) => {
        const lab = document.createElement("label");
        lab.className = "ps-pair on";
        lab.title = (psRu() ? "Пара " : "Pair ") + (i + 1);
        const cb = document.createElement("input");
        cb.type = "checkbox";
        cb.checked = true;
        for (const c of pair) { const d = document.createElement("i"); d.className = "ps-lamp"; d.style.background = psRgb(c); lab.appendChild(d); }
        lab.appendChild(cb);
        cb.addEventListener("change", () => {
          const all = psNeoAllMask();
          let m = psMask ? psMask : all;
          if (cb.checked) m |= (1 << i); else m &= ~(1 << i);
          m &= all;
          if (!m) { cb.checked = true; return; }   // хотя бы одна пара
          psMask = m === all ? 0 : m;
          psRenderTuner();
          psSchedulePreview();
        });
        const custom = i - PS_NEO_PAIRS.length;
        if (custom < 0) { psNeoPairs.appendChild(lab); return; }
        const wrap = document.createElement("div");
        wrap.className = "ps-pair-wrap";
        const del = document.createElement("button");
        del.type = "button";
        del.className = "ps-pair-del";
        del.textContent = "×";
        del.title = psRu() ? "Удалить свою пару" : "Remove custom pair";
        del.setAttribute("aria-label", del.title);
        del.addEventListener("click", e => { e.preventDefault(); e.stopPropagation(); psRemoveCustomPair(custom); });
        wrap.append(lab, del);
        psNeoPairs.appendChild(wrap);
      });
    }
    function psRemoveCustomPair(j) {
      if (j < 0 || j >= psCustomPairs.length) return;
      psCustomPairs.splice(j, 1);
      const bit = PS_NEO_PAIRS.length + j;
      psMask = psDropMaskBit(psMask, bit);
      for (const k of PS_LISTS) {
        for (const p of psLists[k]) {
          if (p.e !== 4 || !p.m) continue;
          const nm = psDropMaskBit(p.m, bit);
          if (nm !== p.m) { p.m = nm; psDirty[k] = true; }
        }
      }
      psDirty.NEOPAIRS = true;
      psRebuildNeoPairs();
      psRenderTabs();
      psRenderList();
      psRenderTuner();
      psSchedulePreview();
      psSetStatus("ok", "Своя пара удалена. Не забудьте сохранить на плату.", "Custom pair removed. Remember to save to the board.");
    }
    psRebuildNeoPairs();
    psNeoAddBtn.addEventListener("click", () => {
      if (psCustomPairs.length >= PS_NEO_MAX_CUSTOM) return;
      psCustomPairs.push([psHexToRgb(psNeoC1.dataset.color), psHexToRgb(psNeoC2.dataset.color)]);
      const bit = PS_NEO_PAIRS.length + psCustomPairs.length - 1;
      if (psMask) psMask |= (1 << bit);   // новая пара сразу включена в текущем наборе
      psDirty.NEOPAIRS = true;
      psRebuildNeoPairs();
      psRenderTabs();
      psRenderList();
      psRenderTuner();
      psSchedulePreview();
      psSetStatus("ok", "Своя пара добавлена. Не забудьте сохранить на плату.", "Custom pair added. Remember to save to the board.");
    });
    psNeoAll.addEventListener("click", () => { psMask = 0; psRenderTuner(); psSchedulePreview(); });

    // ---- tuner events ----
    psRange.addEventListener("input", () => { psRenderTuner(); psSchedulePreview(); });
    psLiveBtn.addEventListener("click", () => { if (pv.on) psStopLive(); else psStartLive(); });
    function psAddToList(target) {
      const l = psLists[target];
      const p = psTunerPreset();
      if (target === "FAV" && psFavIndex(p) >= 0) {
        psSetStatus("ok", "Этот эффект уже есть в «Избранном» (#" + (psFavIndex(p) + 1) + ").",
          "This preset is already in Favorites (#" + (psFavIndex(p) + 1) + ").");
        return;
      }
      if (l.length >= 24) { psSetStatus("err", "В списке уже 24 пресета.", "The list already has 24 presets."); return; }
      l.push(psClone(p));
      psDirty[target] = true;
      psRenderTabs();
      psRenderList();
      psRenderTuner();
      psSetStatus("ok", "Добавлено в «" + psTabName(target, true) + "»: " + PS_NAMES[p.e] + " " + p.v + ". Не забудьте сохранить на плату.",
        "Added to “" + psTabName(target, false) + "”: " + PS_NAMES[p.e] + " " + p.v + ". Remember to save to the board.");
    }
    psAddBtns.forEach(btn => btn.addEventListener("click", () => psAddToList(btn.getAttribute("data-add-list"))));
    psUpdateBtn.addEventListener("click", () => {
      const sel = psSelectedPreset();
      if (!sel || !PS_EDITABLE.includes(psSelected.list)) return;
      const p = psTunerPreset();
      if (psSame(sel, p)) return;
      const k = psSelected.list;
      if (k === "FAV") {
        const dup = psLists.FAV.findIndex(f => psSame(f, p));
        if (dup >= 0 && dup !== psSelected.index) {
          psSetStatus("err", "Такой пресет уже есть в «Избранном» (#" + (dup + 1) + ").", "This preset is already in Favorites (#" + (dup + 1) + ").");
          return;
        }
      }
      psLists[k][psSelected.index] = psClone(p);
      psDirty[k] = true;
      if (k === "FAV") psAliceClose();
      psRenderTabs();
      psRenderList();
      psRenderTuner();
      psSetStatus("ok", "Обновлено в «" + psTabName(k, true) + "»: " + PS_NAMES[p.e] + ". Не забудьте сохранить на плату.",
        "Updated in “" + psTabName(k, false) + "”: " + PS_NAMES[p.e] + ". Remember to save to the board.");
    });
    function psTabName(k, ru) {
      return { MAIN: ru ? "Основной" : "Main", NY: ru ? "Новый год" : "New Year", HW: ru ? "Хеллоуин" : "Halloween", FAV: ru ? "Избранное" : "Favorites" }[k];
    }
    psTabs.forEach(t => t.addEventListener("click", () => {
      const k = t.getAttribute("data-list");
      if (k !== psTab) {
        psTab = k;
        psSelectDefaultRow();
        if (pv.on) psSchedulePreview();
      }
      psRenderTabs(); psRenderList(); psRenderTuner();
    }));

    psReadBtn.addEventListener("click", async () => {
      if (!hasWebSerial || psBusy) return;
      psSetBusy(true);
      psSetStatus("", "Чтение пресетов с платы...", "Reading presets from the board...");
      try {
        const res = await psSendPresets("CFG PRESETS GET");
        if (!res) return;
        if (res.lines && psApplyLines(res.lines)) {
          psLoadedFromBoard = true;
          psAutoReadFailed = false;
          psAutoReadSeq++;
          psSelectDefaultRow();
          psAliceClose();
          psRenderTabs(); psRenderList(); psRenderTuner();
          psSetStatus("ok", "Пресеты считаны с платы.", "Presets read from the board.");
        } else if (res.err === "timeout") {
          psSetStatus("err", "Плата не ответила. Прошейте свежую прошивку.", "The board did not reply. Flash the latest firmware.");
        } else {
          psSetStatus("err", "Плата отклонила запрос пресетов.", "The board rejected the presets request.");
        }
      } catch (e) { psSerialError(e); }
      finally { psSetBusy(false); }
    });

    psSaveBtn.addEventListener("click", () => {
      if (!hasWebSerial || psBusy) return;
      if (!psLoadedFromBoard) {
        psConfirm({
          titleRu: "Сохранение на плату", titleEn: "Save to board",
          msgRu: "Списки ещё не считаны с платы: в окне показаны стандартные списки. Если сохранить сейчас, изменённые списки на плате будут перезаписаны.",
          msgEn: "The lists have not been read from the board yet: this window shows the default lists. Saving now will overwrite the modified lists on the board.",
          okRu: "Всё равно сохранить", okEn: "Save anyway"
        }, psDoSave);
        return;
      }
      psDoSave();
    });

    async function psDoSave() {
      if (!hasWebSerial || psBusy) return;
      let todo = PS_LISTS.filter(k => psDirty[k]);
      const saveNeo = psDirty.NEOPAIRS;
      if (!todo.length && !saveNeo) todo = [psTab];
      psSetBusy(true);
      psSetStatus("", "Сохранение на плату...", "Saving to the board...");
      try {
        const done = [];
        for (const k of todo) {
          const l = psLists[k];
          if (!l.length && k !== "FAV") { psSetStatus("err", "Список не может быть пустым.", "A list cannot be empty."); return; }
          const res = await psSendPresets(("CFG PRESETS SET " + k + " " + l.map(psEncode).join(",")).trim());
          if (!res) return;
          if (!res.lines) {
            psSetStatus("err", res.err === "board" ? "Плата отклонила список «" + psTabName(k, true) + "»." : "Плата не ответила при сохранении.",
              res.err === "board" ? "The board rejected the “" + psTabName(k, false) + "” list." : "The board did not reply while saving.");
            return;
          }
          psDirty[k] = false;
          done.push(psTabName(k, psRu()));
        }
        if (saveNeo) {
          const list = psEncodeNeoPairs();
          const res = await psSendPresets(("CFG PRESETS NEOPAIRS " + list).trim());
          if (!res) return;
          if (!res.lines) {
            psSetStatus("err", res.err === "board" ? "Плата отклонила свои пары Neo. Прошейте свежую прошивку." : "Плата не ответила при сохранении.",
              res.err === "board" ? "The board rejected the custom Neo pairs. Flash the latest firmware." : "The board did not reply while saving.");
            return;
          }
          psDirty.NEOPAIRS = false;
          done.push(psRu() ? "пары Neo" : "Neo pairs");
        }
        psRenderTabs();
        psSetStatus("ok", "Сохранено на плату: " + done.join(", ") + ".", "Saved to the board: " + done.join(", ") + ".");
      } catch (e) { psSerialError(e); }
      finally { psSetBusy(false); psRenderSync(); }
    }

    psResetBtn.addEventListener("click", () => {
      if (!hasWebSerial || psBusy) return;
      psConfirm({
        titleRu: "Сброс пресетов", titleEn: "Reset presets",
        msgRu: "Сбросить списки «Основной», «Новый год» и «Хеллоуин» к значениям по умолчанию? Избранное останется без изменений.",
        msgEn: "Reset the Main, New Year and Halloween lists to their defaults? Favorites will stay unchanged.",
        okRu: "Сбросить", okEn: "Reset"
      }, psDoReset);
    });

    async function psDoReset() {
      if (!hasWebSerial || psBusy) return;
      psSetBusy(true);
      psSetStatus("", "Сброс списков к значениям по умолчанию...", "Resetting lists to defaults...");
      try {
        const res = await psSendPresets("CFG PRESETS RESET");
        if (!res) return;
        if (res.lines && psApplyLines(res.lines, psDirty.FAV, psDirty.NEOPAIRS)) {
          psLoadedFromBoard = true;
          psAutoReadFailed = false;
          psAutoReadSeq++;
          psSelectDefaultRow();
          psRenderTabs(); psRenderList(); psRenderTuner();
          psSetStatus("ok", "Основной, Новый год и Хеллоуин сброшены. Избранное не тронуто.", "Main, New Year and Halloween reset. Favorites left as is.");
        } else {
          psSetStatus("err", "Плата не ответила на сброс.", "The board did not reply to reset.");
        }
      } catch (e) { psSerialError(e); }
      finally { psSetBusy(false); psRenderSync(); }
    }

    // ---- modal window ----
    function psCenter() {
      if (bcDesktopDrag()) {
        const w = psWin.offsetWidth || Math.min(880, window.innerWidth - 24);
        const left = Math.max(12, Math.round((window.innerWidth - w) * 0.35));
        const top = Math.max(92, Math.round(window.innerHeight * 0.11));
        psWin.style.transform = "none";
        psWin.style.left = left + "px";
        psWin.style.top = top + "px";
      } else {
        psWin.style.left = "50%";
        psWin.style.top = "max(92px, 11vh)";
        psWin.style.transform = "translateX(-50%)";
      }
    }
    function psPlace(left, top) {
      const w = psWin.offsetWidth;
      const barH = psBar.offsetHeight + 6;
      const keep = Math.min(80, w);
      left = Math.min(Math.max(left, keep - w), window.innerWidth - keep);
      top = Math.min(Math.max(top, 0), window.innerHeight - barH);
      psWin.style.transform = "none";
      psWin.style.left = left + "px";
      psWin.style.top = top + "px";
    }
    function psHasUnsavedEdits() { return PS_LISTS.some(k => psDirty[k]) || psDirty.NEOPAIRS; }
    // Silent auto-read on open: only an already authorized port (never requestPort, so no picker pops up),
    // never over unsaved edits or lists already read from the board. Failures only turn the sync lamp red.
    async function psAutoReadOnOpen() {
      if (!hasWebSerial || psLoadedFromBoard || psHasUnsavedEdits() || psBusy || pv.port) return;
      const seq = ++psAutoReadSeq;
      const fail = () => {
        if (seq !== psAutoReadSeq || psLoadedFromBoard) return;
        psAutoReadFailed = true;
        psRenderSync();
      };
      let port = null;
      try {
        const ports = await navigator.serial.getPorts();
        if (!ports || !ports.length) { fail(); return; }
        if (rememberedPort && ports.includes(rememberedPort)) port = rememberedPort;
        else if (ports.length === 1) port = ports[0];
        else port = ports.find(p => { try { return p.getInfo().usbVendorId === 0x303A; } catch (_) { return false; } }) || ports[0];
      } catch (_) { fail(); return; }
      if (seq !== psAutoReadSeq || !psIsOpen() || psBusy || pv.port || psLoadedFromBoard || psHasUnsavedEdits()) return;
      psSetBusy(true);
      let res = null;
      try { res = await psTalkPresets(port, "CFG PRESETS GET"); } catch (_) { res = null; }
      finally { psSetBusy(false); }
      if (seq !== psAutoReadSeq) return;
      if (psLoadedFromBoard || psHasUnsavedEdits()) return;
      if (res && res.lines && psApplyLines(res.lines)) {
        psLoadedFromBoard = true;
        psAutoReadFailed = false;
        rememberedPort = port;
        psSelectDefaultRow();
        psAliceClose();
        psRenderTabs(); psRenderList(); psRenderTuner();
        psSetStatus("ok", "Пресеты считаны с платы.", "Presets read from the board.", true);
      } else {
        fail();
      }
      psRenderSync();
    }
    function psOpen() {
      if (!hasWebSerial) return;
      if (!bcWin.classList.contains("hidden")) closeBarcodeWin();
      psWin.classList.remove("hidden");
      psShield.classList.remove("hidden");
      psCenter();
      psSelectDefaultRow();
      psRenderTabs(); psRenderList(); psRenderTuner(); psRenderLive();
      if (!psStatusState.ru) psSetStatus("", "Считайте пресеты с платы или подберите эффект на ленте.", "Read presets from the board or tune an effect on the strip.", true);
      document.getElementById("presets-x").focus({ preventScroll: true });
      psAutoReadOnOpen();
    }
    async function psClose() {
      if (!psIsOpen()) return;
      psWin.classList.add("hidden");
      psShield.classList.add("hidden");
      psWin.classList.remove("ps-attn");
      clearTimeout(psFlashTimer);
      psDrag = null;
      psAliceClose();
      psConfirmClose();
      psOpenBtn.focus({ preventScroll: true });
      await psStopLive(true);
    }
    function psAttention() {
      playWinErrorSound();
      psWin.classList.remove("ps-attn");
      void psWin.offsetWidth;
      psWin.classList.add("ps-attn");
      clearTimeout(psFlashTimer);
      psFlashTimer = setTimeout(() => psWin.classList.remove("ps-attn"), 650);
      document.getElementById("presets-close").focus({ preventScroll: true });
    }
    psOpenBtn.addEventListener("click", psOpen);
    document.getElementById("presets-x").addEventListener("click", psClose);
    document.getElementById("presets-close").addEventListener("click", psClose);
    psShield.addEventListener("pointerdown", e => { e.preventDefault(); });
    psShield.addEventListener("click", psAttention);
    document.addEventListener("keydown", e => {
      if (!psIsOpen() || psConfirmOpen() || psAliceIsOpen() || cpIsOpen() || e.defaultPrevented) return;
      if (e.key === "Escape") { e.preventDefault(); psClose(); return; }
      if (e.key !== "Tab") return;
      const f = [...psWin.querySelectorAll("button, input, select")].filter(el => !el.disabled && el.offsetParent !== null);
      if (!f.length) return;
      const i = f.indexOf(document.activeElement);
      e.preventDefault();
      f[(i + (e.shiftKey ? -1 : 1) + f.length) % f.length].focus({ preventScroll: true });
    });
    psBar.addEventListener("pointerdown", e => {
      if (e.target.closest(".bc-x")) return;
      if (e.pointerType !== "mouse" || e.button !== 0 || !bcDesktopDrag()) return;
      const r = psWin.getBoundingClientRect();
      psPlace(r.left, r.top);
      psDrag = { id: e.pointerId, dx: e.clientX - r.left, dy: e.clientY - r.top };
      psBar.setPointerCapture(e.pointerId);
      e.preventDefault();
    });
    psBar.addEventListener("pointermove", e => {
      if (!psDrag || e.pointerId !== psDrag.id) return;
      if (!bcDesktopDrag()) { psDrag = null; psCenter(); return; }
      psPlace(e.clientX - psDrag.dx, e.clientY - psDrag.dy);
    });
    const psEndDrag = e => { if (psDrag && e.pointerId === psDrag.id) psDrag = null; };
    psBar.addEventListener("pointerup", psEndDrag);
    psBar.addEventListener("pointercancel", psEndDrag);
    window.addEventListener("resize", () => {
      if (!psIsOpen()) return;
      if (!bcDesktopDrag() || psWin.style.transform !== "none") { psCenter(); return; }
      const r = psWin.getBoundingClientRect();
      psPlace(r.left, r.top);
    });
    window.addEventListener("pagehide", () => { if (pv.port) psStopLive(true); });
    if (hasWebSerial) {
      try {
        navigator.serial.addEventListener("disconnect", e => {
          const p = e.target || e.port;
          if (pv.port && p === pv.port) { pv.on = false; pvClosePort(); psRenderLive(); }
        });
      } catch (_) {}
    }
    psOpenBtn.disabled = !hasWebSerial;
    psSetBusy(false);
    psRenderSync();

    // Any other USB action first ends live preview and frees the port
    const psOrigSendBoardCommand = sendBoardCommand;
    sendBoardCommand = async function (cmd, matchRe) {
      await psStopLive(true);
      return psOrigSendBoardCommand(cmd, matchRe);
    };
    const psOrigOpenFlashModal = openFlashModal;
    openFlashModal = async function () {
      await psStopLive(true);
      if (psIsOpen()) await psClose();
      return psOrigOpenFlashModal();
    };


    // ---- Aurora: 6 built-in palettes + custom triad ----
    const psAuroraBox = document.getElementById("ps-aurora");
    const psAuroraGrid = document.getElementById("ps-aurora-grid");
    const psAuroraCustomRow = document.getElementById("ps-aurora-custom");
    const psAuroraBtns = [...document.querySelectorAll("[data-aurora-color]")];
    const psSliderRow = document.getElementById("ps-slider-row");
    let psAuroraMask = 0;
    let psAuroraColorsNow = psAuroraTriad(819);   // медь — Aurora из DEFAULT_MAIN

    function psTriLamps(colors) {
      const tri = document.createElement("span");
      tri.className = "ps-tri";
      tri.setAttribute("aria-hidden", "true");
      for (const c of colors) { const i = document.createElement("i"); i.style.background = psRgb(c); tri.appendChild(i); }
      return tri;
    }
    function psAuroraLoad(p) {
      psAuroraMask = psAuroraCustom(p) ? 1 : 0;
      psAuroraColorsNow = psAuroraColors(p);
    }
    function psBuildAuroraGrid() {
      psAuroraGrid.innerHTML = "";
      PS_AURORA.forEach((a, i) => {
        const b = document.createElement("button");
        b.type = "button";
        b.className = "ps-aurora-pal";
        b.setAttribute("role", "radio");
        b.dataset.value = String(a[0]);
        b.appendChild(psTriLamps(psAuroraTriad(a[0])));
        const label = document.createElement("span");
        label.className = "ps-aurora-label";
        label.textContent = psRu() ? a[1] : a[2];
        b.appendChild(label);
        b.addEventListener("click", () => {
          psRange.value = String(a[0]);
          psAuroraMask = 0;
          psAuroraColorsNow = psAuroraTriad(a[0]);
          psRenderTuner();
          psSchedulePreview();
        });
        psAuroraGrid.appendChild(b);
      });
    }
    function psRenderAurora() {
      const isAurora = psEffect === 5;
      psAuroraBox.classList.toggle("hidden", !isAurora);
      psSliderRow.classList.toggle("hidden", isAurora);
      if (!isAurora) return;
      const v = +psRange.value;
      [...psAuroraGrid.children].forEach((b, i) => {
        const on = psAuroraMask === 0 && +b.dataset.value === v;
        b.classList.toggle("on", on);
        b.setAttribute("aria-checked", on ? "true" : "false");
        b.querySelector(".ps-aurora-label").textContent = psRu() ? PS_AURORA[i][1] : PS_AURORA[i][2];
      });
      psAuroraCustomRow.classList.toggle("on", psAuroraMask === 1);
      const names = psRu() ? ["Главный цвет", "Цвет края", "Цвет ядра"] : ["Main color", "Edge color", "Core color"];
      psAuroraBtns.forEach((btn, k) => {
        btn.querySelector("i").style.background = psRgb(psAuroraColorsNow[k]);
        btn.title = names[k] + " #" + psRgbToHex(psAuroraColorsNow[k]);
      });
    }
    // Live color preview while the picker is open: throttled to ~90 ms with a trailing send,
    // and on Cancel / X / Escape the previous color is restored on the strip.
    function psLiveColorSession(apply) {
      let timer = null, pending = null, last = 0;
      const flush = () => {
        timer = null;
        if (!pending) return;
        const rgb = pending;
        pending = null;
        last = Date.now();
        apply(rgb);
        psRenderTuner();
        psSchedulePreview();
      };
      const onChange = rgb => {
        pending = rgb.slice();
        if (timer) return;
        timer = setTimeout(flush, Math.max(0, 90 - (Date.now() - last)));
      };
      // drop anything not sent yet (called when the picker closes, before OK/Cancel is applied)
      onChange.stop = () => { clearTimeout(timer); timer = null; pending = null; };
      return onChange;
    }
    psAuroraBtns.forEach((btn, k) => {
      btn.addEventListener("click", async () => {
        const prevColors = psAuroraColorsNow.map(c => c.slice());
        const prevMask = psAuroraMask;
        const live = psLiveColorSession(rgb => {
          psAuroraColorsNow = psAuroraColorsNow.map(c => c.slice());
          psAuroraColorsNow[k] = rgb;
          psAuroraMask = 1;
        });
        const picked = await psPickColor("#" + psRgbToHex(psAuroraColorsNow[k]), btn, live);
        live.stop();
        if (!picked) {
          psAuroraColorsNow = prevColors;
          psAuroraMask = prevMask;
          psRenderTuner();
          psSchedulePreview();
          return;
        }
        psAuroraColorsNow = psAuroraColorsNow.map(c => c.slice());
        psAuroraColorsNow[k] = psHexToRgb(picked);
        psAuroraMask = 1;
        psRenderTuner();
        psSchedulePreview();
      });
    });
    [psNeoC1, psNeoC2].forEach(btn => {
      btn.addEventListener("click", async () => {
        const picked = await psPickColor(btn.dataset.color, btn);
        if (!picked) return;
        btn.dataset.color = picked.toUpperCase();
        btn.querySelector("i").style.background = picked;
      });
    });
    psBuildAuroraGrid();

    // ---- Garland: value = blink intensity (0 steady, 512 strobe 0.5 s, 1023 slow fade) + one color tile ----
    const psGarlandBox = document.getElementById("ps-garland");
    const psGarlandColorRow = document.getElementById("ps-garland-color");
    const psGarlandBtn = document.getElementById("ps-garland-btn");
    const psGarlandReset = document.getElementById("ps-garland-reset");
    let psGarlandMask = 0;
    let psGarlandColorNow = PS_GARLAND_DEFAULT.slice();

    function psGarlandLoad(p) {
      psGarlandMask = psGarlandCustom(p) ? 1 : 0;
      psGarlandColorNow = psGarlandColor(p);
    }
    // Mode name for the current value, same zones as firmware/Garland.h
    function psGarlandModeText(v) {
      const ru = psRu();
      if (v === 0) return ru ? "Ровный свет" : "Steady";
      if (v < 512) return ru ? "Ровный свет + строб" : "Steady + strobe";
      if (v === 512) return ru ? "Строб 0.5 с" : "Strobe 0.5 s";
      if (v < 1023) return ru ? "Строб + плавное затухание" : "Strobe + slow fade";
      return ru ? "Плавное затухание" : "Slow fade";
    }
    function psRenderGarland() {
      const isGarland = psEffect === 6;
      psGarlandBox.classList.toggle("hidden", !isGarland);
      if (!isGarland) return;
      psHint.textContent = psGarlandModeText(+psRange.value) + " · " + psRange.value;
      psGarlandColorRow.classList.toggle("on", psGarlandMask === 1);
      psGarlandBtn.querySelector("i").style.background = psRgb(psGarlandColorNow);
      psGarlandBtn.title = (psRu() ? "Цвет гирлянды #" : "Garland color #") + psRgbToHex(psGarlandColorNow);
      psGarlandReset.disabled = psGarlandMask === 0;
    }
    psGarlandBtn.addEventListener("click", async () => {
      const prevColor = psGarlandColorNow.slice();
      const prevMask = psGarlandMask;
      const live = psLiveColorSession(rgb => {
        psGarlandColorNow = rgb;
        psGarlandMask = 1;
      });
      const picked = await psPickColor("#" + psRgbToHex(psGarlandColorNow), psGarlandBtn, live);
      live.stop();
      if (!picked) {
        psGarlandColorNow = prevColor;
        psGarlandMask = prevMask;
        psRenderTuner();
        psSchedulePreview();
        return;
      }
      psGarlandColorNow = psHexToRgb(picked);
      psGarlandMask = 1;
      psRenderTuner();
      psSchedulePreview();
    });
    psGarlandReset.addEventListener("click", () => {
      psGarlandMask = 0;
      psGarlandColorNow = PS_GARLAND_DEFAULT.slice();
      psRenderTuner();
      psSchedulePreview();
    });
