/* scene.js: what the scenes share: a replay driven by the scene's timeline, and the
 * entrances and exits of SPEC.md (titles per word, blur swaps between scenes). */

/* a replay scene: PLQ.road in #<id>-stage, the clock in #<id>-clock-t / -s, and one
   tween over the whole scene that draws the frame for its time (no other clock) */
function plqReplay(o) {
  var R = PLQ.road(document.getElementById(o.id + "-stage"), o.D, o.road || {});
  var ct = document.getElementById(o.id + "-clock-t"), cs = document.getElementById(o.id + "-clock-s");
  var st = { u: 0 };
  function draw(u) {
    var g = R.render(u);
    if (ct) ct.textContent = PLQ.clockText(g.t, g.speed);
    if (cs) cs.textContent = PLQ.slowText(g.speed);
    if (o.onFrame) o.onFrame(g, u, R);
    return g;
  }
  var tl = gsap.timeline({ paused: true });
  tl.fromTo(st, { u: 0 }, { u: o.dur, duration: o.dur, ease: "none",
                           onUpdate: function () { draw(st.u); } }, 0);
  return { R: R, tl: tl, draw: draw };
}

/* a title arrives per word: blur 6 px to 0 and opacity 0 to 1 in 0.13 s, 0.067 s apart */
function plqWordsIn(tl, node, at) {
  var w = PLQ.words(node);
  tl.fromTo(w, { opacity: 0.35, color: "#3a424b" },
            { opacity: 1, color: "#eef1f3", duration: 0.16, stagger: 0.08, ease: "power2.out" }, at);
  return w;
}
/* blur swap on one stage: in, blur 8 px to 0; out, to 8 px and transparent */
function plqBlurIn(tl, nodes, at, d) {
  tl.fromTo(nodes, { opacity: 0, x: -56, filter: "blur(8px)" },
            { opacity: 1, x: 0, filter: "blur(0px)", duration: Math.max(0.3, d || 0.2), ease: "expo.out" }, at);
}
function plqBlurOut(tl, nodes, at, d) {
  tl.fromTo(nodes, { opacity: 1, x: 0, filter: "blur(0px)" },
            { opacity: 0, x: 56, filter: "blur(8px)", duration: d || 0.15, ease: "power3.in",
              immediateRender: false }, at);
}
/* an element arrives: expo.out 0.5 s, from 24 px lower and transparent */
function plqEnter(tl, nodes, at, stagger) {
  tl.fromTo(nodes, { opacity: 0, x: -40 },
            { opacity: 1, x: 0, duration: 0.5, ease: "expo.out", stagger: stagger || 0 }, at);
}
function plqFadeIn(tl, nodes, at, d, stagger) {
  tl.fromTo(nodes, { opacity: 0 }, { opacity: 1, duration: d || 0.3, ease: "power2.out",
                                     stagger: stagger || 0 }, at);
}
