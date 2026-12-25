/* Presets model: lists, defaults, Neo palettes (built-in + custom), serialization, swatch colors, Alice slot tables. */
    const PS_NAMES = ["Firefly", "Bulbs", "Wave", "Vintage", "Neo", "Aurora"];
    const PS_LISTS = ["MAIN", "NY", "HW", "FAV"];
    const PS_DEFAULTS = {
      MAIN: [[0, 512], [1, 512], [2, 512], [3, 512], [4, 512], [5, 512]],
      NY: [[3, 512], [1, 323], [5, 870], [5, 512], [2, 128]],
      HW: [[5, 1023], [2, 771], [5, 395], [1, 753], [2, 128]],
      FAV: []
    };
    const PS_NEO_PAIRS = [
      [[255, 0, 0], [0, 60, 255]], [[255, 60, 0], [50, 0, 255]], [[255, 60, 0], [140, 0, 255]],
      [[255, 25, 0], [0, 200, 255]], [[255, 25, 0], [0, 255, 60]], [[255, 0, 60], [0, 200, 255]],
      [[255, 0, 60], [90, 255, 0]], [[255, 0, 140], [0, 60, 255]], [[140, 0, 255], [90, 255, 0]],
      [[0, 60, 255], [90, 255, 0]]
    ];
    const PS_AURORA = [
      [0, "Мороз", "Frost", [0, 150, 255]], [100, "Зима", "Winter", [0, 70, 255]],
      [240, "Сияние", "Aurora", [0, 200, 90]], [285, "Синий", "Blue", [0, 60, 255]],
      [330, "Сумерки", "Dusk", [60, 0, 255]], [395, "Слива", "Plum", [160, 0, 110]],
      [455, "Роза", "Rose", [230, 0, 50]], [512, "Медь", "Copper", [220, 28, 0]],
      [620, "Закат", "Sunset", [255, 50, 0]], [740, "Янтарь", "Amber", [255, 85, 0]],
      [870, "Золото", "Gold", [255, 105, 0]], [1023, "Лава", "Lava", [255, 40, 0]]
    ];
    const PS_HUES = [["Красный", "Red"], ["Жёлтый", "Yellow"], ["Зелёный", "Green"], ["Голубой", "Cyan"], ["Синий", "Blue"], ["Пурпурный", "Magenta"]];
    const PS_SATS = [[100, "макс. насыщенность", "max saturation"], [50, "средняя насыщенность", "medium saturation"], [20, "мин. насыщенность", "min saturation"]];

    const psLists = {};
    const psDirty = { MAIN: false, NY: false, HW: false, FAV: false, NEOPAIRS: false };
    const PS_NEO_MAX_CUSTOM = 6;
    let psCustomPairs = [];      // custom Neo pairs: [[[r,g,b],[r,g,b]], ...], indices 10..15 in masks
    for (const k of PS_LISTS) psLists[k] = PS_DEFAULTS[k].map(([e, v]) => ({ e, v, m: 0 }));
    const PS_EDITABLE = ["NY", "HW", "FAV"];
    const psRu = () => lang === "ru";

    // ---- preset helpers ----
    // Aurora with m === 1 carries its own triad p.c = [[r,g,b] x3] (main, edge, core)
    const psAuroraCustom = p => p.e === 5 && (p.m || 0) === 1 && Array.isArray(p.c);
    const psClone = p => { const q = { e: p.e, v: p.v, m: p.m || 0 }; if (psAuroraCustom(p)) q.c = p.c.map(c => c.slice()); return q; };
    const psKey = p => p.e + ":" + p.v + ":" + (p.m || 0) + (psAuroraCustom(p) ? ":" + p.c.map(psRgbToHex).join("-") : "");
    const psSame = (a, b) => psKey(a) === psKey(b);
    function psEncode(p) {
      let s = p.e + ":" + p.v + (p.m ? ":" + p.m.toString(16).toUpperCase() : "");
      if (psAuroraCustom(p)) s += ":" + p.c.map(psRgbToHex).join("-");
      return s;
    }
    function psParseList(str) {
      const out = [];
      if (!str) return out;
      for (const part of str.split(",")) {
        const f = part.trim().split(":");
        if (f.length < 2 || f.length > 4) return null;
        const e = Number(f[0]), v = Number(f[1]);
        const m = f.length >= 3 ? parseInt(f[2], 16) : 0;
        if (!Number.isInteger(e) || !Number.isInteger(v) || e < 0 || e > 5 || v < 0 || v > 1023 || !(m >= 0 && m <= 0xFFFF)) return null;
        const p = { e, v, m };
        if (f.length === 4) {
          const cm = f[3].match(/^([0-9A-F]{6})-([0-9A-F]{6})-([0-9A-F]{6})$/i);
          if (e !== 5 || m !== 1 || !cm) return null;
          p.c = [cm[1], cm[2], cm[3]].map(h => { const n = parseInt(h, 16); return [(n >> 16) & 255, (n >> 8) & 255, n & 255]; });
        } else if (e === 5 && m === 1) return null;
        out.push(p);
      }
      return out.length > 24 ? null : out;
    }
    function psFavIndex(p) { return psLists.FAV.findIndex(f => psSame(f, p)); }
    function psMap(x, a, b, c, d) { return Math.trunc((x - a) * (d - c) / (b - a) + c); }
    function psHsv(h, s, v) { // h 0..255, s/v 0..1
      const hh = h / 255 * 6, i = Math.floor(hh), f = hh - i;
      const p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
      const rgb = [[v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q]][i % 6];
      return "rgb(" + rgb.map(x => Math.round(x * 255)).join(",") + ")";
    }
    function psRgb(c) { return "rgb(" + c[0] + "," + c[1] + "," + c[2] + ")"; }
    function psAuroraAt(v) {
      let best = PS_AURORA[0];
      for (const a of PS_AURORA) if (Math.abs(a[0] - v) < Math.abs(best[0] - v)) best = a;
      return best;
    }
    // Swatch color of a preset (null = no color)
    function psSwatchColor(p) {
      if (p.e === 2) return psHsv(psMap(p.v, 0, 1023, 0, 255), 1, 1);
      if (p.e === 5) return psRgb(psAuroraAt(p.v)[3]);
      return null;
    }
    // ---- Neo pairs (10 built-in + up to 6 custom) ----
    function psNeoPairsAll() { return PS_NEO_PAIRS.concat(psCustomPairs); }
    function psNeoAllMask() { return (1 << psNeoPairsAll().length) - 1; }
    // number of pairs a mask enables (0 = all; bits of removed pairs are ignored)
    function psNeoActiveCount(m) {
      const total = psNeoPairsAll().length;
      const mask = (m || 0) & psNeoAllMask();
      if (!mask) return total;
      let n = 0;
      for (let i = 0; i < total; i++) if ((mask >> i) & 1) n++;
      return n;
    }
    function psPairsWord(n) {
      if (!psRu()) return n === 1 ? "pair" : "pairs";
      const a = n % 10, b = n % 100;
      if (a === 1 && b !== 11) return "пара";
      if (a >= 2 && a <= 4 && (b < 12 || b > 14)) return "пары";
      return "пар";
    }
    // Built-in Aurora triads from Aurora.h tris[]: [at, main, edge, core]
    const PS_AURORA_TRIS = [
      [0,    [0, 150, 255], [0, 70, 220],  [0, 200, 255]],
      [100,  [0, 70, 255],  [0, 15, 200],  [0, 130, 255]],
      [240,  [0, 200, 90],  [0, 120, 110], [20, 255, 120]],
      [285,  [0, 60, 255],  [0, 20, 190],  [0, 110, 255]],
      [330,  [60, 0, 255],  [25, 0, 190],  [100, 0, 255]],
      [395,  [160, 0, 110], [100, 0, 85],  [210, 0, 120]],
      [455,  [230, 0, 50],  [150, 0, 35],  [255, 10, 35]],
      [512,  [220, 28, 0],  [140, 8, 0],   [255, 45, 0]],
      [620,  [255, 50, 0],  [150, 0, 60],  [255, 30, 90]],
      [740,  [255, 85, 0],  [110, 0, 70],  [255, 110, 0]],
      [870,  [255, 105, 0], [160, 50, 0],  [255, 115, 0]],
      [1023, [255, 40, 0],  [180, 5, 0],   [255, 75, 0]]
    ];
    // Main triad for a palette position, same RGB interpolation as Aurora::palette()
    function psAuroraTriad(v) {
      const T = PS_AURORA_TRIS;
      let j = 0;
      while (j < T.length - 2 && v > T[j + 1][0]) j++;
      const a = T[j], b = T[j + 1];
      const f = Math.min(1, Math.max(0, (v - a[0]) / (b[0] - a[0])));
      return [1, 2, 3].map(k => a[k].map((x, ch) => Math.round(x + (b[k][ch] - x) * f)));
    }
    // The 3 colors an Aurora preset shows: its own triad or the built-in palette at value
    function psAuroraColors(p) { return psAuroraCustom(p) ? p.c.map(c => c.slice()) : psAuroraTriad(p.v); }
    // Index of the built-in palette a preset uses exactly, -1 for custom or in-between values
    function psAuroraBuiltinIndex(p) {
      if (p.e !== 5 || (p.m || 0) !== 0) return -1;
      return PS_AURORA_TRIS.findIndex(t => t[0] === p.v);
    }
    // List row text: "Vintage" | "Neo · N пар" | "Aurora" | "<Name> · <value>"
    function psRowText(p) {
      const name = PS_NAMES[p.e];
      if (p.e === 3 || p.e === 5) return name;
      if (p.e === 4) { const n = psNeoActiveCount(p.m); return name + " · " + n + " " + psPairsWord(n); }
      return name + " · " + p.v;
    }
    function psHexToRgb(h) { const n = parseInt(h.slice(1), 16); return [(n >> 16) & 255, (n >> 8) & 255, n & 255]; }
    function psRgbToHex(c) { return c.map(x => x.toString(16).toUpperCase().padStart(2, "0")).join(""); }
    function psEncodeNeoPairs() { return psCustomPairs.map(p => psRgbToHex(p[0]) + "-" + psRgbToHex(p[1])).join(","); }
    function psParseNeoPairs(str) {
      str = (str || "").trim();
      if (!str) return [];
      const out = [];
      for (const part of str.split(",")) {
        const m = part.trim().match(/^([0-9A-F]{6})-([0-9A-F]{6})$/i);
        if (!m) return null;
        const rgb = h => { const n = parseInt(h, 16); return [(n >> 16) & 255, (n >> 8) & 255, n & 255]; };
        out.push([rgb(m[1]), rgb(m[2])]);
      }
      return out.length > PS_NEO_MAX_CUSTOM ? null : out;
    }
    // Remove bit number 'bit' from a mask, shifting higher bits down (a custom pair was deleted)
    function psDropMaskBit(m, bit) {
      if (!m) return 0;
      const low = m & ((1 << bit) - 1);
      const high = (m >> (bit + 1)) << bit;
      const res = (low | high) & psNeoAllMask();
      return res === psNeoAllMask() ? 0 : res;
    }
    function psPaintSwatch(el, p) {
      const color = psSwatchColor(p);
      el.classList.toggle("none", !color);
      el.style.background = color || "";
    }

