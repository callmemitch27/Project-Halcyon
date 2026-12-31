/* The worker's side of page.html. Put after the compiled harness by build.py. */
onmessage = async ({data: job}) => {
  try {
    const m = await Harness();
    const put = d => { const p = m._malloc(Math.max(d.length, 1)); m.HEAPU8.set(d, p); return p; };
    const text = p => p ? m.UTF8ToString(p) : "";
    const save = new Uint8Array(32768);
    if (job.standIn) { const p = put(save); m._Web_StandIn(p); save.set(m.HEAPU8.subarray(p, p + save.length)); }
    else {
      if (job.save.length < save.length) throw new Error("The save file is too small. It should be 32 KB or a little more.");
      save.set(job.save.subarray(0, save.length));
    }
    const rom = put(job.rom), sav = put(save);
    if (job.kind === "check") {
      const game = job.standIn ? "stand-in" : text(m._Web_Rom(rom, job.rom.length));
      if (!game) throw new Error("This ROM is not an unchanged English Pokemon Crystal 1.0 or 1.1.");
      const problem = text(m._Web_Save(sav));
      if (problem) throw new Error(problem);
      const names = [];
      for (let i = 0; i < m._Web_Count(); i++) names.push(text(m._Web_Name(i)));
      postMessage({end: true, game, names});
    } else postMessage({end: true, ok: m._Web_Run(job.scenario, rom, job.rom.length, sav) === 1});
  } catch (e) { postMessage({end: true, error: e.message || String(e)}); }
};
