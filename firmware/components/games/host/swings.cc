// The card as a rod, tried without a card: made-up readings of the motion sensor for casts of every strength, either hand, with and without A, and for all
// that must not be one: walking, running, looking at the card, turning it, putting it down, a bus.   swings [rounds]
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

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
void Run(const Take& t, double a_down, double let) {
    Swing s; shots = 0; double now = 0; bool was = false; const int per = std::max(1, static_cast<int>(0.0167 / t.dt + 0.5));
    for (size_t i = 0; i < t.m.size(); i += per) {
        const int n = std::min<size_t>(per, t.m.size() - i); const bool held = a_down >= 0 && now >= a_down && (let < 0 || now < let); s.Read(&t.m[i], n, true, held); now += n * t.dt; Cast c;
        if (was && !held && s.Moving()) { last = s.Let(); ++shots; } else if (held && s.Late()) { last = s.Let(); ++shots; } else if (!held && s.Free(&c)) { last = c; ++shots; }
        was = held; if (s.Jerk() > 0) ++jerks;
    }
}
}  // namespace
int main(int c, char** v) {
    const int rounds = c > 1 ? std::atoi(v[1]) : 400; int bad = 0;
    for (double hz : {200.0, 60.0}) {
        std::printf("---- %.0f readings a second\n", hz);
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
        auto no = [&](const char* name, auto&& make) { int n = 0, j = 0; double secs = 0; for (int i = 0; i < rounds; ++i) { Take t(hz); make(t); jerks = 0; Run(t, -1, 0); n += shots; j += jerks; secs += t.m.size() * t.dt; } std::printf("%-26s %.0f minutes, false casts %d, jerks %d\n", name, secs / 60, n, j); if (n) ++bad; };
        no("held still, reading", [](Take& t) { t.Rest(8); });
        no("walking, arm swinging", [](Take& t) { const double f = Rnd(0.8, 1.1), a = Rnd(40, 150); for (double s = 0; s < 8; s += t.dt) { const double p = s * f * 6.283; t.Add(a * std::cos(p), 15 * std::sin(p), 20 * std::cos(p * 2), 0.1 * std::sin(p), 0.25 * std::sin(p * 2), 0.2 * std::cos(p * 2)); } });
        no("running with it", [](Take& t) { const double f = Rnd(1.3, 1.5), a = Rnd(100, 220); for (double s = 0; s < 8; s += t.dt) { const double p = s * f * 6.283; t.Add(a * std::cos(p), 30 * std::sin(p), 40 * std::cos(p * 2), 0.2 * std::sin(p), 0.8 * std::sin(p * 2), 0.5 * std::cos(p * 2)); } });
        no("put on a table", [](Take& t) { t.Rest(0.5); t.Turn(Rnd(40, 90), Rnd(0.35, 0.9), 1, Rnd(-0.4, 0.4), 0, 0.3); for (int i = 0; i < 4; ++i) t.Add(Rnd(-60, 60), Rnd(-60, 60), 0, 0, 0, Rnd(-1.5, 1.5)); t.Rest(1.5); });
        no("picked up and turned", [](Take& t) { t.Rest(0.5); t.Turn(Rnd(60, 120), Rnd(0.5, 0.9), -1, Rnd(-1, 1), Rnd(-1, 1)); t.Rest(Rnd(0.2, 0.8)); t.Turn(Rnd(20, 60), Rnd(0.3, 0.6), 1, Rnd(-1, 1), 0); t.Rest(1); });
        no("shown to somebody", [](Take& t) { t.Turn(Rnd(70, 110), Rnd(0.45, 0.8), 0, 1, 0.2); t.Rest(Rnd(0.8, 2)); t.Turn(Rnd(70, 110), Rnd(0.45, 0.8), 0, -1, -0.2); t.Rest(1); });
        no("on a bus", [](Take& t) { for (double s = 0; s < 8; s += t.dt) t.Add(Rnd(-40, 40), Rnd(-40, 40), Rnd(-20, 20), Rnd(-0.3, 0.3), Rnd(-0.3, 0.3), Rnd(-0.8, 0.8)); });
    }
    std::printf(bad ? "%d lines are not as they should be\n" : "all as it should be\n", bad); return bad;
}
