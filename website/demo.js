// "Hear it": a track, and the kit KITNAP made from it on three pads, all played in the browser
// (Web Audio). The demos are listed in demos/demos.json (made by tools/make_web_demo.sh) and only
// load once the section scrolls into view.
(() => {
  const root = document.querySelector(".demo");
  if (!root) return;
  const aurora = ["#7b61ff", "#00b7ff", "#00d9a0", "#ffb547", "#ff5c8a"];
  const PADS = [
    { id: "kick", name: "Kick", note: "C1", key: "1" },
    { id: "snare", name: "Snare", note: "D1", key: "2" },
    { id: "cymbals", name: "Cymbals", note: "F#1", key: "3" },
  ];

  const tabs = root.querySelector(".demo-tabs");
  const title = root.querySelector(".demo-title");
  const credit = root.querySelector(".demo-credit");
  const playButton = root.querySelector(".demo-play");
  const canvas = root.querySelector(".demo-wave");
  const padRow = root.querySelector(".demo-pads");
  const g = canvas.getContext("2d");

  let context = null, demos = [], demo = null, track = null, source = null, startedAt = 0, frame = 0;
  const buffers = new Map();
  const selected = { kick: 0, snare: 0, cymbals: 0 };

  const audio = () => {
    if (!context) context = new (window.AudioContext || window.webkitAudioContext)();
    if (context.state === "suspended") context.resume();
    return context;
  };
  const load = url => {
    if (!buffers.has(url))
      buffers.set(url, fetch(url).then(r => r.arrayBuffer()).then(data => new Promise((ok, fail) => audio().decodeAudioData(data, ok, fail))));
    return buffers.get(url);
  };

  // The pads, built once; their sounds change with the demo.
  const pads = PADS.map((pad, index) => {
    const el = document.createElement("div");
    el.className = "pad demo-pad";
    el.innerHTML = `
      <button class="pad-hit" type="button" aria-label="Play the ${pad.name.toLowerCase()}">
        <span class="pad-head"><span>${pad.name}</span><span class="mono">${pad.note}</span></span>
        <svg viewBox="0 0 200 64" preserveAspectRatio="none" aria-hidden="true"><path d="M0 32 L200 32 Z"/></svg>
      </button>
      <div class="pad-foot mono">
        <button class="pad-step" type="button" data-step="-1" aria-label="Previous ${pad.name.toLowerCase()}">‹</button>
        <span class="pad-count">–</span>
        <button class="pad-step" type="button" data-step="1" aria-label="Next ${pad.name.toLowerCase()}">›</button>
        <span class="pad-key">key ${pad.key}</span>
      </div>`;
    el.querySelector(".pad-hit").addEventListener("click", () => play(index));
    el.querySelectorAll(".pad-step").forEach(b => b.addEventListener("click", () => step(index, +b.dataset.step)));
    padRow.appendChild(el);
    return el;
  });

  async function play(index) {
    const pad = PADS[index];
    const urls = demo && demo.pads[pad.id];
    if (!urls || !urls.length) return;
    const buffer = await load(urls[selected[pad.id]]);
    const node = audio().createBufferSource();
    node.buffer = buffer;
    node.connect(context.destination);
    node.start();
    const el = pads[index];
    el.classList.add("on");
    clearTimeout(el.glow);
    el.glow = setTimeout(() => el.classList.remove("on"), 120);
  }

  function step(index, delta) {
    const pad = PADS[index];
    const count = demo ? demo.pads[pad.id].length : 0;
    if (count < 2) return;
    selected[pad.id] = (selected[pad.id] + delta + count) % count;
    showPad(index);
    play(index);
  }

  // A sound's shape, as in the plugin: its envelope, mirrored.
  async function showPad(index) {
    const pad = PADS[index], el = pads[index];
    const urls = demo.pads[pad.id];
    el.querySelector(".pad-count").textContent = urls.length ? `${selected[pad.id] + 1}/${urls.length}` : "–";
    el.querySelectorAll(".pad-step").forEach(b => (b.disabled = urls.length < 2));
    const path = el.querySelector("path");
    if (!urls.length) { path.setAttribute("d", "M0 32 L200 32 Z"); return; }
    const data = (await load(urls[selected[pad.id]])).getChannelData(0);
    const n = 60, size = Math.max(1, Math.floor(data.length / n)), env = [];
    let peak = 1e-6;
    for (let i = 0; i < n; i++) {
      let m = 0;
      for (let j = i * size; j < Math.min(data.length, (i + 1) * size); j++) m = Math.max(m, Math.abs(data[j]));
      env.push(m); peak = Math.max(peak, m);
    }
    const top = env.map((v, i) => `${(i / (n - 1)) * 200} ${32 - (v / peak) * 30}`);
    const bottom = env.map((v, i) => `${(i / (n - 1)) * 200} ${32 + (v / peak) * 30}`).reverse();
    path.setAttribute("d", `M0 32 L${top.join(" L")} L${bottom.join(" L")} Z`);
  }

  // The track's waveform: grey, in the aurora up to where it's playing.
  let peaks = [];
  function measure() {
    const scale = window.devicePixelRatio || 1;
    canvas.width = Math.round(canvas.clientWidth * scale);
    canvas.height = Math.round(canvas.clientHeight * scale);
    g.setTransform(scale, 0, 0, scale, 0, 0);
    if (!track) return;
    const columns = Math.max(60, Math.round(canvas.clientWidth / 3));
    const data = track.getChannelData(0), size = Math.floor(data.length / columns);
    peaks = [];
    let top = 1e-6;
    for (let c = 0; c < columns; c++) {
      let m = 0;
      for (let j = c * size; j < (c + 1) * size; j += 4) m = Math.max(m, Math.abs(data[j]));
      peaks.push(m); top = Math.max(top, m);
    }
    peaks = peaks.map(v => v / top);
  }

  function draw() {
    const w = canvas.clientWidth, h = canvas.clientHeight, mid = h / 2;
    g.clearRect(0, 0, w, h);
    if (!peaks.length) return;
    const step = w / (peaks.length - 1);
    const shape = new Path2D();
    shape.moveTo(0, mid);
    peaks.forEach((v, i) => shape.lineTo(i * step, mid - v * mid * 0.92));
    for (let i = peaks.length - 1; i >= 0; i--) shape.lineTo(i * step, mid + peaks[i] * mid * 0.92);
    shape.closePath();
    g.fillStyle = "#e9e9e9";
    g.fill(shape);
    if (source) {
      const x = Math.min(1, (context.currentTime - startedAt) / track.duration) * w;
      const grad = g.createLinearGradient(0, 0, w, 0);
      aurora.forEach((c, i) => grad.addColorStop(i / (aurora.length - 1), c));
      g.save();
      g.beginPath();
      g.rect(0, 0, x, h);
      g.clip();
      g.fillStyle = grad;
      g.fill(shape);
      g.restore();
      g.fillStyle = "rgba(10,10,10,0.8)";
      g.fillRect(Math.round(x), 0, 1.5, h);
    }
  }

  function animate() {
    draw();
    if (source) frame = requestAnimationFrame(animate);
  }

  function stopTrack() {
    if (source) { source.onended = null; source.stop(); source = null; }
    cancelAnimationFrame(frame);
    playButton.textContent = "Play the track";
    draw();
  }

  playButton.addEventListener("click", () => {
    if (source) { stopTrack(); return; }
    if (!track) return;
    source = audio().createBufferSource();
    source.buffer = track;
    source.connect(context.destination);
    source.onended = stopTrack;
    startedAt = context.currentTime;
    source.start();
    playButton.textContent = "Stop";
    animate();
  });

  async function choose(index) {
    stopTrack();
    demo = demos[index];
    tabs.querySelectorAll("button").forEach((b, i) => b.setAttribute("aria-selected", i === index ? "true" : "false"));
    title.textContent = demo.title;
    credit.textContent = demo.credit || "";
    PADS.forEach(p => (selected[p.id] = 0));
    playButton.disabled = true;
    track = null; peaks = []; draw();
    PADS.forEach((_, i) => showPad(i));
    track = await load(demo.track);
    if (demo !== demos[index]) return; // another demo was picked meanwhile
    measure(); draw();
    playButton.disabled = false;
  }

  async function start() {
    demos = await (await fetch(root.dataset.demos)).json();
    tabs.hidden = demos.length < 2;
    demos.forEach((d, i) => {
      const b = document.createElement("button");
      b.type = "button";
      b.className = "button small";
      b.setAttribute("role", "tab");
      b.textContent = d.title;
      b.addEventListener("click", () => choose(i));
      tabs.appendChild(b);
    });
    if (demos.length) choose(0);
  }

  // Keys 1, 2 and 3 play the pads while the section is on screen.
  let onScreen = false;
  document.addEventListener("keydown", e => {
    if (!onScreen || !demo || e.metaKey || e.ctrlKey || e.altKey || /input|textarea/i.test(e.target.tagName)) return;
    const index = PADS.findIndex(p => p.key === e.key);
    if (index >= 0) { play(index); e.preventDefault(); }
  });

  let started = false;
  new IntersectionObserver(entries => {
    onScreen = entries[0].isIntersecting;
    if (onScreen && !started) { started = true; start(); }
  }, { rootMargin: "200px" }).observe(root);
  window.addEventListener("resize", () => { measure(); draw(); });
  measure();
})();
