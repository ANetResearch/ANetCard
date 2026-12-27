// For tests on the board: straight to the places that cost most, without hours of play before them. "games watch tidings", then "games jump <word>" on the console; only in builds
// with CONFIG_GAMES_JUMP. It obeys only in the game that the card plays by itself, so the owner's saved game is neither read nor written.
#if GAMES_JUMP
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app.h"
#include "film.h"
#include "model.h"
#include "works.h"

namespace games::tide {
bool App::Jump(const char* word) {
    if (!automatic) return false; auto is = [&](const char* s) { return !std::strcmp(word, s); }; Saved& s = w.s;
    // enough of everything: the best tackle, every kind of animal seen here and there, full tanks, a full shelf
    s.boat = 5; s.rod = s.line = s.reel = kLevels - 1; s.crate = 3; s.lantern = 1; s.baits = 63; s.hold_n = 0; s.works = kWorkCount; s.stamps = std::max<uint32_t>(s.stamps, 5000); s.landed = std::max<uint32_t>(s.landed, 200); s.casts = std::max<uint32_t>(s.casts, 250); s.lights = ~0ull >> (64 - kWaterCount);
    for (int i = 0; i < kFishCount; i += 3) if (!s.count[i] && kFish[i].rare != kLegend) s.count[i] = 1, s.first[i] = 1, s.best[i] = static_cast<uint16_t>(kFish[i].to * 7);
    if (!s.pets[5].mm10) { s.tanks = kMostTanks; int k = 0; for (int i = 3; i < kFishCount && k < kMostPets; i += 5) if (kFish[i].rare < kLegend && kFish[i].to < 150) s.pets[k] = {static_cast<uint16_t>(i), static_cast<uint16_t>(w.SizeOf(i, 0.6f)), static_cast<uint8_t>(k / kPerTank), 1}, ++k; }
    if (s.models[0].fish == kNoFish) for (int i = 0; i < kMostModels; ++i) { Model& m = s.models[i]; m.fish = static_cast<uint16_t>(i * 37 + 5); m.mm10 = static_cast<uint16_t>(kFish[m.fish].to * 8); m.look = static_cast<uint8_t>(i * 29); m.state = static_cast<uint8_t>(i % 7); SetPhase(&m, mpStands); }
    w.Check(); for (Told t; w.News(&t);) {} news_n_ = 0;                                                  // what all this has earned is not told
    stay_test = deep_test = false; w.sky_test = -1; film.then = pgHarbour; auto sea = [&](int place, int minute) { s.place = static_cast<uint8_t>(place); s.base = static_cast<uint8_t>(place >= kPlaces ? place : 0); s.minute = static_cast<uint16_t>(minute); Go(pgSea); };
    if (is("storm")) w.sky_test = kStormy, fight_test = 22, s.opened = 1, sea(kBlueWater, 21 * 60);                      // night, a large one is on the line; afterwards it goes on fishing in the storm
    else if (is("hole")) deep_test = true, sea(kPlaces + 39, 13 * 60);                                     // the first of the four deep waters
    else if (!std::strncmp(word, "film ", 5)) { const int n = std::atoi(word + 5); if (n < 0 || n >= FilmCount()) return false; Show(n, 5, pgHarbour); }
    else if (is("model")) stay_test = true, Go(pgModel);
    else if (is("tanks")) stay_test = true, Go(pgTanks);
    else if (is("book")) stay_test = true, Go(pgBook);
    else if (is("letter")) stay_test = true, s.mail_n ? Go(pgMail) : Go(pgBook);
    else if (is("globe")) stay_test = true, Go(pgGlobe);
    else if (is("evening")) s.minute = 18 * 60, Go(pgEvening);
    else if (is("harbour")) stay_test = true, Go(pgHarbour);
    else if (is("play")) Go(pgHarbour);
    else if (is("save")) { static Keep test("tidtest"); return test.Write(*out, &s, sizeof s, kSaveVersion); }      // as large as a real one, under a name of its own
    else return false;
    return true;
}
}  // namespace games::tide
#endif
