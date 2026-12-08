// arduino_fake.cpp - host implementations of the Arduino, ArduinoBLE and console.h fakes.
//
// BLECharacteristic::writeValue follows ArduinoBLE 1.4.1's BLELocalCharacteristic:
// the value is stored (truncated to valueSize); a notification goes out only if the
// characteristic has BLENotify, a central has subscribed and a peer is connected.
// Return value: bytes notified, 0 if subscribed but nothing could be sent, the stored
// length if nobody is subscribed.
#include "Arduino.h"
#include "ArduinoBLE.h"
#include "arduino_fake.h"
#include "console.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace fake {
uint32_t millis_now = 0;
std::vector<PinWrite> &pin_writes() { static std::vector<PinWrite> v; return v; }
std::vector<PinModeCall> &pin_modes() { static std::vector<PinModeCall> v; return v; }
Ble &ble() { static Ble b; return b; }
std::vector<std::string> &console_printf_lines() { static std::vector<std::string> v; return v; }
std::vector<std::string> &console_writes() { static std::vector<std::string> v; return v; }
bool console_listening = true;
std::string serial_input;
}  // namespace fake

// ---- Arduino
void pinMode(int pin, int mode) { fake::pin_modes().push_back({pin, mode}); }
void digitalWrite(int pin, int value) { fake::pin_writes().push_back({pin, value, fake::millis_now}); }
unsigned long millis(void) { return fake::millis_now; }
FakeSerial Serial;
int FakeSerial::available() { return (int)fake::serial_input.size(); }
int FakeSerial::read()
{
    if (fake::serial_input.empty()) return -1;
    int c = (unsigned char)fake::serial_input[0];
    fake::serial_input.erase(0, 1);
    return c;
}

// ---- ArduinoBLE
static BLELocalDevice s_ble_device;
BLELocalDevice &BLE = s_ble_device;

BLECharacteristic::BLECharacteristic(const char *uuid, uint16_t permissions, int valueSize, bool fixedLength)
    : uuid_(uuid), props_(permissions), valueSize_(valueSize), fixedLength_(fixedLength)
{
    fake::ble().characteristics.push_back(this);
}

int BLECharacteristic::writeValue(const uint8_t value[], int length, bool)
{
    fake::Ble &b = fake::ble();
    int stored = length < valueSize_ ? length : valueSize_;
    if (stored < 0) stored = 0;
    std::string v(reinterpret_cast<const char *>(value), (size_t)stored);
    if (b.live_uuid == uuid_) {
        b.live_value = v;
        const bool live_notify = (props_ & BLENotify) && b.live_subscribed;
        if (live_notify && b.connected && b.hci_buffers > 0 && b.hci_in_flight >= b.hci_buffers) b.writes_while_full++;
        const bool live_delivered = live_notify && b.connected;
        b.live_writes.push_back({std::string(reinterpret_cast<const char *>(value), (size_t)(length > 0 ? length : 0)),
                                 length, live_delivered && !b.notify_fails, fake::millis_now,
                                 fake::console_printf_lines().size()});
        b.calls.push_back("writeValue(live)");
        if (live_notify) return live_delivered && !b.notify_fails ? stored : 0;
        return stored;
    }
    b.value = v;
    bool notify = (props_ & BLENotify) && b.subscribed;
    if (notify && b.connected && b.hci_buffers > 0 && b.hci_in_flight >= b.hci_buffers) b.writes_while_full++;
    bool delivered = notify && b.connected;
    b.writes.push_back({std::string(reinterpret_cast<const char *>(value), (size_t)(length > 0 ? length : 0)),
                        length, delivered && !b.notify_fails, fake::millis_now,
                        fake::console_printf_lines().size()});
    b.calls.push_back("writeValue");
    if (notify) return delivered && !b.notify_fails ? stored : 0;
    return stored;
}

bool BLECharacteristic::written()
{
    fake::Ble &b = fake::ble();
    if (b.command_uuid != uuid_ || !b.command_written) return false;
    b.command_written = false;
    b.command_reads++;
    return true;
}
const uint8_t *BLECharacteristic::value() const
{
    fake::Ble &b = fake::ble();
    return reinterpret_cast<const uint8_t *>(b.command_uuid == uuid_ ? b.command_value.data() : b.value.data());
}
int BLECharacteristic::valueLength() const
{
    fake::Ble &b = fake::ble();
    return (int)(b.command_uuid == uuid_ ? b.command_value.size() : b.value.size());
}

bool BLECharacteristic::subscribed()
{
    return fake::ble().live_uuid == uuid_ ? fake::ble().live_subscribed : fake::ble().subscribed;
}

BLEService::BLEService(const char *uuid) : uuid_(uuid) { fake::ble().service_uuids.push_back(uuid); }

void BLEService::addCharacteristic(BLECharacteristic &c)
{
    fake::ble().attached.push_back({uuid_, c.uuid_});
    fake::ble().calls.push_back("addCharacteristic");
}

int BLELocalDevice::begin() { fake::ble().begin_calls++; fake::ble().calls.push_back("begin"); return fake::ble().begin_result; }
void BLELocalDevice::poll() { fake::ble().poll_calls++; }
void BLELocalDevice::poll(unsigned long) { fake::ble().poll_calls++; }
bool BLELocalDevice::connected() const { return fake::ble().connected; }
bool BLELocalDevice::setLocalName(const char *n) { fake::ble().local_name = n; fake::ble().calls.push_back("setLocalName"); return true; }
void BLELocalDevice::setDeviceName(const char *n) { fake::ble().device_name = n; fake::ble().calls.push_back("setDeviceName"); }
void BLELocalDevice::addService(BLEService &s) { fake::ble().services_added.push_back(&s); fake::ble().calls.push_back("addService"); }
int BLELocalDevice::advertise() { fake::ble().advertise_calls++; fake::ble().calls.push_back("advertise"); return fake::ble().advertise_result; }
int BLELocalDevice::disconnect()
{
    fake::ble().disconnect_calls++;
    fake::ble().calls.push_back("disconnect");
    if (fake::ble().disconnect_drops_link) fake::ble().connected = false;
    return 1;
}

// include/ble_hci_peek.h on top of the fake's HCI counters
uint8_t ble_hci_in_flight(void) { return (uint8_t)fake::ble().hci_in_flight; }
uint8_t ble_hci_buffers(void) { return (uint8_t)fake::ble().hci_buffers; }
void ble_hci_forget_in_flight(void) { fake::ble().hci_in_flight = 0; }
void ble_hci_set_in_flight(uint8_t n) { fake::ble().hci_in_flight = n; }

// ---- console.h
bool console_write(const char *buf, size_t len)
{
    fake::console_writes().push_back(std::string(buf, len));
    return fake::console_listening;
}

bool console_printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fake::console_printf_lines().push_back(buf);
    return fake::console_listening;
}
