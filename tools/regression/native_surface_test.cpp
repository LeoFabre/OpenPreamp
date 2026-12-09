// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_surface_test.cpp -- control surface, Bela side: pot map, takeover state machine (spec
// 2026-06-11, living in the engine), meter hold, link supervision, pot-position telemetry.
// Host only, no DSP and no I2C hardware: everything goes through fakes.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -Wall -Wextra -I native-preamp tools/regression/native_surface_test.cpp -pthread -o /tmp/surface_test && /tmp/surface_test

#include "SurfaceLink.h"
#include "InputCore.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace nxsurface;
using P = ParamId;

static int gFail = 0, gChecks = 0;
#define CHECK(c) do { ++gChecks; if (!(c)) { ++gFail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define NEAR(a, b, t) do { ++gChecks; const double a_ = (a), b_ = (b); if (std::fabs(a_ - b_) > (t)) { ++gFail; \
    std::printf("FAIL %s:%d: %s = %.5f, expected %.5f\n", __FILE__, __LINE__, #a, a_, b_); } } while (0)

// EQ pots are wired non-inverted. They are center-detented (2026-11-14), so raw() applies the inverse of
// the dead-zone stretch: potNorm(kPot, raw(p)) == p within one ADC count, as the takeover tests assume.
static const int kPot = 30;
static const uint16_t kId = (uint16_t)kPots[kPot].id;

static uint16_t raw(double p) {
    const double d = p - 0.5, a = std::fabs(d), hw = kDetentHalfWidth;
    const double q = a == 0.0 ? 0.5 : 0.5 + (d < 0 ? -1.0 : 1.0) * (a * (0.5 - hw) / 0.5 + hw);
    return (uint16_t)std::lround(q * NXS_POT_MAX);
}

// A fake engine: values[] is paramNorm_, the queue is the SPSC, drain() is the audio thread.
struct FakeEngine {
    std::vector<float> values = std::vector<float>((size_t)ParamId::_COUNT, 0.f);
    std::vector<std::pair<uint16_t, float>> queue, log;
    bool autoDrain = true, refuse = false;
    // The engine boots every param at defaultNorm(); the send-pot targets must too, or a zero would
    // re-point every Send pot at slot 1 (echo).
    FakeEngine() {
        values[(size_t)ParamId::SURFACE_SEND_A_SLOT] = InputCore::defaultNorm(ParamId::SURFACE_SEND_A_SLOT);
        values[(size_t)ParamId::SURFACE_SEND_B_SLOT] = InputCore::defaultNorm(ParamId::SURFACE_SEND_B_SLOT);
        values[(size_t)ParamId::SURFACE_BOOTH_INPUT] = InputCore::defaultNorm(ParamId::SURFACE_BOOTH_INPUT);
        values[(size_t)ParamId::SURFACE_BOOTH_SLOT] = InputCore::defaultNorm(ParamId::SURFACE_BOOTH_SLOT);
    }
    float read(uint16_t id) const { return values[id]; }
    bool push(uint16_t id, float v) {
        if (refuse) return false;
        log.push_back({id, v});
        if (autoDrain) values[id] = v; else queue.push_back({id, v});
        return true;
    }
    void drain() { for (auto& m : queue) values[m.first] = m.second; queue.clear(); }
};

struct Rig {
    FakeEngine e;
    SurfaceTakeover t;
    nxs_status s{};
    uint32_t now = 1000;
    Rig() { for (auto& p : s.pots) p = 2000; for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = potNorm(i, 2000); }
    void frame() {
        t.onFrame(s, now, [&](uint16_t id) { return e.read(id); }, [&](uint16_t id, float v) { return e.push(id, v); });
        now += 10;
    }
    void pot(double p) { s.pots[kPot] = raw(p); frame(); }
    float val() const { return e.values[kId]; }
};

// Boots kPot with the pot at `p` and the parameter at `v`.
static void bootAt(Rig& r, double p, double v) {
    r.s.pots[kPot] = raw(p);
    r.e.values[kId] = (float)v;
    r.frame();
}

static void testMap() {
    std::set<int> seen;
    for (int i = 0; i < NXS_POT_COUNT; ++i) {
        CHECK((int)kPots[i].id < (int)ParamId::_COUNT);
        CHECK(seen.insert((int)kPots[i].id).second);
    }
    for (int i = 0; i < NXS_TOGGLE_COUNT; ++i) CHECK(seen.insert((int)kToggles[i]).second);
    CHECK((int)seen.size() == NXS_POT_COUNT + NXS_TOGGLE_COUNT);
    // None of the deprecated ids (CLAUDE.md), none of the switches.
    for (int i = 0; i < NXS_POT_COUNT; ++i) {
        const P id = kPots[i].id;
        CHECK(id != P::FX_SEND_SAT_ON && id != P::FX_BIGKNOB_BYPASS && id != P::LARSEN_CLEAR);
        CHECK(id != P::SIREN_CHARGE && id != P::SIREN_AMOUNT);
        CHECK(id != P::MOSES_BAND1_KILL && id != P::STRIP_A_EQ_ON);
    }
    // Pinned against the faceplate and the webapp (InputControls.tsx, FxReturnsColumn.tsx, SEND_SLOTS).
    CHECK(kPots[0].id == P::STRIP_A_GAIN);   CHECK(kPots[1].id == P::STRIP_A_EQ_HIGH);
    CHECK(kPots[2].id == P::STRIP_A_EQ_MID); CHECK(kPots[3].id == P::STRIP_A_EQ_LOW);
    CHECK(kPots[4].id == P::SENDS_A_G6);     CHECK(kPots[5].id == P::SENDS_A_G7);
    CHECK(kPots[23].id == P::SENDS_D_G7);
    CHECK(kPots[24].id == P::FXA_STRIP_GAIN); CHECK(kPots[25].id == P::FXA_STRIP_HP_FREQ);
    CHECK(kPots[26].id == P::FXA_STRIP_LP_FREQ); CHECK(kPots[27].id == P::FXB_STRIP_GAIN);
    CHECK(kPots[29].id == P::FXB_STRIP_LP_FREQ);
    CHECK(kPots[30].id == P::MASTER_EQ_B0);  CHECK(kPots[42].id == P::MASTER_EQ_B12);
    CHECK(kPots[43].id == P::MOSES_BAND1_RELEASE); CHECK(kPots[44].id == P::MOSES_BAND1_ATTACK);
    CHECK(kPots[45].id == P::MOSES_BAND1_RATIO);   CHECK(kPots[46].id == P::MOSES_BAND1_THRESHOLD);
    CHECK(kPots[47].id == P::MOSES_BAND1_MAKEUP);  CHECK(kPots[62].id == P::MOSES_BAND4_MAKEUP);
    CHECK(kPots[63].id == P::MASTER_GAIN);   CHECK(kPots[64].id == P::BOOTH_GAIN);
    CHECK(kToggles[0] == P::MOSES_BAND1_KILL); CHECK(kToggles[3] == P::MOSES_BAND4_KILL);
    // Invert: the machine only ever sees the position after it.
    CHECK(kPots[0].invert); NEAR(potNorm(0, 0), 1.0, 1e-6); NEAR(potNorm(0, NXS_POT_MAX), 0.0, 1e-6);
    CHECK(!kPots[kPot].invert); NEAR(potNorm(kPot, NXS_POT_MAX), 1.0, 1e-6);
}

static void testScaleLaw() {
    // Spec numbers. 53.4 in the spec comes from rounding 46.7 first: the exact value is 53.33.
    NEAR(scaleValue(0.70f, 0.30f, 0.40f), 0.7429, 1e-3);
    const float down = scaleValue(0.70f, 0.30f, 0.20f);
    NEAR(down, 0.4667, 1e-3);
    NEAR(scaleValue(down, 0.20f, 0.30f), 0.5333, 1e-3);
    // The path does not matter: 30 -> 35 -> 40 lands where 30 -> 40 does.
    NEAR(scaleValue(scaleValue(0.70f, 0.30f, 0.35f), 0.35f, 0.40f), 0.7429, 1e-4);
    // Stops: never a division by zero, always finite, always in range.
    CHECK(std::isfinite(scaleValue(0.5f, 1.f, 1.f))); CHECK(std::isfinite(scaleValue(0.5f, 0.f, 0.f)));
    NEAR(scaleValue(0.5f, 1.f, 1.f), 0.5, 1e-6);
    NEAR(scaleValue(0.5f, 0.f, 1.f), 1.0, 1e-6);
    NEAR(scaleValue(0.5f, 1.f, 0.f), 0.0, 1e-6);
    CHECK(scaleValue(2.f, 0.1f, 0.9f) <= 1.f);
}

static void testSpecNumbersThroughTheMachine() {
    Rig r; bootAt(r, 0.30, 0.70);
    CHECK(r.t.state(kPot) == PotState::Diverged); CHECK(r.e.log.empty());
    r.pot(0.40); NEAR(r.val(), 0.743, 0.002);
    CHECK(r.e.log.size() == 1);

    Rig d; bootAt(d, 0.30, 0.70);
    d.pot(0.20); NEAR(d.val(), 0.467, 0.002);
    d.pot(0.30); NEAR(d.val(), 0.534, 0.002);
    CHECK(d.t.state(kPot) == PotState::Diverged);
}

static void testBootAndReconnect() {
    Rig r; bootAt(r, 0.30, 0.70);
    for (int i = 0; i < 1000; ++i) r.frame();
    CHECK(r.e.log.empty());                         // boot with divergent pots: nothing is written
    NEAR(r.val(), 0.70, 1e-6);
    for (int i = 0; i < NXS_POT_COUNT; ++i) r.s.pots[i] = (uint16_t)(i * 60);
    r.now += NXS_LINK_TIMEOUT_MS;                   // silence, then everything has moved
    r.frame();
    CHECK(r.e.log.empty());                         // the first frame after a timeout is a baseline
    r.frame();
    CHECK(r.e.log.empty());

    Rig n; bootAt(n, 0.50, 0.51);
    CHECK(n.t.state(kPot) == PotState::Synced);     // |pos - value| < 2 %
    Rig b; bootAt(b, 0.50, 0.53);
    CHECK(b.t.state(kPot) == PotState::Diverged);

    Rig w; bootAt(w, 0.30, 0.70);                   // a short gap is not a reconnect
    w.now += NXS_LINK_TIMEOUT_MS - 20;
    w.pot(0.40);
    CHECK(w.e.log.size() == 1);
}

static void testSynced() {
    Rig r; bootAt(r, 0.50, 0.50);
    for (double p : {0.51, 0.60, 0.10}) { r.pot(p); NEAR(r.val(), p, 1e-3); }
    CHECK(r.e.log.size() == 3); CHECK(r.t.state(kPot) == PotState::Synced);
    const size_t n = r.e.log.size();
    for (int i = 0; i < 1000; ++i) r.frame();       // a stable pot writes nothing
    CHECK(r.e.log.size() == n);
}

static void testForeignWrite() {
    Rig r; bootAt(r, 0.30, 0.30);
    r.e.values[kId] = 0.70f;                        // preset recalled / web UI / MIDI
    r.frame();
    CHECK(r.t.state(kPot) == PotState::Diverged);
    CHECK(r.e.log.empty());                         // never written back without a gesture
    NEAR(r.val(), 0.70, 1e-6);
    r.pot(0.40); NEAR(r.val(), 0.743, 0.002);       // then the same law as at boot

    Rig s; bootAt(s, 0.50, 0.50);
    s.e.values[kId] = 0.51f;                        // inside the snap window: stays 1:1
    s.frame();
    CHECK(s.t.state(kPot) == PotState::Synced); CHECK(s.e.log.empty());

    Rig d; bootAt(d, 0.30, 0.70);
    d.e.values[kId] = 0.60f;                        // while diverged: only the reference moves
    d.frame();
    CHECK(d.t.state(kPot) == PotState::Diverged); CHECK(d.e.log.empty());
    d.pot(0.40); NEAR(d.val(), 0.60 + 0.10 * 0.40 / 0.70, 0.002);

    Rig n; bootAt(n, 0.30, 0.70);                   // near the pot, no move: stays put until a gesture
    n.e.values[kId] = 0.30f;
    n.frame();
    CHECK(n.t.state(kPot) == PotState::Diverged); CHECK(n.e.log.empty());
    n.pot(0.31);
    CHECK(n.t.state(kPot) == PotState::Synced);
}

static void testOwnWriteIsNotForeign() {
    // Still in the queue on the next frame: the old value must not read as a foreign write.
    Rig r; bootAt(r, 0.50, 0.50);
    r.e.autoDrain = false;
    r.pot(0.90);
    CHECK(r.e.queue.size() == 1); NEAR(r.val(), 0.50, 1e-6);
    r.frame(); r.frame();
    CHECK(r.t.state(kPot) == PotState::Synced);     // |pot - value| is 40 % and it is still synced
    CHECK(r.e.log.size() == 1);
    r.e.drain(); r.frame();
    CHECK(r.t.state(kPot) == PotState::Synced); CHECK(r.e.log.size() == 1);

    // One write in flight per pot: a move during it is deferred and coalesced, not lost.
    Rig c; bootAt(c, 0.50, 0.50);
    c.e.autoDrain = false;
    c.pot(0.60); c.pot(0.70); c.pot(0.80);
    CHECK(c.e.log.size() == 1);
    c.e.drain(); c.frame();
    CHECK(c.e.log.size() == 2); NEAR(c.e.log.back().second, 0.80, 1e-3);

    // Same thing while diverged: the reference does not move until the write lands.
    Rig d; bootAt(d, 0.30, 0.70);
    d.e.autoDrain = false;
    d.pot(0.40); d.frame();
    CHECK(d.t.state(kPot) == PotState::Diverged); CHECK(d.e.log.size() == 1);
    d.e.drain(); d.frame();
    CHECK(d.t.state(kPot) == PotState::Diverged); CHECK(d.e.log.size() == 1);

    // A foreign write landing while ours is in flight wins (the control queue drains first and a
    // value that is neither ours nor the old one can only be someone else's).
    Rig f; bootAt(f, 0.50, 0.50);
    f.e.autoDrain = false;
    f.pot(0.60);
    f.e.values[kId] = 0.10f;
    f.frame();
    CHECK(f.t.state(kPot) == PotState::Diverged);

    // A write that never lands (audio stalled for good): after the grace period the engine's value
    // is the truth again, without any write.
    Rig g; bootAt(g, 0.50, 0.50);
    g.e.autoDrain = false;
    g.pot(0.90);
    g.now += kOwnWriteGraceMs + 10;
    g.frame();
    CHECK(g.t.state(kPot) == PotState::Diverged); CHECK(g.e.log.size() == 1);

    // Queue full: nothing is committed, the gesture is retried on the next frame.
    Rig q; bootAt(q, 0.50, 0.50);
    q.e.refuse = true; q.pot(0.70); CHECK(q.e.log.empty());
    q.e.refuse = false; q.frame();
    CHECK(q.e.log.size() == 1); NEAR(q.val(), 0.70, 1e-3);
}

static void testEcho() {
    // The bridge re-dumps and broadcasts: it never writes. And if a client sends back the value it
    // was just told about, that is the value we already know, not a foreign write.
    Rig r; bootAt(r, 0.50, 0.50);
    r.pot(0.70);
    size_t n = r.e.log.size();
    for (int i = 0; i < 100; ++i) {
        r.e.values[kId] = r.e.values[kId];          // client echo of the same float
        r.frame();
    }
    CHECK(r.t.state(kPot) == PotState::Synced); CHECK(r.e.log.size() == n);
}

static void testStopsAndSnap() {
    Rig u; bootAt(u, 0.30, 0.70);
    u.pot(1.0); NEAR(u.val(), 1.0, 1e-5); CHECK(u.t.state(kPot) == PotState::Synced);
    Rig d; bootAt(d, 0.70, 0.30);
    d.pot(0.0); NEAR(d.val(), 0.0, 1e-5); CHECK(d.t.state(kPot) == PotState::Synced);

    Rig s; bootAt(s, 0.30, 0.34);                   // converges, then snaps back to 1:1
    CHECK(s.t.state(kPot) == PotState::Diverged);
    s.pot(0.60);
    NEAR(s.val(), 0.34 + 0.30 * 0.66 / 0.70, 0.002);
    CHECK(s.t.state(kPot) == PotState::Diverged);   // 62.3 against 60: still 2.3 % apart
    s.pot(0.70);
    NEAR(s.val(), 0.7171, 0.002);
    CHECK(s.t.state(kPot) == PotState::Synced);     // 71.7 against 70: snapped
    s.pot(0.75);
    NEAR(s.val(), 0.75, 1e-3);                      // and 1:1 from there
}

static void testStopsNoWriteWhenNothingChanges() {
    Rig z; bootAt(z, 0.50, 0.0);                    // value at 0, pot going down: still 0
    z.pot(0.40);
    CHECK(z.e.log.empty()); NEAR(z.val(), 0.0, 1e-6);
    CHECK(z.t.state(kPot) == PotState::Diverged);
    z.pot(0.0);
    CHECK(z.t.state(kPot) == PotState::Synced); CHECK(z.e.log.empty());
    Rig nf; bootAt(nf, 0.5, 0.5);
    nf.e.values[kId] = std::nanf("");               // never reaches the machine's reference
    nf.frame();
    CHECK(nf.t.state(kPot) == PotState::Synced); CHECK(nf.e.log.empty());
}

static void testToggles() {
    Rig r;
    r.s.toggles = 0x5;
    r.frame();
    for (int i = 0; i < NXS_POT_COUNT; ++i) CHECK(r.t.state(i) == PotState::Synced);
    CHECK(r.e.log.empty());                         // no write at connection, whatever the lever says
    r.frame(); CHECK(r.e.log.empty());
    r.s.toggles = 0x4; r.frame();                   // band 1 opened
    CHECK(r.e.log.size() == 1);
    CHECK(r.e.log[0].first == (uint16_t)P::MOSES_BAND1_KILL); NEAR(r.e.log[0].second, 0.0, 1e-6);
    r.s.toggles = 0x6; r.frame();                   // band 2 closed
    CHECK(r.e.log.size() == 2);
    CHECK(r.e.log[1].first == (uint16_t)P::MOSES_BAND2_KILL); NEAR(r.e.log[1].second, 1.0, 1e-6);
    for (int i = 0; i < 100; ++i) r.frame();
    CHECK(r.e.log.size() == 2);
    r.e.values[(size_t)P::MOSES_BAND2_KILL] = 0.f;  // web UI un-kills: no takeover, no write-back
    r.frame(); CHECK(r.e.log.size() == 2);
    r.e.refuse = true; r.s.toggles = 0x7; r.frame(); CHECK(r.e.log.size() == 2);
    r.e.refuse = false; r.frame(); CHECK(r.e.log.size() == 3);   // a refused edge is not lost
    r.now += NXS_LINK_TIMEOUT_MS; r.s.toggles = 0; r.frame();    // rebaseline: no write either
    CHECK(r.e.log.size() == 3);
}

static void testMeterHold() {
    SurfaceMeterHold h;
    SurfaceMeterInput a{}, b{};
    a.mosesPeak[0] = 1.0f; a.mosesGr[1] = 6.f; a.masterPeakL = 0.5f; a.masterGr = 3.f; a.statusPeak[5] = 0.1f;
    a.boothPeak = 0.1f;
    b.mosesPeak[0] = 0.1f; b.mosesGr[1] = 2.f; b.masterPeakL = 0.25f; b.masterPeakR = 0.125f;
    h.accumulate(a); h.accumulate(b);               // the max survives a quieter later block
    const nxs_meters m = h.take();
    CHECK(m.mosesLevel[0] == nxs_level_encode(0.f));
    CHECK(m.mosesGr[1] == nxs_gr_encode(6.f));
    NEAR(nxs_level_decode(m.masterLevelL), -6.0, 0.5);   // L and R keep their own max
    NEAR(nxs_level_decode(m.masterLevelR), -18.0, 0.5);
    CHECK(m.masterGr == nxs_gr_encode(3.f));
    NEAR(nxs_level_decode(m.boothLevel), -20.0, 0.5);
    NEAR(nxs_level_decode(m.statusLevel[5]), -20.0, 0.5);
    CHECK(m.mosesLevel[3] == 0);                    // silence is the bottom of the scale
    const nxs_meters e = h.take();                  // take() resets
    CHECK(e.mosesLevel[0] == 0); CHECK(e.mosesGr[1] == 0); CHECK(e.seq == (uint8_t)(m.seq + 1));
    SurfaceMeterInput n{};
    n.mosesPeak[0] = std::nanf(""); n.mosesGr[0] = -4.f;  // NaN ignored; GR read as a magnitude
    h.accumulate(n);
    const nxs_meters q = h.take();
    CHECK(q.mosesLevel[0] == 0); CHECK(q.mosesGr[0] == nxs_gr_encode(4.f));
}

// LED_VU_MODE (v5, 2026-12-01): with the flag, [12] = master max L/R, [14] = booth, [15] = booth GR.
static void testMeterHoldVuBooth() {
    SurfaceMeterHold h;
    SurfaceMeterInput a{};
    a.masterPeakL = 0.25f; a.masterPeakR = 0.5f; a.masterGr = 3.f; a.boothPeak = 0.125f; a.boothGr = -5.f;
    h.accumulate(a);
    const nxs_meters m = h.take(true);
    NEAR(nxs_level_decode(m.masterLevelL), -6.0, 0.5);   // max of L and R
    NEAR(nxs_level_decode(m.masterLevelR), -18.0, 0.5);  // the booth level
    CHECK(m.masterGr == nxs_gr_encode(3.f));
    CHECK(m.boothLevel == nxs_gr_encode(5.f));           // booth GR, as a magnitude
    h.accumulate(a);
    const nxs_meters s = h.take();                       // default: master stereo, unchanged
    NEAR(nxs_level_decode(s.masterLevelL), -12.0, 0.5); NEAR(nxs_level_decode(s.masterLevelR), -6.0, 0.5);
    NEAR(nxs_level_decode(s.boothLevel), -18.0, 0.5);
}

// SurfaceLink sets the flag from the engine param, read every frame.
static void testMeterFrameCarriesVuMode();

// ---- link supervision -----------------------------------------------------------------------
struct FakeTransport : ISurfaceTransport {
    bool canOpen = true, answers = true, garbage = false, isOpen = false, corrupt = false;
    int opens = 0, reads = 0, writes = 0;
    uint8_t forceVersion = 0;   // nonzero: answer with that protocol version (CRC recomputed)
    nxs_status status{};
    std::vector<uint8_t> lastWrite;
    bool open() override { ++opens; isOpen = canOpen; return canOpen; }
    void close() override { isOpen = false; }
    bool read(uint8_t* b, size_t n) override {
        ++reads;
        if (!answers) return false;
        if (garbage) { std::memset(b, 0x42, n); return true; }
        nxs_status_pack(&status, b);
        if (forceVersion) { b[1] = forceVersion; b[n - 1] = nxs_crc8(b, n - 1); }
        if (corrupt) b[10] ^= 0xFF;
        return true;
    }
    bool write(const uint8_t* b, size_t n) override { ++writes; lastWrite.assign(b, b + n); return true; }
};

static FakeEngine* gEngine;
static SurfaceHooks hooksFor(FakeEngine& e) {
    gEngine = &e;
    SurfaceHooks h;
    h.ctx = nullptr;
    h.push = [](void*, uint16_t id, float v) { return gEngine->push(id, v); };
    h.read = [](void*, uint16_t id) { return gEngine->read(id); };
    return h;
}

static void testLink() {
    FakeEngine e; FakeTransport t;
    for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 2000;
    for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = potNorm(i, 2000);
    SurfaceLinkCore c(t, hooksFor(e), nullptr);
    uint32_t now = 1000;

    // No bus: quiet retry every 2 s, not one attempt per tick.
    t.canOpen = false;
    for (int i = 0; i < 300; ++i) { c.tick(now); now += 10; }
    CHECK(t.opens == 2); CHECK(t.reads == 0); CHECK(!c.online());

    // A bus, but nothing that speaks the protocol at this address: never written to.
    t.canOpen = true; t.garbage = true;
    for (int i = 0; i < 500; ++i) { c.tick(now); now += 10; }
    CHECK(t.reads >= 2); CHECK(t.reads <= 4);       // the 2 s back-off, not 100 Hz
    CHECK(t.writes == 0); CHECK(!c.online());

    // The Pico answers: online, 100 Hz, baseline without any parameter write.
    t.garbage = false;
    for (int i = 0; i < 300 && !c.online(); ++i) { c.tick(now); now += 10; }
    CHECK(c.online()); CHECK(e.log.empty()); CHECK(t.writes == 1);
    const int r0 = t.reads;
    for (int i = 0; i < 100; ++i) { c.tick(now); now += 10; }
    CHECK(t.reads - r0 == 100); CHECK(t.writes == 101);
    CHECK(t.lastWrite.size() == NXS_METER_FRAME_LEN);
    nxs_meters m; CHECK(nxs_meters_unpack(t.lastWrite.data(), &m));

    // A gesture reaches the sink.
    t.status.pots[kPot] = raw(0.8);
    c.tick(now); now += 10;
    CHECK(e.log.size() == 1); NEAR(e.values[kId], 0.8, 1e-3);

    // Bad frames are ignored: state kept, link still up below the timeout.
    t.corrupt = true;
    const size_t n = e.log.size();
    for (int i = 0; i < 10; ++i) { c.tick(now); now += 10; }
    CHECK(c.online()); CHECK(e.log.size() == n);
    t.corrupt = false;

    // Pico gone: offline after the timeout, back-off again, then a baseline on return.
    t.answers = false;
    for (int i = 0; i < 100; ++i) { c.tick(now); now += 10; }
    CHECK(!c.online());
    t.answers = true;
    for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 100;
    const size_t before = e.log.size();
    for (int i = 0; i < 300 && !c.online(); ++i) { c.tick(now); now += 10; }
    CHECK(c.online()); CHECK(e.log.size() == before);   // moved while away: still no jump
}

// Brings a fresh link online on a still faceplate (pots at 2000, parameters already matching).
struct LinkRig {
    FakeEngine e; FakeTransport t;
    SurfaceLinkCore c{t, hooksFor(e), nullptr};
    uint32_t now = 1000;
    LinkRig() {
        for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 2000;
        for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = potNorm(i, 2000);
        for (int i = 0; i < 300 && !c.online(); ++i) tick();
    }
    void tick() { c.tick(now); now += 10; }
    nxs_meters lastMeters() {
        nxs_meters m{}; CHECK(nxs_meters_unpack(t.lastWrite.data(), &m)); return m;
    }
};

// The MeterFrame carries LED_BRIGHTNESS (through the law) and LED_RAINBOW (flag bit 0).
static void testMeterFrameCarriesLedParams() {
    LinkRig r; CHECK(r.c.online());
    r.e.values[(size_t)P::LED_BRIGHTNESS] = 1.f; r.e.values[(size_t)P::LED_RAINBOW] = 1.f;
    r.tick();
    nxs_meters m = r.lastMeters();
    CHECK(m.brightness == 255); CHECK(m.flags == NXS_METER_FLAG_RAINBOW);
    r.e.values[(size_t)P::LED_BRIGHTNESS] = 0.70711f; r.e.values[(size_t)P::LED_RAINBOW] = 0.f;
    r.tick();
    m = r.lastMeters();
    CHECK(m.brightness == 128); CHECK(m.flags == 0);
}

static int countPushes(const FakeEngine& e, ParamId id, float v) {
    int n = 0;
    for (auto& m : e.log) n += (m.first == (uint16_t)id && m.second == v);
    return n;
}
static int countPushes(const FakeEngine& e, ParamId id) {
    int n = 0;
    for (auto& m : e.log) n += (m.first == (uint16_t)id);
    return n;
}

// The MeterFrame carries the palette (LED_COLOR_*) and the clip mode, read through the hooks every frame.
static void testMeterFrameCarriesPalette() {
    LinkRig r;
    r.e.values[(size_t)P::LED_COLOR_GREEN] = param_conv::ledColorNorm(0x123456u);
    r.e.values[(size_t)P::LED_COLOR_AMBER] = param_conv::ledColorNorm(0xFF6000u);
    r.e.values[(size_t)P::LED_COLOR_RED]   = param_conv::ledColorNorm(0x0000FFu);
    r.e.values[(size_t)P::LED_COLOR_GR]    = param_conv::ledColorNorm(0x010203u);
    r.e.values[(size_t)P::LED_COLOR_CLIP]  = param_conv::ledColorNorm(0xFFFFFFu);
    r.e.values[(size_t)P::LED_CLIP_MODE]   = 0.5f;
    r.tick();
    const nxs_meters m = r.lastMeters();
    CHECK(m.palette[NXS_PAL_GREEN][0] == 0x12 && m.palette[NXS_PAL_GREEN][1] == 0x34 && m.palette[NXS_PAL_GREEN][2] == 0x56);
    CHECK(m.palette[NXS_PAL_AMBER][0] == 0xFF && m.palette[NXS_PAL_AMBER][1] == 0x60 && m.palette[NXS_PAL_AMBER][2] == 0);
    CHECK(m.palette[NXS_PAL_RED][0] == 0 && m.palette[NXS_PAL_RED][2] == 0xFF);
    CHECK(m.palette[NXS_PAL_GR][0] == 1 && m.palette[NXS_PAL_GR][1] == 2 && m.palette[NXS_PAL_GR][2] == 3);
    CHECK(m.palette[NXS_PAL_CLIP][0] == 0xFF && m.palette[NXS_PAL_CLIP][1] == 0xFF && m.palette[NXS_PAL_CLIP][2] == 0xFF);
    CHECK(m.clipMode == NXS_CLIP_LAST);
    CHECK(!(m.flags & NXS_METER_FLAG_VU_BOOTH));          // LED_VU_MODE default: master stereo
}

static void testMeterFrameCarriesVuMode() {
    LinkRig r;
    CHECK(InputCore::defaultNorm(P::LED_VU_MODE) == 0.f);
    r.e.values[(size_t)P::LED_VU_MODE] = 1.f;
    r.tick();
    CHECK(r.lastMeters().flags & NXS_METER_FLAG_VU_BOOTH);
    r.e.values[(size_t)P::LED_VU_MODE] = 0.f;
    r.tick();
    CHECK(!(r.lastMeters().flags & NXS_METER_FLAG_VU_BOOTH));
}

// A pot that moves stops the rainbow, and still does its normal job (takeover unchanged).
static void testRainbowStopsOnPotGesture() {
    LinkRig r;
    r.e.values[(size_t)P::LED_RAINBOW] = 1.f;
    for (int i = 0; i < 5; ++i) r.tick();                   // still faceplate: the pot repeats its value
    CHECK(countPushes(r.e, P::LED_RAINBOW) == 0);
    r.t.status.pots[kPot] = raw(0.8);
    r.tick();
    CHECK(countPushes(r.e, P::LED_RAINBOW, 0.f) == 1);
    CHECK(r.e.values[(size_t)P::LED_RAINBOW] == 0.f);
    NEAR(r.e.values[kId], 0.8, 1e-3);
    r.tick();
    CHECK(countPushes(r.e, P::LED_RAINBOW) == 1);           // once, not every frame
}

// A KILL that flips stops it too.
static void testRainbowStopsOnToggle() {
    LinkRig r;
    r.e.values[(size_t)P::LED_RAINBOW] = 1.f;
    r.tick();
    r.t.status.toggles ^= 1;
    r.tick();
    CHECK(countPushes(r.e, P::LED_RAINBOW, 0.f) == 1);
}

// The first frame after a (re)connection is the reference, never a gesture, even if everything moved.
static void testRainbowBaselineAfterReconnectIsNotAGesture() {
    LinkRig r;
    r.e.values[(size_t)P::LED_RAINBOW] = 1.f;
    r.tick();
    r.t.answers = false;
    for (int i = 0; i < 100; ++i) r.tick();
    CHECK(!r.c.online());
    for (int i = 0; i < NXS_POT_COUNT; ++i) r.t.status.pots[i] = 100;
    r.t.status.toggles = 0x0F;
    r.t.answers = true;
    for (int i = 0; i < 300 && !r.c.online(); ++i) r.tick();
    CHECK(r.c.online());
    r.tick(); r.tick();
    CHECK(countPushes(r.e, P::LED_RAINBOW) == 0);
    CHECK(r.e.values[(size_t)P::LED_RAINBOW] == 1.f);
}

// Rainbow off: a gesture never writes LED_RAINBOW.
static void testNoPushWhenRainbowOff() {
    LinkRig r;
    r.t.status.pots[kPot] = raw(0.8); r.tick();
    r.t.status.toggles ^= 1; r.tick();
    CHECK(countPushes(r.e, P::LED_RAINBOW) == 0);
}

// A Pico on another protocol version: no parameter write, but the MeterFrame keeps flowing.
static void testVersionMismatch() {
    FakeEngine e; FakeTransport t;
    for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 2000;
    for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = potNorm(i, 2000);
    SurfaceLinkCore c(t, hooksFor(e), nullptr);
    uint32_t now = 1000;
    t.forceVersion = 1;
    t.status.pots[kPot] = raw(0.8);
    for (int i = 0; i < 20; ++i) { c.tick(now); now += 10; }
    CHECK(c.mismatch()); CHECK(!c.online());
    CHECK(e.log.empty());
    CHECK(t.writes > 5);
    nxs_meters m; CHECK(nxs_meters_unpack(t.lastWrite.data(), &m));
    // Stays in the state far past the timeout while frames keep coming.
    for (int i = 0; i < 400; ++i) { c.tick(now); now += 10; }
    CHECK(c.mismatch()); CHECK(e.log.empty());
    // A valid frame of our version ends it.
    t.forceVersion = 0;
    for (int i = 0; i < 5; ++i) { c.tick(now); now += 10; }
    CHECK(!c.mismatch()); CHECK(c.online());
    // Silence ends it through the offline path.
    t.forceVersion = 1;
    c.tick(now); now += 10;
    CHECK(c.mismatch());
    t.answers = false;
    for (int i = 0; i < 100; ++i) { c.tick(now); now += 10; }
    CHECK(!c.mismatch()); CHECK(!c.online());
}

// The standby setting rides byte [39] of the MeterFrame.
static void testMeterFrameCarriesIdle() {
    FakeEngine e; FakeTransport t;
    for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 2000;
    for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = potNorm(i, 2000);
    e.values[(size_t)P::SURFACE_IDLE_ENABLED] = 1.f;
    e.values[(size_t)P::SURFACE_IDLE_DELAY] = (60.f - 10.f) / 2530.f;
    SurfaceLinkCore c(t, hooksFor(e), nullptr);
    uint32_t now = 1000;
    for (int i = 0; i < 300 && !c.online(); ++i) { c.tick(now); now += 10; }
    CHECK(c.online()); CHECK(t.lastWrite.size() == NXS_METER_FRAME_LEN);
    CHECK(t.lastWrite[39] == 6);
    e.values[(size_t)P::SURFACE_IDLE_ENABLED] = 0.f;
    c.tick(now); now += 10;
    CHECK(t.lastWrite[39] == 255);
    CHECK(param_conv::toSurfaceIdleDelaySec(InputCore::defaultNorm(P::SURFACE_IDLE_DELAY)) == 30u);
    CHECK(InputCore::defaultNorm(P::SURFACE_IDLE_ENABLED) == 1.f);
}

static void testBusPath() {
    char p[64];
    CHECK(!resolveBusPath("off", p, sizeof p));
    CHECK(!resolveBusPath("OFF", p, sizeof p));
    CHECK(resolveBusPath("2", p, sizeof p)); CHECK(std::string(p) == "/dev/i2c-2");
    CHECK(resolveBusPath("0", p, sizeof p)); CHECK(std::string(p) == "/dev/i2c-0");
    CHECK(resolveBusPath("/dev/i2c-7", p, sizeof p)); CHECK(std::string(p) == "/dev/i2c-7");
    CHECK(resolveBusPath(nullptr, p, sizeof p)); CHECK(std::string(p) == kDefaultBusPath);
    CHECK(resolveBusPath("", p, sizeof p)); CHECK(std::string(p) == kDefaultBusPath);
}

static void testShmReaderAndTelemetry() {
    // A private segment, a real writer on the slots the engine publishes, the real reader.
    char name[64];
    std::snprintf(name, sizeof name, "/nexus-surface-test-%d", (int)getpid());
    setenv(nxmeter::kNameEnvVar, name, 1);
    {
        nxmeter::MeterShmWriter w0, w9, w10, s1, s6;
        CHECK(w0.open(0)); CHECK(w9.open(9)); CHECK(w10.open(10)); CHECK(s1.open(1)); CHECK(s6.open(6));
        const float mv[8] = {0.1f, 0.2f, 0.3f, 0.4f, 1.f, 2.f, 3.f, 4.f};
        w0.publish(mv, 8);
        const float out[3] = {0.5f, 0.25f, 6.f};
        w9.publish(out, 3);
        const float boo[3] = {0.1f, 0.8f, 1.f};
        w10.publish(boo, 3);
        s1.publish(0.6f, 0.7f);
        s6.publish(0.2f, 0.1f);

        MeterShmReader rd;
        CHECK(rd.open());
        SurfaceMeterInput in{};
        CHECK(rd.sample(in));
        NEAR(in.mosesPeak[2], 0.3, 1e-6); NEAR(in.mosesGr[3], 4.0, 1e-6);
        NEAR(in.masterPeakL, 0.5, 1e-6);  NEAR(in.masterPeakR, 0.25, 1e-6); NEAR(in.masterGr, 6.0, 1e-6);
        NEAR(in.boothPeak, 0.8, 1e-6);    // booth: max L/R
        NEAR(in.boothGr, 1.0, 1e-6);      // its gr: the vu_booth bottom row in LED_VU_MODE (v5)
        NEAR(in.statusPeak[0], 0.7, 1e-6); NEAR(in.statusPeak[5], 0.2, 1e-6);
        NEAR(in.statusPeak[2], 0.0, 1e-6);  // never written: frame_counter 0 reads as silence

        // Telemetry: additive slots, published from this non-RT thread, read back as the bridge would.
        PotTelemetry tm;
        CHECK(tm.open());
        float pos[NXS_POT_COUNT];
        for (int i = 0; i < NXS_POT_COUNT; ++i) pos[i] = (float)i / 100.f;
        tm.publish(pos);

        int fd = shm_open(name, O_RDONLY, 0);
        CHECK(fd >= 0);
        void* base = mmap(nullptr, nxmeter::kSegmentSize, PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        const auto* slots = reinterpret_cast<const nxmeter::Slot*>(static_cast<const char*>(base) + sizeof(nxmeter::Header));
        CHECK(kPotSlotCount == 9); CHECK(kPotSlotFirst == 17);
        CHECK(kPotSlotFirst + kPotSlotCount <= (int)nxmeter::kNumSlots);
        NEAR(slots[17].values[0], 0.0, 1e-6);
        NEAR(slots[17].values[7], 0.07, 1e-6);
        NEAR(slots[25].values[0], 0.64, 1e-6);      // pot 64 = booth, first value of the 9th slot
        NEAR(slots[25].values[1], -1.0, 1e-6);      // the rest of the last slot: no pot
        CHECK(slots[17].frame_counter == 1);
        CHECK(slots[0].frame_counter == 1);         // nobody else's slot was touched
        // Only the slots that changed are republished.
        tm.publish(pos); CHECK(slots[17].frame_counter == 1);
        pos[9] = 0.5f; tm.publish(pos);
        CHECK(slots[18].frame_counter == 2); CHECK(slots[17].frame_counter == 1);
        // Link down: "position unknown" for the ghost needle, not a stale position.
        tm.publishUnknown();
        NEAR(slots[17].values[3], -1.0, 1e-6);
        munmap(base, nxmeter::kSegmentSize);
    }
    shm_unlink(name);
    unsetenv(nxmeter::kNameEnvVar);
}

static void testThreadLifecycle() {
    char name[64];
    std::snprintf(name, sizeof name, "/nexus-surface-test-t%d", (int)getpid());
    setenv(nxmeter::kNameEnvVar, name, 1);
    FakeEngine e; FakeTransport t;
    for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 2000;
    for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = potNorm(i, 2000);
    {
        SurfaceLink l;
        l.stop();                                   // safe when never started
        CHECK(l.startWith(t, hooksFor(e)));
        CHECK(!l.startWith(t, hooksFor(e)));        // double start refused
        struct timespec ts{0, 300000000}; nanosleep(&ts, nullptr);
        l.stop(); l.stop();
        CHECK(t.writes > 5);                        // ~100 Hz for 300 ms, generous on a loaded host
        CHECK(e.log.empty());
    }
    // A previous run's positions must not survive into the next one, the segment outlives the engine.
    auto readPot0 = [&]() {
        int fd = shm_open(name, O_RDONLY, 0);
        void* base = mmap(nullptr, nxmeter::kSegmentSize, PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        const auto* slots = reinterpret_cast<const nxmeter::Slot*>(static_cast<const char*>(base) + sizeof(nxmeter::Header));
        const float v = slots[kPotSlotFirst].values[0];
        munmap(base, nxmeter::kSegmentSize);
        return v;
    };
    auto leaveStalePositions = []() {
        PotTelemetry stale; CHECK(stale.open());
        float pos[NXS_POT_COUNT];
        for (float& p : pos) p = 0.5f;
        stale.publish(pos);
    };
    leaveStalePositions();
    NEAR(readPot0(), 0.5, 1e-6);
    setenv("NEXUS_SURFACE_I2C", "off", 1);
    { SurfaceLink l; CHECK(!l.start(hooksFor(e))); l.stop(); }
    NEAR(readPot0(), -1.0, 1e-6);               // disabled: cleared without starting the thread
    unsetenv("NEXUS_SURFACE_I2C");
    leaveStalePositions();
    {
        FakeTransport dead;
        dead.answers = false;
        SurfaceLink l; CHECK(l.startWith(dead, hooksFor(e)));
        struct timespec ts{0, 100000000}; nanosleep(&ts, nullptr);
        NEAR(readPot0(), -1.0, 1e-6);           // no Pico: unknown, not the old position
        l.stop();
    }
    setenv("NEXUS_SURFACE_I2C", "off", 1);
    unsetenv("NEXUS_SURFACE_I2C");
    shm_unlink(name);
    unsetenv(nxmeter::kNameEnvVar);
}

// MeterFrame v5 (2026-12-01) = v4 + flags bit 1 (LED_VU_MODE), same 41 bytes. v4 (2026-11-15): v3 (master
// L/R split, booth level for D37, clip mode, 5-colour palette) plus the standby byte [39], CRC moved to [40].
static void testProtocolV5() {
    CHECK(NXS_PROTO_VERSION == 5); CHECK(NXS_METER_FRAME_LEN == 41);
    nxs_meters m{}; m.seq = 7; m.brightness = 200; m.flags = NXS_METER_FLAG_RAINBOW;
    m.masterLevelL = 11; m.masterGr = 12; m.masterLevelR = 13; m.boothLevel = 14;
    m.statusLevel[NXS_STATUS_LEDS - 1] = 33; m.clipMode = NXS_CLIP_FULL; m.idle = 42;
    for (int c = 0; c < NXS_PAL_COUNT; ++c) for (int k = 0; k < 3; ++k) m.palette[c][k] = (uint8_t)(100 + 3 * c + k);
    uint8_t b[NXS_METER_FRAME_LEN]; nxs_meters_pack(&m, b);
    CHECK(b[3] == 200); CHECK(b[12] == 11); CHECK(b[13] == 12); CHECK(b[14] == 13); CHECK(b[15] == 14);
    CHECK(b[21] == 33); CHECK(b[22] == NXS_METER_FLAG_RAINBOW); CHECK(b[23] == NXS_CLIP_FULL);
    CHECK(b[24] == 100); CHECK(b[24 + 3 * NXS_PAL_CLIP + 2] == 100 + 3 * NXS_PAL_CLIP + 2); CHECK(b[38] == 114); CHECK(b[39] == 42);
    nxs_meters r{}; CHECK(nxs_meters_unpack(b, &r));
    CHECK(r.brightness == 200); CHECK(r.flags == NXS_METER_FLAG_RAINBOW);
    CHECK(r.masterLevelL == 11); CHECK(r.masterGr == 12); CHECK(r.masterLevelR == 13); CHECK(r.boothLevel == 14);
    CHECK(r.statusLevel[NXS_STATUS_LEDS - 1] == 33); CHECK(r.clipMode == NXS_CLIP_FULL); CHECK(r.idle == 42);
    CHECK(std::memcmp(r.palette, m.palette, sizeof m.palette) == 0);
    b[1] = 4; b[40] = nxs_crc8(b, 40); CHECK(!nxs_meters_unpack(b, &r));      // v4 refused
    b[1] = 5; b[40] = nxs_crc8(b, 40); CHECK(nxs_meters_unpack(b, &r));
    b[39] ^= 1; CHECK(!nxs_meters_unpack(b, &r));                              // the CRC covers byte 39
}

// Palette colours: norm = rgb24 / 2^24, exact both ways; clip mode 0 / 0.5 / 1 -> off / last / full.
static void testColorLaw() {
    const uint32_t samples[] = {0u, 0xFFFFFFu, 0x0000FFu, 0x000001u, 0x123456u, 0xFF6000u, 0x00FF00u};
    for (uint32_t c : samples) CHECK(param_conv::ledColorRgb(param_conv::ledColorNorm(c), 0xABCDEFu) == c);
    CHECK(param_conv::ledColorRgb(NAN, 0xABCDEFu) == 0xABCDEFu);
    CHECK(param_conv::ledColorRgb(INFINITY, 0xABCDEFu) == 0xABCDEFu);
    CHECK(param_conv::ledColorRgb(5.f, 0u) == 0xFFFFFFu);
    CHECK(param_conv::ledColorRgb(-1.f, 0xFFu) == 0u);
    CHECK(param_conv::ledClipMode(0.f) == NXS_CLIP_OFF);
    CHECK(param_conv::ledClipMode(0.5f) == NXS_CLIP_LAST);
    CHECK(param_conv::ledClipMode(1.f) == NXS_CLIP_FULL);
    CHECK(param_conv::ledClipMode(NAN) == NXS_CLIP_OFF);
}

// LED brightness law: byte = 1 + round(254 n^2), floor 1 (never dark), non-finite -> default 128.
static void testBrightnessLaw() {
    CHECK(param_conv::ledBrightnessByte(0.f) == 1);
    CHECK(param_conv::ledBrightnessByte(0.70711f) == 128);
    CHECK(param_conv::ledBrightnessByte(1.f) == 255);
    CHECK(param_conv::ledBrightnessByte(-3.f) == 1); CHECK(param_conv::ledBrightnessByte(9.f) == 255);
    CHECK(param_conv::ledBrightnessByte(NAN) == 128);
    CHECK(param_conv::ledBrightnessByte(INFINITY) == 128);
}

// Center-detent pots (2026-11-14, Leo): the 3-band EQ of the four inputs and the 13 master EQ bands, all
// -12..+12 dB. A dead zone of +-0.2 dB around the detent gives exactly 0 dB; outside it the rest of the
// travel is stretched so the stops stay exactly -12 / +12 dB and leaving the detent starts from 0 dB.
static void testDetentDeadzone() {
    int n = 0;
    for (int i = 0; i < NXS_POT_COUNT; ++i) {
        const ParamId id = kPots[i].id;
        const bool eq = (id >= P::MASTER_EQ_B0 && id <= P::MASTER_EQ_B12)
            || id == P::STRIP_A_EQ_HIGH || id == P::STRIP_A_EQ_MID || id == P::STRIP_A_EQ_LOW
            || id == P::STRIP_B_EQ_HIGH || id == P::STRIP_B_EQ_MID || id == P::STRIP_B_EQ_LOW
            || id == P::STRIP_C_EQ_HIGH || id == P::STRIP_C_EQ_MID || id == P::STRIP_C_EQ_LOW
            || id == P::STRIP_D_EQ_HIGH || id == P::STRIP_D_EQ_MID || id == P::STRIP_D_EQ_LOW;
        CHECK(kPots[i].detent == eq);
        n += kPots[i].detent;
    }
    CHECK(n == 25);

    const int eqPot = 30;   // MASTER_EQ_B0, not inverted
    const int inPot = 1;    // STRIP_A_EQ_HIGH, inverted
    const auto db = [](float norm) { return param_conv::toEq13GainDb(norm); };
    const uint16_t mid = NXS_POT_MAX / 2;
    // +-0.19 dB of travel around the center: exactly 0 dB, both wirings.
    const int w = (int)(0.19 / 24.0 * NXS_POT_MAX);
    for (int d = -w; d <= w; ++d) {
        CHECK(potNorm(eqPot, (uint16_t)(mid + d)) == 0.5f);
        CHECK(potNorm(inPot, (uint16_t)(mid + d)) == 0.5f);
    }
    CHECK(db(potNorm(eqPot, mid)) == 0.f);
    // Stops unchanged.
    CHECK(potNorm(eqPot, 0) == 0.f); CHECK(potNorm(eqPot, NXS_POT_MAX) == 1.f);
    CHECK(potNorm(inPot, 0) == 1.f); CHECK(potNorm(inPot, NXS_POT_MAX) == 0.f);
    // Continuous at the edge: just outside the zone is within a hair of 0 dB, not a 0.2 dB jump.
    const int e = (int)(0.21 / 24.0 * NXS_POT_MAX) + 1;
    CHECK(std::fabs(db(potNorm(eqPot, (uint16_t)(mid + e)))) < 0.05f);
    CHECK(potNorm(eqPot, (uint16_t)(mid + e)) > 0.5f);
    CHECK(potNorm(eqPot, (uint16_t)(mid - e)) < 0.5f);
    // Monotonic over the whole travel.
    float prev = -1.f; bool mono = true;
    for (int r = 0; r <= NXS_POT_MAX; ++r) { const float v = potNorm(eqPot, (uint16_t)r); mono &= v >= prev; prev = v; }
    CHECK(mono);
    // A pot without a detent stays linear.
    NEAR(potNorm(0, mid), 1.0 - (double)mid / NXS_POT_MAX, 1e-6);
    NEAR(potNorm(0, (uint16_t)(mid + 10)), 1.0 - (double)(mid + 10) / NXS_POT_MAX, 1e-6);
}

// Send-pot targets (2026-11-19): the device settings SURFACE_SEND_A_SLOT / _B_SLOT re-point the Send A /
// Send B pots of all four inputs at another send slot, and switching never jumps the new send.
static void testSendTargets() {
    for (int slot = 1; slot <= 8; ++slot) CHECK(param_conv::toSurfaceSendSlot(param_conv::surfaceSendSlotNorm(slot)) == slot);
    CHECK(param_conv::toSurfaceSendSlot(InputCore::defaultNorm(P::SURFACE_SEND_A_SLOT)) == 6);
    CHECK(param_conv::toSurfaceSendSlot(InputCore::defaultNorm(P::SURFACE_SEND_B_SLOT)) == 7);
    CHECK(param_conv::toSurfaceSendSlot(std::nanf("")) == 1);
    CHECK(param_conv::toSurfaceSendSlot(-1.f) == 1);
    CHECK(param_conv::toSurfaceSendSlot(2.f) == 8);

    ParamId t[NXS_POT_COUNT];
    resolveTargets(6, 7, t);                                   // defaults = the faceplate as printed
    for (int i = 0; i < NXS_POT_COUNT; ++i) CHECK(t[i] == kPots[i].id);
    resolveTargets(1, 4, t);                                   // echo and verb
    CHECK(t[4] == P::SENDS_A_G1);  CHECK(t[5] == P::SENDS_A_G4);
    CHECK(t[10] == P::SENDS_B_G1); CHECK(t[11] == P::SENDS_B_G4);
    CHECK(t[22] == P::SENDS_D_G1); CHECK(t[23] == P::SENDS_D_G4);
    CHECK(t[0] == P::STRIP_A_GAIN); CHECK(t[30] == kPots[30].id); // nothing else moves
    resolveTargets(1, 1, t);                                   // same slot twice: B keeps a default
    CHECK(t[4] == P::SENDS_A_G1);  CHECK(t[5] == P::SENDS_A_G7);
    resolveTargets(7, 7, t);
    CHECK(t[4] == P::SENDS_A_G7);  CHECK(t[5] == P::SENDS_A_G6);

    // Booth pot (64): booth level by default, a send of the chosen input otherwise.
    for (int i = 0; i <= 4; ++i) CHECK(param_conv::toSurfaceBoothInput(param_conv::surfaceBoothInputNorm(i)) == i);
    CHECK(param_conv::toSurfaceBoothInput(InputCore::defaultNorm(P::SURFACE_BOOTH_INPUT)) == 0);
    CHECK(param_conv::toSurfaceSendSlot(InputCore::defaultNorm(P::SURFACE_BOOTH_SLOT)) == 3);
    CHECK(param_conv::toSurfaceBoothInput(std::nanf("")) == 0);
    resolveTargets(6, 7, t);                         CHECK(t[64] == P::BOOTH_GAIN);
    resolveTargets(6, 7, t, 0, 3);                   CHECK(t[64] == P::BOOTH_GAIN);
    resolveTargets(6, 7, t, 1, 3);                   CHECK(t[64] == P::SENDS_A_G3);   // input A -> roar
    resolveTargets(1, 4, t, 4, 8);                   CHECK(t[64] == P::SENDS_D_G8);
    resolveTargets(1, 4, t, 1, 1);                   CHECK(t[64] == P::BOOTH_GAIN);   // Send A owns echo
    resolveTargets(1, 4, t, 2, 4);                   CHECK(t[64] == P::BOOTH_GAIN);   // Send B owns verb
    CHECK(t[4] == P::SENDS_A_G1); CHECK(t[11] == P::SENDS_B_G4);                     // sends untouched

    // Through the link: Send A of input A (pot 4).
    LinkRig r;
    const int pot = 4;
    r.e.values[(size_t)P::SURFACE_SEND_A_SLOT] = param_conv::surfaceSendSlotNorm(6);
    r.e.values[(size_t)P::SURFACE_SEND_B_SLOT] = param_conv::surfaceSendSlotNorm(7);
    r.tick();
    r.e.log.clear();
    r.t.status.pots[pot] = 1000; r.tick();
    CHECK(r.e.log.size() == 1); CHECK(r.e.log.back().first == (uint16_t)P::SENDS_A_G6);
    const float g6 = r.e.values[(size_t)P::SENDS_A_G6];

    // Switch Send A to echo (slot 1), well after boot. Echo send at 0, the pot sits elsewhere: no
    // write, no jump.
    r.now += kBootRetargetMs;
    r.e.values[(size_t)P::SENDS_A_G1] = 0.f;
    r.e.values[(size_t)P::SURFACE_SEND_A_SLOT] = param_conv::surfaceSendSlotNorm(1);
    r.e.log.clear();
    for (int i = 0; i < 5; ++i) r.tick();
    CHECK(r.e.log.empty());

    // The next move drives the echo send (takeover: from 0, toward the pot), never fxA again.
    r.t.status.pots[pot] = 900; r.tick();
    CHECK(r.e.log.size() == 1); CHECK(r.e.log.back().first == (uint16_t)P::SENDS_A_G1);
    CHECK(r.e.values[(size_t)P::SENDS_A_G1] > 0.f);
    CHECK(r.e.values[(size_t)P::SENDS_A_G1] < potNorm(pot, 900));   // scaled, not snapped
    CHECK(r.e.values[(size_t)P::SENDS_A_G6] == g6);

    // Back to the default: fxA again, still no jump on the switch.
    r.e.values[(size_t)P::SURFACE_SEND_A_SLOT] = param_conv::surfaceSendSlotNorm(6);
    r.e.log.clear();
    for (int i = 0; i < 5; ++i) r.tick();
    CHECK(r.e.log.empty());
    r.t.status.pots[pot] = 800; r.tick();
    CHECK(r.e.log.size() == 1); CHECK(r.e.log.back().first == (uint16_t)P::SENDS_A_G6);

    // Booth pot onto input A's roar send, then back: same no-jump rule, BOOTH_GAIN left where it was.
    const float booth = r.e.values[(size_t)P::BOOTH_GAIN];
    r.e.values[(size_t)P::SENDS_A_G3] = 0.f;
    r.e.values[(size_t)P::SURFACE_BOOTH_INPUT] = param_conv::surfaceBoothInputNorm(1);
    r.e.values[(size_t)P::SURFACE_BOOTH_SLOT] = param_conv::surfaceSendSlotNorm(3);
    r.e.log.clear();
    for (int i = 0; i < 5; ++i) r.tick();
    CHECK(r.e.log.empty());
    r.t.status.pots[kBoothPot] = 900; r.tick();
    CHECK(r.e.log.size() == 1); CHECK(r.e.log.back().first == (uint16_t)P::SENDS_A_G3);
    CHECK(r.e.values[(size_t)P::SENDS_A_G3] > 0.f);
    CHECK(r.e.values[(size_t)P::BOOTH_GAIN] == booth);
    r.e.values[(size_t)P::SURFACE_BOOTH_INPUT] = 0.f;
    r.e.log.clear();
    for (int i = 0; i < 5; ++i) r.tick();
    CHECK(r.e.log.empty());
    r.t.status.pots[kBoothPot] = 1500; r.tick();
    CHECK(r.e.log.size() == 1); CHECK(r.e.log.back().first == (uint16_t)P::BOOTH_GAIN);
}

// Faceplate present at engine start (2026-11-19): its pots and kills set the sound once; a reconnection
// or a faceplate first seen later keeps the no-jump takeover.
static void testApplyAtBoot() {
    // Boot: every parameter elsewhere than its pot, band 1 kill lever down while the engine plays it.
    {
        FakeEngine e; FakeTransport t;
        for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 3000;
        for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = 0.f;
        t.status.toggles = 0x01;
        SurfaceLinkCore c(t, hooksFor(e), nullptr);
        uint32_t now = 1000;
        for (int i = 0; i < 300 && !c.online(); ++i) { c.tick(now); now += 10; }
        CHECK(c.online());
        for (int i = 0; i < NXS_POT_COUNT; ++i) NEAR(e.values[(size_t)kPots[i].id], potNorm(i, 3000), 1e-6);
        c.tick(now); now += 10;                                   // kills: the frame after
        CHECK(e.values[(size_t)P::MOSES_BAND1_KILL] == 1.f);
        CHECK(e.values[(size_t)P::MOSES_BAND2_KILL] == 0.f);
        const size_t n = e.log.size();
        for (int i = 0; i < 20; ++i) { c.tick(now); now += 10; }
        CHECK(e.log.size() == n);                                  // applied once, then quiet

        // The bridge restores Send A = echo 2 s after boot: applied on the new target too.
        e.values[(size_t)P::SENDS_A_G1] = 0.f;
        e.values[(size_t)P::SURFACE_SEND_A_SLOT] = param_conv::surfaceSendSlotNorm(1);
        c.tick(now); now += 10; c.tick(now); now += 10;
        NEAR(e.values[(size_t)P::SENDS_A_G1], potNorm(4, 3000), 1e-6);

        // Link drop mid-show, pots moved meanwhile: the reconnection writes nothing.
        t.answers = false;
        for (int i = 0; i < 100; ++i) { c.tick(now); now += 10; }
        CHECK(!c.online());
        t.answers = true;
        for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 500;
        t.status.toggles = 0x02;
        const size_t before = e.log.size();
        for (int i = 0; i < 300 && !c.online(); ++i) { c.tick(now); now += 10; }
        c.tick(now); now += 10;
        CHECK(c.online()); CHECK(e.log.size() == before);
    }
    // Faceplate first seen 40 s after the engine started: takeover, no jump.
    {
        FakeEngine e; FakeTransport t;
        for (int i = 0; i < NXS_POT_COUNT; ++i) t.status.pots[i] = 3000;
        for (int i = 0; i < NXS_POT_COUNT; ++i) e.values[(size_t)kPots[i].id] = 0.f;
        t.status.toggles = 0x01;
        t.answers = false;
        SurfaceLinkCore c(t, hooksFor(e), nullptr);
        uint32_t now = 1000;
        for (int i = 0; i < 4000; ++i) { c.tick(now); now += 10; }
        CHECK(!c.online());
        t.answers = true;
        for (int i = 0; i < 300 && !c.online(); ++i) { c.tick(now); now += 10; }
        for (int i = 0; i < 5; ++i) { c.tick(now); now += 10; }
        CHECK(c.online()); CHECK(e.log.empty());
    }
}

int main() {
    testMap();
    testScaleLaw();
    testSpecNumbersThroughTheMachine();
    testBootAndReconnect();
    testSynced();
    testForeignWrite();
    testOwnWriteIsNotForeign();
    testEcho();
    testStopsAndSnap();
    testStopsNoWriteWhenNothingChanges();
    testToggles();
    testMeterHold();
    testLink();
    testMeterFrameCarriesIdle();
    testVersionMismatch();
    testBusPath();
    testShmReaderAndTelemetry();
    testThreadLifecycle();
    testProtocolV5();
    testColorLaw();
    testBrightnessLaw();
    testMeterFrameCarriesLedParams();
    testMeterFrameCarriesPalette();
    testMeterFrameCarriesVuMode();
    testMeterHoldVuBooth();
    testRainbowStopsOnPotGesture();
    testRainbowStopsOnToggle();
    testRainbowBaselineAfterReconnectIsNotAGesture();
    testNoPushWhenRainbowOff();
    testDetentDeadzone();
    testSendTargets();
    testApplyAtBoot();
    std::printf("native_surface_test: %d checks, %d failed\n", gChecks, gFail);
    return gFail ? 1 : 0;
}
