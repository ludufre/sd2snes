// Pin level bench for a whole core: 96 MHz clock, SPI master, SD card data, PSRAM and
// SNES bus. Time is in 1/64 of a clock, so the SPI clock can have any phase.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include <vector>

struct Byte { uint8_t out; int gap; bool rdy; int *in; bool last; };  // gap: clocks before it; rdy: wait for MCU_RDY

struct Pins { // inputs shared by the cores under test
  uint8_t sclk = 0, mosi = 0, ss = 1, sd = 0xf;
  uint32_t addr = 0; uint8_t rd = 1, wr = 1, romsel = 1, cpuclk = 0, sysclk = 0, pa = 0, pard = 1, pawr = 1, data = 0;
};

template<class T> struct Core {
  T d;
  uint16_t rom = 0; uint8_t bus = 0;
  void set(const Pins &p) {
    d.SPI_MOSI = p.mosi; d.SPI_SS = p.ss; d.SPI_SCK = p.sclk; d.SD_DAT = p.sd;
    d.SNES_ADDR_IN = p.addr; d.SNES_READ_IN = p.rd; d.SNES_WRITE_IN = p.wr; d.SNES_ROMSEL_IN = p.romsel;
    d.SNES_CPU_CLK_IN = p.cpuclk; d.SNES_SYSCLK = p.sysclk; d.SNES_PA_IN = p.pa; d.SNES_PARD_IN = p.pard; d.SNES_PAWR_IN = p.pawr;
    d.SNES_DATA = p.data;
    d.SD_CLK = 1; d.SD_CMD = 1; d.SPI_MISO = 1; d.RAM_DATA = 0xff;
  }
  void eval() {
    // PSRAM: data is a function of the address, valid while selected and not written
    d.eval();
    uint32_t a = d.ROM_ADDR * 2654435761u + (d.ROM_1CE ? 0x1234567 : 0);
    d.ROM_DATA = (d.ROM_1CE && d.ROM_2CE) ? 0xffff : (a >> 13) & 0xffff;
    // a driven bus reads back what is driven
    d.ROM_DATA = (d.ROM_DATA & ~d.ROM_DATA__en) | (d.ROM_DATA__out & d.ROM_DATA__en);
    d.SNES_DATA = (d.SNES_DATA & ~d.SNES_DATA__en) | (d.SNES_DATA__out & d.SNES_DATA__en);
    d.eval();
  }
};

struct Spi { // mode 0 master with a queue of bytes
  std::deque<Byte> q;
  double half = 64; // SCK half period in 1/64 clocks: 64 = 48 MHz
  double next = 0;
  int bit = -1; uint8_t rx = 0; bool high = false, busy = false; double rdy_since = 0;
  void send(std::vector<Byte> m) { m.back().last = true; for(auto &b : m) q.push_back(b); }
  bool idle() { return q.empty() && !busy; }
  // called at every time step; true if a pin changed
  bool step(double t, Pins &p, int miso, bool rdy) {
    if(!busy) {
      if(q.empty()) return false;
      Byte &b = q.front();
      if(p.ss) { if(t < next) return false; p.ss = 0; next = t + 64 * 4; busy = true; bit = -1; return true; }
      busy = true; bit = -1;
    }
    Byte &b = q.front();
    if(bit < 0) {
      if(b.rdy && !rdy) { next = t + 64 * 8 > next ? t + 64 * 8 : next; return false; }
      if(t < next) return false;
      bit = 7; high = false; p.mosi = b.out >> 7; next = t + half; return true;
    }
    if(t < next) return false;
    if(!high) { rx = rx << 1 | miso; p.sclk = 1; high = true; next += half; return true; }
    p.sclk = 0; high = false;
    if(bit-- == 0) {
      if(b.in) *b.in = rx;
      bool last = b.last; q.pop_front(); busy = false; bit = -1;
      if(last) { ending = true; next = t + 64 * 7; busy = true; }
      else next = t + 64 * (q.empty() ? 0 : q.front().gap) + 1;
      return true;
    }
    p.mosi = (b.out >> bit) & 1; next += half;
    return true;
  }
  bool ending = false;
  bool finish(double t, Pins &p) { // raises /SS after the last byte
    if(!ending || t < next) return false;
    p.ss = 1; ending = false; busy = false; next = t + 64 * 6; return true;
  }
};
