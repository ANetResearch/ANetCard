// The certificates of "Tidings": what one has done, written out with great seriousness (content/tidings/certs.txt). Each can be carried away: the card shows a code whose
// address holds everything that is on the paper, and the page behind it draws the same certificate large. Nothing is sent anywhere: the data stand behind the "#", which a
// browser keeps to itself.
#pragma once
#include "world.h"

namespace games { class Pen; }
namespace games::tide {
class App;

inline constexpr const char* kCertBase = "https://anetresearch.github.io/ANetCardPCB/c/#";      // the one place where the address stands (the page: certificate/index.html)
enum CertKey : uint8_t { ckLanded, ckKinds, ckFamily, ckWater, ckOld, ckOlds, ckLamps, ckEmpty, ckTurtles, ckBoot, ckSize, ckBeyond, ckUnknown, ckFar, ckWorld, ckLetters, ckYears, ckGuests, ckFree, ckBoxes, ckGilts, kCertKeys };
enum CertGrade : uint8_t { cgPaper, cgInk, cgCopper, cgSilver, cgGold, cgLamp, kCertGrades };
struct CertRow { uint8_t key, grade; uint16_t from; };                   // a row of certs.txt; its number stands in every code that has been given away
struct Cert { int row = -1, what = -1, value = 0, mm10 = 0; };           // what: the family, the water or the animal
constexpr int kMostCerts = 176;

int CertRows();
const CertRow& CertAt(int row);
int CertsOf(const World& w, Cert* to, int most);                         // all that one has earned, in the order of the file
Cert* CertDesk();                                                        // room for kMostCerts of them, one for all who ask in passing (in the large memory, not in the program)
int CertBit(const Cert& c);                                              // its place in Saved::certs
const char* CertTitle(int row, bool zh);
void CertText(const World& w, const Cert& c, bool zh, char* out, int size);      // the sentence, with its numbers
void PenName(const World& w, bool zh, char* out, int size);              // the name that the player has put together from two words
int PenWords();                                                          // so many first words, and as many second ones
const char* PenWord(int which, int i, bool zh);
void DrawCert(Pen& p, App& g, const Cert& c, fl t);

// ---- the code ----
// The address with the data, as text. A certificate: what is on it. A postcard: the animal, its length, where, when.
int CertAddress(const World& w, const Cert& c, bool zh, char* out, int size);
int CardAddress(const World& w, int fish, int mm10, int form, int water, int minute, int sky, bool zh, char* out, int size);
int ModelAddress(const World& w, const Model& m, bool zh, char* out, int size);
struct Code { uint8_t n = 0; uint8_t bits[41 * 41 / 8 + 1] = {}; bool At(int x, int y) const { const int i = y * n + x; return bits[i >> 3] >> (i & 7) & 1; } };      // n modules square
bool MakeCode(const char* text, Code* to);                               // versions 4 to 6, correction L; false: too long
void DrawCodePage(Pen& p, App& g, const Code& c, const char* keep);         // keep: what A does there, or nullptr
void DrawCode(Pen& p, const Code& c, int x, int y);                      // two pixels a module, with its white margin
}  // namespace games::tide
