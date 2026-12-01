// The hero: a drum loop's waveform in the plugin's flowing aurora, a playhead crossing it, and the
// three pads lighting up as their hits go by. Everything is drawn here; there's no audio.
(() => {
  const canvas = document.querySelector(".wave");
  const pads = [...document.querySelectorAll(".pad")];
  if (!canvas) return;
  const ctx = canvas.getContext("2d");
  const still = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  const aurora = ["#7b61ff", "#00b7ff", "#00d9a0", "#ffb547", "#ff5c8a"];
  const bars = 2, steps = bars * 16, bpm = 92;
  const loopSeconds = (bars * 4 * 60) / bpm;
  // Which pad plays on each 16th: 0 kick, 1 snare, 2 cymbals (hats on the 8ths, a crash on the one).
  const pattern = [];
  const kicks = [0, 6, 8, 10, 16, 22, 24, 27], snares = [4, 12, 20, 28];
  for (let s = 0; s < steps; s++) {
    if (kicks.includes(s)) pattern.push({ s, pad: 0, level: 1.0, decay: 7 });
    if (snares.includes(s)) pattern.push({ s, pad: 1, level: 0.86, decay: 11 });
    if (s % 2 === 0) pattern.push({ s, pad: 2, level: s === 0 ? 0.7 : 0.32, decay: s === 0 ? 3 : 26 });
  }

  // The waveform: one value per pixel column, each hit a sharp attack and an exponential tail.
  let width = 0, height = 0, envelope = [];
  const random = (seed => () => ((seed = (seed * 16807) % 2147483647) / 2147483647))(7);
  function build() {
    const scale = window.devicePixelRatio || 1;
    width = canvas.clientWidth; height = canvas.clientHeight;
    canvas.width = Math.round(width * scale); canvas.height = Math.round(height * scale);
    ctx.setTransform(scale, 0, 0, scale, 0, 0);
    const columns = Math.max(60, Math.round(width / 3));
    envelope = new Array(columns).fill(0.02);
    for (const hit of pattern) {
      const start = (hit.s / steps) * columns;
      for (let c = Math.floor(start); c < columns; c++) {
        const t = ((c - start) / columns) * loopSeconds;
        const v = hit.level * Math.exp(-t * hit.decay);
        if (v < 0.01) break;
        envelope[c] = Math.min(1, Math.sqrt(envelope[c] ** 2 + v ** 2));
      }
    }
    envelope = envelope.map(v => v * (0.82 + 0.18 * random()));
  }

  // A horizontal gradient repeating the aurora, moved `flow` colours to the left.
  function gradient(flow) {
    const spacing = Math.max(140, width / 3.5);
    const shift = ((flow % aurora.length) + aurora.length) % aurora.length;
    const first = -(shift - Math.floor(shift)) * spacing;
    const g = ctx.createLinearGradient(first, 0, width + spacing, 0);
    const length = width + spacing - first;
    for (let x = first, i = Math.floor(shift); x <= width + spacing + 0.5; x += spacing, i++)
      g.addColorStop(Math.min(1, Math.max(0, (x - first) / length)), aurora[i % aurora.length]);
    return g;
  }

  function draw(seconds) {
    ctx.clearRect(0, 0, width, height);
    const mid = height / 2, n = envelope.length, step = width / (n - 1);
    ctx.beginPath();
    ctx.moveTo(0, mid);
    for (let i = 0; i < n; i++) ctx.lineTo(i * step, mid - envelope[i] * mid * 0.94);
    for (let i = n - 1; i >= 0; i--) ctx.lineTo(i * step, mid + envelope[i] * mid * 0.94);
    ctx.closePath();
    ctx.fillStyle = gradient(seconds / (14 / 6));
    ctx.fill();

    if (!still) { // the playhead
      const x = ((seconds % loopSeconds) / loopSeconds) * width;
      ctx.fillStyle = "rgba(10,10,10,0.8)";
      ctx.fillRect(Math.round(x), 0, 1.5, height);
    }
  }

  let lastStep = -1, visible = true, start = performance.now();
  function frame(now) {
    const seconds = (now - start) / 1000;
    draw(seconds);
    const current = Math.floor(((seconds % loopSeconds) / loopSeconds) * steps);
    if (current !== lastStep) {
      lastStep = current;
      for (const hit of pattern)
        if (hit.s === current && pads[hit.pad]) {
          const pad = pads[hit.pad];
          pad.classList.add("on");
          setTimeout(() => pad.classList.remove("on"), 90);
        }
    }
    if (visible) requestAnimationFrame(frame);
  }

  build();
  if (still) { draw(0); return; }
  new IntersectionObserver(entries => {
    const was = visible;
    visible = entries[0].isIntersecting;
    if (visible && !was) requestAnimationFrame(frame);
  }).observe(canvas);
  window.addEventListener("resize", () => { build(); if (!visible) draw(0); });
  requestAnimationFrame(frame);
})();
