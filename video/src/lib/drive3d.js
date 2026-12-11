/* drive3d.js: one recorded run as a 3D scale model, drawn as a function of scene time.
 *
 * plqDrive({id, D, dur, cam, hud}) builds the set in #<id>-stage and returns {tl, draw}.
 * Metres: x along the road (the lead's front is x = 0, traffic drives towards +x), y up,
 * z towards the camera side. Gaps, speeds, modes, beacons and the safe distance come from
 * the same log data and helpers as road.js; trucks are to scale along the road and the
 * ground moves with the lead's logged distance. No state is kept between frames.
 *   cam(u, st) -> {p: [x, y, z], t: [x, y, z]}; st.front[i], st.rear[i] in metres
 *   hud: {chart, strips} as in PLQ.road, drawn flat over the picture
 *   labels: [{tr, u0, u1, text, red}] notes over a truck
 */
function plqDrive(o) {
  var D = o.D, N = D.rel.length, L = D.lengths, T3 = window.THREE;
  var at = PLQ.finder(D.t), clk = PLQ.clock(D.t0, D.slow), lerp = PLQ.lerp;
  var host = document.getElementById(o.id + "-stage");
  var W = 1920, H = 1080, LANE = 3.75, TW = 2.6;
  var cv = document.createElement("canvas");
  cv.style.cssText = "position:absolute;left:0;top:0;width:1920px;height:1080px;";
  host.appendChild(cv);
  var R = new T3.WebGLRenderer({ canvas: cv, antialias: true, preserveDrawingBuffer: true });
  R.setPixelRatio(1); R.setSize(W, H, false);
  R.shadowMap.enabled = true; R.shadowMap.type = T3.PCFSoftShadowMap;
  R.toneMapping = T3.NoToneMapping;
  var SKY = 0xe9e4da, sc = new T3.Scene();
  sc.background = new T3.Color(SKY); sc.fog = new T3.Fog(SKY, 110, 360);
  var camera = new T3.PerspectiveCamera(o.fov || 32, W / H, 0.5, 900);
  var sky = new T3.HemisphereLight(0xffffff, 0xb9b2a2, 1.75); sc.add(sky);
  var sun = new T3.DirectionalLight(0xfff0d8, 2.3);
  sun.castShadow = true; sun.shadow.mapSize.set(4096, 4096); sun.shadow.bias = -0.0006;
  sun.shadow.normalBias = 0.05;
  var sh = sun.shadow.camera; sh.left = -120; sh.right = 120; sh.top = 60; sh.bottom = -60; sh.far = 260;
  sc.add(sun); sc.add(sun.target);
  var C0 = new T3.Color(SKY), C1 = new T3.Color(0x9a9a9e), CS = new T3.Color();

  function mat(c, rough) { return new T3.MeshStandardMaterial({ color: c, roughness: rough || 0.85 }); }
  function flat(c, op) {
    return new T3.MeshBasicMaterial({ color: c, transparent: op !== undefined, opacity: op === undefined ? 1 : op,
                                      depthWrite: op === undefined });
  }
  function box(w, h, d, m, parent) {
    var b = new T3.Mesh(new T3.BoxGeometry(w, h, d), m);
    b.castShadow = true; b.receiveShadow = true; (parent || sc).add(b); return b;
  }
  function plane(w, d, m, y, parent) {
    var p = new T3.Mesh(new T3.PlaneGeometry(w, d), m);
    p.rotation.x = -Math.PI / 2; p.position.y = y; p.receiveShadow = true; (parent || sc).add(p); return p;
  }
  /* seeded: the same number for the same place along the road, in any frame */
  function rnd(k, s) { var v = Math.sin(k * 127.1 + s * 311.7) * 43758.5453; return v - Math.floor(v); }

  /* the set: ground, a two-lane carriageway with shoulders, rails, posts, trees */
  plane(1400, 700, mat(0xd3cdb9, 1), -0.06);
  plane(1400, 12.4, mat(0x4a4d52, 0.95), 0).position.z = -LANE / 2;
  [[2.9, 0.16], [-LANE - 2.9, 0.16]].forEach(function (e) {
    plane(1400, e[1], mat(0xf6f3ea, 0.9), 0.015).position.z = e[0];
  });
  var moving = [];  // things fixed to the ground: {m, x} drawn at x - leadS, wrapped
  function ground(m, every, n, jitter) { moving.push({ m: m, every: every, n: n, jitter: jitter }); }
  var M4 = new T3.Matrix4(), Q0 = new T3.Quaternion(), V1 = new T3.Vector3(), V2 = new T3.Vector3();
  function inst(geo, m, n, cast) {
    var im = new T3.InstancedMesh(geo, m, n); im.castShadow = !!cast; im.receiveShadow = true;
    im.frustumCulled = false; sc.add(im); return im;
  }
  var nDash = 50, dashes = inst(new T3.BoxGeometry(4, 0.02, 0.18), mat(0xf6f3ea, 0.9), nDash);
  ground(dashes, 12, nDash, function () { return [0, 0.02, -LANE / 2, 1]; });
  [4.1, -LANE - 4.1].forEach(function (z, side) {
    var rail = box(1400, 0.34, 0.12, mat(0xf2eee4, 0.7)); rail.position.set(0, 0.72, z);
    var posts = inst(new T3.BoxGeometry(0.16, 0.8, 0.16), mat(0xbdb6a6), 110, true);
    ground(posts, 5, 110, function () { return [0, 0.4, z, 1]; });
  });
  var nTree = 130, crown = inst(new T3.ConeGeometry(2.3, 7, 7), mat(0x8c9a78, 1), nTree, true),
      trunk = inst(new T3.CylinderGeometry(0.3, 0.35, 2, 6), mat(0x8a7a66, 1), nTree, true);
  function spot(k, y) {
    var s = 0.6 + 0.8 * rnd(k, 3);
    return [4 * rnd(k, 2), y * s, -13 - 62 * Math.pow(rnd(k, 1), 1.5), s];
  }
  ground(crown, 4, nTree, function (k) { return spot(k, 5); });
  ground(trunk, 4, nTree, function (k) { return spot(k, 1); });
  function placeGround(leadS) {
    moving.forEach(function (g) {
      var k0 = Math.floor((leadS - 70) / g.every) - Math.floor(g.n / 2);
      for (var j = 0; j < g.n; j++) {
        var k = k0 + j, p = g.jitter(k);
        V1.set(k * g.every + p[0] - leadS, p[1], p[2]); V2.set(p[3], p[3], p[3]);
        g.m.setMatrixAt(j, M4.compose(V1, Q0, V2));
      }
      g.m.instanceMatrix.needsUpdate = true;
    });
  }

  /* trucks: cab, trailer, wheels, brake lights, and a red shell for "the supervisor brakes" */
  var DARK = mat(0x24272b, 0.7), GLASS = mat(0x2c3640, 0.25), CHASSIS = mat(0x3a3d41, 0.8);
  var wheelGeo = new T3.CylinderGeometry(0.52, 0.52, 0.5, 18); wheelGeo.rotateX(Math.PI / 2);
  var TR = [];
  for (var i = 0; i < N; i++) {
    var g = new T3.Group(), len = L[i], tlen = len - 3.1, body = mat(0xffffff, 0.6);
    sc.add(g);
    var trailer = box(tlen, 2.75, TW, body, g); trailer.position.set(-len + tlen / 2, 2.45, 0);
    box(len - 0.6, 0.3, 1.5, CHASSIS, g).position.set(-len / 2, 0.85, 0);
    var cab = box(2.4, 2.35, TW - 0.1, body, g); cab.position.set(-1.2, 2.0, 0);
    box(0.06, 0.85, TW - 0.5, GLASS, g).position.set(0.01, 2.55, 0);
    [1, -1].forEach(function (s) { box(0.95, 0.75, 0.05, GLASS, g).position.set(-0.75, 2.55, s * (TW / 2 - 0.04)); });
    box(0.08, 0.5, TW - 0.1, DARK, g).position.set(0.02, 1.05, 0);
    [-0.95, -2.9, -len + 1.5, -len + 2.8, -len + 4.1].forEach(function (x) {
      [1, -1].forEach(function (s) {
        var w = new T3.Mesh(wheelGeo, DARK); w.position.set(x, 0.52, s * (TW / 2 - 0.2)); w.castShadow = true; g.add(w);
      });
    });
    var lights = [1, -1].map(function (s) {
      var l = new T3.Mesh(new T3.BoxGeometry(0.1, 0.5, 0.6), flat(0xff2a2a));
      l.position.set(-len - 0.03, 1.4, s * 0.9); g.add(l); return l;
    });
    var shell = new T3.Mesh(new T3.BoxGeometry(len + 0.4, 3.1, TW + 0.4),
                            new T3.MeshBasicMaterial({ color: 0xd7263d, side: T3.BackSide }));
    shell.position.set(-len / 2, 2.5, 0); g.add(shell);
    TR.push({ g: g, body: body, lights: lights, shell: shell });
  }
  /* between trucks: the safe distance on the road, the radio arc with its beacons */
  var hc = document.createElement("canvas"); hc.width = hc.height = 64;
  var hx = hc.getContext("2d"); hx.strokeStyle = "rgba(255,255,255,0.75)"; hx.lineWidth = 15;
  for (var hq = -64; hq <= 128; hq += 32) { hx.beginPath(); hx.moveTo(hq, 72); hx.lineTo(hq + 80, -8); hx.stroke(); }
  var F = [];
  for (var i1 = 1; i1 < N; i1++) {
    var tex = new T3.CanvasTexture(hc); tex.wrapS = tex.wrapT = T3.RepeatWrapping;
    var zm = new T3.MeshBasicMaterial({ map: tex, transparent: true, depthWrite: false });
    var rm = flat(0xff3348, 0.62);
    var z = plane(1, TW, zm, 0.04); z.receiveShadow = false;
    var ze = plane(0.22, TW + 0.5, flat(0xffffff), 0.05);
    var arc = new T3.Mesh(new T3.BufferGeometry(), flat(0x3c4046, 0.85)); arc.frustumCulled = false; sc.add(arc);
    var dots = [];
    for (var j1 = 0; j1 < 4; j1++) {
      var dm = new T3.Mesh(new T3.SphereGeometry(0.3, 16, 12), flat(0x191919)); sc.add(dm); dots.push(dm);
    }
    F.push({ i: i1, zone: z, hatch: zm, red: rm, tex: tex, end: ze, arc: arc, dots: dots });
  }

  /* flat over the picture: a tag over each truck, the gap on the road, notes, charts */
  var over = document.createElement("div"); over.className = "stage d3-over"; host.appendChild(over);
  over.setAttribute("data-layout-allow-overlap", "");
  over.setAttribute("data-layout-allow-overflow", "");
  function div(cls) { var d = document.createElement("div"); d.className = cls; over.appendChild(d); return d; }
  var gapL = F.map(function () { return div("d3-gap"); });
  var tags = TR.map(function (_, k) {
    var d = div("d3-tag"); d.innerHTML = '<b></b><i></i><u></u>'; d.firstChild.textContent = k ? k : "L"; return d;
  });
  var notes = (o.labels || []).map(function (l) {
    var d = div("d3-note" + (l.red ? " red" : "")); d.textContent = l.text; return { l: l, d: d };
  });
  var flatR = null;
  if (o.hud) {
    flatR = PLQ.road(host, D, o.hud);
    flatR.layers.road.style.display = "none"; flatR.layers.obj.style.display = "none";
    flatR.layers.chart.style.zIndex = 2; flatR.layers.strips.style.zIndex = 2;
  }
  var P = new T3.Vector3();
  function put(d, x, y, z, dy, taken, hold) {
    P.set(x, y, z).project(camera);
    var on = P.z < 1 && Math.abs(P.x) < 0.84 && P.y > -0.98 && P.y < 0.72;
    d.style.display = on ? "" : "none";
    if (on && taken) {  // tags do not cover each other: the later one moves up
      var sx = (P.x + 1) * W / 2, sy = (1 - P.y) * H / 2 + (dy || 0);
      for (var n = 0; n < taken.length; n++)
        if (Math.abs(taken[n][0] - sx) < 330 && Math.abs(taken[n][1] - sy) < 52) { dy = (dy || 0) - 52 + (taken[n][1] - sy); sy = taken[n][1] - 52; }
      taken.push([sx, sy]);
    }
    if (on) d.style.transform = "translate(" + (hold ? Math.max(270, Math.min(1650, (P.x + 1) * W / 2)) : (P.x + 1) * W / 2).toFixed(1) + "px," +
      ((1 - P.y) * H / 2 + (dy || 0)).toFixed(1) + "px) translate(-50%,-100%)";
    return on;
  }
  var ct = document.getElementById(o.id + "-clock-t"), cs = document.getElementById(o.id + "-clock-s");

  function draw(u) {
    var t = clk.t(u), k = at(t), i, f;
    var st = { t: t, front: [], rear: [] };
    for (i = 0; i < N; i++) { st.front[i] = lerp(D.rel[i], k); st.rear[i] = st.front[i] - L[i]; }
    placeGround(lerp(D.lead_s, k));
    for (i = 0; i < N; i++) {
      var tr = TR[i], m = i ? PLQ.step(D.mode[i], t) : "LEAD";
      tr.g.position.x = st.front[i];
      tr.body.color.set(PLQ.MODE[m] || PLQ.MODE["no log"]);
      var braking = lerp(D.a[i], k) < -1;
      tr.lights.forEach(function (l) { l.material.color.set(braking ? 0xff2020 : 0x6b2020); });
      tr.shell.visible = i > 0 && PLQ.inside(D.brake[i], t);
    }
    for (var q = 0; q < F.length; q++) {
      f = F[q]; i = f.i;
      var kk = [Math.min(k[0], D.gap[i].length - 1), k[1]], gap = lerp(D.gap[i], kk), ds = lerp(D.dsafe[i], kk);
      var viol = gap < ds, zl = Math.max(0.1, viol ? Math.max(0.1, st.rear[i - 1] - st.front[i]) : ds);
      f.zone.material = viol ? f.red : f.hatch;
      f.zone.scale.x = zl; f.zone.position.x = st.front[i] + zl / 2; f.tex.repeat.set(zl / 2.6, 1);
      f.end.position.x = st.front[i] + ds; f.end.visible = !viol;
      if (gap <= 0.3) { TR[i].shell.visible = true; TR[i - 1].shell.visible = true; }
      var xs = st.rear[i - 1] - 0.5, xe = st.front[i] - 1.2, hgt = Math.max(0.6, Math.min(2.6, (xs - xe) * 0.2));
      var cu = new T3.QuadraticBezierCurve3(new T3.Vector3(xs, 4, 0),
        new T3.Vector3((xs + xe) / 2, 4 + 2 * hgt, 0), new T3.Vector3(xe, 3.4, 0));
      f.arc.geometry.dispose(); f.arc.geometry = new T3.TubeGeometry(cu, 24, 0.07, 6);
      var ag = D.beacon_age[i], age = ag ? ag[1][Math.max(0, PLQ.firstAfter(ag[0], t) - 1)] : 0;
      f.arc.material.opacity = age > 0.5 ? 0.22 : 0.85;
      var B = D.beacon[i] || [], b = PLQ.firstAfter(B, t) - 1;
      f.dots.forEach(function (d, n) {
        var bb = B[b - n], on = b - n >= 0 && t - bb <= 0.15;
        d.visible = on; if (on) d.position.copy(cu.getPoint((t - bb) / 0.15));
      });
      f.gap = gap;
    }
    var c = o.cam(u, st);
    camera.position.set(c.p[0], c.p[1], c.p[2]); camera.lookAt(c.t[0], c.t[1], c.t[2]);
    camera.updateMatrixWorld();
    // o.dim(t), 0 to 1: the light goes out of the set (the radio blackout)
    var dim = o.dim ? o.dim(t) : 0;
    CS.copy(C0).lerp(C1, dim); sc.background.copy(CS); sc.fog.color.copy(CS);
    sun.intensity = 2.3 * (1 - 0.7 * dim); sky.intensity = 1.75 * (1 - 0.35 * dim);
    sun.position.set(c.t[0] - 38, 62, 46); sun.target.position.set(c.t[0], 0, 0); sun.target.updateMatrixWorld();
    R.render(sc, camera);
    var taken = [];
    for (i = N - 1; i >= 0; i--) {
      var d = tags[i], m2 = i ? PLQ.step(D.mode[i], t) : "LEAD", ul = lerp(D.u_lead, k);
      d.children[1].textContent = Math.round(lerp(D.v[i], k) * 3.6) + " km/h";
      d.children[2].textContent = i ? PLQ.modeName(m2) : ul < -0.3 ? "BRAKES " + (-ul).toFixed(1) + " m/s²" : "LEAD";
      d.firstChild.style.background = PLQ.MODE[m2] || "#b9bec5";
      d.firstChild.style.color = m2 === "CACC" ? "#ffffff" : "#191919";
      put(d, (st.front[i] + st.rear[i]) / 2, 4.1, 0, -14, taken);
    }
    F.forEach(function (f, n) {
      gapL[n].textContent = Math.max(0, f.gap).toFixed(1) + " m";
      var on = put(gapL[n], (st.rear[f.i - 1] + st.front[f.i]) / 2, 0, 3.6, 44);
      if (o.gaps === false || (on && f.gap < 3)) gapL[n].style.display = "none";
    });
    notes.forEach(function (n) {
      var on = u >= n.l.u0 && u < n.l.u1 && put(n.d, n.l.x ? n.l.x(st) : (st.front[n.l.tr] + st.rear[n.l.tr]) / 2, 4.1, 0, -78 - 62 * (n.l.row || 0), null, true);
      n.d.style.display = on ? "" : "none";
      n.d.style.opacity = Math.max(0, Math.min(1, (u - n.l.u0) / 0.15));
    });
    if (flatR) flatR.render(u);
    if (o.onFrame) o.onFrame(t, u);
    if (ct) ct.textContent = PLQ.clockText(t, clk.speed(u));
    if (cs) cs.textContent = PLQ.slowText(clk.speed(u));
  }
  var s = { u: 0 }, tl = gsap.timeline({ paused: true });
  tl.fromTo(s, { u: 0 }, { u: o.dur, duration: o.dur, ease: "none", onUpdate: function () { draw(s.u); } }, 0);
  return { tl: tl, draw: draw, layers: flatR ? flatR.layers : {}, over: over, canvas: cv, clock: clk };
}
/* a camera that eases between keys [[u, {p, t}], ...]; a key may be a function of st */
function plqCam(keys) {
  return function (u, st) {
    function get(k) { return typeof k[1] === "function" ? k[1](st) : k[1]; }
    if (u <= keys[0][0]) return get(keys[0]);
    for (var j = 1; j < keys.length; j++) if (u < keys[j][0]) {
      var x = (u - keys[j - 1][0]) / (keys[j][0] - keys[j - 1][0]), e = x * x * x * (x * (6 * x - 15) + 10);
      var a = get(keys[j - 1]), b = get(keys[j]);
      var mix = function (v, w) { return v.map(function (q, n) { return q + (w[n] - q) * e; }); };
      return { p: mix(a.p, b.p), t: mix(a.t, b.t) };
    }
    return get(keys[keys.length - 1]);
  };
}
/* between the model and the flat pages: an iris on the stage */
function plqIrisIn(tl, sel, at) {
  tl.fromTo(sel, { clipPath: "circle(0% at 50% 50%)" },
            { clipPath: "circle(75% at 50% 50%)", duration: 0.5, ease: "power2.inOut" }, at);
}
function plqIrisOut(tl, sel, at) {
  tl.fromTo(sel, { clipPath: "circle(75% at 50% 50%)" },
            { clipPath: "circle(0% at 50% 50%)", duration: 0.35, ease: "power2.in", immediateRender: false }, at);
}
