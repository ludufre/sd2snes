// dac.v against a model of its own: random data, fill level, rate, volume, pauses and
// flushes. Compares every word on the I2S pins, bit for bit.
//   dac_test <seed> <output frames>
//   dac_test sine <rate> <frequency> <output frames>   prints the left channel
#include "Vdac.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <random>
#include <vector>

static Vdac d;
static int32_t coef[4097];

struct Model {
  std::deque<uint32_t> fifo;
  int16_t hl[64] = {}, hr[64] = {}; // newest first
  int pos = 0, vol = 0, under = 0, dropped = 0;
  uint32_t played = 0;
  bool starved = false, pop = false;
  int seen = 0;                     // clocks with a frame there: the DUT needs 3 to read it
  int64_t l = 0, r = 0;
  int clearing = 0;                 // a tick is lost while the DUT clears its history
  int32_t h(int i) { return coef[i < 0 ? -i : i]; }
  void flush() {
    fifo.clear(); memset(hl, 0, sizeof hl); memset(hr, 0, sizeof hr);
    pos = under = dropped = seen = 0; played = 0; starved = pop = false; l = r = 0; clearing = 64;
  }
  void tick(int rate, bool run) {
    if(!run || clearing) return;
    int next = pos + rate;
    if(next >= 187500) {
      if(fifo.empty() || seen < 3) { if(!starved && under < 255) under++; starved = true; return; }
      next -= 187500; starved = false; played++;
      memmove(hl + 1, hl, 63 * sizeof *hl); memmove(hr + 1, hr, 63 * sizeof *hr);
      hl[0] = fifo.front(); hr[0] = fifo.front() >> 16; pop = true;
    }
    pos = next;
    int frac = (int64_t)pos * 65536 / 187500, ph = frac >> 9, f = frac & 511;
    int64_t sl = 4096, sr = 4096;
    for(int k = 0; k < 64; k++) {
      int i = (k - 32) * 128 + ph;                      // signed position in the table
      int64_t c0 = h(i), c1 = h(i + 1);
      int64_t c = c0 + (((c1 - c0) * f + 256) >> 9);
      sl += c * hl[k]; sr += c * hr[k];
    }
    l = sl >> 13; r = sr >> 13;
  }
  int out(int64_t s) {
    int64_t v = (s * vol + 2048) >> 12;
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
  }
};

static int scale(int v, int sel) {
  switch(sel) {
    case 1: return v + (v >> 1) + (v >> 7);
    case 2: return v * 2 + (v >> 7) + (v >> 7);
    case 3: return v * 3 + (v >> 6);
    case 4: return v * 4 + (v >> 6);
    default: return v + (v >> 7);
  }
}

int main(int argc, char **argv) {
  FILE *f = fopen("../fir_coef.hex", "r");
  if(!f) { puts("no fir_coef.hex"); return 1; }
  for(int i = 0; i < 4096; i++) { unsigned u; if(fscanf(f, "%x", &u) != 1) return 1; coef[i] = u & 0x20000 ? (int)u - 0x40000 : u; }
  fclose(f);
  bool sine = argc > 1 && !strcmp(argv[1], "sine");
  int seed = sine ? 1 : argc > 1 ? atoi(argv[1]) : 1;
  double freq = sine ? atof(argv[3]) : 0;
  long frames = sine ? atol(argv[4]) : argc > 2 ? atol(argv[2]) : 20000;
  std::mt19937 rng(seed);
  auto rnd = [&](int n) { return (int)(rng() % n); };

  Model m;
  d.rate = sine ? atoi(argv[2]) : 44100; d.volume = 255; d.play = sine; d.reset = 0; d.wr = 0;
  static const int rates[] = {8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 65535, 1, 47999};
  int lp = 0, t = 999;
  unsigned sh = 0;
  int64_t n = 0;                 // frames written, for the sine
  int under_q = 0, rate_q[2] = {d.rate, d.rate};
  int byte = 0; uint32_t word = 0;
  int exp_l = 0, exp_r = 0, next_l = 0, next_r = 0;
  long done = 0, bad = 0, flushes = 0, drops = 0, unders = 0, clips = 0, nonzero = 0;
  int burst = 0, idle = 0, target = 0, mode = 0, loud = 0, feed = 0, wait = 0xf8;
  bool play_q = false; int vol_t = 0;     // registered copies in dac.v
  int lcnt = 0x100, lr0 = 0;              // the DUT's free running counter
  bool wr_q = false; uint32_t wr_word = 0; // a frame is stored a clock after its 4th byte
  std::vector<int> cap;

  d.clkin = 0; d.eval();
  while(done < frames) {
    int lr = (lcnt >> 8) & 1;
    bool rising = lr && !lr0, falling = !lr && lr0;
    // stimulus for this clock
    d.wr = 0; d.reset = 0;
    if(sine) {
      if(byte || m.fifo.size() < 2000) {
        if(!byte) { int s = lround(16000 * sin(2 * M_PI * freq * n++ / d.rate)); word = (s & 0xffff) * 0x10001u; }
        d.wr = 1; d.wr_data = word >> (8 * byte);
      }
    } else {
      if(burst) {
        if(idle) idle--;
        else {
          if(!byte) word = loud == 2 ? (rng() & 1 ? 0x7fff8000u : 0x80007fffu) : loud ? rng() : (rng() & 0x0fff0fff);
          d.wr = 1; d.wr_data = word >> (8 * byte);
          idle = mode ? rnd(mode) : 0;
          burst--;
        }
      } else if(feed == 0) { // mostly full
        if(!rnd(3000)) { burst = 1 + rnd(rnd(8) ? 3000 : 20000); mode = rnd(3) * 12; }
      } else if(feed == 1) { // about as much as the DAC takes, often empty
        if(!rnd(14000)) { burst = 1 + rnd(50); mode = rnd(3) * 12; }
      } else if(m.fifo.empty() && !wr_q && lcnt == wait && m.pos + d.rate >= 187500) { // empty, the next frame comes just as it is needed
        burst = 4 - byte; mode = 0; wait = 0xf4 + rnd(16);
      }
      if(!rnd(300000)) { feed = rnd(3); target = rnd(2); } // a full FIFO would outlast the phase
      if(!rnd(90000)) d.rate = rates[rnd(sizeof rates / sizeof *rates)];
      if(!rnd(150000)) { d.volume = rnd(4) ? rnd(256) : 255; d.vol_select = rnd(6); }
      if(!rnd(150000)) d.play = rnd(4) != 0;
      if(!rnd(100000)) loud = rnd(3);
      // any time but the few clocks in which a word goes through the volume stage
      if(!rnd(400000)) target = 1;
      if(target && (lcnt & 0xff) > 0x08 && (lcnt & 0xff) < 0xf0) { d.reset = 1; target = 0; }
    }
    // model, with the values before the edge
    bool had = !m.fifo.empty(), was_full = m.fifo.size() == 4096, take = m.pop;
    m.pop = false;
    bool silent = !play_q && m.vol == 0;
    if(falling) exp_l = next_l;
    if(rising) {
      exp_r = next_r;
      if(next_l != 0) nonzero++;
      m.tick(rate_q[1], !silent);
      if(m.vol > vol_t) m.vol--; else if(m.vol < vol_t) m.vol++;
      next_l = m.out(m.l); next_r = m.out(m.r);
      if(abs(next_l) >= 32767) clips++;
    }
    if(m.clearing) m.clearing--;
    rate_q[1] = rate_q[0]; rate_q[0] = d.rate; // a new rate counts two clocks later
    vol_t = play_q ? scale(d.volume, d.vol_select) : 0;
    play_q = d.play;
    if(take) m.fifo.pop_front();
    m.seen = take || !had ? 0 : m.seen < 3 ? m.seen + 1 : 3;
    if(wr_q) { if(!was_full) m.fifo.push_back(wr_word); else { if(m.dropped < 255) m.dropped++; drops++; } }
    wr_q = false;
    if(d.wr) { if(++byte == 4) { byte = 0; wr_q = true; wr_word = word; } }
    if(d.reset) { m.flush(); byte = 0; burst = 0; wr_q = false; next_l = next_r = 0; flushes++; }
    lr0 = lr; lcnt = (lcnt + 1) & 0x1ff;

    d.clkin = 1; d.eval(); d.clkin = 0; d.eval();

    // status outputs, once a frame while nothing moves
    if(!sine && lcnt == 0x1c0 && !d.wr && !wr_q) {
      unsigned lev = m.fifo.size();
      if(d.level != lev || d.played != m.played || d.underruns != m.under || d.dropped != m.dropped) {
        printf("status: level %u/%u played %u/%u underruns %u/%u dropped %u/%u\n", d.level, lev, d.played, m.played, d.underruns, m.under, d.dropped, m.dropped);
        if(++bad > 5) return 1;
      }
    }
    if(m.under != under_q) { unders += m.under > under_q; under_q = m.under; }
    // I2S receiver on the pins: MSB 16 clocks after the LRCK edge, LSB just past the next edge
    if(d.lrck_out != lp) { lp = d.lrck_out; t = 0; } else t++;
    if(t % 16 == 6 && t < 256) {
      sh = sh << 1 | d.sdout;
      if(t == 6) {
        int16_t w = sh; int e = lp ? exp_l : exp_r;   // LRCK low: left
        if(done > 1 && w != e) { printf("frame %ld %s: %d, expected %d\n", done, lp ? "left" : "right", w, e); if(++bad > 5) return 1; }
        if(lp) { if(sine) cap.push_back(w); done++; }
      }
    }
  }
  if(sine) { for(int v : cap) printf("%d\n", v); return bad != 0; }
  printf("seed %d: %ld frames, %ld not zero, %ld clipped, %ld flushes, %ld dropped, %ld underruns: %s\n",
         seed, done, nonzero, clips, flushes, drops, unders, bad ? "FAILED" : "ok");
  return bad != 0;
}
