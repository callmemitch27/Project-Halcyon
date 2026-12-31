/* A stand-in for Pokemon Crystal, to test the trade harness without the game.
 * Homebrew written for this repository: no code, text or art from the game. It
 * keeps the few values the harness reads at the game's addresses, and follows
 * the same link steps as the model in tests/host/trade_model_game.h, but on a
 * real (emulated) serial port with a real interrupt.
 *
 * The byte at A300 in save bank 0 picks a fault, to prove the harness notices:
 *   1 trades although the partner refused   2 saves a damaged party
 *   3 stops for ever after the trade        4 loses the other Pokemon's data
 * Released under the GNU General Public License v3.0. */
#include <gb/gb.h>
#include <gb/isr.h>
#include <stdint.h>
#include <string.h>

#define MEM(a) (*(volatile uint8_t *)(a))
#define TILE(x, y) MEM(0xC4A0u + (y) * 20u + (x))
#define SCRIPT MEM(0xD438u)
#define MAP_STATUS MEM(0xD432u)
#define FACING MEM(0xD4DEu)
#define GROUP MEM(0xDCB5u)
#define MAP MEM(0xDCB6u)
#define PY MEM(0xDCB7u)
#define PX MEM(0xDCB8u)
#define CURSOR MEM(0xCFA9u)
#define MONTYPE MEM(0xCF5Fu)
#define STATUS MEM(0xFFCBu)
#define COUNT MEM(0xDCD7u)
#define SPECIES ((uint8_t *)0xDCD8u)
#define DATA ((uint8_t *)0xDCDFu)
#define OTS ((uint8_t *)0xDDFFu)
#define NICKS ((uint8_t *)0xDE41u)
#define MAIL ((uint8_t *)0xA600u)           /* save bank 0 */
#define MAIL_BACKUP ((uint8_t *)0xA71Au)
#define PARTY_LEN 428u

/* The blocks, sent and received. */
#define S_SEED ((uint8_t *)0xC700u)
#define S_PARTY (S_SEED + 17)
#define S_PATCH (S_PARTY + 450)
#define S_MAIL (S_PATCH + 200)
#define R_SEED (S_SEED + 1057)
#define R_PARTY (R_SEED + 17)
#define R_PATCH (R_PARTY + 450)
#define R_MAIL (R_PATCH + 200)

static volatile uint8_t receive, send, fresh;
static uint8_t my_action, other_action, other_mode, fault, body[8];
static uint16_t timeout;

/* ------------------------------------------------------------ the serial port */

static void Listen(void) { SC_REG = 0x00; SC_REG = 0x80; }

void Serial(void) __critical __interrupt
{
    if (STATUS == 0xFF)
    {
        const uint8_t c = SB_REG;
        if (c == 1 || c == 2)
        {
            receive = c;
            STATUS = c;
            SB_REG = 0;
            if (c == 1) { DIV_REG = 0; while (DIV_REG < 0x7D) { } Listen(); }
        }
    }
    else
    {
        receive = SB_REG;
        SB_REG = send;
        if (STATUS != 2) Listen();
    }
    fresh = 1;
    send = 0xFE;
}
ISR_VECTOR(VECTOR_SERIAL, Serial)

static void Frames(uint8_t n) { while (n--) vsync(); }

static uint8_t Exchange(uint8_t c, uint8_t block)
{
    for (;;)
    {
        uint16_t wait = 0;
        send = c;
        fresh = 0;
        if (STATUS == 2) { SC_REG = 0x01; SC_REG = 0x81; }
        while (!fresh) if (block && ++wait == 40000u) break;
        fresh = 0;
        if (receive != 0xFE || block) return receive;
        vsync();
    }
}

static void Block(const uint8_t *out, uint8_t *in, uint16_t len, uint8_t any)
{
    uint8_t ignoring = 1;
    while (len)
    {
        const uint8_t c = Exchange(*out, 1);
        if (!ignoring) { *in++ = c; out++; len--; }
        else if (any || c == 0xFD) ignoring = 0;
    }
}

static void Take(uint8_t prefix)
{
    other_mode = receive;
    if ((other_mode & 0xF0) != prefix) return;
    receive = 0;
    other_action = other_mode & 0x0F;
}
static void Transfer(uint8_t prefix)
{
    Take(prefix);
    send = prefix + my_action;
    if (STATUS == 2) { SC_REG = 0x01; SC_REG = 0x81; }
    Take(prefix);
}
static uint8_t Nibble(uint8_t prefix, uint8_t action)
{
    my_action = action;
    other_action = 0xFF;
    do
    {
        Transfer(prefix);
        vsync();
        if (timeout && --timeout == 0) return 0;
    } while (other_action == 0xFF);
    for (uint8_t i = 0; i < 10; i++) { vsync(); Transfer(prefix); }
    for (uint8_t i = 0; i < 10; i++) { vsync(); send = 0; }
    other_mode = other_action;
    return 1;
}
static uint8_t Timed(uint8_t prefix, uint8_t action, uint16_t first, uint8_t again)
{
    timeout = first;
    if (!Nibble(prefix, action))
    {
        for (uint8_t i = 0; i < 10; i++) { vsync(); send = 0; }
        timeout = again;
        if (!Nibble(prefix, action)) return 0;
    }
    timeout = 0;
    return 1;
}

static void CloseLink(void)
{
    Frames(3);
    STATUS = 0xFF; SB_REG = 0; receive = 0;
    SC_REG = 0x01; SC_REG = 0x81;
    Frames(3);
    SB_REG = 0; receive = 0; Listen();
    Frames(3);
    SB_REG = 0; receive = 0; SC_REG = 0;
    Frames(3);
    STATUS = 0xFF;
    timeout = 0;
}

/* ------------------------------------------------------------ screen and buttons */

static void Clear(void) { memset((void *)0xC4A0u, 0x7F, 360); }
static void Text(uint8_t x, uint8_t y, const char *s)
{
    volatile uint8_t *t = &TILE(x, y);
    for (; *s; s++, t++) *t = *s == ' ' ? 0x7F : *s == '>' ? 0xED : (uint8_t)(*s - 'A' + 0x80);
}
/* Waits for a new press. */
static uint8_t Press(void)
{
    uint8_t was = joypad(), now;
    for (;;)
    {
        vsync();
        now = joypad();
        if (now & (uint8_t)~was) return now & (uint8_t)~was;
        was = now;
    }
}
static uint8_t YesNo(void)
{
    uint8_t yes = 1;
    Text(15, 8, "YES"); Text(15, 10, "NO");
    for (;;)
    {
        TILE(14, 8) = yes ? 0xED : 0x7F; TILE(14, 10) = yes ? 0x7F : 0xED;
        const uint8_t k = Press();
        if (k & J_UP) yes = 1;
        if (k & J_DOWN) yes = 0;
        if (k & J_B) yes = 0;
        if (k & (J_A | J_B)) { Clear(); return yes; }
    }
}

/* ------------------------------------------------------------ the party */

static void SaveParty(void)
{
    SWITCH_RAM(1); memcpy((void *)0xA865u, (void *)0xDCD7u, PARTY_LEN);
    SWITCH_RAM(0); memcpy((void *)0xBA65u, (void *)0xDCD7u, PARTY_LEN);
    memcpy(MAIL_BACKUP, MAIL, 282);
}
static void SaveGame(void)
{
    SaveParty();
    SWITCH_RAM(1); MEM(0xA843u) = GROUP; MEM(0xA844u) = MAP; MEM(0xA845u) = PY; MEM(0xA846u) = PX;
    SWITCH_RAM(0);
}

static void Pack(void)
{
    uint16_t i, at;
    memset(S_SEED, 0, 1057);
    memset(S_SEED, 0xFD, 7);
    for (i = 7; i < 17; i++) S_SEED[i] = DIV_REG % 0xFD;
    memset(S_PARTY, 0xFD, 6); memset(S_PATCH, 0xFD, 3); memset(S_MAIL, 0x20, 5);
    memcpy(S_PARTY + 6, (void *)0xD47Du, 11);
    memcpy(S_PARTY + 17, (void *)0xDCD7u, 8);
    memcpy(S_PARTY + 25, (void *)0xD47Bu, 2);
    memcpy(S_PARTY + 27, DATA, 288 + 66 + 66);
    for (i = 0; i < COUNT; i++)
    {
        memcpy(S_MAIL + 5 + 33 * i, MAIL + 47 * i, 33);
        memcpy(S_MAIL + 203 + 14 * i, MAIL + 47 * i + 33, 14);
    }
    at = 10;
    for (i = 0; i < 290; i++)
    {
        if (i == 252) S_PATCH[at++] = 0xFF;
        if (S_PARTY[25 + i] == 0xFE) { S_PARTY[25 + i] = 0xFF; S_PATCH[at++] = i % 252 + 1; }
    }
    S_PATCH[at] = 0xFF;
    for (i = 5; i < 203; i++) if (S_MAIL[i] == 0xFE) S_MAIL[i] = 0x21;
    at = 287;
    for (i = 0; i < 84; i++) if (S_MAIL[203 + i] == 0xFE) { S_MAIL[203 + i] = 0xFF; S_MAIL[at++] = i + 1; }
    S_MAIL[at] = 0xFF;
}

/* The received party, tidied in place. R_PARTY[0] becomes the trainer's name. */
static void Unpack(void)
{
    uint16_t at = 0, n = 0;
    uint8_t part = 0;
    while (at < 450 && (R_PARTY[at] == 0 || R_PARTY[at] >= 0xFD)) at++;
    for (; at < 450; at++) if (R_PARTY[at] != 0xFE) R_PARTY[n++] = R_PARTY[at];
    for (at = 0; part < 2 && at < 200; at++)
    {
        const uint8_t c = R_PATCH[at];
        if (c == 0xFF) part++;
        else if (c != 0 && c < 0xFD) R_PARTY[19 + (part ? 252 : 0) + c - 1] = 0xFE;
    }
    at = 0; n = 0;
    while (at < 390 && R_MAIL[at] != 0x20) at++;
    while (at < 390 && (R_MAIL[at] == 0x20 || R_MAIL[at] == 0xFE)) at++;
    for (; at < 390; at++) R_MAIL[n++] = R_MAIL[at];
    for (at = 0; at < 198; at++) if (R_MAIL[at] == 0x21) R_MAIL[at] = 0xFE;
    for (at = 282; R_MAIL[at] != 0xFF && at < 390; at++) R_MAIL[198 + R_MAIL[at] - 1] = 0xFE;
    MEM(0xD280u) = R_PARTY[11];
}

static void Swap(uint8_t mine, uint8_t theirs)
{
    const uint8_t gone = SPECIES[mine];
    const uint8_t last = COUNT - 1;
    uint8_t check = 0;
    for (uint8_t i = mine; i < last; i++)
    {
        SPECIES[i] = SPECIES[i + 1];
        memcpy(DATA + 48 * i, DATA + 48 * (i + 1), 48);
        memcpy(OTS + 11 * i, OTS + 11 * (i + 1), 11);
        memcpy(NICKS + 11 * i, NICKS + 11 * (i + 1), 11);
        memcpy(MAIL + 47 * i, MAIL + 47 * (i + 1), 47);
    }
    memcpy(MAIL + 47 * last, R_MAIL + 33 * theirs, 33);
    memcpy(MAIL + 47 * last + 33, R_MAIL + 198 + 14 * theirs, 14);
    Clear();
    Frames(200); Frames(200);
    SPECIES[last] = R_PARTY[12 + theirs];
    memcpy(DATA + 48 * last, R_PARTY + 21 + 48 * theirs, 48);
    memcpy(OTS + 11 * last, R_PARTY + 309 + 11 * theirs, 11);
    memcpy(NICKS + 11 * last, R_PARTY + 375 + 11 * theirs, 11);
    DATA[48 * last + 27] = 70;
    if (fault == 4) DATA[48 * last + 8] ^= 1;
    if (gone == 151 || SPECIES[last] == 151) check = 1;
    else if (gone == 251 || SPECIES[last] == 251) check = 2;
    do { Frames(50); Nibble(0x70, check); } while (check && other_action != check);
    SaveParty();
    if (fault == 2) MEM(0xBA65u + 9) ^= 0xFF;
    if (fault == 3) for (;;) { }
    Frames(150);
}

/* ------------------------------------------------------------ the link room */

static void Menu(void)
{
    Clear();
    Text(1, 16, "CANCEL");
    Text(10, 17, "CANCEL");
    MONTYPE = 0;
}

/* The player's pick: a slot, or 0x0F. */
static uint8_t Choose(void)
{
    MONTYPE = 0; CURSOR = 1;
    for (;;)
    {
        TILE(9, 17) = 0x7F;
        const uint8_t k = Press();
        if (k & J_DOWN) { if (CURSOR < COUNT) CURSOR++; }
        else if (k & J_UP)
        {
            if (CURSOR > 1) { CURSOR--; continue; }
            TILE(9, 17) = 0xED;
            if (Press() & J_A) return 0x0F;
        }
        else if (k & J_A)
        {
            const uint8_t slot = CURSOR - 1;
            uint8_t trade = 0;
            Text(2, 16, "STATS     TRADE");
            for (;;)
            {
                TILE(1, 16) = trade ? 0x7F : 0xED; TILE(11, 16) = trade ? 0xED : 0x7F;
                const uint8_t j = Press();
                if (j & J_RIGHT) trade = 1;
                if (j & J_LEFT) trade = 0;
                if (j & J_B) break;
                if ((j & J_A) && trade) return slot;
            }
            Menu();
            CURSOR = slot + 1;
        }
    }
}

static void Console(void)
{
    for (;;)
    {
        Clear();
        Pack();
        Frames(2);
        uint8_t ok = Timed(0x70, 5, 768, 128);
        if (ok) { Frames(26); ok = other_mode == 5; }
        if (ok) ok = Timed(0x70, 6, 50, 12) && other_mode == 6;
        if (!ok) return;
        Frames(3);
        IE_REG = SIO_IFLAG;
        Block(S_SEED, R_SEED, 17, 0);
        Block(S_PARTY, R_PARTY, 450, 0);
        Block(S_PATCH, R_PATCH, 200, 0);
        Block(S_MAIL, R_MAIL, 390, 1);
        IF_REG = 0;
        IE_REG = SIO_IFLAG | VBL_IFLAG;
        Unpack();
        Frames(40);
        for (;;)
        {
            Menu();
            const uint8_t slot = Choose();
            Frames(50);
            Nibble(0x70, slot);
            if (slot == 0x0F)
            {
                if (other_mode != 0x0F) continue;
                SB_REG = 0; send = 0; SC_REG = 0x01; SC_REG = 0x81;
                Clear();
                Frames(30);
                return;
            }
            if (other_mode == 0x0F) continue;
            const uint8_t theirs = other_mode;
            Frames(100);
            Clear();
            Text(12, 8, "TRADE"); Text(12, 10, "CANCEL"); TILE(11, 8) = 0xED;
            CURSOR = 1;
            uint8_t k;
            do k = Press(); while (!(k & (J_A | J_B)));
            Frames(50);
            Nibble(0x70, k & J_A ? 2 : 1);
            if (k & J_B) { Frames(100); continue; }
            if (other_mode == 1 && fault != 1) { Frames(100); continue; }
            Swap(slot, theirs);
            break;
        }
    }
}

/* False: no link. */
static uint8_t Attendant(void)
{
    Text(1, 14, "TRADE"); 
    if (!YesNo()) return 0;
    STATUS = 0xFF; SB_REG = 2; receive = 0; Listen();
    Frames(3);
    uint16_t left = 511;
    while (STATUS == 0xFF)
    {
        if (--left == 0) { CloseLink(); return 0; }
        SB_REG = 2; receive = 0; Listen();
        SB_REG = 1; SC_REG = 0x01; SC_REG = 0x81;
        vsync();
    }
    send = 0; vsync(); send = 0;
    Frames(50);
    Text(1, 14, "SAVE");
    if (!YesNo()) { CloseLink(); return 0; }
    SaveGame();
    Frames(30);
    if (!Timed(0x60, 1, 768, 128) || other_mode == 0) { CloseLink(); return 0; }
    Frames(2);
    do
    {
        for (uint8_t i = 0; i < 3; i++) { vsync(); body[i] = Exchange(i < 2 ? 0xD1 : 0, 0); }
    } while ((body[1] & 0xF0) != 0xD0 && (body[2] & 0xF0) != 0xD0);
    send = 0; vsync(); send = 0;
    if (((body[1] & 0xF0) == 0xD0 ? body[1] : body[2]) != 0xD1) { CloseLink(); return 0; }
    return 1;
}

/* ------------------------------------------------------------ walking */

static uint8_t Solid(uint8_t x, uint8_t y)
{
    if (MAP == 1) return x > 15 || y > 7 || y < 3 || (y == 5 && x > 2 && x < 9);
    return x > 9 || y > 7 || y < 3 || (y < 6 && (x == 4 || x == 5)) || (x == 3 && y == 4 && STATUS == 1);
}

static void Enter(uint8_t map, uint8_t x, uint8_t y)
{
    MAP_STATUS = 1;
    Frames(40);
    MAP = map; PX = x; PY = y;
    MAP_STATUS = 2;
}

static void Overworld(void)
{
    Clear();
    MAP_STATUS = 2;
    SCRIPT = 0;
    for (;;)
    {
        vsync();
        const uint8_t k = joypad();
        uint8_t x = PX, y = PY, want;
        if (k & J_A)
        {
            while (joypad() & J_A) vsync();
            if (MAP == 1 && x == 5 && y == 3 && FACING == 4)
            {
                SCRIPT = 0xFF;
                if (Attendant()) { Clear(); Frames(60); Enter(2, 4, 7); FACING = 4; }
                Clear();
                SCRIPT = 0;
            }
            else if (MAP == 2 && ((x == 6 && y == 4 && FACING == 8) || (x == 3 && y == 4 && FACING == 12)))
            {
                SCRIPT = 0xFF;
                Console();
                Clear();
                SCRIPT = 0;
            }
            continue;
        }
        if (k & J_DOWN) { want = 0; y++; }
        else if (k & J_UP) { want = 4; y--; }
        else if (k & J_LEFT) { want = 8; x--; }
        else if (k & J_RIGHT) { want = 12; x++; }
        else continue;
        if (FACING != want) { FACING = want; Frames(8); continue; }
        if (MAP == 2 && PY == 7 && want == 0 && (PX == 4 || PX == 5))
        {
            SCRIPT = 0xFF;
            Enter(1, 5, 1);
            CloseLink();
            Frames(48);
            PY = 3; FACING = 0;
            SCRIPT = 0;
            continue;
        }
        if (Solid(x, y)) continue;
        PX = x; PY = y;
        /* Poison takes 1 HP; the game does it every fourth step, outside the trade room. */
        if (MAP == 1) for (uint8_t i = 0; i < COUNT; i++) if ((DATA[48 * i + 32] & 8) && DATA[48 * i + 35] > 1) DATA[48 * i + 35]--;
        Frames(16);
    }
}

void main(void)
{
    disable_interrupts();
    STATUS = 0xFF;
    fault = 0;
    MAP_STATUS = 0; SCRIPT = 0; MONTYPE = 0; CURSOR = 0;
    Clear();
    IF_REG = 0;
    set_interrupts(SIO_IFLAG | VBL_IFLAG);
    enable_interrupts();
    DISPLAY_ON;
    ENABLE_RAM;
    Text(5, 5, "TITLE");
    while (!(Press() & (J_START | J_A))) { }
    Clear();
    Text(2, 2, "CONTINUE");
    while (!(Press() & J_A)) { }
    SWITCH_RAM(1);
    memcpy((void *)0xDCD7u, (void *)0xA865u, PARTY_LEN);
    memcpy((void *)0xD47Bu, (void *)0xA009u, 13);
    GROUP = MEM(0xA843u); MAP = MEM(0xA844u); PY = MEM(0xA845u); PX = MEM(0xA846u);
    SWITCH_RAM(0);
    /* As the game: letters come back from the backup, and a new day wears off Pokerus. */
    memcpy(MAIL, MAIL_BACKUP, 282);
    for (uint8_t i = 0; i < COUNT; i++) if (DATA[48 * i + 28] & 0x0F) DATA[48 * i + 28]--;
    fault = MEM(0xA300u);
    FACING = 0;
    Frames(60);
    Overworld();
}
