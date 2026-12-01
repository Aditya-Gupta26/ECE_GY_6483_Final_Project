// sample_ring.h - the rolling window: a ring buffer of ImuSample.
//
// Fixed size, no malloc (Recitation 2: "ring buffers ... communication between tasks
// without dynamic allocation"). A new sample overwrites the oldest one once full.
//
// NOT thread-safe by itself: imu_acquisition.cpp wraps every call in a Mutex
// (Lecture 11). Pure C++14, no Mbed: also compiled into the host unit tests.
#pragma once
#include <stdint.h>
#include "imu_sample.h"

typedef struct {
    ImuSample *slots;     // storage supplied by the caller (a static array)
    uint32_t   capacity;  // number of slots
    uint32_t   head;      // slot the next sample goes into
    uint32_t   count;     // slots holding real data (grows to capacity, then stays there)
    uint32_t   total;     // samples ever pushed; sample k (k = 0, 1, 2, ...) is "global index k"
} SampleRing;

// Prepare an empty ring that uses `storage` (capacity must be >= 1).
void ring_init(SampleRing *r, ImuSample *storage, uint32_t capacity);

// Store one sample, overwriting the oldest one if the ring is full.
void ring_push(SampleRing *r, const ImuSample *s);

// Copy the newest n samples into dst, oldest first. Returns how many were copied
// (fewer than n if the ring doesn't hold that many yet). This is what B's detector uses.
uint32_t ring_copy_latest(const SampleRing *r, ImuSample *dst, uint32_t n);

// Copy up to `max` samples starting at global index `first`, oldest first. For readers
// that must see every sample exactly once (the recorder):
//   - if `first` is older than anything still stored, copying starts at the oldest
//     stored sample instead; *actual_first tells the caller where it really started,
//     so (*actual_first - first) samples were skipped;
//   - if `first` is not stored yet (it is the next sample or later), 0 is returned.
// Indices are compared with wrap-safe unsigned arithmetic.
uint32_t ring_copy_from(const SampleRing *r, uint32_t first, ImuSample *dst, uint32_t max,
                        uint32_t *actual_first);

// The oldest and newest stored samples. Returns false if the ring is empty.
bool ring_oldest_newest(const SampleRing *r, ImuSample *oldest, ImuSample *newest);
