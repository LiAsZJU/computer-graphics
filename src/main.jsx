import { render } from 'preact';
import { useEffect, useRef, useState } from 'preact/hooks';
import { MAX_MISSILES, startGame } from './game.js';

const cameras = ['01 / OVERHEAD', '02 / CHASE', '03 / COCKPIT'];

function FlightStage({ game, onAmmo }) {
  const world = useRef(null);
  const overlay = useRef(null);
  const pressedAt = useRef(null);
  const [flight, setFlight] = useState(null);
  const [loaded, setLoaded] = useState(false);

  useEffect(() => {
    const events = new AbortController();
    const { signal } = events;
    const engine = startGame(overlay.current, world.current, setFlight, onAmmo, signal);
    game.current = engine;

    window.addEventListener('resize', engine.resize, { signal });
    window.addEventListener('keydown', e => {
      const key = e.key.toLowerCase();
      if (key === ' ' && e.target instanceof HTMLButtonElement) return;
      if (key === ' ' || key.startsWith('arrow')) e.preventDefault();
      if (e.repeat) return;
      if (key === ' ') engine.cycleCam();
      if (key === 'f') engine.fireMissile();
      if (key === 'r') engine.startRoll();
      if (key === 'shift' || key.startsWith('arrow')) engine.key(key, true);
    }, { signal });
    window.addEventListener('keyup', e => {
      const key = e.key.toLowerCase();
      if (key === 'shift' || key.startsWith('arrow')) engine.key(key, false);
    }, { signal });
    window.addEventListener('mouseup', e => {
      if (e.button !== 0 || pressedAt.current === null) return;
      engine.boost(false);
      if (performance.now() - pressedAt.current < 240) engine.startRoll();
      pressedAt.current = null;
    }, { signal });
    window.addEventListener('blur', () => {
      pressedAt.current = null;
      engine.clearInput();
    }, { signal });
    return () => {
      events.abort();
      engine.destroy();
      game.current = null;
    };
  }, [game, onAmmo]);

  function steer(e) {
    const rect = e.currentTarget.getBoundingClientRect();
    game.current.steer((e.clientX - rect.left) / rect.width, (e.clientY - rect.top) / rect.height);
  }

  function press(e) {
    steer(e);
    if (e.button === 2) game.current.fireMissile();
    if (e.button === 0) {
      pressedAt.current = performance.now();
      game.current.boost(true);
    }
  }

  return <>
    <div id="stage">
      <canvas ref={world} id="world3d" aria-hidden="true" />
      <canvas ref={overlay} id="game" onMouseMove={steer} onMouseDown={press}
        onDblClick={() => game.current.startRoll()} onContextMenu={e => e.preventDefault()} />
      {flight && <>
        <div class="chip" id="chipTL">
          <i class="dot" /><span id="camName">{cameras[flight.cam]}</span>
        </div>
        <div class="chip" id="chipTR">
          <b id="hdg">{String(flight.heading).padStart(3, '0')}°</b>
          <span id="spd">{flight.speed} KT</span>
        </div>
      </>}
    </div>
    {!loaded && <div id="loading" class={flight ? 'hide' : ''} onTransitionEnd={() => setLoaded(true)}>
      <div class="ttl">DUSK PATROL</div><div>GENERATING TERRAIN…</div>
    </div>}
  </>;
}

function Controls({ game, ammo }) {
  const [sound, setSound] = useState(false);
  const [fullscreen, setFullscreen] = useState(!!document.fullscreenElement);
  useEffect(() => {
    const sync = () => setFullscreen(!!document.fullscreenElement);
    document.addEventListener('fullscreenchange', sync);
    return () => document.removeEventListener('fullscreenchange', sync);
  }, []);

  function toggleFullscreen() {
    if (document.fullscreenElement) document.exitFullscreen();
    else document.documentElement.requestFullscreen?.();
  }

  return <div id="bar">
    <div class="brand">
      <svg viewBox="0 0 18 14"><path d="M1 11 L9 1 L17 11 L9 7 Z" fill="#e2a03c"/></svg>
      DUSK PATROL
    </div>
    <div class="sep" />
    <div class="keys">
      <span class="key">Mouse / ↑↓←→</span><span class="keylbl">Steer</span>
      <span class="sep" />
      <span class="key">Click / R</span><span class="keylbl">Roll</span>
      <span class="sep" />
      <span class="key">Hold / Shift</span><span class="keylbl">Boost</span>
      <span class="sep" />
      <span class="key">Space</span><span class="keylbl">Camera</span>
      <span class="sep" />
      <span class="key">F / RMB</span><span class="keylbl">Missile</span>
    </div>
    <div class="spacer" />
    <div class="right">
      <div class="ammo">
        <span id="pips" class="pips">
          {Array.from({ length: MAX_MISSILES }, (_, i) =>
            <span key={i} class={i < ammo ? 'pip' : 'pip spent'} />)}
        </span>
        <span id="ammoNum">{ammo}/{MAX_MISSILES}</span>
      </div>
      <button class="btn" id="snd" aria-pressed={sound} onClick={() => setSound(game.current.toggleSound())}>
        <svg viewBox="0 0 16 16"><path d="M2 6h3l4-3v10l-4-3H2z"/><path d="M11 5.5a4 4 0 0 1 0 5"/></svg>
        <span id="sndLabel">{sound ? 'SOUND ON' : 'SOUND OFF'}</span>
      </button>
      <button class="btn" id="fs" onClick={toggleFullscreen}>
        <svg viewBox="0 0 16 16"><path d="M2 6V2h4M14 6V2h-4M2 10v4h4M14 10v4h-4"/></svg>
        <span id="fsLabel">{fullscreen ? 'EXIT FULLSCREEN' : 'ENTER FULLSCREEN'}</span>
      </button>
    </div>
  </div>;
}

function App() {
  const game = useRef(null);
  const [ammo, setAmmo] = useState(MAX_MISSILES);
  return <>
    <FlightStage game={game} onAmmo={setAmmo} />
    <Controls game={game} ammo={ammo} />
  </>;
}

render(<App />, document.getElementById('app'));
