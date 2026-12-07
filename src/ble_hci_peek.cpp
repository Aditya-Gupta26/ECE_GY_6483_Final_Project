// ble_hci_peek.cpp - see ble_hci_peek.h.
#if defined(SYNAPSENSE_BLE)
#include <ArduinoBLE.h>
#include "utility/HCI.h"
#include "ble_hci_peek.h"

// HCIClass keeps the count (_pendingPkt) and the buffer total (_maxPkt) private, with
// no accessor. An explicit template instantiation may name private members
// (C++14 [temp.explicit]/12), which gives a member pointer to each without editing the
// downloaded library. Both are uint8_t members of the single HCI object.
namespace {
template <typename Tag, typename Tag::type Member>
struct Grant {
    friend typename Tag::type member(Tag) { return Member; }
};
struct InFlight { typedef uint8_t HCIClass::*type; friend type member(InFlight); };
struct Buffers { typedef uint8_t HCIClass::*type; friend type member(Buffers); };
template struct Grant<InFlight, &HCIClass::_pendingPkt>;
template struct Grant<Buffers, &HCIClass::_maxPkt>;
}  // namespace

uint8_t ble_hci_in_flight(void) { return HCI.*member(InFlight()); }
uint8_t ble_hci_buffers(void) { return HCI.*member(Buffers()); }
void ble_hci_forget_in_flight(void) { HCI.*member(InFlight()) = 0; }
void ble_hci_set_in_flight(uint8_t n) { HCI.*member(InFlight()) = n; }
#endif
