#ifndef GB_AUDIO_H
#define GB_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

uint8_t audio_read(uint_fast32_t addr);
void audio_write(uint_fast32_t addr, uint8_t value);

bool gb_audio_init(void);
void gb_audio_begin_frame(void);
bool gb_audio_submit_frame(void);
void gb_audio_get_stats(uint32_t *underruns, uint32_t *buffer_drops,
                        uint32_t *apu_event_drops);
bool gb_audio_set_volume(uint8_t volume_percent);
bool gb_audio_play_sine_test(uint32_t frequency_hz, uint32_t duration_ms);

#endif
