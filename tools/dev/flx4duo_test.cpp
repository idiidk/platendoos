// Tests mods/flx4duo.h (two DDJ-FLX4s): which controller is which, their decks, the shared crossfader, the beat FX echo.
//   clang++ -std=c++20 -Wall -o $TMPDIR/flx4duo_test tools/dev/flx4duo_test.cpp && $TMPDIR/flx4duo_test
#include "../../mods/flx4duo.h"
#include <cstdio>

using namespace flx4duo;
static int failed, checks;
#define CHECK(x) (checks++, (x) ? (void)0 : (void)(failed++, printf("FAILED line %d: %s\n", __LINE__, #x)))

int main() {
    int d1, d2, d3;
    void *a = &d1, *b = &d2, *c = &d3;
    // decks: every deck on exactly one side, a side keeps left/right
    for (bool sw : {false, true}) {
        int seen = 0;
        for (int s = 0; s < 4; s++) seen |= 1 << pairDeck(s, sw), CHECK((pairDeck(s, sw) & 1) == (s & 1));
        CHECK(seen == 15);
    }
    CHECK(pairDeck(0, false) == 0 && pairDeck(1, false) == 1 && pairDeck(2, false) == 2 && pairDeck(3, false) == 3);
    CHECK(pairDeck(0, true) == 2 && pairDeck(3, true) == 1);
    // names
    CHECK(sameModel("DDJ-FLX4", "DDJ-FLX4") && sameModel("DDJ-FLX4-2", "DDJ-FLX4") && sameModel("2- DDJ-FLX4", "DDJ-FLX4"));
    CHECK(!sameModel("DDJ-FLX4-", "DDJ-FLX4") && !sameModel("DDJ-FLX4-2x", "DDJ-FLX4") && !sameModel("DDJ-FLX6", "DDJ-FLX4") && !sameModel("DDJ-FLX", "DDJ-FLX4"));
    CHECK(!sameModel("- DDJ-FLX4", "DDJ-FLX4") && !sameModel("2x- DDJ-FLX4", "DDJ-FLX4") && !sameModel("2- DDJ-FLX6", "DDJ-FLX4"));
    // units
    { void* now[2] = {nullptr, nullptr}; auto u = assign(now, {a}); CHECK(u.dev[0] == a && !u.dev[1] && !u.moved); }
    { void* now[2] = {nullptr, nullptr}; auto u = assign(now, {a, b}); CHECK(u.dev[0] == a && u.dev[1] == b); }
    { void* now[2] = {a, nullptr}; auto u = assign(now, {b, a}); CHECK(u.dev[0] == a && u.dev[1] == b && !u.moved); }
    { void* now[2] = {a, b}; auto u = assign(now, {a}); CHECK(u.dev[0] == a && !u.dev[1] && !u.moved); }
    { void* now[2] = {a, b}; auto u = assign(now, {b}); CHECK(u.dev[0] == b && !u.dev[1] && u.moved); }
    { void* now[2] = {a, b}; auto u = assign(now, {c, b}); CHECK(u.dev[0] == b && u.dev[1] == c && u.moved); }
    { void* now[2] = {a, b}; auto u = assign(now, {}); CHECK(!u.dev[0] && !u.dev[1] && !u.moved); }
    { void* now[2] = {a, b}; auto u = assign(now, {a, b, c}); CHECK(u.dev[0] == a && u.dev[1] == b); }
    // crossfader
    {
        Crossfader x;
        CHECK(x.msb(0, 64) && x.lsb(0));
        CHECK(x.msb(0, 100));
        CHECK(!x.msb(1, 0) && !x.lsb(1));   // the second's is elsewhere
        CHECK(!x.msb(1, 50));
        CHECK(x.msb(1, 110) && x.lsb(1));   // moved across it
        CHECK(!x.lsb(0) && !x.msb(0, 90));  // now the first has to catch up
        CHECK(x.msb(0, 109));               // close to it
        x.forget(1);
        CHECK(!x.msb(1, 20) && x.msb(0, 40));
    }
    {
        Crossfader x;
        x.msb(0, 10), x.msb(1, 11);
        x.moved();
        CHECK(x.msb(0, 60));  // the one left has it
    }
    // beat FX sent on both channels counts once; a later or another press isn't an echo
    {
        FxEcho e;
        CHECK(!e.echo(0x94, 0x47, 0x7F, 1.000) && e.echo(0x95, 0x47, 0x7F, 1.001));
        CHECK(!e.echo(0x94, 0x47, 0x00, 1.100) && e.echo(0x95, 0x47, 0x00, 1.101));
        CHECK(!e.echo(0x94, 0x47, 0x7F, 2.0) && !e.echo(0x95, 0x47, 0x7F, 2.1));
        CHECK(!e.echo(0x94, 0x4A, 0x7F, 3.0) && !e.echo(0x94, 0x4A, 0x7F, 3.001));
    }
    printf("%d checks, %d failed\n", checks, failed);
    return failed != 0;
}
