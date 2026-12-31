// trade_wire.c: see trade_wire.h. Released under the GNU General Public License v3.0.
#include "trade_wire.h"

#include <stddef.h>
#include <string.h>

enum {
    // The party block after its preamble: trainer, count, list, end mark, ID, data, trainers, nicknames.
    kPreambleLen = 6,
    kListLen = 1 + kTrade_PartyMax + 1,
    kIdAt = kTrade_NameLen + kListLen,
    kDataAt = kIdAt + 2,
    kOtAt = kDataAt + kTrade_PartyMax * kTrade_DataLen,
    kNickAt = kOtAt + kTrade_PartyMax * kTrade_NameLen,
    kBodyLen = kNickAt + kTrade_PartyMax * kTrade_NameLen,

    // What the two patch lists cover: the ID and the six Pokemon.
    kPatchedLen = 2 + kTrade_PartyMax * kTrade_DataLen,
    kPatchPart1 = 252,
    kPatchPreamble = 3,
    kPatchListsAt = 10,

    kMailPreambleLen = 5,
    kMailTexts = kTrade_PartyMax * kTrade_MailTextLen,
    kMailInfos = kTrade_PartyMax * kTrade_MailInfoLen,
    kMailInfoKind = kTrade_MailInfoLen - 1,
};

// ---------------------------------------------------------------- checks

static unsigned Get16(const uint8_t *at) { return ((unsigned)at[0] << 8) | at[1]; }

static bool IsMail(uint8_t item) { return item == 0x9E || (item >= 0xB5 && item <= 0xBD); }

static bool IsItem(uint8_t item)
{
    static const uint8_t unused[] = {
        0x19, 0x2D, 0x32, 0x5A, 0x64, 0x78, 0x87, 0x88, 0x89, 0x8D, 0x8E, 0x91, 0x93, 0x94, 0x95,
        0x99, 0x9A, 0x9B, 0xA2, 0xAB, 0xB0, 0xB3, 0xBE, 0xC3, 0xDC,
    };
    if (item == 0 || item > 0xF9) return false;
    return memchr(unused, item, sizeof(unused)) == NULL;
}

// Letters, digits and marks of the English games. The digits 7, 8 and 9 are
// FD, FE and FF, which a name can't carry over the cable.
static bool IsNameChar(uint8_t c)
{
    return (c >= 0x7F && c <= 0xB9) || (c >= 0xC0 && c <= 0xC5) || (c >= 0xD0 && c <= 0xD6) ||
           (c >= 0xE0 && c <= 0xE3) || (c >= 0xE6 && c <= 0xEA) || (c >= 0xEF && c <= 0xFC);
}

static bool NameOk(const uint8_t *name)
{
    for (int i = 0; i < kTrade_NameLen; i++)
    {
        if (name[i] == kTrade_NameEnd) return i > 0;
        if (!IsNameChar(name[i])) return false;
    }
    return false;
}

bool TradeMon_HoldsMail(const TradeMon_t *m) { return IsMail(m->data[kTradeData_Item]); }

TradeCheck_t TradeMon_Check(const TradeMon_t *m)
{
    const uint8_t *d = m->data;
    const uint8_t species = d[kTradeData_Species];
    if (species < 1 || species > kTrade_Species) return kTradeCheck_Species;
    if (m->listed != species && m->listed != kTrade_Egg) return kTradeCheck_Species;
    if (d[kTradeData_Item] != 0 && !IsItem(d[kTradeData_Item])) return kTradeCheck_Item;

    int moves = 0;
    for (int i = 0; i < 4; i++)
    {
        const uint8_t move = d[kTradeData_Moves + i];
        if (move == 0) continue;
        if (move > kTrade_Moves) return kTradeCheck_Moves;
        for (int j = 0; j < i; j++)
            if (d[kTradeData_Moves + j] == move) return kTradeCheck_Moves;
        moves++;
    }
    if (moves == 0) return kTradeCheck_Moves;

    if (d[kTradeData_Level] < 1 || d[kTradeData_Level] > 100) return kTradeCheck_Level;
    if (Get16(&d[kTradeData_MaxHp]) == 0) return kTradeCheck_Stats;
    if (Get16(&d[kTradeData_Hp]) > Get16(&d[kTradeData_MaxHp])) return kTradeCheck_Hp;
    for (int i = 0; i < 5; i++)
        if (Get16(&d[kTradeData_Stats + 2 * i]) == 0) return kTradeCheck_Stats;
    if (!NameOk(m->ot) || !NameOk(m->nick)) return kTradeCheck_Name;

    if (TradeMon_HoldsMail(m))
    {
        // The game skips every 20 and FE before the first letter's text.
        if (m->mail[0] == kTradeByte_MailPreamble || m->mail[0] == kTradeByte_NoData) return kTradeCheck_Mail;
        if (memchr(m->mail, kTrade_NameEnd, kTrade_MailTextLen) == NULL) return kTradeCheck_Mail;
        if (m->mail[kTrade_MailTextLen + kMailInfoKind] != d[kTradeData_Item]) return kTradeCheck_Mail;
    }
    return kTradeCheck_Ok;
}

TradeCheck_t TradeParty_Check(const TradeParty_t *p)
{
    if (p->count < 1 || p->count > kTrade_PartyMax) return kTradeCheck_Count;
    if (!NameOk(p->name)) return kTradeCheck_Name;
    for (int i = 0; i < p->count; i++)
    {
        const TradeCheck_t c = TradeMon_Check(&p->mon[i]);
        if (c != kTradeCheck_Ok) return c;
    }
    return kTradeCheck_Ok;
}

// ---------------------------------------------------------------- the placeholder

static void PutName(uint8_t *out, const char *capitals)
{
    memset(out, kTrade_NameEnd, kTrade_NameLen);
    for (int i = 0; capitals[i] != '\0' && i < kTrade_NameLen - 1; i++)
        out[i] = (uint8_t)(0x80 + (capitals[i] - 'A'));
}

void TradeParty_Placeholder(TradeParty_t *p)
{
    memset(p, 0, sizeof(*p));
    PutName(p->name, "HALCYON");
    p->count = 1;
    TradeMon_t *m = &p->mon[0];
    uint8_t *d = m->data;
    m->listed = d[kTradeData_Species] = 132;    // Ditto, which knows Transform (10 PP)
    d[kTradeData_Moves] = 144;
    d[kTradeData_Pp] = 10;
    d[kTradeData_Exp + 2] = 125;                // 5 cubed: level 5
    d[kTradeData_Dvs] = d[kTradeData_Dvs + 1] = 0x88;
    d[kTradeData_Happiness] = 70;
    d[kTradeData_Level] = 5;
    // All its base stats are 48. HP: 2 x 48 x 5 / 100 + 5 + 10. Others: 2 x (48 + 8) x 5 / 100 + 5.
    d[kTradeData_Hp + 1] = d[kTradeData_MaxHp + 1] = 19;
    for (int i = 0; i < 5; i++) d[kTradeData_Stats + 2 * i + 1] = 10;
    PutName(m->ot, "HALCYON");
    PutName(m->nick, "DITTO");
}

// ---------------------------------------------------------------- to the cable

// Bytes after the end mark are cleaned: names have no patch list, and the game
// drops an FE there, which would move everything after it.
static void CopyName(uint8_t *out, const uint8_t *in)
{
    int i = 0;
    for (; i < kTrade_NameLen && in[i] != kTrade_NameEnd; i++) out[i] = in[i];
    for (; i < kTrade_NameLen; i++) out[i] = kTrade_NameEnd;
}

static bool EncodePatches(uint8_t *patched, uint8_t *patch)
{
    memset(patch, 0, kTradeWire_PatchLen);
    memset(patch, kTradeByte_Preamble, kPatchPreamble);
    unsigned at = kPatchListsAt;
    for (unsigned i = 0; i < kPatchedLen; i++)
    {
        if (i == kPatchPart1) patch[at++] = kTradeByte_Patched;
        if (patched[i] != kTradeByte_NoData) continue;
        if (at + 2 >= kTradeWire_PatchLen) return false;    // keep room for both end marks
        patched[i] = kTradeByte_Patched;
        patch[at++] = (uint8_t)(i < kPatchPart1 ? i + 1 : i - kPatchPart1 + 1);
    }
    patch[at] = kTradeByte_Patched;
    return true;
}

static void EncodeMail(const TradeParty_t *p, uint8_t *out)
{
    memset(out, 0, kTradeWire_MailLen);
    memset(out, kTradeByte_MailPreamble, kMailPreambleLen);
    uint8_t *texts = &out[kMailPreambleLen];
    uint8_t *infos = &texts[kMailTexts];
    uint8_t *patch = &infos[kMailInfos];
    for (int i = 0; i < p->count; i++)
    {
        const TradeMon_t *m = &p->mon[i];
        if (!TradeMon_HoldsMail(m)) continue;
        memcpy(&texts[i * kTrade_MailTextLen], m->mail, kTrade_MailTextLen);
        memcpy(&infos[i * kTrade_MailInfoLen], &m->mail[kTrade_MailTextLen], kTrade_MailInfoLen);
    }
    for (int i = 0; i < kMailTexts; i++)
        if (texts[i] == kTradeByte_NoData) texts[i] = kTradeByte_MailPatched;
    for (int i = 0; i < kMailInfos; i++)
    {
        if (infos[i] != kTradeByte_NoData) continue;
        infos[i] = kTradeByte_Patched;
        *patch++ = (uint8_t)(i + 1);
    }
    *patch = kTradeByte_Patched;
}

bool TradeWire_Encode(const TradeParty_t *p, TradeWire_t *w)
{
    if (TradeParty_Check(p) != kTradeCheck_Ok) return false;
    memset(w->party, 0, sizeof(w->party));
    memset(w->party, kTradeByte_Preamble, kPreambleLen);
    uint8_t *b = &w->party[kPreambleLen];
    CopyName(b, p->name);
    b[kTrade_NameLen] = p->count;
    for (int i = 0; i < p->count; i++)
    {
        const TradeMon_t *m = &p->mon[i];
        b[kTrade_NameLen + 1 + i] = m->listed;
        memcpy(&b[kDataAt + i * kTrade_DataLen], m->data, kTrade_DataLen);
        CopyName(&b[kOtAt + i * kTrade_NameLen], m->ot);
        CopyName(&b[kNickAt + i * kTrade_NameLen], m->nick);
    }
    b[kTrade_NameLen + 1 + p->count] = 0xFF;
    memcpy(&b[kIdAt], p->id, 2);
    if (!EncodePatches(&b[kIdAt], w->patch)) return false;
    EncodeMail(p, w->mail);
    return true;
}

// ---------------------------------------------------------------- from the cable

static bool IsFiller(uint8_t c) { return c == 0 || c == kTradeByte_Preamble || c == kTradeByte_NoData; }

static bool DecodePatches(const uint8_t *patch, uint8_t *patched)
{
    int part = 0;
    for (int i = 0; i < kTradeWire_PatchLen; i++)
    {
        const uint8_t c = patch[i];
        if (IsFiller(c)) continue;
        if (c == kTradeByte_Patched)
        {
            if (++part == 2) return true;
            continue;
        }
        const int at = (part == 0 ? 0 : kPatchPart1) + c - 1;
        if (at >= kPatchedLen) return false;
        patched[at] = kTradeByte_NoData;
    }
    return false;
}

static bool DecodeMail(const uint8_t *in, TradeParty_t *p)
{
    int at = 0;
    while (at < kTradeWire_MailLen && in[at] != kTradeByte_MailPreamble) at++;
    while (at < kTradeWire_MailLen && (in[at] == kTradeByte_MailPreamble || in[at] == kTradeByte_NoData)) at++;
    if (at + kMailTexts + kMailInfos >= kTradeWire_MailLen) return false;
    const uint8_t *texts = &in[at];
    const uint8_t *infos = &texts[kMailTexts];
    uint8_t info[kMailInfos];
    memcpy(info, infos, sizeof(info));
    at += kMailTexts + kMailInfos;
    for (;; at++)
    {
        if (at == kTradeWire_MailLen) return false;
        if (in[at] == kTradeByte_Patched) break;
        if (in[at] < 1 || in[at] > kMailInfos) return false;
        info[in[at] - 1] = kTradeByte_NoData;
    }
    for (int i = 0; i < p->count; i++)
    {
        TradeMon_t *m = &p->mon[i];
        if (!TradeMon_HoldsMail(m)) continue;
        for (int j = 0; j < kTrade_MailTextLen; j++)
        {
            const uint8_t c = texts[i * kTrade_MailTextLen + j];
            m->mail[j] = c == kTradeByte_MailPatched ? kTradeByte_NoData : c;
        }
        memcpy(&m->mail[kTrade_MailTextLen], &info[i * kTrade_MailInfoLen], kTrade_MailInfoLen);
    }
    return true;
}

bool TradeWire_Decode(const TradeWire_t *w, TradeParty_t *p)
{
    uint8_t b[kBodyLen];
    int at = 0, n = 0;
    while (at < kTradeWire_PartyLen && IsFiller(w->party[at])) at++;
    for (; at < kTradeWire_PartyLen && n < kBodyLen; at++)
        if (w->party[at] != kTradeByte_NoData) b[n++] = w->party[at];
    if (n < kBodyLen) return false;

    memset(p, 0, sizeof(*p));
    p->count = b[kTrade_NameLen];
    if (p->count < 1 || p->count > kTrade_PartyMax) return false;
    if (b[kTrade_NameLen + 1 + p->count] != 0xFF) return false;
    if (!DecodePatches(w->patch, &b[kIdAt])) return false;

    CopyName(p->name, b);
    memcpy(p->id, &b[kIdAt], 2);
    for (int i = 0; i < p->count; i++)
    {
        TradeMon_t *m = &p->mon[i];
        m->listed = b[kTrade_NameLen + 1 + i];
        memcpy(m->data, &b[kDataAt + i * kTrade_DataLen], kTrade_DataLen);
        CopyName(m->ot, &b[kOtAt + i * kTrade_NameLen]);
        CopyName(m->nick, &b[kNickAt + i * kTrade_NameLen]);
    }
    return DecodeMail(w->mail, p);
}
