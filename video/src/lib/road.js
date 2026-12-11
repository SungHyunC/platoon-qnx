/* road.js: one recorded run seen from above, drawn as a function of scene time.
 *
 * PLQ.road(host, D, opt) builds the picture once and returns {render(u), clock, ...};
 * render(u) draws the frame for u seconds into the scene and returns where things
 * are on screen. Everything comes from D, the run's logs as exported by
 * tools/export_data.py: positions, speeds and gaps (100 Hz, linear between rows), what
 * drives each follower, the supervisor's brake override, every beacon from the truck
 * ahead (send time and fate), the true safe distance, the events. Nothing depends on
 * the previous frame, so any frame can be drawn on its own.
 */
var PLQ = (function () {
  "use strict";
  var NS = "http://www.w3.org/2000/svg";
  var MODE = {
    CACC: "#257de0", ACC: "#f47230", FALLBACK: "#00b894", EMERGENCY: "#f2a600",
    "dead-man": "#ee7fac", "no log": "#b9bec5", LEAD: "#c9ced4"
  };
  var INK = "#15171a", INK2 = "#55595f", RULE = "#c4bfb4", GRID = "#e2ded5", RED = "#b81d33", CARD = "#fbfaf7";
  var GREYS = ["#15171a", "#6b6f75", "#a8a49b"], LABEL_GREYS = ["#15171a", "#55595f", "#6f6b62"];
  var ASPHALT = "#2b2f35";

  function el(tag, attrs, parent) {
    var e = document.createElementNS(NS, tag);
    for (var k in attrs) e.setAttribute(k, attrs[k]);
    if (parent) parent.appendChild(e);
    return e;
  }
  function txt(attrs, s, parent) {
    var e = el("text", attrs, parent);
    e.textContent = s;
    return e;
  }
  function show(e, on) { e.setAttribute("display", on ? "inline" : "none"); }
  /* a full-frame layer: a div (for the scene to move, blur or fade) holding one svg */
  function layer(host, cls) {
    var d = document.createElement("div");
    d.className = "plq-layer " + cls;
    d.style.cssText = "position:absolute;left:0;top:0;width:1920px;height:1080px;";
    host.appendChild(d);
    var s = el("svg", { width: 1920, height: 1080, viewBox: "0 0 1920 1080" });
    s.style.cssText = "position:absolute;left:0;top:0;overflow:visible";
    d.appendChild(s);
    return { div: d, svg: s };
  }

  /* scene time u <-> scenario time t, with slowed stretches [[a, b, speed], ...] */
  function clock(t0, slow) {
    var segs = [], t = t0, u = 0;
    (slow || []).forEach(function (s) {
      if (s[0] > t) { segs.push({ u0: u, t0: t, t1: s[0], s: 1 }); u += s[0] - t; t = s[0]; }
      segs.push({ u0: u, t0: s[0], t1: s[1], s: s[2] }); u += (s[1] - s[0]) / s[2]; t = s[1];
    });
    segs.push({ u0: u, t0: t, t1: Infinity, s: 1 });
    function seg(u) {
      for (var k = segs.length - 1; k > 0; k--) if (u >= segs[k].u0) return segs[k];
      return segs[0];
    }
    return {
      t: function (u) { var g = seg(u); return g.t0 + (u - g.u0) * g.s; },
      speed: function (u) { return seg(u).s; },
      u: function (t) {
        for (var k = 0; k < segs.length; k++) {
          var g = segs[k];
          if (t <= g.t1) return g.u0 + Math.max(0, t - g.t0) / g.s;
        }
        return 0;
      }
    };
  }
  /* "t = 35.40 s", with more digits while slowed down; and "replay 25x slower" */
  function clockText(t, speed) {
    var d = speed >= 1 ? 2 : speed >= 0.1 ? 3 : 4;
    return "t = " + t.toFixed(d) + " s";
  }
  function slowText(speed) {
    return speed < 0.999 ? "replay " + Math.round(1 / speed) + "× slower" : "";
  }

  function finder(T) {
    return function (t) {
      var lo = 0, hi = T.length - 1;
      if (t <= T[0]) return [0, 0];
      if (t >= T[hi]) return [hi, 0];
      while (hi - lo > 1) { var m = (lo + hi) >> 1; if (T[m] <= t) lo = m; else hi = m; }
      return [lo, (t - T[lo]) / (T[hi] - T[lo])];
    };
  }
  function lerp(a, k) {
    var i = Math.min(k[0], a.length - 1);
    return i + 1 < a.length ? a[i] + (a[i + 1] - a[i]) * k[1] : a[i];
  }
  function step(chg, t) {
    var v = chg[0][1];
    for (var j = 1; j < chg.length && chg[j][0] <= t; j++) v = chg[j][1];
    return v;
  }
  function inside(iv, t) {
    for (var j = 0; j < (iv || []).length; j++) if (t >= iv[j][0] && t < iv[j][1]) return true;
    return false;
  }
  function firstAfter(a, x) { // first index with a[i] > x
    var lo = 0, hi = a.length;
    while (lo < hi) { var m = (lo + hi) >> 1; if (a[m] > x) hi = m; else lo = m + 1; }
    return lo;
  }
  function modeName(m) { return m === "dead-man" ? "DEAD-MAN" : m === "no log" ? "NO LOG" : m; }
  function quad(x0, y0, x1, y1, x2, y2, p) {
    var a = (1 - p) * (1 - p), b = 2 * (1 - p) * p, c = p * p;
    return [a * x0 + b * x1 + c * x2, a * y0 + b * y1 + c * y2];
  }

  /* the repository's own event texts (host/platoon/replay.py), shortened to fit */
  var CALLOUT = {
    mode_ACC: "beacons stale → radar only (ACC)",
    mode_CACC: "beacons fresh again → CACC",
    mode_FALLBACK: "controller silent → the supervisor drives",
    mode_EMERGENCY: "radar silent → emergency braking",
    deadman_gone: "process gone → the world brakes it",
    deadman_watchdog: "no command for 0.1 s → the world brakes it",
    ctrl_resume: "back under its own supervisor",
    collision: "COLLISION"
  };

  function road(host, D, opt) {
    var o = {
      xL: 96, xR: 1824, roadY: 340, roadH: 200, truckH: 76,
      chart: { x0: 196, x1: 1036, y0: 700, y1: 872 },
      strips: { x0: 1324, x1: 1784, y0: 730, gap: 54, h: 26 },
      bands: [], extent: null, callouts: {}, rows: {}, dur: {}, extra: [],
      gapLabels: true
    };
    for (var k in opt) o[k] = opt[k];
    var clk = clock(D.t0, D.slow);
    var N = D.rel.length, L = D.lengths, T = D.t, at = finder(T);
    var cy = o.roadY + o.roadH / 2, TH = o.truckH;

    /* one scale for the scene: the longest the platoon gets in it */
    var ext = o.extent;
    if (!ext) {
      ext = 0;
      for (var q = 0; q < T.length; q++) {
        if (T[q] < D.t0 || T[q] > D.t1) continue;
        ext = Math.max(ext, L[N - 1] - D.rel[N - 1][q]);
      }
    }
    var xlo = -(ext + 8), xhi = 10, pxm = (o.xR - o.xL) / (xhi - xlo);
    function X(m) { return o.xL + (m - xlo) * pxm; }

    var cam = document.createElement("div");
    cam.className = "plq-cam";
    cam.style.cssText = "position:absolute;left:0;top:0;width:1920px;height:1080px;";
    host.appendChild(cam);
    var Lroad = layer(cam, "plq-road"), Lobj = layer(cam, "plq-obj"),
        Lchart = layer(host, "plq-chart"), Lstrip = layer(host, "plq-strips");
    var gRoad = el("g", {}, Lroad.svg);
    var gZone = el("g", {}, Lobj.svg), gArc = el("g", {}, Lobj.svg), gTruck = el("g", {}, Lobj.svg),
        gLab = el("g", {}, Lobj.svg), gGap = el("g", {}, Lobj.svg),
        gLead = el("g", {}, Lobj.svg), gCall = el("g", {}, Lobj.svg);

    /* road: asphalt, edge lines, lane dashes fixed to the ground (they move with the lead) */
    el("rect", { x: -200, y: o.roadY, width: 2320, height: o.roadH, fill: ASPHALT }, gRoad);
    [o.roadY + 7, o.roadY + o.roadH - 10].forEach(function (y) {
      el("rect", { x: -200, y: y, width: 2320, height: 4, fill: "#ffcc00", "fill-opacity": 0.9 }, gRoad);
    });
    var period = 12, dashLen = 4, nd = Math.ceil((xhi - xlo) / period) + 3, dashes = [];
    [o.roadY + 22, o.roadY + o.roadH - 26].forEach(function (y) {
      for (var j = 0; j < nd; j++)
        dashes.push(el("rect", { x: 0, y: y, width: dashLen * pxm, height: 4,
                                  fill: "#ffffff", "fill-opacity": 0.7 }, gRoad));
    });

    /* per follower: safe-distance band (hatched), radio arc with beacon dots, gap bracket */
    var hid = "plq-hatch-" + D.name;
    var pat = el("pattern", { id: hid, width: 12, height: 12, patternUnits: "userSpaceOnUse",
                              patternTransform: "rotate(45)" }, el("defs", {}, Lobj.svg));
    el("rect", { x: 0, y: 0, width: 4, height: 12, fill: "#ffffff", "fill-opacity": 0.42 }, pat);
    var F = [];
    for (var i = 1; i < N; i++) {
      var f = { i: i };
      f.zone = el("rect", { y: cy - TH / 2 + 7, height: TH - 14 }, gZone);
      f.zoneEnd = el("line", { y1: cy - TH / 2 - 4, y2: cy + TH / 2 + 4, stroke: "#ffffff",
                               "stroke-width": 3, "stroke-dasharray": "6 4",
                               "stroke-opacity": 0.9 }, gZone);
      f.arc = el("path", { fill: "none", "stroke-width": 2, "stroke-linecap": "round" }, gArc);
      f.dots = []; f.lostDots = [];
      for (var j = 0; j < 6; j++) {
        f.dots.push(el("circle", { r: 6, fill: INK }, gArc));
        f.lostDots.push(el("circle", { r: 6, fill: "#ffffff", stroke: INK2, "stroke-width": 2 }, gArc));
      }
      f.br = el("path", { fill: "none", stroke: INK2, "stroke-width": 1.5 }, gGap);
      f.gapTxt = txt({ "text-anchor": "middle", "font-family": "IBM Plex Mono",
                       "font-weight": 500, "font-size": 28, fill: INK }, "", gGap);
      F.push(f);
    }

    /* trucks: cab and trailer in the colour of what drives them */
    var TR = [];
    for (var i2 = 0; i2 < N; i2++) {
      var tr = { i: i2 };
      tr.outline = el("rect", { fill: "none", stroke: RED, "stroke-width": 5, rx: 12 }, gTruck);
      tr.trailer = el("rect", { y: cy - TH / 2, height: TH, rx: 7 }, gTruck);
      tr.cab = el("rect", { y: cy - TH / 2 + 4, height: TH - 8, rx: 9 }, gTruck);
      tr.brakeA = el("rect", { y: cy - TH / 2 + 3, width: 7, height: 13, rx: 2, fill: "#ff3030" }, gTruck);
      tr.brakeB = el("rect", { y: cy + TH / 2 - 16, width: 7, height: 13, rx: 2, fill: "#ff3030" }, gTruck);
      tr.num = txt({ "font-family": "Roboto", "font-weight": 700, "font-size": 34,
                     "dominant-baseline": "central", y: cy + 1, class: "plq-num" },
                   i2 ? String(i2) : "L", gTruck);
      tr.spd = txt({ "font-family": "IBM Plex Mono", "font-weight": 700, "font-size": 22,
                     "text-anchor": "end", "dominant-baseline": "central", y: cy + 1,
                     class: "plq-spd" }, "", gTruck);
      tr.lab = txt({ "font-family": "Roboto", "font-weight": 700, "font-size": 22,
                     "letter-spacing": 1, "text-anchor": "middle", fill: INK,
                     y: o.roadY + o.roadH + 46 }, "", gLab);
      TR.push(tr);
    }

    /* callouts: the run's events (and the scene's own), each above its truck */
    var calls = [];
    (D.events || []).forEach(function (e) {
      var key = e[2], at_ = key + "@" + e[0], text;
      if (e[1] < 0 || e[1] >= N) return;
      text = at_ in o.callouts ? o.callouts[at_] : key in o.callouts ? o.callouts[key] : CALLOUT[key];
      if (!text) return;
      var u0 = clk.u(e[0]);
      calls.push({ tr: e[1], u0: u0, u1: u0 + (o.dur[at_] || o.dur[key] || (key === "collision" ? 30 : 3.4)),
                   text: text, red: key === "collision",
                   row: at_ in o.rows ? o.rows[at_] : key in o.rows ? o.rows[key] : e[1] % 2 });
    });
    (o.extra || []).forEach(function (c) {
      var u0 = c.u0 !== undefined ? c.u0 : clk.u(c.t);
      calls.push({ tr: c.tr, u0: u0, u1: c.u1 !== undefined ? c.u1 : u0 + (c.dur || 3.4),
                   text: c.text, red: !!c.red, row: c.row !== undefined ? c.row : c.tr % 2 });
    });
    calls.sort(function (a, b) { return a.u0 - b.u0; });
    calls.forEach(function (c, n) { // a newer callout on the same truck and row ends this one
      for (var m = n + 1; m < calls.length; m++)
        if (calls[m].tr === c.tr && calls[m].row === c.row && calls[m].u0 < c.u1) { c.u1 = calls[m].u0; break; }
      // a white halo, so another callout's leader line passes behind the text
      c.node = txt({ "font-family": "Roboto", "font-weight": c.red ? 700 : 500,
                     "font-size": c.red ? 36 : 28, "text-anchor": "middle", fill: c.red ? RED : INK,
                     stroke: "#e6e3dc", "stroke-width": 8, "stroke-linejoin": "round",
                     "paint-order": "stroke" }, c.text, gCall);
      c.lead = el("line", { stroke: c.red ? RED : INK2, "stroke-width": 1.5 }, gLead);
    });

    /* chart: gap to the truck ahead over scenario time; the past strong, the rest faint */
    var C = o.chart, tc0 = D.chart_t0, tc1 = D.t1, chartClip = null, cursor = null, endLabs = [], CY = null;
    function CX(tt) { return C.x0 + (tt - tc0) / (tc1 - tc0) * (C.x1 - C.x0); }
    var defs = el("defs", {}, Lchart.svg);
    if (C) {
      var gC = el("g", {}, Lchart.svg), gmax = 0;
      el("rect", { x: C.x0 - 100, y: C.y0 - 76, width: C.x1 - C.x0 + 136, height: C.y1 - C.y0 + 112,
                   fill: CARD }, gC);
      el("rect", { x: C.x0 - 100, y: C.y0 - 76, width: C.x1 - C.x0 + 136, height: 4, fill: INK }, gC);
      for (var i3 = 1; i3 < N; i3++) for (var q3 = 0; q3 < D.gap[i3].length; q3++)
        if (T[q3] >= tc0 && T[q3] <= tc1) gmax = Math.max(gmax, D.gap[i3][q3]);
      var stepY = gmax > 32 ? 10 : 5;
      gmax = Math.ceil(gmax * 1.06 / stepY) * stepY;
      CY = function (g) { return C.y1 - g / gmax * (C.y1 - C.y0); };
      o.bands.forEach(function (b) {
        el("rect", { x: CX(b.t0), width: CX(b.t1) - CX(b.t0), y: C.y0 - 8, height: C.y1 - C.y0 + 8,
                     fill: "#ece9e2" }, gC);
        if (b.label) txt({ x: CX(b.t0) + 6, y: C.y0 - 14, "font-family": "Roboto", "font-size": 17,
                           fill: INK2 }, b.label, gC);
      });
      for (var gy = 0; gy <= gmax + 1e-9; gy += stepY) {
        el("line", { x1: C.x0, x2: C.x1, y1: CY(gy), y2: CY(gy), stroke: gy ? GRID : RULE,
                     "stroke-width": gy ? 1 : 1.5 }, gC);
        txt({ x: C.x0 - 12, y: CY(gy), "text-anchor": "end", "dominant-baseline": "central",
              "font-family": "IBM Plex Mono", "font-size": 18, fill: INK2 }, String(gy), gC);
      }
      for (var tx = Math.ceil(tc0 / 5) * 5; tx <= tc1 + 1e-9; tx += 5)
        txt({ x: CX(tx), y: C.y1 + 26, "text-anchor": "middle", "font-family": "IBM Plex Mono",
              "font-size": 18, fill: INK2 }, tx + " s", gC);
      txt({ x: C.x0 - 76, y: C.y0 - 34, "font-family": "Roboto", "font-weight": 500,
            "font-size": 24, fill: INK2 }, "gap to the truck ahead, m", gC);
      el("line", { x1: C.x0, x2: C.x1, y1: CY(2), y2: CY(2), stroke: RED, "stroke-width": 1.5,
                   "stroke-dasharray": "6 5" }, gC);
      txt({ x: C.x0 + 8, y: CY(2) - 9, "font-family": "Roboto",
            "font-size": 19, fill: RED }, "2 m: the smallest gap allowed", gC);
      var cid = "plq-clip-" + D.name, cp = el("clipPath", { id: cid }, defs);
      chartClip = el("rect", { x: C.x0 - 4, y: C.y0 - 40, height: C.y1 - C.y0 + 44 }, cp);
      var faint = el("g", { opacity: 0.16 }, gC), strong = el("g", { "clip-path": "url(#" + cid + ")" }, gC);
      for (var i4 = 1; i4 < N; i4++) {
        var pts = [];
        for (var q4 = 0; q4 < D.gap[i4].length; q4 += 4) {
          if (T[q4] < tc0 - 0.01 || T[q4] > tc1) continue;
          pts.push(CX(T[q4]).toFixed(1) + "," + CY(Math.max(0, D.gap[i4][q4])).toFixed(1));
        }
        [faint, strong].forEach(function (g) {
          el("polyline", { points: pts.join(" "), fill: "none", stroke: GREYS[i4 - 1],
                           "stroke-width": 3, "stroke-linejoin": "round" }, g);
        });
      }
      cursor = el("line", { y1: C.y0 - 6, y2: C.y1, stroke: INK2, "stroke-width": 1.5 }, gC);
      for (var i5 = 1; i5 < N; i5++)
        endLabs.push(txt({ "font-family": "Roboto", "font-weight": 700, "font-size": 20,
                           fill: LABEL_GREYS[i5 - 1] }, "truck " + i5, gC));
    }

    /* strips: what drives each follower over the same time; the supervisor's braking
       as red marks above */
    var S = o.strips, stripClip = null, scursor = null;
    function SX(tt) { return S.x0 + (tt - tc0) / (tc1 - tc0) * (S.x1 - S.x0); }
    if (S) {
      var gS = el("g", {}, Lstrip.svg);
      el("rect", { x: S.x0 - 130, y: (C ? C.y0 : S.y0 + 14) - 76, width: S.x1 - S.x0 + 170,
                   height: (C ? C.y1 - C.y0 : 160) + 112, fill: CARD }, gS);
      el("rect", { x: S.x0 - 130, y: (C ? C.y0 : S.y0 + 14) - 76, width: S.x1 - S.x0 + 170, height: 4,
                   fill: INK }, gS);
      txt({ x: S.x0 - 106, y: C ? C.y0 - 34 : S.y0 - 30, "font-family": "Roboto",
            "font-weight": 500, "font-size": 24, fill: INK2 }, "what drives each follower", gS);
      var sid = "plq-sclip-" + D.name, cp2 = el("clipPath", { id: sid }, defs);
      stripClip = el("rect", { x: S.x0, y: S.y0 - 20, height: S.gap * (N - 1) + 20 }, cp2);
      o.bands.forEach(function (b) {
        el("rect", { x: SX(b.t0), width: SX(b.t1) - SX(b.t0), y: S.y0 - 16,
                     height: S.gap * (N - 2) + S.h + 22, fill: "#ece9e2" }, gS);
      });
      var sf = el("g", { opacity: 0.18 }, gS), ss = el("g", { "clip-path": "url(#" + sid + ")" }, gS);
      for (var i6 = 1; i6 < N; i6++) {
        var y = S.y0 + (i6 - 1) * S.gap;
        txt({ x: S.x0 - 14, y: y + S.h / 2, "text-anchor": "end", "dominant-baseline": "central",
              "font-family": "Roboto", "font-size": 20, fill: INK2 }, "truck " + i6, gS);
        var chg = D.mode[i6];
        for (var c6 = 0; c6 < chg.length; c6++) {
          var a6 = Math.max(chg[c6][0], tc0), b6 = c6 + 1 < chg.length ? chg[c6 + 1][0] : tc1;
          if (b6 <= tc0 || a6 >= tc1) continue;
          b6 = Math.min(b6, tc1);
          var m6 = chg[c6][1], w6 = SX(b6) - SX(a6);
          [sf, ss].forEach(function (g) {
            el("rect", { x: SX(a6), y: y, width: Math.max(w6, 1.2), height: S.h,
                         fill: MODE[m6] || MODE["no log"] }, g);
          });
          if (w6 > 64)
            txt({ x: SX(a6) + 8, y: y + S.h / 2 + 1, "dominant-baseline": "central",
                  "font-family": "Roboto", "font-weight": 700, "font-size": 15,
                  fill: m6 === "CACC" ? "#ffffff" : INK }, modeName(m6), ss);
        }
        (D.brake[i6] || []).forEach(function (iv) {
          if (iv[1] < tc0 || iv[0] > tc1) return;
          var a7 = SX(Math.max(iv[0], tc0)), b7 = SX(Math.min(iv[1], tc1));
          el("rect", { x: a7, y: y - 9, height: 6, width: Math.max(3, b7 - a7), fill: RED }, ss);
        });
      }
      for (var tx2 = Math.ceil(tc0 / 5) * 5; tx2 <= tc1 + 1e-9; tx2 += 5)
        txt({ x: SX(tx2), y: S.y0 + S.gap * (N - 2) + S.h + 24, "text-anchor": "middle",
              "font-family": "IBM Plex Mono", "font-size": 16, fill: INK2 }, tx2 + " s", gS);
      scursor = el("line", { y1: S.y0 - 14, y2: S.y0 + S.gap * (N - 2) + S.h + 4,
                             stroke: INK2, "stroke-width": 1.5 }, gS);
      var anyBrake = false;
      for (var i7 = 1; i7 < N; i7++) if ((D.brake[i7] || []).length) anyBrake = true;
      if (anyBrake)
        txt({ x: S.x1, y: S.y0 + S.gap * (N - 2) + S.h + 52, "text-anchor": "end",
              "font-family": "Roboto", "font-size": 18, fill: RED },
            "red mark: the supervisor brakes", gS);
    }
    if (!o.gapLabels) show(gGap, false);

    function render(u) {
      var t = clk.t(u), k = at(t), i, f, tr;
      var leadS = lerp(D.lead_s, k);
      var k0 = Math.floor((leadS + xlo) / period) - 1;
      for (var j = 0; j < dashes.length; j++)
        dashes[j].setAttribute("x", X((k0 + (j % nd)) * period - leadS));
      var front = [], rear = [], zoneEnd = [];
      for (i = 0; i < N; i++) {
        var rel = lerp(D.rel[i], k);
        front[i] = X(rel); rear[i] = X(rel - L[i]);
        tr = TR[i];
        var m = i ? step(D.mode[i], t) : "LEAD";
        var fill = MODE[m] || MODE["no log"];
        var cabX = X(rel - 2.4), trailEnd = X(rel - 3.0);
        tr.trailer.setAttribute("x", rear[i]);
        tr.trailer.setAttribute("width", Math.max(2, trailEnd - rear[i]));
        tr.trailer.setAttribute("fill", fill);
        tr.cab.setAttribute("x", cabX); tr.cab.setAttribute("width", Math.max(2, front[i] - cabX));
        tr.cab.setAttribute("fill", fill);
        var tc = (m === "CACC") ? "#ffffff" : INK;
        tr.num.setAttribute("x", rear[i] + 16); tr.num.setAttribute("fill", tc);
        tr.spd.setAttribute("x", trailEnd - 12); tr.spd.setAttribute("fill", tc);
        tr.spd.textContent = Math.round(lerp(D.v[i], k) * 3.6) + " km/h";
        var braking = lerp(D.a[i], k) < -1.0;
        tr.brakeA.setAttribute("x", rear[i] - 3); tr.brakeB.setAttribute("x", rear[i] - 3);
        show(tr.brakeA, braking); show(tr.brakeB, braking);
        tr.outline.setAttribute("x", rear[i] - 6);
        tr.outline.setAttribute("width", front[i] - rear[i] + 12);
        tr.outline.setAttribute("y", cy - TH / 2 - 6); tr.outline.setAttribute("height", TH + 12);
        show(tr.outline, i > 0 && inside(D.brake[i], t));
        var lab = i ? modeName(m) : "LEAD";
        if (!i) {
          var ul = lerp(D.u_lead, k);
          if (ul < -0.3) lab = "BRAKES " + (-ul).toFixed(1) + " m/s²";
        }
        tr.lab.textContent = lab;
        tr.lab.setAttribute("x", (front[i] + rear[i]) / 2);
      }
      var arcs = [];
      for (var q = 0; q < F.length; q++) {
        f = F[q]; i = f.i;
        var kk = [Math.min(k[0], D.gap[i].length - 1), k[1]];
        var gap = lerp(D.gap[i], kk), ds = lerp(D.dsafe[i], kk);
        var zx0 = front[i] + 5, zx1 = X(lerp(D.rel[i], k) + ds);
        zoneEnd[i] = zx1;
        f.zone.setAttribute("x", zx0); f.zone.setAttribute("width", Math.max(0, zx1 - zx0));
        var viol = gap < ds;
        f.zone.setAttribute("fill", viol ? "#ff4d5e" : "url(#" + hid + ")");
        f.zone.setAttribute("fill-opacity", viol ? 0.6 : 1);
        f.zoneEnd.setAttribute("x1", zx1); f.zoneEnd.setAttribute("x2", zx1);
        /* the radio arc, from the truck ahead to this one */
        var xs = rear[i - 1], xe = front[i], y0 = o.roadY - 6;
        var span = Math.max(8, xs - xe), h = Math.max(12, Math.min(34, span * 0.22));
        var xm = (xs + xe) / 2, yc = y0 - 2 * h;
        arcs[i] = [xm, y0 - h];
        f.arc.setAttribute("d", "M" + xs + " " + y0 + " Q" + xm + " " + yc + " " + xe + " " + y0);
        var ag = D.beacon_age[i], age = 0;
        if (ag) age = ag[1][Math.max(0, firstAfter(ag[0], t) - 1)];
        var stale = age > 0.5;
        f.arc.setAttribute("stroke", stale ? "#b9b9b9" : INK2);
        f.arc.setAttribute("stroke-dasharray", stale ? "3 7" : "none");
        var B = D.beacon[i] || [], LB = D.lost[i] || [];
        var hiB = firstAfter(B, t), nb = 0;
        for (var b = hiB - 1; b >= 0 && t - B[b] <= 0.15 && nb < f.dots.length; b--, nb++) {
          var P = quad(xs, y0, xm, yc, xe, y0, (t - B[b]) / 0.15);
          f.dots[nb].setAttribute("cx", P[0]); f.dots[nb].setAttribute("cy", P[1]);
          show(f.dots[nb], true);
        }
        for (; nb < f.dots.length; nb++) show(f.dots[nb], false);
        var hiL = firstAfter(LB, t), nl = 0;
        for (var l = hiL - 1; l >= 0 && t - LB[l] <= 0.0825 && nl < f.lostDots.length; l--, nl++) {
          var pl = (t - LB[l]) / 0.15, PL = quad(xs, y0, xm, yc, xe, y0, pl);
          f.lostDots[nl].setAttribute("cx", PL[0]); f.lostDots[nl].setAttribute("cy", PL[1]);
          f.lostDots[nl].setAttribute("opacity", Math.max(0, 1 - pl / 0.55));
          show(f.lostDots[nl], true);
        }
        for (; nl < f.lostDots.length; nl++) show(f.lostDots[nl], false);
        /* gap bracket and length */
        var by = o.roadY + o.roadH + 16;
        f.br.setAttribute("d", "M" + (xe + 3) + " " + (by - 7) + " V" + by + " H" + (xs - 3) + " V" + (by - 7));
        f.gapTxt.setAttribute("x", (xs + xe) / 2); f.gapTxt.setAttribute("y", by + 32);
        f.gapTxt.textContent = span > 74 ? Math.max(0, gap).toFixed(1) + " m" : "";
        if (gap <= 0.3) { show(TR[i].outline, true); show(TR[i - 1].outline, true); }
      }
      /* callouts; one stacked on another over the same truck needs no leader line of its own */
      var live = {};
      for (var c0 = 0; c0 < calls.length; c0++)
        if (u >= calls[c0].u0 && u < calls[c0].u1) live[calls[c0].tr + ":" + calls[c0].row] = true;
      for (var c = 0; c < calls.length; c++) {
        var ca = calls[c];
        if (u < ca.u0 || u >= ca.u1) { show(ca.node, false); show(ca.lead, false); continue; }
        var a = Math.max(0, Math.min(1, (u - ca.u0) / 0.15, (ca.u1 - u) / 0.2));
        var cx = (front[ca.tr] + rear[ca.tr]) / 2;
        var half = ca.text.length * (ca.red ? 11.5 : 7.4);
        var x = Math.min(1900 - half, Math.max(20 + half, cx));
        var ty = o.roadY - 66 - ca.row * 38;
        ca.node.setAttribute("x", x); ca.node.setAttribute("y", ty);
        ca.node.setAttribute("opacity", a); show(ca.node, true);
        ca.lead.setAttribute("x1", cx); ca.lead.setAttribute("x2", cx);
        ca.lead.setAttribute("y1", ty + 9); ca.lead.setAttribute("y2", o.roadY - 4);
        ca.lead.setAttribute("opacity", a); show(ca.lead, !live[ca.tr + ":" + (ca.row - 1)]);
      }
      /* the chart and the strips follow the cursor */
      var tcur = Math.max(tc0, Math.min(tc1, t));
      if (chartClip) {
        chartClip.setAttribute("width", Math.max(0, CX(tcur) - C.x0 + 4));
        cursor.setAttribute("x1", CX(tcur)); cursor.setAttribute("x2", CX(tcur));
        var ys = [];
        for (var e = 0; e < endLabs.length; e++) {
          var ii = e + 1, gg = lerp(D.gap[ii], [Math.min(k[0], D.gap[ii].length - 1), k[1]]);
          ys.push({ e: endLabs[e], y: CY(Math.max(0, gg)) });
        }
        ys.sort(function (p1, p2) { return p1.y - p2.y; });
        for (var s2 = 1; s2 < ys.length; s2++) if (ys[s2].y - ys[s2 - 1].y < 20) ys[s2].y = ys[s2 - 1].y + 20;
        ys.forEach(function (p3) {
          p3.e.setAttribute("x", CX(tcur) + 10); p3.e.setAttribute("y", p3.y + 6);
        });
      }
      if (stripClip) {
        stripClip.setAttribute("width", Math.max(0, SX(tcur) - S.x0));
        scursor.setAttribute("x1", SX(tcur)); scursor.setAttribute("x2", SX(tcur));
      }
      return { t: t, speed: clk.speed(u), front: front, rear: rear, zoneEnd: zoneEnd, arcs: arcs, cy: cy };
    }
    /* look closer: draw the road and the trucks scaled s times, with screen point (qx, qy)
       showing what is at (px, py) at scale 1 (the charts are not affected) */
    function view(s, px, py, qx, qy) {
      var vb = s === 1 ? "0 0 1920 1080"
        : [px - qx / s, py - qy / s, 1920 / s, 1080 / s].map(function (v) { return v.toFixed(3); }).join(" ");
      Lroad.svg.setAttribute("viewBox", vb); Lobj.svg.setAttribute("viewBox", vb);
    }
    return { render: render, clock: clk, cam: cam, view: view,
             layers: { road: Lroad.div, obj: Lobj.div, chart: Lchart.div, strips: Lstrip.div },
             X: X, cy: cy };
  }

  /* the guest's terminal lines, each shown from the scenario time it names */
  function term(box, D, clk) {
    (D.term.cmds || []).forEach(function (c) {
      var d = document.createElement("div"); d.className = "term-cmd"; d.textContent = "# " + c;
      box.appendChild(d);
    });
    var lines = D.term.lines.map(function (l) {
      var d = document.createElement("div"); d.className = "term-line"; d.textContent = l[1];
      box.appendChild(d);
      return { u: clk.u(l[0]), node: d };
    });
    return function (u) {
      lines.forEach(function (l) { l.node.style.opacity = u >= l.u ? 1 : 0; });
    };
  }

  /* split an element's text into word spans, for per-word entrances */
  function words(node) {
    var parts = node.textContent.split(/(\s+)/), out = [];
    node.textContent = "";
    parts.forEach(function (p) {
      if (/^\s+$/.test(p) || !p) { node.appendChild(document.createTextNode(p)); return; }
      var s = document.createElement("span");
      s.className = "w"; s.textContent = p; s.style.display = "inline-block";
      node.appendChild(s); out.push(s);
    });
    return out;
  }

  return { road: road, term: term, clock: clock, clockText: clockText, slowText: slowText,
           words: words, MODE: MODE, INK: INK, INK2: INK2, RED: RED, el: el, txt: txt };
})();
