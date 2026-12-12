#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rom_browser_scroll.h"
#include "rom_title.h"

/* Halcyon letter jump: a sorted game folder with a subfolder first. */
static const char *const kJumpNames[] = {
    "_Favourites", "1942 (USA).gb", "Alleyway (World).gb", "Asteroids (USA).gb",
    "Batman (USA).gb", "Bomberman GB (USA).gb", "Dr. Mario (World).gb",
    "Legend of Zelda, The - Link's Awakening (USA).gb", "Tetris (World).gb" };
static const char *JumpName(size_t I) { return kJumpNames[I]; }
static bool JumpDir(size_t I) { return I == 0; }

static void TestJumpLetter(void) {
    const size_t N = sizeof(kJumpNames) / sizeof(kJumpNames[0]);
    /* Right: next group's first game; from the folder, the first game. */
    assert(RomBrowserScroll_JumpLetter(N, 0, 1, JumpName, JumpDir) == 1);
    assert(RomBrowserScroll_JumpLetter(N, 1, 1, JumpName, JumpDir) == 2);   /* 0-9 -> A */
    assert(RomBrowserScroll_JumpLetter(N, 2, 1, JumpName, JumpDir) == 4);   /* A -> B */
    assert(RomBrowserScroll_JumpLetter(N, 3, 1, JumpName, JumpDir) == 4);
    assert(RomBrowserScroll_JumpLetter(N, 6, 1, JumpName, JumpDir) == 7);   /* D -> L (title drops nothing: "Legend") */
    assert(RomBrowserScroll_JumpLetter(N, 8, 1, JumpName, JumpDir) == 1);   /* T wraps to 0-9, skipping the folder */
    /* Left: previous group's first game, wrapping. */
    assert(RomBrowserScroll_JumpLetter(N, 5, -1, JumpName, JumpDir) == 2);  /* mid B -> first A */
    assert(RomBrowserScroll_JumpLetter(N, 4, -1, JumpName, JumpDir) == 2);
    assert(RomBrowserScroll_JumpLetter(N, 2, -1, JumpName, JumpDir) == 1);  /* A -> 0-9 */
    assert(RomBrowserScroll_JumpLetter(N, 1, -1, JumpName, JumpDir) == 8);  /* 0-9 wraps to T */
    assert(RomBrowserScroll_JumpLetter(N, 0, -1, JumpName, JumpDir) == 8);  /* folder -> last group */
    /* Nothing to jump to. */
    assert(RomBrowserScroll_JumpLetter(0, 0, 1, JumpName, JumpDir) == 0);
    assert(RomBrowserScroll_JumpLetter(1, 0, 1, JumpName, JumpDir) == 0);
    assert(RomBrowserScroll_JumpLetter(2, 1, 1, JumpName, JumpDir) == 1);   /* a single game */
    assert(RomBrowserScroll_JumpLetter(3, 2, -1, JumpName, JumpDir) == 1);  /* A -> 0-9 in a short list */
}

int main(void) {
    TestJumpLetter();
    RomBrowserScroll_t s = {0};
    RomBrowserScrollStep_t step = RomBrowserScroll_Update(&s, 0, kScrollDown, kScrollDown);
    assert(step.Steps == 1 && step.Wrap);
    for (unsigned t = 10; t < 350; t += 10) assert(!RomBrowserScroll_Update(&s,t,2,0).Steps);
    assert(RomBrowserScroll_Update(&s,350,2,0).Steps == 1 && s.Rate == 5);
    unsigned count = 0;
    for (unsigned t = 360; t <= 5000; t += 10) {
        step = RomBrowserScroll_Update(&s,t,2,0); count += step.Steps;
        assert(!step.Wrap && step.Steps >= 0 && step.Steps <= 1);
        if (t == 1190) assert(s.Rate == 5);
        if (t == 1200 || t == 2490) assert(s.Rate == 12);
        if (t == 2500 || t == 3990) assert(s.Rate == 30);
        if (t == 4000) assert(s.Rate == 60);
    }
    assert(count == 124); /* 4.25 + 15.6 + 45 + 60 repeats, rounded down. */
    assert(!RomBrowserScroll_Update(&s,5010,0,0).Steps && s.Rate == 0);
    assert(!RomBrowserScroll_Update(&s,9000,0,0).Steps);
    assert(RomBrowserScroll_Update(&s,9010,1,1).Steps == -1 && s.Rate == 0);
    assert(!RomBrowserScroll_Update(&s,9020,3,2).Steps && s.Rate == 0);
    assert(RomBrowserScroll_Update(&s,9030,2,0).Steps == 1 && s.Rate == 0);
    RomBrowserScroll_Reset(&s,2);
    assert(!RomBrowserScroll_Update(&s,10000,2,2).Steps);
    assert(!RomBrowserScroll_Update(&s,10010,0,0).Steps);
    assert(RomBrowserScroll_Update(&s,10020,0,2).Steps == 1); /* tap released between frames */
    assert(!RomBrowserScroll_Update(&s,10030,0,0).Steps);
    assert(RomBrowserScroll_Update(&s,10040,2,2).Steps == 1);
    assert(RomBrowserScroll_Update(&s,60000,2,0).Steps <= 4); /* long task stall */
    assert(!RomBrowserScroll_Update(&s,100,2,0).Steps); /* clock rollback */
    for (int dir = -1; dir <= 1; dir += 2) {
        s = (RomBrowserScroll_t){0}; unsigned mask=dir<0?1:2;
        assert(RomBrowserScroll_Update(&s,0,mask,mask).Steps == dir);
        int total=0;
        for (unsigned t=30;t<6000;t+=30) total+=RomBrowserScroll_Update(&s,t,mask,0).Steps;
        assert(total * dir >= 180 && total * dir <= 190);
    }
    assert(RomTitle_IsDemo("Game (World) (Demo).gb"));
    assert(RomTitle_IsDemo("Game [KIOSK].gbc"));
    assert(RomTitle_IsDemo("Game (Demo v1.2).gb"));
    assert(!RomTitle_IsDemo("Demolition Man (World).gb"));
    assert(!RomTitle_IsDemo("Game (Demographic).gb"));
    assert(!RomTitle_IsDemo("/Demo (Kiosk)/Game (World).gb"));
    char title[256], letter[2];
    RomTitle_Make("  _Pokemon_Crystal.gbc",false,title,sizeof(title));
    assert(!strcmp(title,"POKEMON CRYSTAL"));
    assert(!strcmp(RomTitle_Group(title,false,letter),"P"));
    RomTitle_Show("  _Pokemon_Crystal (USA).gbc",false,title,sizeof(title)); assert(!strcmp(title,"Pokemon Crystal (USA)"));
    RomTitle_Make("Japan.v1",true,title,sizeof(title)); assert(!strcmp(title,"JAPAN.V1"));
    assert(!strcmp(RomTitle_Group(title,true,letter),"DIR"));
    assert(!strcmp(RomTitle_Group("1999",false,letter),"0-9"));
    RomTitle_Make("\xc3\xa9xample.gb",false,title,sizeof(title)); assert(!strcmp(title,"?XAMPLE"));
    assert(!strcmp(RomTitle_Group(title,false,letter),"#"));
    assert(RomTitle_Compare(" _Alpha.gb","Beta.gb",false)<0);
    assert(RomTitle_Compare("alpha.gb","alpha.gbc",false)<0);
    puts("PASS: acceleration tiers, tap/release/reversal, cancellation, stalled frames and title groups");
}
