/* web.c: the harness inside a web page (page.html). Runs in a worker.
 * Released under the GNU General Public License v3.0. */
#include <emscripten.h>
#include <stdlib.h>
#include "pilot.h"
#include "run.h"
#include "stand_in.h"

EM_JS(void, PostLine, (const char *line), { postMessage({line: UTF8ToString(line)}); });
EM_JS(void, PostScreen, (const uint32_t *px, int bytes), {
    const now = Date.now();
    if (now - (globalThis.lastScreen || 0) < 80) return;
    globalThis.lastScreen = now;
    const copy = HEAPU8.slice(px, px + bytes);
    postMessage({screen: copy.buffer}, [copy.buffer]);
});
static void Show(Emu_t *e) { PostScreen(Emu_Screen(e), kEmu_W * kEmu_H * 4); }

EMSCRIPTEN_KEEPALIVE const char *Web_Rom(const uint8_t *rom, int len) { return Run_KnownRom(rom, (size_t)len); }
EMSCRIPTEN_KEEPALIVE const char *Web_Save(const uint8_t *save) { return Save_Problem(save); }
EMSCRIPTEN_KEEPALIVE void Web_StandIn(uint8_t *save) { StandIn_Save(save, 0); }
EMSCRIPTEN_KEEPALIVE int Web_Count(void) { return Run_Count(); }
EMSCRIPTEN_KEEPALIVE const char *Web_Name(int s) { return Run_Name(s); }
EMSCRIPTEN_KEEPALIVE int Web_Run(int s, const uint8_t *rom, int len, const uint8_t *save)
{
    Emu_OnFrame = Show;
    return Run_Scenario(s, rom, (size_t)len, save, PostLine);
}
