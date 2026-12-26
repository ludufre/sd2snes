// The audio commands of the whole core through its SPI and SD pins: PCM writes, the
// SD DMA to the FIFO, rate, status, flush. The FIFO's memory is compared with what was
// sent; the DAC behind it is dac_test's job.
#include "Vsnesamp.h"
#include "Vsnesamp___024root.h"
#include "bench.h"
#define R(x) c.d.rootp->main__DOT__##x

int main(int argc, char **argv) {
  int seed = argc > 1 ? atoi(argv[1]) : 1;
  std::mt19937 rng(seed); auto rnd = [&](int n) { return (int)(rng() % n); };
  static Core<Vsnesamp> c; Pins p; Spi spi;
  spi.half = seed & 1 ? 64 : 73.14; // 48 MHz (LPC), 42 MHz (STM32)
  long clocks = 0; double t = rnd(64); int sdclk = 1; int sdhist[2] = {};
  std::deque<uint8_t> nib; bool feeding = false; int nibs = 0;
  auto tick = [&] {
    for(int u = 0; u < 64; u += 2) {
      bool ch = false;
      if(u == 0) { c.d.CLKIN = 1; ch = true; }
      if(u == 32) { c.d.CLKIN = 0; ch = true; }
      if(!spi.ending && spi.step(t, p, c.d.SPI_MISO__en ? c.d.SPI_MISO__out : 1, c.d.MCU_RDY)) ch = true;
      if(spi.finish(t, p)) ch = true;
      if(ch) { c.set(p); c.eval(); }
      t += 2;
    }
    // SD card: next nibble after each falling clock edge
    int k = c.d.SD_CLK__en ? c.d.SD_CLK__out : 1;
    if(sdclk && !k && feeding) { nibs++; if(nibs >= 2 && !nib.empty()) { p.sd = nib.front(); nib.pop_front(); } }
    sdclk = k; clocks++;
  };
  auto run = [&] { while(!spi.idle() || spi.ending) tick(); };
  auto cmd = [&](std::vector<int> b, int gap = 0) { std::vector<Byte> m; for(int x : b) m.push_back({(uint8_t)x, gap, false, nullptr, false}); spi.send(m); run(); };
  int fails = 0;
  auto check = [&](bool ok, const char *what) { if(!ok) { printf("seed %d, clock %ld: %s\n", seed, clocks, what); if(++fails > 5) exit(1); } };
  auto read = [&](int code, int n, int gap) { std::vector<int> v(n); std::vector<Byte> m{{(uint8_t)code, 0, false, nullptr, false}}; for(int i = 0; i < n; i++) m.push_back({0xff, gap, false, &v[i], false}); spi.send(m); run(); return v; };
  for(int i = 0; i < 200; i++) tick();

  std::vector<uint8_t> sent; // since the flush
  auto compare = [&] {
    for(int i = 0; i < 8; i++) tick();
    unsigned fr = sent.size() / 4;
    unsigned kept = fr > 4096 ? 4096 : fr;
    check(R(snes_dac__DOT__snes_pcm_fifo__DOT__level) == kept, "level");
    for(unsigned i = 0; i < kept; i++) {
      uint32_t w = sent[4*i] | sent[4*i+1] << 8 | sent[4*i+2] << 16 | (uint32_t)sent[4*i+3] << 24;
      if(R(snes_dac__DOT__snes_pcm_fifo__DOT__mem)[i] != w) { check(false, "FIFO contents"); return; }
    }
    auto v = read(0xb2, 8, 8 + rnd(6));
    check(v[0] == (0x80 | kept >> 8) && v[1] == (int)(kept & 255), "status: level");
    check(v[2] == 0 && v[3] == (int)(fr - kept > 255 ? 255 : fr - kept), "status: underruns, dropped");
    check((v[4] | v[5] | v[6] | v[7]) == 0, "status: played");
    auto s = read(0xf1, 2, 8 + rnd(6));
    check(((s[0] >> 6) & 1) == (kept < 2048), "GETSTATUS bit 6");
  };
  long bytes = 0, dmas = 0;
  for(int round = 0; round < 12; round++) {
    cmd({0xe1, 0}); cmd({0xe3, 0, 0}); sent.clear();
    int parts = 1 + rnd(8);
    for(int i = 0; i < parts; i++) {
      if(rnd(2)) { // SPI block, back to back or with gaps, any length
        int n = 1 + rnd(rnd(6) ? 600 : 6000), gap = rnd(3) ? 0 : rnd(20);
        std::vector<int> m{0xb0}; for(int j = 0; j < n; j++) { m.push_back(rnd(256)); sent.push_back(m.back()); }
        cmd(m, gap); bytes += n;
      } else { // SD DMA of a sector, whole or in part
        bool part = rnd(2); int a = part ? rnd(512) : 0, b = part ? a + 1 + rnd(512 - a) : 512;
        if(part) cmd({0x60, a >> 8, a & 255, b >> 8, b & 255});
        std::vector<uint8_t> sec(512); for(auto &x : sec) x = rnd(256);
        nib.clear(); for(int j = 0; j < 512; j++) { nib.push_back(sec[j] >> 4); nib.push_back(sec[j] & 15); }
        for(int j = 0; j < 17; j++) nib.push_back(15);
        nibs = 1; p.sd = nib.front(); nib.pop_front(); feeding = true;
        cmd({0x41 | (part ? 4 : 0), 0});
        std::vector<int> s; int guard = 0;
        do s = read(0xf1, 1, 8); while((s[0] & 0x80) && ++guard < 2000);
        check(guard < 2000, "SD DMA doesn't end"); feeding = false;
        for(int j = a; j < b; j++) sent.push_back(sec[j]);
        dmas++;
      }
    }
    compare();
    int rate = rnd(65536); cmd({0xb1, rate >> 8, rate & 255});
    check((int)R(pcm_rate) == rate, "rate");
  }
  // play: 'played' moves, pause ramps down and stops it
  cmd({0xe3, 0, 0}); cmd({0xb1, 0xbb, 0x80}); sent.clear();
  std::vector<int> m{0xb0}; for(int j = 0; j < 4000; j++) m.push_back(rnd(256)); cmd(m);
  cmd({0xe2, 0}); for(int i = 0; i < 200000; i++) tick();
  auto v = read(0xb2, 8, 8); int played = v[4] << 24 | v[5] << 16 | v[6] << 8 | v[7];
  check(!(v[0] & 0x80) && played >= 98 && played <= 102 && 1000 - played == ((v[0] & 0x1f) << 8 | v[1]), "played after 200000 clocks at 48 kHz");
  cmd({0xe1, 0}); for(int i = 0; i < 3000; i++) tick();
  v = read(0xb2, 8, 8); int p1 = v[6] << 8 | v[7]; check(v[0] & 0x80, "silent after pause (volume 0)");
  for(int i = 0; i < 20000; i++) tick();
  v = read(0xb2, 8, 8); check(p1 == (v[6] << 8 | v[7]), "paused");
  auto e = read(0xf0, 1, 8); check(e[0] == 0xa5, "test command");
  printf("seed %d (%s MHz SPI): %ld bytes by SPI, %ld SD DMAs, %ld clocks: %s\n", seed, seed & 1 ? "48" : "42", bytes, dmas, clocks, fails ? "FAILED" : "ok");
  return fails != 0;
}
