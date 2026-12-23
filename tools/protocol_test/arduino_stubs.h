/* Host stubs: the slice of the Arduino core that FlipperScreenLink and
 * FlipperMirrorWire use, so both can be compiled and exercised on a PC. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <vector>

extern std::vector<uint8_t> g_wire;  // what the module "sends" to the Flipper
extern uint32_t g_millis;

static inline uint32_t millis() { return g_millis; }
static inline void yield() {}
static inline void delay(uint32_t ms) { g_millis += ms; }

class Print {
  public:
    virtual ~Print() {}
    virtual size_t write(uint8_t value) = 0;
    virtual size_t write(const uint8_t* buffer, size_t size) {
        for(size_t i = 0; i < size; i++) write(buffer[i]);
        return size;
    }
};

class Stream : public Print {
  public:
    virtual int available() { return 0; }
    virtual int read() { return -1; }
    virtual int peek() { return -1; }
    virtual void flush() {}
};

/* Stands in for Serial: everything written lands in g_wire. */
class SerialStub : public Stream {
  public:
    size_t write(uint8_t value) override {
        g_wire.push_back(value);
        return 1;
    }
    size_t write(const uint8_t* buffer, size_t size) override {
        for(size_t i = 0; i < size; i++) g_wire.push_back(buffer[i]);
        return size;
    }
    void begin(uint32_t baud) { (void)baud; }
};

extern SerialStub Serial;
