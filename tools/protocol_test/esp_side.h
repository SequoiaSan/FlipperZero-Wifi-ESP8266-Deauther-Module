// Minimal stand-ins for the Arduino/OLEDDisplay pieces FlipperZeroSerial.h uses,
// so the real encoder can run on the host.
#include <stdint.h>
#include <string.h>
#include <vector>
#define UINT8_MAX_ 255
static std::vector<uint8_t> g_wire;
static uint32_t g_millis = 0;
static inline uint32_t millis() { return g_millis; }
static inline void yield() {}
struct SerialMock {
  void write(const uint8_t* d, size_t n) { for(size_t i = 0; i < n; i++) g_wire.push_back(d[i]); }
};
static SerialMock Serial;
enum OLEDDISPLAY_GEOMETRY { GEOMETRY_128_64 };
#define OLEDDISPLAY_DOUBLE_BUFFER
class OLEDDisplay {
 public:
  uint8_t buffer[1024];
  uint8_t buffer_back[1024];
  uint16_t displayWidth = 128, displayHeight = 64;
  void setGeometry(OLEDDISPLAY_GEOMETRY) { memset(buffer,0,sizeof buffer); memset(buffer_back,0,sizeof buffer_back); }
};
