export function createAudio() {
  return {
    ctx: null, on: false, master: null, eng: [], noise: null, engGain: null,
    init() {
      if (this.ctx) return;
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return;
      this.ctx = new AC();
      this.master = this.ctx.createGain();
      this.master.gain.value = 0;
      this.master.connect(this.ctx.destination);
      // engine: two detuned saws through a lowpass
      this.engGain = this.ctx.createGain();
      this.engGain.gain.value = 0.0;
      const lp = this.ctx.createBiquadFilter();
      lp.type = 'lowpass'; lp.frequency.value = 520; lp.Q.value = 3;
      this.engGain.connect(lp); lp.connect(this.master);
      [58, 87, 131].forEach((f, i) => {
        const o = this.ctx.createOscillator();
        o.type = i === 2 ? 'triangle' : 'sawtooth';
        o.frequency.value = f;
        const g = this.ctx.createGain(); g.gain.value = i === 2 ? 0.10 : 0.22;
        o.connect(g); g.connect(this.engGain); o.start();
        this.eng.push({ o, g, base: f });
      });
      // noise buffer for wind / explosions
      const len = this.ctx.sampleRate * 2;
      const buf = this.ctx.createBuffer(1, len, this.ctx.sampleRate);
      const ch = buf.getChannelData(0);
      for (let i = 0; i < len; i++) ch[i] = Math.random() * 2 - 1;
      this.noise = buf;
    },
    toggle() {
      this.init();
      if (!this.ctx) return false;
      this.on = !this.on;
      if (this.on && this.ctx.state === 'suspended') this.ctx.resume();
      this.master.gain.setTargetAtTime(this.on ? 0.55 : 0, this.ctx.currentTime, 0.05);
      return this.on;
    },
    engine(speedKts, boost) {
      if (!this.ctx || !this.on) return;
      const t = this.ctx.currentTime;
      const base = 0.9 + speedKts / 900;
      this.eng.forEach(e => e.o.frequency.setTargetAtTime(e.base * base * (1 + boost * 0.22), t, 0.08));
      this.engGain.gain.setTargetAtTime(0.16 + boost * 0.26, t, 0.09);
    },
    burst(dur, freq, vol, type) {
      if (!this.ctx || !this.on) return;
      const t = this.ctx.currentTime;
      const src = this.ctx.createBufferSource(); src.buffer = this.noise;
      const f = this.ctx.createBiquadFilter(); f.type = type || 'lowpass';
      f.frequency.setValueAtTime(freq, t);
      f.frequency.exponentialRampToValueAtTime(Math.max(60, freq * 0.18), t + dur);
      const g = this.ctx.createGain();
      g.gain.setValueAtTime(vol, t);
      g.gain.exponentialRampToValueAtTime(0.0001, t + dur);
      src.connect(f); f.connect(g); g.connect(this.master);
      src.start(t); src.stop(t + dur);
    },
    launch() { this.burst(0.55, 2600, 0.5, 'highpass'); },
    boom()   { this.burst(0.75, 900, 0.7, 'lowpass'); }
  };
}
