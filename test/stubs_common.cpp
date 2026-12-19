/**
 * Common stub globals for native unit testing.
 */
#include "Arduino.h"
#include "Wire.h"
#include "LittleFS.h"
#include "WiFi.h"
#include "modules.h"
#include "api_utils.h"
#include <Update.h>

ApiServer server(HTTP_PORT);
UpdateStub Update;

SerialStub Serial;
EspStub ESP;
TwoWire Wire;
LittleFSClass LittleFS;
WiFiClass WiFi;

void stub_resetModuleReadings() {
  Wire.stub_reset();
  Modules.begin();
}

void stub_setModuleReading(const char* uid, float value) {
  uint8_t addr = Modules.addrForUid(uid);
  if (!addr) {
    addr = I2C_ADDR_MIN + Modules.registeredCount();
    Descriptor d = {};
    memcpy(d.magic, MODULE_MAGIC, sizeof(d.magic));
    strlcpy(d.uid, uid, sizeof(d.uid));
    Wire.stub_setResponse(addr, CMD_GET_DESCRIPTOR, (uint8_t*)&d, sizeof(d));
    Modules.scanModules();
    Modules.registerModule(uid);
  }
  SensorResponse reading = {0, value};
  Wire.stub_setResponse(addr, CMD_GET_READING, (uint8_t*)&reading, sizeof(reading));
}
