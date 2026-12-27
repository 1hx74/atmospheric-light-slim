/* Web Serial transport: remembered port, port picker, board commands; board settings panel. */
    // Board Settings via Web Serial
    const ledsInput = document.getElementById("cfg-leds");
    const autoOtaCheckbox = document.getElementById("cfg-auto-ota");
    const ditherCheckbox = document.getElementById("cfg-dither");
    // null — ещё не читали плату; false — старая прошивка без DITHER=
    let ditherSupported = null;
    const CFG_GET_RE = /^CFG LEDS=(\d+) AUTO_OTA=([01])(?: DITHER=([01]))?(?: VER=(\S+))?(?: MAT=([\d-]+) QR=(\S+))?$/;
    const CFG_OK_RE = /^CFG OK LEDS=(\d+) AUTO_OTA=([01])(?: DITHER=([01]))? REBOOT=([01])(?: MAT=([\d-]+) QR=(\S+))?$/;

    function applyDitherFromGet(m) {
      if (m[3] === "0" || m[3] === "1") {
        ditherSupported = true;
        ditherCheckbox.checked = m[3] === "1";
        ditherCheckbox.disabled = false;
      } else {
        ditherSupported = false;
        ditherCheckbox.checked = true;
        ditherCheckbox.disabled = true;
      }
    }
    // Суффикс статуса про дизеринг; пустой, если прошивка не сообщила DITHER=
    function ditherStatusSuffix(flag, lang) {
      if (flag !== "0" && flag !== "1") return "";
      const on = flag === "1";
      return lang === "ru"
        ? ", дизеринг " + (on ? "вкл" : "выкл")
        : ", dithering " + (on ? "on" : "off");
    }
    const saveBtn = document.getElementById("cfg-save-btn");
    const readBtn = document.getElementById("cfg-read-btn");
    const cfgStatus = document.getElementById("cfg-status");
    let cfgStatusState = { kind: "", ru: "Подключите плату по USB и выберите действие.", en: "Connect the board via USB and choose an action." };

    function renderCfgStatus() {
      cfgStatus.textContent = lang === "ru" ? cfgStatusState.ru : cfgStatusState.en;
      cfgStatus.className = "cfg-status" + (cfgStatusState.kind ? " " + cfgStatusState.kind : "");
    }

    function setCfgStatus(kind, ru, en, silent = false) {
      cfgStatusState = { kind, ru, en };
      renderCfgStatus();
      if (kind === "err" && !silent) playWinErrorSound();
    }

    document.querySelectorAll(".preset-btn").forEach(btn => {
      btn.addEventListener("click", () => {
        ledsInput.value = btn.getAttribute("data-leds");
      });
    });

    const hasWebSerial = !!(navigator && navigator.serial && typeof navigator.serial.requestPort === "function");
    const flashBrowserNote = document.getElementById("flash-browser-note");
    function renderFlashBrowserNote() {
      if (!flashBrowserNote) return;
      if (hasWebSerial) {
        flashBrowserNote.classList.add("hidden");
        flashBrowserNote.textContent = "";
      } else {
        flashBrowserNote.classList.remove("hidden");
        flashBrowserNote.textContent = lang === "ru"
          ? "Откройте страницу в Chrome или Edge на компьютере — в данном браузере прошивка недоступна."
          : "Open this page in desktop Chrome or Edge — flashing is unavailable in this browser.";
      }
    }
    renderFlashBrowserNote();
    if (!hasWebSerial) {
      saveBtn.disabled = true;
      readBtn.disabled = true;
      setCfgStatus(
        "err",
        "Web Serial недоступен в этом браузере. Откройте страницу в Chrome или Edge на компьютере.",
        "Web Serial is unavailable in this browser. Open this page in desktop Chrome or Edge.",
        true
      );
    } else {
      renderCfgStatus();
    }

    // Re-render status lines & pairing readout on language switch
    const origApplyLang = applyLang;
    applyLang = function () {
      origApplyLang();
      renderCfgStatus();
      renderMatterStatus();
      renderPairingBox();
      renderBoardStatus();
      renderFlashDevice();
      renderFlashInfo();
      renderFlashBrowserNote();
      flRenderLog();
      flStage.textContent = lang === "ru" ? flStageState.ru : flStageState.en;
    };
    renderPairingBox();
    if (!hasWebSerial) {
      pairingCode.disabled = true;
      matterRefreshBtn.disabled = true;
    }

    // Remembers the board's serial port so the picker is shown only once
    let rememberedPort = null;
    if (hasWebSerial) {
      try {
        navigator.serial.addEventListener("disconnect", e => {
          if (e.target === rememberedPort || e.port === rememberedPort) rememberedPort = null;
        });
      } catch (_) {}
    }

    async function findAuthorizedPort() {
      if (rememberedPort) return rememberedPort;
      try {
        const ports = await navigator.serial.getPorts();
        if (!ports.length) return null;
        if (ports.length === 1) return ports[0];
        const esp = ports.find(p => {
          try { return p.getInfo().usbVendorId === 0x303A; } catch (_) { return false; }
        });
        return esp || ports[0];
      } catch (_) {
        return null;
      }
    }

    // Resolves to the chosen port, null if the user cancelled the picker
    async function askUserPort() {
      try {
        return await navigator.serial.requestPort();
      } catch (e) {
        if (e && e.name === "NotFoundError") {
          setCfgStatus("", "Выбор порта отменён.", "Port selection cancelled.");
          return null;
        }
        throw e;
      }
    }

    async function sendBoardCommand(cmd, matchRe) {
      const candidate = await findAuthorizedPort();
      if (candidate) {
        let res = null;
        try { res = await talkToPort(candidate, cmd, matchRe); } catch (_) { res = null; }
        // success or the board itself rejected the command: keep this port
        if (res && (res.match || res.err === "board")) {
          rememberedPort = candidate;
          return res;
        }
        // remembered/authorized port failed (unplugged, wrong port, no reply): forget and ask again
        rememberedPort = null;
      }
      const chosen = await askUserPort();
      if (!chosen) return null;
      const res = await talkToPort(chosen, cmd, matchRe);
      if (res && (res.match || res.err === "board")) rememberedPort = chosen;
      return res;
    }

    async function talkToPort(port, cmd, matchRe) {
      let reader = null;
      let writer = null;
      let timer = null;
      let retry = null;

      try {
        await port.open({ baudRate: 115200 });
        // DTR=1: HWCDC sees an open terminal; RTS=0: never pull EN (no reset)
        await port.setSignals({ dataTerminalReady: true, requestToSend: false }).catch(() => {});
        await new Promise(r => setTimeout(r, 150));

        const encoder = new TextEncoder();
        const send = async () => {
          const w = port.writable.getWriter();
          try { await w.write(encoder.encode("\n" + cmd + "\n")); } finally { w.releaseLock(); }
        };
        await send();

        reader = port.readable.getReader();
        const decoder = new TextDecoder();
        let buffer = "";
        let timedOut = false;

        // board may have rebooted on port open (~1 s): resend once
        retry = setTimeout(() => { send().catch(() => {}); }, 1200);
        timer = setTimeout(() => {
          timedOut = true;
          clearTimeout(retry);
          if (reader) reader.cancel().catch(() => {});
        }, 4500);

        while (true) {
          const { value, done } = await reader.read();
          if (done) break;
          if (value) {
            buffer += decoder.decode(value, { stream: true });
            const lines = buffer.split(/\r?\n/);
            buffer = lines.pop() || "";
            for (const line of lines) {
              const trimmed = line.trim();
              if (trimmed === "CFG ERR" || trimmed.startsWith("CFG ERR ")) {
                return { err: "board" };
              }
              const m = trimmed.match(matchRe);
              if (m) {
                return { match: m };
              }
            }
          }
        }

        if (timedOut) {
          return { err: "timeout" };
        }
        return { err: "closed" };
      } finally {
        if (timer) clearTimeout(timer);
        if (retry) clearTimeout(retry);
        if (writer) {
          try { writer.releaseLock(); } catch (_) {}
        }
        if (reader) {
          try { await reader.cancel(); } catch (_) {}
          try { reader.releaseLock(); } catch (_) {}
        }
        if (port) {
          try { await port.close(); } catch (_) {}
        }
      }
    }

    function setCfgBusy(busy) {
      saveBtn.disabled = busy || !hasWebSerial;
      readBtn.disabled = busy || !hasWebSerial;
      matterRefreshBtn.disabled = busy || matterBusy || !hasWebSerial;
      if (!currentManualCode) pairingCode.disabled = busy || matterBusy || !hasWebSerial;
    }

    function setMatterBusy(busy) {
      matterBusy = busy;
      pairingCode.disabled = busy || !hasWebSerial;
      matterRefreshBtn.disabled = busy || !hasWebSerial;
      saveBtn.disabled = busy || !hasWebSerial;
      readBtn.disabled = busy || !hasWebSerial;
      renderPairingBox();
    }

    function handleSerialError(e) {
      const name = (e && e.name) || "";
      const msg = (e && e.message) || "";
      if (name === "NetworkError" || name === "InvalidStateError" || /busy|open|in use|locked/i.test(msg)) {
        setCfgStatus(
          "err",
          "Порт занят. Закройте Serial Monitor или другую вкладку с платой и попробуйте снова.",
          "Port is busy. Close Serial Monitor or another tab using the board and try again."
        );
      } else {
        setCfgStatus(
          "err",
          "Ошибка USB: " + (msg || name || "нет связи"),
          "USB error: " + (msg || name || "connection failed")
        );
      }
    }

    readBtn.addEventListener("click", async () => {
      if (!hasWebSerial) return;
      setCfgBusy(true);
      setCfgStatus("", "Чтение настроек с платы...", "Reading settings from board...");
      try {
        const res = await sendBoardCommand("CFG GET", CFG_GET_RE);
        if (!res) return;
        if (res.match) {
          const n = parseInt(res.match[1], 10);
          const autoOta = res.match[2] === "1";
          const ver = res.match[4] || "";
          const mat = res.match[5] || "";
          const qr = res.match[6] || "";
          ledsInput.value = String(n);
          autoOtaCheckbox.checked = autoOta;
          applyDitherFromGet(res.match);
          if (mat && qr) {
            setMatterCode(mat, qr);
            setMatterStatus("", "", "");
          }
          markBoardResponding(ver, rememberedPort);
          const verSuffix = ver ? " · v" + ver : "";
          setCfgStatus(
            "ok",
            "Прочитано: " + n + " диодов, автообновление " + (autoOta ? "вкл" : "выкл") + ditherStatusSuffix(res.match[3], "ru") + verSuffix,
            "Read: " + n + " LEDs, auto-OTA " + (autoOta ? "on" : "off") + ditherStatusSuffix(res.match[3], "en") + verSuffix
          );
        } else if (res.err === "timeout") {
          markBoardNoFirmware(rememberedPort);
          setCfgStatus(
            "err",
            "Плата не ответила за 5 с. Убедитесь, что прошита свежая версия прошивки.",
            "Board did not reply within 5 s. Make sure the latest firmware is flashed."
          );
        } else {
          setCfgStatus("err", "Не удалось прочитать ответ платы.", "Failed to read board response.");
        }
      } catch (e) {
        handleSerialError(e);
      } finally {
        setCfgBusy(false);
      }
    });

    saveBtn.addEventListener("click", async () => {
      if (!hasWebSerial) return;
      const n = parseInt(ledsInput.value, 10);
      if (!Number.isFinite(n) || n < 10 || n > 300) {
        setCfgStatus("err", "Введите число диодов от 10 до 300.", "Enter an LED count between 10 and 300.");
        ledsInput.focus();
        return;
      }
      const autoVal = autoOtaCheckbox.checked ? 1 : 0;
      setCfgBusy(true);
      setCfgStatus("", "Сохранение настроек на плату...", "Saving settings to board...");
      try {
        const sendDither = ditherSupported !== false;
        let res = await sendBoardCommand(
          "CFG SET LEDS=" + n + " AUTO_OTA=" + autoVal + (sendDither ? " DITHER=" + (ditherCheckbox.checked ? 1 : 0) : ""),
          CFG_OK_RE
        );
        // старая прошивка отвергает неизвестный DITHER=: повторяем без него
        if (sendDither && ditherSupported === null && res && res.err === "board") {
          ditherSupported = false;
          ditherCheckbox.checked = true;
          ditherCheckbox.disabled = true;
          res = await sendBoardCommand(
            "CFG SET LEDS=" + n + " AUTO_OTA=" + autoVal,
            CFG_OK_RE
          );
        }
        if (!res) return;
        if (res.match) {
          const savedN = parseInt(res.match[1], 10);
          const savedAuto = res.match[2] === "1";
          const rebooted = res.match[4] === "1";
          const mat = res.match[5] || "";
          const qr = res.match[6] || "";
          if (res.match[3] === "0" || res.match[3] === "1") {
            ditherSupported = true;
            ditherCheckbox.checked = res.match[3] === "1";
            ditherCheckbox.disabled = false;
          }
          if (mat && qr) {
            setMatterCode(mat, qr);
            setMatterStatus("", "", "");
          }
          markBoardResponding(null, rebooted ? null : rememberedPort);
          if (rebooted) rememberedPort = null;
          setCfgStatus(
            "ok",
            "Сохранено: " + savedN + " диодов, автообновление " + (savedAuto ? "вкл" : "выкл") + ditherStatusSuffix(res.match[3], "ru") + (rebooted ? " (плата перезагружается)" : ""),
            "Saved: " + savedN + " LEDs, auto-OTA " + (savedAuto ? "on" : "off") + ditherStatusSuffix(res.match[3], "en") + (rebooted ? " (board rebooting)" : "")
          );
        } else if (res.err === "timeout") {
          setCfgStatus(
            "err",
            "Плата не ответила за 5 с. Убедитесь, что прошита свежая версия прошивки.",
            "Board did not reply within 5 s. Make sure the latest firmware is flashed."
          );
        } else {
          setCfgStatus("err", "Плата отклонила настройки.", "Board rejected the settings.");
        }
      } catch (e) {
        handleSerialError(e);
      } finally {
        setCfgBusy(false);
      }
    });

    async function readMatterFromBoard() {
      if (!hasWebSerial || matterBusy) return;
      tipHide();
      setMatterBusy(true);
      setMatterStatus("", "Чтение кода Matter с платы...", "Reading Matter code from board...");
      try {
        const res = await sendBoardCommand(
          "CFG GET",
          CFG_GET_RE
        );
        if (!res) {
          setMatterStatus("", "", "");
          return;
        }
        if (res.match) {
          const n = parseInt(res.match[1], 10);
          const autoOta = res.match[2] === "1";
          const mat = res.match[5] || "";
          const qr = res.match[6] || "";
          ledsInput.value = String(n);
          autoOtaCheckbox.checked = autoOta;
          applyDitherFromGet(res.match);
          markBoardResponding(res.match[4] || "", rememberedPort);
          if (mat && qr) {
            setMatterCode(mat, qr);
            setMatterStatus("", "", "");
          } else {
            setMatterStatus(
              "err",
              "Прошивка на плате не поддерживает уникальные коды. Обновите прошивку.",
              "Board firmware does not support unique codes. Please update firmware."
            );
          }
        } else if (res.err === "timeout") {
          markBoardNoFirmware(rememberedPort);
          setMatterStatus(
            "err",
            "Плата не ответила. Проверьте USB и нажмите «Считать» ещё раз.",
            "Board did not reply. Check USB and click Read again."
          );
        } else {
          setMatterStatus("err", "Не удалось считать код с платы.", "Failed to read code from board.");
        }
      } catch (e) {
        const name = (e && e.name) || "";
        const msg = (e && e.message) || "";
        if (name === "NetworkError" || name === "InvalidStateError" || /busy|open|in use|locked/i.test(msg)) {
          setMatterStatus(
            "err",
            "Порт занят. Закройте Serial Monitor или другую вкладку с платой.",
            "Port is busy. Close Serial Monitor or another tab using the board."
          );
        } else {
          setMatterStatus("err", "Ошибка USB: " + (msg || name || "нет связи"), "USB error: " + (msg || name || "connection failed"));
        }
      } finally {
        setMatterBusy(false);
      }
    }

    pairingCode.addEventListener("click", e => {
      if (!currentManualCode) {
        readMatterFromBoard();
      } else {
        copyFromDigits(pairingCode, e);
      }
    });

    matterRefreshBtn.addEventListener("click", async () => {
      if (!hasWebSerial || matterBusy) return;
      tipHide();
      setMatterBusy(true);
      setMatterStatus("", "Создание нового кода Matter...", "Generating new Matter code...");
      try {
        const res = await sendBoardCommand(
          "CFG MAT_NEW",
          /^CFG MAT=([\d-]+) QR=(\S+)(?: REBOOT=([01]))?$/
        );
        if (!res) {
          setMatterStatus("", "", "");
          return;
        }
        if (res.match) {
          const mat = res.match[1];
          const qr = res.match[2];
          setMatterCode(mat, qr);
          markBoardResponding(null, null);
          rememberedPort = null; // board reboots after MAT_NEW
          setMatterStatus(
            "ok",
            "Создан новый код, плата перезагружается.",
            "New code generated, board is rebooting."
          );
        } else if (res.err === "timeout") {
          setMatterStatus(
            "err",
            "Плата не ответила. Убедитесь, что прошита свежая версия прошивки.",
            "Board did not reply. Make sure the latest firmware is flashed."
          );
        } else {
          setMatterStatus("err", "Не удалось создать новый код.", "Failed to generate a new code.");
        }
      } catch (e) {
        const name = (e && e.name) || "";
        const msg = (e && e.message) || "";
        if (name === "NetworkError" || name === "InvalidStateError" || /busy|open|in use|locked/i.test(msg)) {
          setMatterStatus(
            "err",
            "Порт занят. Закройте Serial Monitor или другую вкладку с платой.",
            "Port is busy. Close Serial Monitor or another tab using the board."
          );
        } else {
          setMatterStatus("err", "Ошибка USB: " + (msg || name || "нет связи"), "USB error: " + (msg || name || "connection failed"));
        }
      } finally {
        setMatterBusy(false);
      }
    });

