/* Bootstrap: composition root — wires language switching to every controller. */
    const psPrevApplyLang = applyLang;
    applyLang = function () {
      psPrevApplyLang();
      psRenderStatus();
      psRenderLive();
      psRenderSync();
      psRenderConfirm();
      psRebuildNeoPairs();
      if (psIsOpen()) { psRenderList(); psRenderTuner(); }
    };

    // Public namespace shared by all modules (handy for debugging from the console)
    window.ALS = {
      i18n: { get lang() { return lang; }, apply: applyLang },
      utils: { writeClipboard, playWinErrorSound, confirm: psConfirm, confirmClose: psConfirmClose },
      serial: { hasWebSerial, findAuthorizedPort, askUserPort, sendBoardCommand },
      barcode: { renderCode128Svg, open: openBarcodeWin, close: closeBarcodeWin },
      flasher: { open: openFlashModal, loadManifest: loadFlashManifest },
      presetsModel: { lists: psLists, dirty: psDirty, customNeoPairs: () => psCustomPairs, encode: psEncode, parseList: psParseList },
      presetsUi: { open: psOpen, close: psClose, isOpen: psIsOpen }
    };
