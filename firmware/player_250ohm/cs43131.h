// Minimal CS43131 driver: I2S master on ASP, 24.576 MHz crystal, headphone output.
// Register values follow datasheet DS1155F1, examples 5-3, 5-5, 5-7, 5-16 and table 4-4.
#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <map>

class CS43131 {
public:
  bool begin(TwoWire &w, int pin1v8, int pinReset) {
    wire = &w;
    lock = xSemaphoreCreateRecursiveMutex();
    pinMode(pinReset, OUTPUT); digitalWrite(pinReset, LOW);
    pinMode(pin1v8, OUTPUT);   digitalWrite(pin1v8, HIGH);
    delay(20);
    digitalWrite(pinReset, HIGH);
    delay(20);
    if (rd(0x10000) != 0x43 || rd(0x10001) != 0x13) return false;

    wr(0x20052, 0x04);              // crystal bias 12.5 uA
    rd(0xF0000);                    // clear stale status
    wr(0xF0010, 0xE0);              // crystal, PLL and power-down-done events
    pdn = 0xF6;                     // only the crystal on
    wr(0x20000, pdn);
    if (!waitFor(0x10, 0x08, 200)) return false;

    // ---- Output level for 250 ohm headphones ----
    // 1.41 Vrms is the highest level the chip supports below 600 ohm (about 8 mW
    // into 250 ohm). The 1.73/2 V settings need HV_EN = 1, which is 600 ohm and up.
    wr(0xB0000, 0x1C);              // class H follows the signal, HV_EN = 0
    wr(0x80000, 0x20);              // OUT_FS = 10: 1.41 Vrms full scale
    wr(0xD0000, 0x04);              // headphone detect off (pin not wired on this board)

    wr(0x90000, 0x02);              // high-pass (DC blocking) filter on
    wr(0x90003, 0xEC);              // both channels from volume A, soft ramp, auto mute
    wr(0x90004, 0x00);
    return !err;
  }

  // rate: 32000, 44100 or 48000. The DAC generates the I2S clocks.
  bool start(int rate) {
    Guard g(lock);
    stop();
    bool pll = rate == 44100;
    uint8_t mclk = pll ? 0x04 : 0x00;
    wr(0x10006, mclk | 0x02);       // internal RC oscillator while switching
    delayMicroseconds(300);
    if (pll) {                      // 24.576 / 8 * 73.5 / 10 = 22.5792 MHz
      pdn &= ~0x04; wr(0x20000, pdn);
      wr(0x40002, 0x03); wr(0x30008, 0x0A);
      wr(0x30002, 0x00); wr(0x30003, 0x00); wr(0x30004, 0x80); wr(0x30005, 0x49);
      wr(0x3001B, 0x03); wr(0x3000A, 118);
      rd(0xF0000);
      wr(0x30001, 0x01);
      if (!waitFor(0x04, 0x02, 200)) return false;  // never switch to a dead clock
    } else {
      wr(0x30001, 0x00);
      pdn |= 0x04; wr(0x20000, pdn);
    }
    wr(0x10006, mclk | (pll ? 0x01 : 0x00));
    delayMicroseconds(300);

    wr(0x1000B, rate == 32000 ? 0 : rate == 44100 ? 1 : 2);
    wr(0x1000C, 0x04);              // 32-bit samples
    wr(0x40010, 1); wr(0x40011, 0); // bit clock = MCLK / M = 64 x rate
    wr(0x40012, rate == 32000 ? 12 : 8); wr(0x40013, 0);
    wr(0x40014, 0x1F); wr(0x40015, 0);
    wr(0x40016, 0x3F); wr(0x40017, 0);
    wr(0x40018, 0x1C);              // clock master, I2S polarity
    wr(0x40019, 0x0A);              // I2S framing
    wr(0x50000, 0); wr(0x50001, 0);
    wr(0x5000A, 0x07); wr(0x5000B, 0x0F);
    wr(0x1000D, 0x02);              // drive the clocks

    wr(0xB0000, classH);
    wr(0x10010, 0x99); wr(0x80032, 0x20);           // pop-free power-up
    pdn &= ~0x40; wr(0x20000, pdn);
    pdn &= ~0x10; wr(0x20000, pdn);
    delay(12);
    wr(0x80032, 0x00); wr(0x10010, 0x00);
    rd(0xF0000); rd(0xF0001);
    running = true;
    return !err;
  }

  void stop() {
    Guard g(lock);
    if (!running) return;
    rd(0xF0000);
    pdn |= 0x10; wr(0x20000, pdn);
    waitFor(0x01, 0, 200);
    pdn |= 0x40; wr(0x20000, pdn);
    wr(0x1000D, 0x03);
    running = false;
  }

  void volume(int halfDb) { wr(0x90002, (uint8_t)constrain(-halfDb, 0, 254)); }  // 0 = full scale
  void mute(bool on)      { wr(0x90003, on ? 0xEF : 0xEC); }

  uint8_t rd(uint32_t reg) {
    Guard g(lock);
    addr(reg);
    if (wire->endTransmission()) { err = true; return 0; }
    if (wire->requestFrom(ADDR, 1) != 1) { err = true; return 0; }
    return wire->read();
  }
  void wr(uint32_t reg, uint8_t v) {
    Guard g(lock);
    addr(reg);
    wire->write(v);
    if (wire->endTransmission()) err = true;
    sent[reg] = v;
  }
  // Reads back every register written so far. Returns the number of differences.
  int verify() {
    Guard g(lock);
    int bad = 0;
    for (auto &e : sent) {
      if (e.first == 0x10010 || e.first == 0x80032) continue;   // undocumented pop-free registers
      uint8_t v = rd(e.first);
      if (v != e.second) { bad++; Serial.printf("  reg 0x%05lX: wrote 0x%02X, reads 0x%02X\n", (unsigned long)e.first, e.second, v); }
    }
    Serial.printf("DAC registers: %d checked, %d different\n", (int)sent.size() - 2, bad);
    return bad;
  }
  uint8_t classH = 0x1C;                     // 0x1C follow signal, 0x04 always +-2.6 V, 0x08 always +-1.8 V
  volatile bool err = false;

private:
  static constexpr uint8_t ADDR = 0x30;
  struct Guard {
    SemaphoreHandle_t s;
    Guard(SemaphoreHandle_t m) : s(m) { xSemaphoreTakeRecursive(s, portMAX_DELAY); }
    ~Guard() { xSemaphoreGiveRecursive(s); }
  };
  void addr(uint32_t r) {
    wire->beginTransmission(ADDR);
    wire->write(r >> 16); wire->write(r >> 8); wire->write(r); wire->write(0);
  }
  bool waitFor(uint8_t good, uint8_t bad, uint32_t ms) {
    for (uint32_t t = millis(); millis() - t < ms; delay(1)) {
      uint8_t s = rd(0xF0000);
      if (s & good) return true;
      if (s & bad) return false;
    }
    return false;
  }
  std::map<uint32_t, uint8_t> sent;
  TwoWire *wire = nullptr;
  SemaphoreHandle_t lock = nullptr;
  uint8_t pdn = 0xFE;
  bool running = false;
};
