// sample_ring.h - the rolling window: a fixed-size ring buffer of ImuSample, no malloc
// (Recitation 2). Not thread-safe: imu_acquisition.cpp wraps every call in a Mutex (Lecture 11).
#pragma once
#include <stdint.h>
#include "imu_sample.h"

typedef struct {
    ImuSample *slots;
    uint32_t   capacity;
    uint32_t   head;      // slot the next sample goes into
    uint32_t   count;     // slots holding data (up to capacity)
    uint32_t   total;     // samples ever pushed; sample k has global index k
} SampleRing;

// Empty ring over storage (capacity >= 1).
void ring_init(SampleRing *r, ImuSample *storage, uint32_t capacity);

// Overwrites the oldest sample when full.
void ring_push(SampleRing *r, const ImuSample *s);

// Copy the newest n samples into dst, oldest first; returns how many.
uint32_t ring_copy_latest(const SampleRing *r, ImuSample *dst, uint32_t n);

// Copy up to max samples from global index first, oldest first. If first is no longer stored,
// starts at the oldest (*actual_first says where); 0 if first is not stored yet. Wrap-safe.
uint32_t ring_copy_from(const SampleRing *r, uint32_t first, ImuSample *dst, uint32_t max,
                        uint32_t *actual_first);

// False if the ring is empty.
bool ring_oldest_newest(const SampleRing *r, ImuSample *oldest, ImuSample *newest);
