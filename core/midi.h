/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_MIDI_H
#define STREAM_MIDI_H
#include <stdint.h>
/* Event 1..6 = note on 36..41, 9..14 = off; 127 = all sound off. */
#define MIDI_PANIC 127u
#define MIDI_CC_FLAG (1u<<18)
#define MIDI_CC(ch,cc,val) (MIDI_CC_FLAG|((ch)<<14)|((cc)<<7)|(val))
typedef struct {uint8_t status,first,got;} stream_midi;
unsigned midi_byte(stream_midi *p,uint8_t b);
/* v0.6 event: 3-bit type, 4-bit channel, 7-bit note; 0 = none. */
unsigned midi_pitched_byte(stream_midi *p,uint8_t b);
#endif
