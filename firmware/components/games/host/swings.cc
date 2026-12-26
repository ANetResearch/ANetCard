// The card as a rod, tried without a card: made-up readings of the motion sensor for casts of every strength, either hand, with and without A, and for all
// that must not be one: walking, running, looking at the card, turning it, putting it down, a bus.   swings [rounds]
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "angler/app.h"
#include "angler/craft.h"
#include "angler/swing.h"
using namespace games;
using namespace games::tide;
namespace {
std::mt19937 dice(7);
double Rnd(double a, double b) { return std::uniform_real_distribution<double>(a, b)(dice); }
struct Take {      // a movement as turning speed about an axis; gravity turns with it
    std::vector<Motion> m; double g[3] = {0.05, 0.55, 0.83}; double dt; double noise = 1;
    explicit Take(double hz) : dt(1 / hz) {}
    void Add(double wx, double wy, double wz, double ax, double ay, double az) {
        const double d = 3.14159265 / 180 * dt; const double x = g[0], y = g[1], z = g[2];      // what stands still seems to turn the other way
        g[0] = x + (wz * y - wy * z) * d; g[1] = y + (wx * z - wz * x) * d; g[2] = z + (wy * x - wx * y) * d; const double l = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]); for (double& v : g) v /= l;
        auto c = [](double v, double most) { return static_cast<float>(std::max(-most, std::min(most, v))); }; auto n = [&](double s) { return Rnd(-s, s) * noise; };
        m.push_back({c(g[0] + ax + n(0.02), 4), c(g[1] + ay + n(0.02), 4), c(g[2] + az + n(0.02), 4), c(wx + n(2), 512), c(wy + n(2), 512), c(wz + n(2), 512), static_cast<float>(dt)});
    }
    void Rest(double s) { for (double t = 0; t < s; t += dt) { const double k = std::sin(t * 5) * 6; Add(k, k * 0.5, 0, 0, 0, 0); } }
    // a turn of `angle` degrees within s seconds about the axis (x, y, z); the arm (r metres) pulls with it
    void Turn(double angle, double s, double x, double y, double z, double r = 0.35, double late = 0.5) {
        const double l = std::sqrt(x * x + y * y + z * z); x /= l; y /= l; z /= l; double was = 0; const int n = std::max(2, static_cast<int>(s / dt));
        for (int i = 0; i <= n; ++i) { const double q = double(i) / n, u = q < late ? q / late / 2 : 0.5 + (q - late) / (1 - late) / 2, w = angle / s * 2 * std::pow(std::sin(u * 3.14159265), 2), rad = w * 3.14159265 / 180, acc = (rad - was) / dt; was = rad; Add(w * x, w * y, w * z, 0, r * rad * rad / 9.81, r * acc / 9.81 * (i % 1 == 0 ? 0.6 : 0)); }
    }
};
int jerks = 0;
// runs the readings through; a_down: the second A goes down, let: the second it is let go (<0: never)
Cast last; int shots;
double picture = 0.0167, lost = 0; int in_row = 1; bool told = false;      // the readings of so many seconds come at once; this part of them comes late, up to so many in a row: the next one then stands for a longer time
void Run(const Take& take, double a_down, double let) {
    Take t = take; if (lost > 0) { t.m.clear(); double owed = 0; int left = 0; for (const Motion& m : take.m) { if (!left && Rnd(0, 1) < lost) left = 1 + static_cast<int>(Rnd(0, in_row - 0.001)); if (left) { --left; owed += m.dt; continue; } t.m.push_back(m); t.m.back().dt += static_cast<float>(owed); owed = 0; } }
    if (told) { double at = 0; for (Motion& m : t.m) at += m.dt, m.a = a_down >= 0 && at >= a_down && (let < 0 || at < let); }
    Swing s; shots = 0; double now = 0; bool was = false;
    for (size_t i = 0; i < t.m.size();) {
        int n = 0; double time = 0; while (i + n < t.m.size() && time < picture - 0.0001 && n < 32) time += t.m[i + n++].dt; const bool held = a_down >= 0 && now >= a_down && (let < 0 || now < let); s.Read(&t.m[i], n, true, held); now += time; i += n; Cast c;
        if (was && !held && s.Moving()) { last = s.Let(); ++shots; } else if (held && s.Late()) { last = s.Let(); ++shots; } else if (!held && s.Free(&c)) { last = c; ++shots; }
        was = held; if (s.Jerk() > 0) ++jerks;
    }
}
// The techniques with the card in the air: each asked for many times, in three ways of holding it, by a hand that is not exact. Returns how many are below what is wanted.
struct Mute : Sink { void Sound(const char*, int) override {} };
int Crafts(int rounds) {
    std::printf("---- the techniques, by movement alone (keys only where they belong to it)\n"); int bad = 0; Mute mute; App app(3); app.out = &mute; static const char* names[] = {"upright", "slanted", "flat", "still", "swaying", "wild"}; const double held[3][3] = {{0, 0.98, 0.17}, {0.05, 0.6, 0.8}, {0.03, 0.12, 0.99}};
    for (int c = cfJig; c < kCrafts; ++c) {
        if (c == cfRush) continue; for (int way = 0; way < 6; ++way) {      // 3: the hand keeps still, with the keys held; 4: it only sways; 5: it shakes wildly, whatever is asked
            int well = 0; double secs = 0; for (int i = 0; i < rounds; ++i) {
                Take t(200); for (int k = 0; k < 3; ++k) t.g[k] = held[way % 3][k]; app.swing = Swing(); app.swing.Settle(true); t.Rest(1); app.swing.Read(t.m.data(), static_cast<int>(t.m.size()), false, false); app.swing.Settle(false); fl x, y; app.swing.Aim(&x, &y); app.swing.Jerk(); app.swing.Nods();
                Trial q; q.Begin(c, false, 1, 9, static_cast<uint32_t>(i * 7919 + 13)); const double f = Rnd(1.7, 3.0), a = Rnd(90, 190), late = Rnd(0.45, 0.7), slow = Rnd(0.85, 1.2), gain = Rnd(0.75, 1.3); double now = 0, sway = Rnd(0, 6); bool over = false; int lifts = 0; double angle = 0, goal = 0;
                while (!over && now < 14) {
                    const size_t from = t.m.size(); Keys k; for (int j = 0; j < 3 + (static_cast<int>(now * 60) % 3 == 0); ++j) {
                        const double T = t.m.size() * t.dt, tremor = 5 * std::sin(T * 50 + sway) + 4 * std::sin(T * 31);
                        // about what lies level and to the right, and about what is upright, as the arm would do it
                        const double gx = t.g[0], gy = t.g[1], gz = t.g[2]; double rx = 1 - gx * gx, ry = -gx * gy, rz = -gx * gz; const double l = std::sqrt(rx * rx + ry * ry + rz * rz) + 1e-9; rx /= l; ry /= l; rz /= l; double pitch = tremor, yaw = tremor * 0.7, ax = 0;
                        if (c == cfJig) pitch += a * std::sin(T * f * 6.283); if (c == cfTwice && now > late && now < late + 0.12) pitch += 330, ax = 0.9; if (c == cfShake) pitch += 300 * std::sin(T * 24), yaw += 220 * std::cos(T * 21);
                        if (c == cfPump || c == cfGive) { goal = c == cfGive ? (now > 0.35 ? -40 : 0) : q.Up() ? -4 : 40; const double w = std::max(-140.0, std::min(140.0, (goal - angle) * 6)); angle += w * t.dt; pitch += w; }
                        if (c == cfTrace) { double dx, dy; q.Aim(&dx, &dy); const double d = std::hypot(dx, dy) + 1e-6, v = std::min(26.0, d * 3.2) * slow; yaw += -dx / d * v * gain; pitch += -dy / d * v * gain; k.ha = true; k.hdown = now < 0.5; k.a = now < 0.02; }
                        if (way == 3) pitch = tremor, yaw = tremor * 0.7, ax = 0; if (way == 4) pitch = tremor + 25 * std::sin(T * 4 + sway), yaw = 25 * std::cos(T * 3 + sway), ax = 0; if (way == 5) pitch = 320 * std::sin(T * 45 + sway), yaw = 260 * std::cos(T * 39), ax = 0;
                        t.Add(rx * pitch + gx * yaw, ry * pitch + gy * yaw, rz * pitch + gz * yaw, ax, ax * 0.5, 0);
                    }
                    if (c == cfShake) k.ha = k.hb = true; if (c == cfPump) k.ha = q.Up(); app.swing.Read(&t.m[from], static_cast<int>(t.m.size() - from), false, k.ha); over = q.Step(k, app); now += 1 / 60.0;
                }
                (void)lifts; well += over && q.Well(); secs += now;
            }
            const double part = 100.0 * well / rounds; std::printf("%-18s %-8s well %5.1f %%  %.1f s\n", CraftName(c, false), names[way], part, secs / rounds); if (way < 3 ? part < 85 : way < 5 && part > 10) ++bad;
        }
    }
    return bad;
}
}  // namespace
int main(int c, char** v) {
    const int rounds = c > 1 ? std::atoi(v[1]) : 400; int bad = 0;
    // the S3; the least that is worth anything; and the C6, which looks at the sensor's readings once a picture, some of them late
    struct Way { double hz, picture, lost; int row; bool told; }; for (auto [hz, pic, part, row, tells] : {Way{200, 0.0167, 0, 1, true}, {60, 0.0167, 0, 1, false}, {200, 0.038, 0, 1, true}, {200, 0.038, 0.11, 2, true}, {200, 0.038, 0.3, 4, true}}) {
        told = tells; picture = pic; lost = part; in_row = row; std::printf("---- %.0f readings a second, taken every %.0f ms, %.0f in a hundred times up to %d of them late\n", hz, pic * 1000, part * 100, row);
        for (int held = 0; held < 2; ++held) for (int hand = -1; hand <= 1; hand += 2) for (auto [name, speed] : {std::pair{"soft", 0.55}, {"middle", 1.0}, {"hard", 1.6}}) {
            int hit = 0, perfect = 0, two = 0; double sum = 0, low = 9, high = 0;
            for (int i = 0; i < rounds; ++i) {
                Take t(hz); t.Rest(0.4); const double x = 1, y = hand * Rnd(0.05, 0.8), z = hand * Rnd(0, 0.7), back = Rnd(35, 70), fore = Rnd(60, 105), bs = Rnd(0.28, 0.45) / std::max(0.8, speed), fs = fore / (330 * speed) * Rnd(0.9, 1.15);
                t.Turn(back, bs, x, y, z); if (Rnd(0, 1) < 0.5) t.Rest(Rnd(0.02, 0.25)); const double at = t.m.size() * t.dt; t.Turn(fore, fs, -x, -y * Rnd(0.7, 1.2), -z, 0.5, 0.62); t.Turn(8, 0.15, x, y, z); t.Rest(0.6);
                Run(t, held ? 0.2 : -1, held ? at + fs * Rnd(0.5, 0.8) : 0);
                if (shots) { ++hit; sum += last.power; low = std::min<double>(low, last.power); high = std::max<double>(high, last.power); perfect += last.perfect; } if (shots > 1) ++two;
            }
            std::printf("%-6s %-5s %-5s  seen %5.1f %%  twice %d  power %.2f..%.2f..%.2f  perfect %4.1f %%\n", name, held ? "A" : "free", hand < 0 ? "left" : "right", 100.0 * hit / rounds, two, hit ? low : 0, hit ? sum / hit : 0, high, 100.0 * perfect / rounds);
            const double want = held ? 97 : speed < 0.8 ? 0 : speed < 1.2 ? 80 : 97; if (100.0 * hit / rounds < want || two > rounds / 100) ++bad;
        }
        auto no = [&](const char* name, auto&& make) { int n = 0, j = 0; double secs = 0; for (int i = 0; i < rounds; ++i) { Take t(hz); make(t); jerks = 0; Run(t, -1, 0); n += shots; j += jerks; secs += t.m.size() * t.dt; } std::printf("%-26s %.0f minutes, false casts %d, jerks %d\n", name, secs / 60, n, j); if (n > std::max(1, rounds / 200)) ++bad; };      // one of four hundred ways to pick it up looks like a cast
        no("held still, reading", [](Take& t) { t.Rest(8); });
        no("walking, arm swinging", [](Take& t) { const double f = Rnd(0.8, 1.1), a = Rnd(40, 150); for (double s = 0; s < 8; s += t.dt) { const double p = s * f * 6.283; t.Add(a * std::cos(p), 15 * std::sin(p), 20 * std::cos(p * 2), 0.1 * std::sin(p), 0.25 * std::sin(p * 2), 0.2 * std::cos(p * 2)); } });
        no("running with it", [](Take& t) { const double f = Rnd(1.3, 1.5), a = Rnd(100, 220); for (double s = 0; s < 8; s += t.dt) { const double p = s * f * 6.283; t.Add(a * std::cos(p), 30 * std::sin(p), 40 * std::cos(p * 2), 0.2 * std::sin(p), 0.8 * std::sin(p * 2), 0.5 * std::cos(p * 2)); } });
        no("put on a table", [](Take& t) { t.Rest(0.5); t.Turn(Rnd(40, 90), Rnd(0.35, 0.9), 1, Rnd(-0.4, 0.4), 0, 0.3); for (int i = 0; i < 4; ++i) t.Add(Rnd(-60, 60), Rnd(-60, 60), 0, 0, 0, Rnd(-1.5, 1.5)); t.Rest(1.5); });
        no("picked up and turned", [](Take& t) { t.Rest(0.5); t.Turn(Rnd(60, 120), Rnd(0.5, 0.9), -1, Rnd(-1, 1), Rnd(-1, 1)); t.Rest(Rnd(0.2, 0.8)); t.Turn(Rnd(20, 60), Rnd(0.3, 0.6), 1, Rnd(-1, 1), 0); t.Rest(1); });
        no("shown to somebody", [](Take& t) { t.Turn(Rnd(70, 110), Rnd(0.45, 0.8), 0, 1, 0.2); t.Rest(Rnd(0.8, 2)); t.Turn(Rnd(70, 110), Rnd(0.45, 0.8), 0, -1, -0.2); t.Rest(1); });
        no("on a bus", [](Take& t) { for (double s = 0; s < 8; s += t.dt) t.Add(Rnd(-40, 40), Rnd(-40, 40), Rnd(-20, 20), Rnd(-0.3, 0.3), Rnd(-0.3, 0.3), Rnd(-0.8, 0.8)); });
    }
    bad += Crafts(rounds / 4);
    std::printf(bad ? "%d lines are not as they should be\n" : "all as it should be\n", bad); return bad;
}
