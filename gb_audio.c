#include "gb_audio.h"

#include "gb_audio_i2s.pio.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/platform.h"
#include <string.h>

#define I2S_DATA_PIN 28
#define I2S_BCLK_PIN 26
#define I2S_LRCLK_PIN 27
#define I2S_SAMPLE_RATE 32768u
#define GB_CPU_CLOCK_HZ 4194304u
#define GB_FRAME_CYCLES 70224u
#define GB_FRAME_SEQUENCER_SAMPLE_PERIOD 64u
#define AUDIO_BUFFER_COUNT 4u
#define AUDIO_BUFFER_FRAMES 600u
#define AUDIO_UNDERRUN_FRAMES 32u
#define AUDIO_APU_EVENT_CAPACITY 512u
/* The TFT driver owns DMA IRQ0; keep I2S on a separate DMA interrupt line. */
#define AUDIO_DMA_IRQ_INDEX 1u
#define AUDIO_DMA_IRQ (DMA_IRQ_0 + AUDIO_DMA_IRQ_INDEX)
#define AUDIO_PIO pio1
#define AUDIO_PIO_SM 0u

enum audio_buffer_state {
    AUDIO_BUFFER_FREE,
    AUDIO_BUFFER_FILLING,
    AUDIO_BUFFER_READY,
    AUDIO_BUFFER_PLAYING
};

struct audio_apu_state {
    uint8_t registers[0x30];
    uint8_t powered;
    uint8_t active_channels;
    uint16_t channel_lengths[4];
    uint8_t envelope_volumes[4];
    uint8_t envelope_periods[4];
    uint8_t envelope_ticks[4];
    uint8_t envelope_increases[4];
    uint16_t sweep_frequency;
    uint8_t sweep_period;
    uint8_t sweep_timer;
    uint8_t sweep_shift;
    uint8_t sweep_negate;
    uint8_t sweep_enabled;
    uint8_t frame_sequencer_step;
    uint8_t frame_sequencer_sample_count;
    uint64_t channel_phases[4];
    uint64_t channel_phase_increments[4];
    uint16_t noise_lfsr;
    int32_t dc_input[2];
    int32_t dc_output[2];
};

struct audio_apu_event {
    uint32_t timestamp_us;
    uint8_t register_index;
    uint8_t value;
};

static uint32_t audio_buffers[AUDIO_BUFFER_COUNT][AUDIO_BUFFER_FRAMES];
static uint32_t silence_buffer[AUDIO_BUFFER_FRAMES];
static volatile uint8_t buffer_states[AUDIO_BUFFER_COUNT];
static uint16_t buffer_frame_counts[AUDIO_BUFFER_COUNT];
static int8_t playing_buffer = -1;
static int8_t building_buffer = -1;
static uint16_t building_frames;
static uint8_t next_buffer_to_scan;
static uint8_t startup_silence_blocks;
static int audio_dma_channel = -1;
static dma_channel_config audio_dma_config;
static uint64_t sample_fraction;
static bool audio_initialized;
static volatile uint32_t audio_underruns;
static volatile uint32_t audio_buffer_drops;
static volatile uint32_t audio_apu_event_drops;
static volatile bool audio_stream_active;
static bool audio_drop_latched;
static uint8_t output_volume_percent = 100;

static uint8_t apu_registers[0x30];
static uint8_t apu_powered;
static uint8_t apu_active_channels;
static uint16_t channel_lengths[4];
static uint8_t envelope_volumes[4];
static uint8_t envelope_periods[4];
static uint8_t envelope_ticks[4];
static uint8_t envelope_increases[4];
static uint16_t sweep_frequency;
static uint8_t sweep_period;
static uint8_t sweep_timer;
static uint8_t sweep_shift;
static uint8_t sweep_negate;
static uint8_t sweep_enabled;
static uint8_t frame_sequencer_step;
static uint8_t frame_sequencer_sample_count;
static uint64_t channel_phases[4];
static uint64_t channel_phase_increments[4];
static uint16_t noise_lfsr = 0x7fff;
static int32_t dc_input[2];
static int32_t dc_output[2];
static struct audio_apu_state frame_start_apu_state;
static struct audio_apu_event apu_events[AUDIO_APU_EVENT_CAPACITY];
static uint16_t apu_event_count;
static uint32_t frame_start_timestamp_us;
static bool apu_frame_recording;
static bool apu_event_overflow;
static const int16_t sine_table[64] = {
    0, 2941, 5853, 8709, 11481, 14142, 16667, 19032,
    21213, 23190, 24944, 26458, 27716, 28708, 29424, 29856,
    30000, 29856, 29424, 28708, 27716, 26458, 24944, 23190,
    21213, 19032, 16667, 14142, 11481, 8709, 5853, 2941,
    0, -2941, -5853, -8709, -11481, -14142, -16667, -19032,
    -21213, -23190, -24944, -26458, -27716, -28708, -29424, -29856,
    -30000, -29856, -29424, -28708, -27716, -26458, -24944, -23190,
    -21213, -19032, -16667, -14142, -11481, -8709, -5853, -2941
};

static void audio_dma_irq_handler(void);

static uint16_t square_frequency(uint8_t low_reg, uint8_t high_reg)
{
    uint16_t frequency = (uint16_t)apu_registers[low_reg] |
                         ((uint16_t)(apu_registers[high_reg] & 7u) << 8);
    return frequency;
}

static void save_apu_state(struct audio_apu_state *state)
{
    memcpy(state->registers, apu_registers, sizeof(apu_registers));
    state->powered = apu_powered;
    state->active_channels = apu_active_channels;
    memcpy(state->channel_lengths, channel_lengths, sizeof(channel_lengths));
    memcpy(state->envelope_volumes, envelope_volumes, sizeof(envelope_volumes));
    memcpy(state->envelope_periods, envelope_periods, sizeof(envelope_periods));
    memcpy(state->envelope_ticks, envelope_ticks, sizeof(envelope_ticks));
    memcpy(state->envelope_increases, envelope_increases,
           sizeof(envelope_increases));
    state->sweep_frequency = sweep_frequency;
    state->sweep_period = sweep_period;
    state->sweep_timer = sweep_timer;
    state->sweep_shift = sweep_shift;
    state->sweep_negate = sweep_negate;
    state->sweep_enabled = sweep_enabled;
    state->frame_sequencer_step = frame_sequencer_step;
    state->frame_sequencer_sample_count = frame_sequencer_sample_count;
    memcpy(state->channel_phases, channel_phases, sizeof(channel_phases));
    memcpy(state->channel_phase_increments, channel_phase_increments,
           sizeof(channel_phase_increments));
    state->noise_lfsr = noise_lfsr;
    memcpy(state->dc_input, dc_input, sizeof(dc_input));
    memcpy(state->dc_output, dc_output, sizeof(dc_output));
}

static void restore_apu_state(const struct audio_apu_state *state)
{
    memcpy(apu_registers, state->registers, sizeof(apu_registers));
    apu_powered = state->powered;
    apu_active_channels = state->active_channels;
    memcpy(channel_lengths, state->channel_lengths, sizeof(channel_lengths));
    memcpy(envelope_volumes, state->envelope_volumes, sizeof(envelope_volumes));
    memcpy(envelope_periods, state->envelope_periods, sizeof(envelope_periods));
    memcpy(envelope_ticks, state->envelope_ticks, sizeof(envelope_ticks));
    memcpy(envelope_increases, state->envelope_increases,
           sizeof(envelope_increases));
    sweep_frequency = state->sweep_frequency;
    sweep_period = state->sweep_period;
    sweep_timer = state->sweep_timer;
    sweep_shift = state->sweep_shift;
    sweep_negate = state->sweep_negate;
    sweep_enabled = state->sweep_enabled;
    frame_sequencer_step = state->frame_sequencer_step;
    frame_sequencer_sample_count = state->frame_sequencer_sample_count;
    memcpy(channel_phases, state->channel_phases, sizeof(channel_phases));
    memcpy(channel_phase_increments, state->channel_phase_increments,
           sizeof(channel_phase_increments));
    noise_lfsr = state->noise_lfsr;
    memcpy(dc_input, state->dc_input, sizeof(dc_input));
    memcpy(dc_output, state->dc_output, sizeof(dc_output));
}

static void record_apu_event(uint_fast32_t addr, uint8_t value)
{
    if (!apu_frame_recording) {
        return;
    }
    if (apu_event_count == AUDIO_APU_EVENT_CAPACITY) {
        apu_event_overflow = true;
        ++audio_apu_event_drops;
        return;
    }
    apu_events[apu_event_count].timestamp_us = time_us_32();
    apu_events[apu_event_count].register_index = (uint8_t)(addr - 0xff10u);
    apu_events[apu_event_count].value = value;
    ++apu_event_count;
}

static int32_t poly_blep_q15(uint32_t phase, uint32_t phase_increment);

static void update_channel_frequency(uint8_t channel)
{
    uint16_t frequency;

    switch (channel) {
    case 0:
        frequency = square_frequency(3, 4);
        channel_phase_increments[channel] =
            ((uint64_t)131072u << 32) /
            ((uint64_t)I2S_SAMPLE_RATE * (2048u - frequency));
        break;
    case 1:
        frequency = square_frequency(8, 9);
        channel_phase_increments[channel] =
            ((uint64_t)131072u << 32) /
            ((uint64_t)I2S_SAMPLE_RATE * (2048u - frequency));
        break;
    case 2:
        frequency = square_frequency(13, 14);
        channel_phase_increments[channel] =
            ((uint64_t)65536u << 32) /
            ((uint64_t)I2S_SAMPLE_RATE * (2048u - frequency));
        break;
    default: {
        static const uint8_t noise_divisors[8] = { 8, 16, 32, 48, 64, 80, 96, 112 };
        uint8_t polynomial = apu_registers[0x12];
        uint32_t divisor = noise_divisors[polynomial & 7u];
        uint8_t shift = polynomial >> 4;
        uint64_t denominator = (uint64_t)divisor << shift;
        channel_phase_increments[channel] =
            ((uint64_t)524288u << 32) / ((uint64_t)I2S_SAMPLE_RATE * denominator);
        return;
    }
    }
}

static void set_channel_active(uint8_t channel, bool active)
{
    if (active) {
        apu_active_channels |= (uint8_t)(1u << channel);
    } else {
        apu_active_channels &= (uint8_t)~(1u << channel);
    }
}

static bool channel_dac_enabled(uint8_t channel)
{
    static const uint8_t dac_registers[4] = { 2, 7, 10, 17 };

    if (channel == 2) {
        return (apu_registers[dac_registers[channel]] & 0x80u) != 0;
    }
    return (apu_registers[dac_registers[channel]] & 0xf8u) != 0;
}

static void clock_length_counters(void)
{
    static const uint8_t control_registers[4] = { 4, 9, 14, 19 };

    for (uint8_t channel = 0; channel < 4; ++channel) {
        if ((apu_registers[control_registers[channel]] & 0x40u) &&
            channel_lengths[channel] > 0) {
            --channel_lengths[channel];
            if (channel_lengths[channel] == 0) {
                set_channel_active(channel, false);
            }
        }
    }
}

static void clock_envelopes(void)
{
    static const uint8_t channels[3] = { 0, 1, 3 };

    for (uint8_t i = 0; i < 3; ++i) {
        uint8_t channel = channels[i];
        uint8_t period = envelope_periods[channel];

        if (period != 0u && (apu_active_channels & (1u << channel)) &&
            ++envelope_ticks[channel] >= period) {
            envelope_ticks[channel] = 0;
            if (envelope_increases[channel] && envelope_volumes[channel] < 15u) {
                ++envelope_volumes[channel];
            } else if (!envelope_increases[channel] && envelope_volumes[channel] > 0u) {
                --envelope_volumes[channel];
            }
        }
    }
}

static bool calculate_sweep_frequency(uint16_t *frequency)
{
    uint16_t delta;
    uint32_t next_frequency;

    if (sweep_shift == 0u) {
        return false;
    }

    delta = (uint16_t)(sweep_frequency >> sweep_shift);
    if (sweep_negate) {
        next_frequency = sweep_frequency - delta;
    } else {
        next_frequency = sweep_frequency + delta;
    }
    if (next_frequency > 2047u) {
        return false;
    }
    *frequency = (uint16_t)next_frequency;
    return true;
}

static void clock_frequency_sweep(void)
{
    uint16_t next_frequency;

    if (!sweep_enabled || sweep_period == 0u) {
        return;
    }
    if (sweep_timer > 0u) {
        --sweep_timer;
    }
    if (sweep_timer > 0u) {
        return;
    }

    sweep_timer = sweep_period;
    if (sweep_shift == 0u) {
        return;
    }
    if (!calculate_sweep_frequency(&next_frequency)) {
        set_channel_active(0, false);
        return;
    }

    sweep_frequency = next_frequency;
    apu_registers[3] = (uint8_t)next_frequency;
    apu_registers[4] = (uint8_t)((apu_registers[4] & 0xf8u) |
                                 (next_frequency >> 8));
    update_channel_frequency(0);

    if (!calculate_sweep_frequency(&next_frequency)) {
        set_channel_active(0, false);
    }
}

static void clock_frame_sequencer(void)
{
    if ((frame_sequencer_step & 1u) == 0u) {
        clock_length_counters();
    }
    if (frame_sequencer_step == 2u || frame_sequencer_step == 6u) {
        clock_frequency_sweep();
    }
    if (frame_sequencer_step == 7u) {
        clock_envelopes();
    }
    frame_sequencer_step = (uint8_t)((frame_sequencer_step + 1u) & 7u);
}

static void advance_frame_sequencer_sample(void)
{
    if (!apu_powered) {
        return;
    }
    if (++frame_sequencer_sample_count >= GB_FRAME_SEQUENCER_SAMPLE_PERIOD) {
        frame_sequencer_sample_count = 0;
        clock_frame_sequencer();
    }
}

static void trigger_channel(uint8_t channel)
{
    static const uint8_t envelope_registers[4] = { 2, 7, 0, 17 };
    static const uint16_t max_lengths[4] = { 64u, 64u, 256u, 64u };
    uint8_t envelope;

    if (channel_lengths[channel] == 0) {
        channel_lengths[channel] = max_lengths[channel];
    }
    envelope = apu_registers[envelope_registers[channel]];
    envelope_volumes[channel] = channel == 2 ? 0u : (envelope >> 4);
    envelope_periods[channel] = channel == 2 ? 0u : (envelope & 7u);
    envelope_increases[channel] = (envelope >> 3) & 1u;
    envelope_ticks[channel] = 0;
    channel_phases[channel] = 0;
    if (channel == 0u) {
        uint8_t sweep = apu_registers[0];
        uint16_t next_frequency;

        sweep_frequency = square_frequency(3, 4);
        sweep_period = (sweep >> 4) & 7u;
        sweep_timer = sweep_period == 0u ? 8u : sweep_period;
        sweep_shift = sweep & 7u;
        sweep_negate = (sweep & 8u) != 0u;
        sweep_enabled = sweep_period != 0u || sweep_shift != 0u;
        if (sweep_shift != 0u &&
            !calculate_sweep_frequency(&next_frequency)) {
            set_channel_active(channel, false);
            return;
        }
    }
    if (channel == 3) {
        noise_lfsr = 0x7fff;
    }
    update_channel_frequency(channel);
    set_channel_active(channel, apu_powered && channel_dac_enabled(channel));
}

static void update_envelope_register(uint8_t channel, uint8_t value)
{
    if (apu_active_channels & (1u << channel)) {
        if (envelope_periods[channel] == 0u) {
            envelope_volumes[channel] += (value & 0x08u) ? 1u : 2u;
        } else {
            envelope_volumes[channel] = 16u - envelope_volumes[channel];
        }
        envelope_volumes[channel] &= 0x0fu;
    }
    envelope_periods[channel] = value & 7u;
}

static int32_t square_sample(uint8_t channel, uint8_t duty_reg)
{
    static const uint8_t duty_patterns[4] = { 0x10, 0x30, 0x3c, 0xcf };
    uint8_t duty = apu_registers[duty_reg] >> 6;
    uint8_t volume = envelope_volumes[channel];
    uint64_t phase_increment = channel_phase_increments[channel];
    uint32_t phase;
    int32_t sample;

    if (phase_increment >= (1ull << 31)) {
        channel_phases[channel] =
            (channel_phases[channel] + phase_increment) & 0xffffffffu;
        return 0;
    }

    phase = (uint32_t)(channel_phases[channel] + phase_increment);
    channel_phases[channel] = phase;
    sample = (duty_patterns[duty] & (1u << (phase >> 29))) ? 32767 : -32768;
    for (uint8_t step = 0; step < 8u; ++step) {
        uint8_t current = (duty_patterns[duty] >> step) & 1u;
        uint8_t previous =
            (duty_patterns[duty] >> ((step + 7u) & 7u)) & 1u;

        if (current != previous) {
            uint32_t edge_phase = (uint32_t)step << 29;
            int32_t correction = poly_blep_q15(
                phase - edge_phase, (uint32_t)phase_increment);
            sample += current ? correction : -correction;
        }
    }

    if (sample > 32767) {
        sample = 32767;
    } else if (sample < -32768) {
        sample = -32768;
    }
    return sample * volume * 1800 / (32768 * 15);
}

static int32_t poly_blep_q15(uint32_t phase, uint32_t phase_increment)
{
    uint32_t end_of_cycle = 0u - phase_increment;
    int32_t t;

    if (phase < phase_increment) {
        t = (int32_t)(((uint64_t)phase << 15) / phase_increment);
        return 2 * t - ((t * t) >> 15) - 32768;
    }
    if (phase > end_of_cycle) {
        int64_t distance = (int64_t)phase - (1ll << 32);
        t = (int32_t)((distance * 32768) / phase_increment);
        return ((t * t) >> 15) + 2 * t + 32768;
    }
    return 0;
}

static uint8_t wave_table_sample(uint8_t index)
{
    uint8_t packed = apu_registers[0x20u + (index >> 1)];
    return (index & 1u) ? (packed & 0x0fu) : (packed >> 4);
}

static int32_t wave_sample(void)
{
    uint8_t volume_code = (apu_registers[12] >> 5) & 3u;
    uint32_t phase;
    uint8_t index;
    uint8_t current_sample;
    uint8_t next_sample;
    uint32_t fraction;
    int32_t sample_q16;

    if (volume_code == 0u) {
        return 0;
    }
    phase = (uint32_t)(channel_phases[2] + channel_phase_increments[2]);
    channel_phases[2] = phase;
    index = (uint8_t)(phase >> 27);
    current_sample = wave_table_sample(index);
    next_sample = wave_table_sample((uint8_t)((index + 1u) & 0x1fu));
    fraction = (phase & 0x07ffffffu) >> 11;
    sample_q16 = ((int32_t)current_sample << 16) +
                 (((int32_t)next_sample - (int32_t)current_sample) *
                  (int32_t)fraction);
    sample_q16 -= 8 << 16;
    if (volume_code == 2u) {
        sample_q16 >>= 1;
    } else if (volume_code == 3u) {
        sample_q16 >>= 2;
    }
    return (int32_t)(((int64_t)sample_q16 * 1800) >> 16);
}

static int32_t noise_sample(void)
{
    uint8_t polynomial = apu_registers[0x12];
    uint8_t volume = envelope_volumes[3];
    uint64_t phase = channel_phases[3] + channel_phase_increments[3];

    while (phase >= (1ull << 32)) {
        uint16_t feedback = (noise_lfsr ^ (noise_lfsr >> 1)) & 1u;
        noise_lfsr = (uint16_t)((noise_lfsr >> 1) | (feedback << 14));
        if (polynomial & 8u) {
            noise_lfsr = (uint16_t)((noise_lfsr & ~(1u << 6)) | (feedback << 6));
        }
        phase -= (1ull << 32);
    }
    channel_phases[3] = phase;
    return ((noise_lfsr & 1u) ? -1 : 1) * (int32_t)volume * 1800 / 15;
}

static int16_t clamp_sample(int32_t sample)
{
    if (sample > 32767) {
        return 32767;
    }
    if (sample < -32768) {
        return -32768;
    }
    return (int16_t)sample;
}

static int32_t remove_dc_offset(uint8_t channel, int32_t input)
{
    int32_t output = input - dc_input[channel] +
                     (dc_output[channel] * 32604 >> 15);
    dc_input[channel] = input;
    dc_output[channel] = output;
    return output;
}

static uint32_t render_sample(void)
{
    int32_t channels[4] = { 0, 0, 0, 0 };
    int32_t left = 0;
    int32_t right = 0;
    uint8_t routing = apu_registers[21];
    uint8_t volume = apu_registers[20];

    if (apu_powered) {
        if (apu_active_channels & 1u) {
            channels[0] = square_sample(0, 1);
        }
        if (apu_active_channels & 2u) {
            channels[1] = square_sample(1, 6);
        }
        if (apu_active_channels & 4u) {
            channels[2] = wave_sample();
        }
        if (apu_active_channels & 8u) {
            channels[3] = noise_sample();
        }
        for (uint8_t channel = 0; channel < 4; ++channel) {
            if (routing & (1u << channel)) {
                right += channels[channel];
            }
            if (routing & (1u << (channel + 4u))) {
                left += channels[channel];
            }
        }
        left = left * (((volume >> 4) & 7u) + 1u) / 8;
        right = right * ((volume & 7u) + 1u) / 8;
    }

    left = left * output_volume_percent / 100;
    right = right * output_volume_percent / 100;
    left = remove_dc_offset(0, left);
    right = remove_dc_offset(1, right);
    return ((uint32_t)(uint16_t)clamp_sample(left) << 16) |
           (uint16_t)clamp_sample(right);
}

static int find_free_buffer(void)
{
    int selected = -1;
    uint32_t irq_state = save_and_disable_interrupts();

    for (uint8_t i = 0; i < AUDIO_BUFFER_COUNT; ++i) {
        uint8_t index = (uint8_t)((next_buffer_to_scan + i) % AUDIO_BUFFER_COUNT);
        if (buffer_states[index] == AUDIO_BUFFER_FREE) {
            buffer_states[index] = AUDIO_BUFFER_FILLING;
            next_buffer_to_scan = (uint8_t)((index + 1u) % AUDIO_BUFFER_COUNT);
            selected = index;
            break;
        }
    }

    restore_interrupts(irq_state);
    return selected;
}

static bool publish_building_buffer(void)
{
    uint32_t irq_state;
    uint8_t buffer;

    if (building_buffer < 0 || building_frames == 0) {
        return false;
    }

    buffer = (uint8_t)building_buffer;
    buffer_frame_counts[buffer] = building_frames;
    irq_state = save_and_disable_interrupts();
    __dmb();
    buffer_states[buffer] = AUDIO_BUFFER_READY;
    restore_interrupts(irq_state);
    building_buffer = -1;
    building_frames = 0;
    return true;
}

static void append_rendered_sample(void)
{
    if (building_buffer < 0) {
        building_buffer = (int8_t)find_free_buffer();
    }
    if (building_buffer < 0) {
        if (!audio_drop_latched) {
            ++audio_buffer_drops;
            audio_drop_latched = true;
        }
        (void)render_sample();
        advance_frame_sequencer_sample();
        return;
    }
    audio_buffers[(uint8_t)building_buffer][building_frames++] = render_sample();
    advance_frame_sequencer_sample();
    if (building_frames == AUDIO_BUFFER_FRAMES) {
        (void)publish_building_buffer();
    }
}

static void audio_dma_irq_handler(void)
{
    int next = -1;

    if (!dma_irqn_get_channel_status(AUDIO_DMA_IRQ_INDEX, (uint)audio_dma_channel)) {
        return;
    }
    dma_hw->irq_ctrl[AUDIO_DMA_IRQ_INDEX].ints = 1u << audio_dma_channel;

    if (playing_buffer >= 0) {
        buffer_states[(uint8_t)playing_buffer] = AUDIO_BUFFER_FREE;
        playing_buffer = -1;
    }
    if (startup_silence_blocks > 0) {
        --startup_silence_blocks;
        dma_channel_configure(
            (uint)audio_dma_channel, &audio_dma_config,
            &AUDIO_PIO->txf[AUDIO_PIO_SM], silence_buffer,
            AUDIO_BUFFER_FRAMES, true);
        return;
    }
    for (uint8_t i = 0; i < AUDIO_BUFFER_COUNT; ++i) {
        uint8_t index = (uint8_t)((next_buffer_to_scan + i) % AUDIO_BUFFER_COUNT);
        if (buffer_states[index] == AUDIO_BUFFER_READY) {
            buffer_states[index] = AUDIO_BUFFER_PLAYING;
            next_buffer_to_scan = (uint8_t)((index + 1u) % AUDIO_BUFFER_COUNT);
            next = index;
            break;
        }
    }
    if (next >= 0) {
        playing_buffer = (int8_t)next;
    } else if (audio_stream_active) {
        ++audio_underruns;
    }

    dma_channel_configure(
        (uint)audio_dma_channel,
        &audio_dma_config,
        &AUDIO_PIO->txf[AUDIO_PIO_SM],
        next >= 0 ? audio_buffers[next] : silence_buffer,
        next >= 0 ? buffer_frame_counts[next] : AUDIO_UNDERRUN_FRAMES,
        true);
}

bool gb_audio_init(void)
{
    uint offset;
    uint32_t divider;
    pio_sm_config sm_config;

    if (audio_initialized) {
        return true;
    }
    if (pio_sm_is_claimed(AUDIO_PIO, AUDIO_PIO_SM) ||
        !pio_can_add_program(AUDIO_PIO, &gb_audio_i2s_program)) {
        return false;
    }
    audio_dma_channel = dma_claim_unused_channel(false);
    if (audio_dma_channel < 0) {
        return false;
    }

    offset = pio_add_program(AUDIO_PIO, &gb_audio_i2s_program);
    pio_sm_claim(AUDIO_PIO, AUDIO_PIO_SM);
    gpio_set_function(I2S_DATA_PIN, GPIO_FUNC_PIO1);
    gpio_set_function(I2S_BCLK_PIN, GPIO_FUNC_PIO1);
    gpio_set_function(I2S_LRCLK_PIN, GPIO_FUNC_PIO1);

    sm_config = gb_audio_i2s_program_get_default_config(offset);
    sm_config_set_out_pins(&sm_config, I2S_DATA_PIN, 1);
    sm_config_set_sideset_pins(&sm_config, I2S_BCLK_PIN);
    sm_config_set_out_shift(&sm_config, false, true, 32);
    sm_config_set_fifo_join(&sm_config, PIO_FIFO_JOIN_TX);
    pio_sm_init(AUDIO_PIO, AUDIO_PIO_SM, offset, &sm_config);
    pio_sm_set_consecutive_pindirs(AUDIO_PIO, AUDIO_PIO_SM, I2S_DATA_PIN, 1, true);
    pio_sm_set_consecutive_pindirs(
        AUDIO_PIO, AUDIO_PIO_SM, I2S_BCLK_PIN,
        I2S_LRCLK_PIN - I2S_BCLK_PIN + 1u, true);
    pio_sm_set_pins(AUDIO_PIO, AUDIO_PIO_SM, 0);
    pio_sm_exec(AUDIO_PIO, AUDIO_PIO_SM, pio_encode_jmp(offset + 7u));

    divider = (clock_get_hz(clk_sys) * 4u) / I2S_SAMPLE_RATE;
    pio_sm_set_clkdiv_int_frac(AUDIO_PIO, AUDIO_PIO_SM,
                               (uint16_t)(divider >> 8), (uint8_t)divider);
    pio_sm_set_enabled(AUDIO_PIO, AUDIO_PIO_SM, true);

    audio_dma_config = dma_channel_get_default_config((uint)audio_dma_channel);
    channel_config_set_dreq(&audio_dma_config, DREQ_PIO1_TX0 + AUDIO_PIO_SM);
    channel_config_set_transfer_data_size(&audio_dma_config, DMA_SIZE_32);
    channel_config_set_read_increment(&audio_dma_config, true);
    channel_config_set_write_increment(&audio_dma_config, false);

    next_buffer_to_scan = 0;
    startup_silence_blocks = 1;

    irq_set_exclusive_handler(AUDIO_DMA_IRQ, audio_dma_irq_handler);
    irq_set_enabled(AUDIO_DMA_IRQ, true);
    dma_irqn_set_channel_enabled(AUDIO_DMA_IRQ_INDEX, (uint)audio_dma_channel, true);
    audio_initialized = true;
    dma_channel_configure((uint)audio_dma_channel, &audio_dma_config,
                          &AUDIO_PIO->txf[AUDIO_PIO_SM], silence_buffer,
                          AUDIO_BUFFER_FRAMES, true);
    return true;
}

void gb_audio_begin_frame(void)
{
    if (!audio_initialized) {
        return;
    }
    save_apu_state(&frame_start_apu_state);
    frame_start_timestamp_us = time_us_32();
    apu_event_count = 0;
    apu_event_overflow = false;
    apu_frame_recording = true;
}

bool gb_audio_submit_frame(void)
{
    uint16_t samples_to_render = 0;
    uint16_t rendered_samples = 0;
    uint32_t frame_end_timestamp_us;
    uint32_t frame_duration_us;
    bool queued;

    if (!audio_initialized) {
        return false;
    }
    audio_stream_active = true;
    sample_fraction += (uint64_t)GB_FRAME_CYCLES * I2S_SAMPLE_RATE;
    while (sample_fraction >= GB_CPU_CLOCK_HZ) {
        sample_fraction -= GB_CPU_CLOCK_HZ;
        ++samples_to_render;
    }

    frame_end_timestamp_us = time_us_32();
    frame_duration_us = frame_end_timestamp_us - frame_start_timestamp_us;
    if (apu_frame_recording && !apu_event_overflow) {
        apu_frame_recording = false;
        restore_apu_state(&frame_start_apu_state);
        for (uint16_t i = 0; i < apu_event_count; ++i) {
            uint32_t event_offset_us =
                apu_events[i].timestamp_us - frame_start_timestamp_us;
            uint16_t event_sample;

            if (event_offset_us > frame_duration_us) {
                event_offset_us = frame_duration_us;
            }
            if (frame_duration_us == 0) {
                event_sample = (uint16_t)(
                    ((uint32_t)(i + 1u) * samples_to_render) /
                    (apu_event_count + 1u));
            } else {
                event_sample = (uint16_t)(
                    ((uint64_t)event_offset_us * samples_to_render) /
                    frame_duration_us);
            }
            while (rendered_samples < event_sample) {
                append_rendered_sample();
                ++rendered_samples;
            }
            audio_write(0xff10u + apu_events[i].register_index,
                        apu_events[i].value);
        }
    } else {
        apu_frame_recording = false;
    }
    while (rendered_samples < samples_to_render) {
        append_rendered_sample();
        ++rendered_samples;
    }
    apu_event_count = 0;
    apu_event_overflow = false;
    queued = publish_building_buffer();
    audio_drop_latched = false;
    return queued;
}

void gb_audio_get_stats(uint32_t *underruns, uint32_t *buffer_drops,
                        uint32_t *apu_event_drops)
{
    uint32_t irq_state = save_and_disable_interrupts();
    *underruns = audio_underruns;
    *buffer_drops = audio_buffer_drops;
    *apu_event_drops = audio_apu_event_drops;
    restore_interrupts(irq_state);
}

bool gb_audio_set_volume(uint8_t volume_percent)
{
    if (volume_percent > 100u) {
        return false;
    }
    output_volume_percent = volume_percent;
    return true;
}

static int16_t sine_sample(uint32_t phase)
{
    uint8_t index = (uint8_t)(phase >> 26);
    uint8_t next_index = (uint8_t)((index + 1u) & 0x3fu);
    uint32_t fraction = phase & 0x03ffffffu;
    int32_t first = sine_table[index];
    int32_t difference = sine_table[next_index] - first;

    return (int16_t)(first +
        ((int64_t)difference * fraction >> 26));
}

bool gb_audio_play_sine_test(uint32_t frequency_hz, uint32_t duration_ms)
{
    uint64_t frames_remaining;
    uint32_t phase = 0;
    uint32_t phase_increment;

    if (!audio_initialized || frequency_hz == 0 ||
        frequency_hz >= I2S_SAMPLE_RATE / 2u || duration_ms == 0) {
        return false;
    }

    frames_remaining = ((uint64_t)I2S_SAMPLE_RATE * duration_ms + 999u) / 1000u;
    phase_increment = (uint32_t)(((uint64_t)frequency_hz << 32) / I2S_SAMPLE_RATE);
    audio_stream_active = true;

    while (frames_remaining > 0) {
        int buffer = find_free_buffer();
        uint16_t frame_count;

        if (buffer < 0) {
            tight_loop_contents();
            continue;
        }

        frame_count = frames_remaining > AUDIO_BUFFER_FRAMES
            ? AUDIO_BUFFER_FRAMES
            : (uint16_t)frames_remaining;
        for (uint16_t i = 0; i < frame_count; ++i) {
            int16_t sample = (int16_t)(
                (int32_t)sine_sample(phase) * output_volume_percent / 100);
            uint32_t packed_sample =
                ((uint32_t)(uint16_t)sample << 16) | (uint16_t)sample;
            audio_buffers[buffer][i] = packed_sample;
            phase += phase_increment;
        }
        buffer_frame_counts[buffer] = frame_count;

        {
            uint32_t irq_state = save_and_disable_interrupts();
            __dmb();
            buffer_states[buffer] = AUDIO_BUFFER_READY;
            restore_interrupts(irq_state);
        }
        frames_remaining -= frame_count;
    }

    audio_stream_active = false;
    while (true) {
        bool all_buffers_free = true;
        for (uint8_t i = 0; i < AUDIO_BUFFER_COUNT; ++i) {
            if (buffer_states[i] != AUDIO_BUFFER_FREE) {
                all_buffers_free = false;
                break;
            }
        }
        if (all_buffers_free) {
            break;
        }
        tight_loop_contents();
    }
    return true;
}

uint8_t audio_read(uint_fast32_t addr)
{
    static const uint8_t read_masks[0x17] = {
        0x80, 0x3f, 0x00, 0xff, 0xbf, 0xff, 0x3f, 0x00,
        0xff, 0xbf, 0x7f, 0xff, 0x9f, 0xff, 0xbf, 0xff,
        0xff, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x70
    };

    if (addr < 0xff10u || addr > 0xff3fu) {
        return 0xff;
    }
    if (addr == 0xff26u) {
        return (uint8_t)(0x70u | (apu_powered ? 0x80u : 0u) |
                         apu_active_channels);
    }
    if (addr >= 0xff30u) {
        return apu_registers[addr - 0xff10u];
    }
    if (addr > 0xff26u) {
        return 0xff;
    }
    return (uint8_t)(apu_registers[addr - 0xff10u] |
                     read_masks[addr - 0xff10u]);
}

void audio_write(uint_fast32_t addr, uint8_t value)
{
    uint8_t index;

    if (addr < 0xff10u || addr > 0xff3fu) {
        return;
    }
    if (addr >= 0xff30u) {
        apu_registers[addr - 0xff10u] = value;
        record_apu_event(addr, value);
        return;
    }
    if (addr == 0xff26u) {
        bool enable = (value & 0x80u) != 0;
        if (apu_powered && !enable) {
            for (uint8_t i = 0; i < 0x20u; ++i) {
                apu_registers[i] = 0;
            }
            apu_active_channels = 0;
            memset(channel_lengths, 0, sizeof(channel_lengths));
            memset(envelope_ticks, 0, sizeof(envelope_ticks));
            sweep_frequency = 0;
            sweep_period = 0;
            sweep_timer = 0;
            sweep_shift = 0;
            sweep_negate = 0;
            sweep_enabled = 0;
            frame_sequencer_step = 0;
            frame_sequencer_sample_count = 0;
        }
        apu_powered = enable;
        record_apu_event(addr, value);
        return;
    }
    if (addr > 0xff25u) {
        return;
    }
    index = (uint8_t)(addr - 0xff10u);
    if (!apu_powered && addr != 0xff11u && addr != 0xff16u &&
        addr != 0xff1bu && addr != 0xff20u) {
        return;
    }
    apu_registers[index] = value;

    switch (addr) {
    case 0xff11u:
        channel_lengths[0] = 64u - (value & 0x3fu);
        break;
    case 0xff14u:
        update_channel_frequency(0);
        if (value & 0x80u) {
            trigger_channel(0);
        }
        break;
    case 0xff16u:
        channel_lengths[1] = 64u - (value & 0x3fu);
        break;
    case 0xff19u:
        update_channel_frequency(1);
        if (value & 0x80u) {
            trigger_channel(1);
        }
        break;
    case 0xff1au:
        if (!channel_dac_enabled(2)) {
            set_channel_active(2, false);
        }
        break;
    case 0xff1bu:
        channel_lengths[2] = 256u - value;
        break;
    case 0xff1eu:
        update_channel_frequency(2);
        if (value & 0x80u) {
            trigger_channel(2);
        }
        break;
    case 0xff20u:
        channel_lengths[3] = 64u - (value & 0x3fu);
        break;
    case 0xff23u:
        if (value & 0x80u) {
            trigger_channel(3);
        }
        break;
    case 0xff12u:
        if (!channel_dac_enabled(0)) {
            set_channel_active(0, false);
        } else {
            update_envelope_register(0, value);
        }
        break;
    case 0xff17u:
        if (!channel_dac_enabled(1)) {
            set_channel_active(1, false);
        } else {
            update_envelope_register(1, value);
        }
        break;
    case 0xff21u:
        if (!channel_dac_enabled(3)) {
            set_channel_active(3, false);
        } else {
            update_envelope_register(3, value);
        }
        break;
    case 0xff13u:
        update_channel_frequency(0);
        break;
    case 0xff18u:
        update_channel_frequency(1);
        break;
    case 0xff1du:
        update_channel_frequency(2);
        break;
    case 0xff22u:
        update_channel_frequency(3);
        break;
    default:
        break;
    }
    record_apu_event(addr, value);
}
