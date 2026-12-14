#pragma once
/* Reads a painted screen back as text, one line per piece: a title as "= Title", a list
 * row as "  Name  Value" ("> " when selected, "*" for a star, ">>" for an arrow, "(...)"
 * when disabled), a hint as "[A Play]". Include it before the .c files of the screens. */
#include <stdio.h>
#include <string.h>
#include "ui_paint.h"

static char Seen[2048];
static void SeeLine(const char *Line) { const size_t Used = strlen(Seen); snprintf(Seen + Used, sizeof(Seen) - Used, "%s\n", Line); }
static bool Shows(const char *Text) { return strstr(Seen, Text) != NULL; }
#define MUST_SHOW(Text) do { if (!Shows(Text)) { printf("line %d: no \"%s\" in:\n%s", __LINE__, (Text), Seen); abort(); } } while (0)
#define MUST_HIDE(Text) do { if (Shows(Text)) { printf("line %d: \"%s\" in:\n%s", __LINE__, (Text), Seen); abort(); } } while (0)

static void SeeTitle(UiPaint_t *P, const char *Text, bool Main)
{
    if (!P->Ctx) { char Line[160]; Seen[0] = '\0'; snprintf(Line, sizeof(Line), "= %.120s%s", Text, Main ? " <>" : ""); SeeLine(Line); }
    UiPaint_Title(P, Text, Main);
}
static void SeeText(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t C) { if (!P->Ctx && Text) SeeLine(Text); UiPaint_Text(P, X, Y, W, Text, Bold, C); }
static void SeeScroll(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t C, uint32_t Since) { if (!P->Ctx && Text) SeeLine(Text); UiPaint_Scroll(P, X, Y, W, Text, Bold, C, Since); }
static void SeeNote(UiPaint_t *P, int Y, const char *Text) { if (!P->Ctx && Text) SeeLine(Text); UiPaint_Note(P, Y, Text); }
static void SeeHints(UiPaint_t *P, const UiHint_t *Hints, unsigned Count)
{
    for (unsigned I = 0; !P->Ctx && I < Count; ++I) { char Line[80]; snprintf(Line, sizeof(Line), "[%s%s%s]", Hints[I].Button ? Hints[I].Button : "", Hints[I].Button ? " " : "", Hints[I].Text); SeeLine(Line); }
    UiPaint_Hints(P, Hints, Count);
}
static void SeeProgress(UiPaint_t *P, int Y, unsigned Percent) { if (!P->Ctx) { char Line[16]; snprintf(Line, sizeof(Line), "%u%%", Percent); SeeLine(Line); } UiPaint_Progress(P, Y, Percent); }
static void SeeKey(UiPaint_t *P, int X, int Y, int W, const char *Key, bool On, lv_color_t C) { if (!P->Ctx) { char Line[16]; snprintf(Line, sizeof(Line), "%s%s", On ? "key " : "", Key); SeeLine(Line); } UiPaint_Key(P, X, Y, W, Key, On, C); }
static void SeeTyped(UiPaint_t *P, const char *Text) { if (!P->Ctx) { char Line[80]; snprintf(Line, sizeof(Line), "%s_", Text); SeeLine(Line); } UiPaint_Typed(P, Text); }
static void SeeImage(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image, uint32_t Version) { if (!P->Ctx) SeeLine("(picture)"); UiPaint_Image(P, X, Y, Image, Version); }
static void SeeList(UiPaint_t *P, int Y, int RowH, unsigned Shown, unsigned Count, unsigned Selected, uint32_t Since, UiRowFn_t Get)
{
    unsigned First = Count <= Shown || Selected < Shown / 2 ? 0 : Selected - Shown / 2;
    if (Count > Shown && First > Count - Shown) First = Count - Shown;
    for (unsigned I = First; !P->Ctx && I < Count && I < First + Shown; ++I) {
        UiRow_t R = {.Name = ""};
        Get(I, &R);
        char Line[400];
        snprintf(Line, sizeof(Line), "%s%s%s%s%s%s%s%s", I == Selected ? "> " : "  ", R.Disabled ? "(" : "", R.Star ? "*" : "", R.Name ? R.Name : "", R.Disabled ? ")" : "",
                 R.Value && R.Value[0] ? "  " : "", R.Value ? R.Value : "", R.Arrow ? " >>" : "");
        SeeLine(Line);
    }
    UiPaint_List(P, Y, RowH, Shown, Count, Selected, Since, Get);
}
#define UiPaint_Title SeeTitle
#define UiPaint_Text SeeText
#define UiPaint_Scroll SeeScroll
#define UiPaint_Note SeeNote
#define UiPaint_Hints SeeHints
#define UiPaint_Progress SeeProgress
#define UiPaint_Image SeeImage
#define UiPaint_List SeeList
#define UiPaint_Key SeeKey
#define UiPaint_Typed SeeTyped
