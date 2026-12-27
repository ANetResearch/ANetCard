// The card as the context server of its owner: who may ask, over which channel, and what is answered. No part of the system is used here; the device
// gives what is needed through Host, a computer does the same in the test (tools/context/test). docs/context-server.rst: threats, protocol, rules.
//
//   frames    first byte  1 first message of a pairing        [1][version][Noise XXpsk3, message 1]
//                         2 the end of a pairing              [2][session 4][message 3; payload: name of the computer, 0, name of the program]
//                         3 a known computer opens a channel  [3][version][Noise IK, message 1]
//                         4 a request                         [4][session 4][count 8][sealed: one JSON-RPC message]
//             answers  0x81 to 1, 0x83 to 3                   [..][session 4][message 2]
//                      0x84 a piece of an answer              [..][session 4][count 8][sealed: 1 if it is the last, else 0; text]
//                      0xEE no                                [..][reason]
//   Over the cable a frame is a line "@C <base64>", or "@C<k>/<n> <base64>" in n parts, an answer "@c <base64>"; over the network POST /ctx, each frame of the answer after its length (u16).
//   Inside is the Model Context Protocol, revision 2026-07-28 or the older ones with initialize; POST /mcp serves the same without the channel.
#pragma once

#include <cstddef>
#include <cstdint>

#include "mind_core.h"

namespace ctx {

constexpr int kComputers = 6, kGrants = 12, kSessions = 4;
constexpr int kName = 24;                    // of a computer or a program, bytes
constexpr int kDirect = 100;                 // "computer" of those that come without the channel
constexpr size_t kMostFrame = 2400;          // a request with everything around it
constexpr int kCode = 16;                    // characters of the code for a pairing without cable (80 bits)

enum class Term : uint8_t { kOnce, kHour, kDay, kAlways };
enum class Need : uint8_t { kPair, kRead, kWrite, kForget };

struct Computer { uint8_t key[32]; char name[kName + 1]; uint8_t used, spare[2]; uint32_t added, seen; };
struct Grant { uint8_t computer; bool used, write; mind::Sens most; Term term; char app[kName + 1]; int64_t until; };

// A question to the owner. The page shows it; Answer() is called with what the owner chose by hand.
struct Wish { Need need; char computer[kName + 1], app[kName + 1], reason[121]; int number; };

struct Host {
    uint32_t (*now)();                       // Unix seconds, 0 when the clock is not set
    int64_t (*ms)();                         // since the start
    void (*random)(uint8_t* out, size_t n);
    mind::Vault* (*hold)();                  // the open vault for one piece of work, nullptr when it cannot be had
    void (*drop)();
    void (*changed)();                       // memories were changed
    void (*ask)();                           // a question waits: show it (called again while it waits)
    bool (*load)(const char* name, void* data, size_t n);     // exactly n bytes, else false
    bool (*save)(const char* name, const void* data, size_t n);
    void (*lock)(bool on);                   // recursive
    const char* card;                        // "ANet Card B008"
    bool test;                               // a bench image: the console can answer; said in card_status
};

void Init(const Host* host);

// ---- what comes in
class Out { public: virtual ~Out() = default; virtual bool Frame(const uint8_t* data, size_t n) = 0; };
void Take(uint8_t* frame, size_t n, bool cable, Out& out);         // the frame is opened in place

// The headers of a request that comes without the channel; "" when absent.
struct Head { const char *host, *origin, *type, *bearer, *version, *method, *name, *agent; const char* own[3]; };   // own: names this card may be called by
class Sink { public: virtual ~Sink() = default; virtual void Status(int http) = 0; virtual bool Write(const char* text, size_t n) = 0; };
void Direct(const Head& head, const char* body, size_t n, Sink& out);

// Reads the head of an HTTP request (text up to and with the empty line) in place. kind: 'c' for POST /ctx, 'm' for POST /mcp, 0 for anything else.
struct Http { char kind; long length; bool origin; Head head; };
bool ReadHttp(char* text, Http* out);

// ---- the owner
bool Waiting(Wish* out);                     // the question that waits, if any
void Answer(bool yes, Term term, bool with_private);
void TakeBack(int computer);                 // every permission of one computer
void Remove(int computer);                   // and its key
int Computers(Computer* out, int capacity, int* index);
int Grants(int computer, Grant* out, int capacity);
bool Standing();                             // somebody may read until taken back: the home screen shows it
bool Reading();                              // somebody may read now

// The code for a pairing without cable, valid for three minutes and for one computer.
void NewCode(char out[kCode + 1]);
void NoCode();
bool DirectOn();
void SetDirect(bool on);                     // a new token each time
void Token(char out[27]);
void Fingerprint(char out[9]);               // of this card's key: how a computer knows its card in a network

}  // namespace ctx
