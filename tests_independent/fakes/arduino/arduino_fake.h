// Control and inspection API for the Arduino, ArduinoBLE and console.h fakes.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

class BLECharacteristic;
class BLEService;

namespace fake {

extern uint32_t millis_now;
struct PinWrite { int pin; int value; uint32_t t_ms; };
struct PinModeCall { int pin; int mode; };
std::vector<PinWrite> &pin_writes();
std::vector<PinModeCall> &pin_modes();

struct BleWrite {
    std::string value;
    int length;
    bool delivered;        // a notification really went out
    uint32_t t_ms;
    size_t console_lines;  // console_printf lines before this write
};
struct Ble {
    // scripted behaviour
    int begin_result = 1;
    int advertise_result = 1;
    bool connected = false;
    bool subscribed = false;
    bool notify_fails = false;     // a delivered notification returns 0 (e.g. no buffer)
    // HCI flow control (include/ble_hci_peek.h): writes_while_full counts writes with every buffer busy.
    int hci_in_flight = 0;
    int hci_buffers = 4;
    long writes_while_full = 0;
    bool disconnect_drops_link = true;   // BLE.disconnect() makes connected() false
    // recorded
    long begin_calls = 0, advertise_calls = 0, poll_calls = 0, disconnect_calls = 0;
    std::string device_name, local_name;
    std::vector<std::string> calls;
    std::vector<BLEService *> services_added;
    std::vector<BLECharacteristic *> characteristics;
    std::vector<std::string> service_uuids;
    std::vector<std::pair<std::string, std::string>> attached;   // (service uuid, characteristic uuid)
    std::vector<BleWrite> writes;
    std::string value;             // what a GATT read returns
    // The live-values characteristic, recorded apart from the alert one.
    std::string live_uuid = "c6b1d0e3-3c2a-4b7f-92bc-4a5f35d60a11";
    bool live_subscribed = false;
    std::vector<BleWrite> live_writes;
    std::string live_value;
    // Command characteristic: a test sets command_value and command_written as the phone would.
    std::string command_uuid = "c6b1d0e2-3c2a-4b7f-92bc-4a5f35d60a11";
    std::string command_value;
    bool command_written = false;
    long command_reads = 0;
};
Ble &ble();

// console.h
std::vector<std::string> &console_printf_lines();
std::vector<std::string> &console_writes();
extern bool console_listening;                      // return value of console_* calls

// Serial (C smoke build only)
extern std::string serial_input;

}  // namespace fake
