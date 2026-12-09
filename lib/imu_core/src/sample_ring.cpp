// sample_ring.cpp - see sample_ring.h
#include "sample_ring.h"

void ring_init(SampleRing *r, ImuSample *storage, uint32_t capacity)
{
    r->slots = storage;
    r->capacity = capacity;
    r->head = 0;
    r->count = 0;
    r->total = 0;
}

void ring_push(SampleRing *r, const ImuSample *s)
{
    r->slots[r->head] = *s;
    r->head = (r->head + 1u) % r->capacity;
    if (r->count < r->capacity) r->count++;
    r->total++;
}

// Slot of the sample back positions behind head (1 = newest); needs 1 <= back <= capacity.
static uint32_t slot_back(const SampleRing *r, uint32_t back)
{
    return (r->head + r->capacity - back) % r->capacity;
}

uint32_t ring_copy_latest(const SampleRing *r, ImuSample *dst, uint32_t n)
{
    if (n > r->count) n = r->count;
    for (uint32_t i = 0; i < n; i++) {
        dst[i] = r->slots[slot_back(r, n - i)];
    }
    return n;
}

uint32_t ring_copy_from(const SampleRing *r, uint32_t first, ImuSample *dst, uint32_t max,
                        uint32_t *actual_first)
{
    *actual_first = first;
    // first not stored yet (signed difference: wrap-safe)
    if ((int32_t)(first - r->total) >= 0) return 0;

    uint32_t behind = r->total - first;
    if (behind > r->count) {                      // older than anything still stored
        behind = r->count;
        *actual_first = r->total - r->count;
    }
    uint32_t n = behind < max ? behind : max;
    for (uint32_t i = 0; i < n; i++) {
        dst[i] = r->slots[slot_back(r, behind - i)];
    }
    return n;
}

bool ring_oldest_newest(const SampleRing *r, ImuSample *oldest, ImuSample *newest)
{
    if (r->count == 0) return false;
    *oldest = r->slots[slot_back(r, r->count)];
    *newest = r->slots[slot_back(r, 1)];
    return true;
}
