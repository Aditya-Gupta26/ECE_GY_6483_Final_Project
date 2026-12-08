// ArduinoBLE.h (host fake) - the subset of ArduinoBLE 1.4.1 used by src/Alerts.cpp.
// Signatures and property values copied from the library's public headers
// (BLEProperty.h, BLECharacteristic.h, BLEService.h, local/BLELocalDevice.h).
// Behaviour is scripted / recorded through arduino_fake.h.
#pragma once
#include <stdint.h>

enum BLEProperty {
    BLEBroadcast = 0x01,
    BLERead = 0x02,
    BLEWriteWithoutResponse = 0x04,
    BLEWrite = 0x08,
    BLENotify = 0x10,
    BLEIndicate = 0x20,
};

class BLECharacteristic {
public:
    BLECharacteristic(const char *uuid, uint16_t permissions, int valueSize, bool fixedLength = false);
    int writeValue(const uint8_t value[], int length, bool withResponse = true);
    bool subscribed();
    bool written();                  // a central wrote a value since the last call
    const uint8_t *value() const;
    int valueLength() const;
    const char *uuid_;
    uint16_t props_;
    int valueSize_;
    bool fixedLength_;
};

class BLEService {
public:
    BLEService(const char *uuid);
    void addCharacteristic(BLECharacteristic &characteristic);
    const char *uuid_;
};

class BLELocalDevice {
public:
    int begin();
    void poll();
    void poll(unsigned long timeout);
    bool connected() const;
    bool setLocalName(const char *localName);
    void setDeviceName(const char *deviceName);
    void addService(BLEService &service);
    int advertise();
    int disconnect();
};

extern BLELocalDevice &BLE;
