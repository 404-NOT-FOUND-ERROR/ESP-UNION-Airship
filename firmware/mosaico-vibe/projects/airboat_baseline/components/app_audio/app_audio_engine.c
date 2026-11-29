// SPDX-License-Identifier: Apache-2.0
#include "app_audio_engine.h"
#include <stdlib.h>
#include <string.h>
#include "local_track.inc"
#include "music_tracks.inc"

const app_audio_track_t *app_audio_engine_track(app_audio_track_id_t id)
{
    static const app_audio_track_t cloud={local_track,sizeof(local_track),LOCAL_TRACK_SAMPLES,104U,
        APP_AUDIO_SAMPLE_RATE};
    return id==APP_AUDIO_TRACK_CLOUD ? &cloud :
        id>APP_AUDIO_TRACK_CLOUD && id<APP_AUDIO_TRACK_COUNT ? &music_tracks[id-1] : NULL;
}

static void free_music_buffers(app_audio_engine_t *e)
{
    if (e->io.buffer_free) {
        if (e->music_pcm) e->io.buffer_free(e->context,e->music_pcm);
        if (e->music_io) e->io.buffer_free(e->context,e->music_io);
    } else {
        free(e->music_pcm);
        free(e->music_io);
    }
    e->music_pcm=NULL;
    e->music_io=NULL;
    e->music_head=e->music_count=0U;
    e->music_io_position=e->music_io_count=0U;
}

static bool allocate_music_buffers(app_audio_engine_t *e)
{
    if (!!e->io.buffer_alloc != !!e->io.buffer_free) return false;
    if (e->music_pcm && e->music_io) return true;
    free_music_buffers(e);
    const size_t pcm_bytes=APP_AUDIO_MUSIC_BUFFER_SAMPLES*sizeof(int16_t);
    const size_t io_bytes=APP_AUDIO_MUSIC_IO_SAMPLES*sizeof(int16_t);
    e->music_pcm=e->io.buffer_alloc ? e->io.buffer_alloc(e->context,pcm_bytes) : malloc(pcm_bytes);
    if (!e->music_pcm) return false;
    e->music_io=e->io.buffer_alloc ? e->io.buffer_alloc(e->context,io_bytes) : malloc(io_bytes);
    if (!e->music_io) { free_music_buffers(e); return false; }
    return true;
}

app_audio_result_t app_audio_engine_music(app_audio_engine_t *e, app_audio_track_id_t id, uint32_t now)
{
    if (!app_audio_engine_track(id)) return APP_AUDIO_INVALID_ARGUMENT;
    if (app_audio_engine_active(e) || e->resource_open) return APP_AUDIO_BUSY;
    e->music_id=id;
    return app_audio_engine_command(e,APP_AUDIO_MUSIC,now);
}

/* S31 queues at most 120ms. An 80ms silence tail plus a 60ms settle wait
 * covers that queue before muting; a write completing is not audible EOF. */
#define TAIL_MS 80U
#define TAIL_SETTLE_MS 60U
#define NO_PROGRESS_MS 250U
#define DRAIN_TIMEOUT_MS 500U
#define CHIME_SAMPLES (APP_AUDIO_SAMPLE_RATE * 320U / 1000U)

static int16_t chime_sample(size_t position)
{
    const unsigned ms=(unsigned)(position * 1000U / APP_AUDIO_SAMPLE_RATE);
    const unsigned start=ms<160U ? 0U : 160U;
    const unsigned age=ms-start;
    if (age>=120U) return 0;
    const unsigned edge=age<60U ? age : 120U-age;
    const int gain=edge<12U ? (int)edge : 12;
    const unsigned period=start ? 16U : 20U;
    const unsigned phase=(unsigned)(position%period);
    const int triangle=phase<period/2U ? (int)(phase*4U)-(int)period : (int)(period*3U-phase*4U);
    return (int16_t)(triangle*gain*380/(int)period);
}

bool app_audio_engine_active(const app_audio_engine_t *e)
{
    return e->snapshot.state == APP_AUDIO_RECORDING || e->snapshot.state == APP_AUDIO_PLAYING ||
           e->snapshot.state == APP_AUDIO_DRAINING;
}

void app_audio_engine_init(app_audio_engine_t *e, const app_audio_io_t *io, void *context)
{
    memset(e, 0, sizeof(*e));
    e->io = *io;
    e->context = context;
    e->sample_rate=APP_AUDIO_SAMPLE_RATE;
    e->snapshot.simulated = io->simulated;
}

app_audio_result_t app_audio_engine_close(app_audio_engine_t *e)
{
    if (e->snapshot.opus_playback || e->snapshot.local_music) {
        app_audio_roundtrip_snapshot(&e->roundtrip, &e->snapshot);
        app_audio_roundtrip_cancel(&e->roundtrip);
    }
    if (!e->resource_open) {
        if (e->snapshot.local_music) free_music_buffers(e);
        return APP_AUDIO_OK;
    }
    const app_audio_result_t result = e->io.end(e->context);
    if (result == APP_AUDIO_OK) {
        e->resource_open = false;
        if (e->snapshot.local_music) free_music_buffers(e);
    }
    return result;
}

static void fail(app_audio_engine_t *e, app_audio_result_t error)
{
    if (e->snapshot.state == APP_AUDIO_RECORDING) {
        e->snapshot.sample_count = 0U;
        e->snapshot.recorded_ms = 0U;
        e->snapshot.ready = false;
    }
    const app_audio_result_t cleanup = app_audio_engine_close(e);
    e->snapshot.error = cleanup == APP_AUDIO_OK ? error : cleanup;
    e->snapshot.state = APP_AUDIO_ERROR;
    e->snapshot.peak_permille = 0U;
}

static void finish(app_audio_engine_t *e)
{
    const app_audio_state_t previous = e->snapshot.state;
    const app_audio_result_t result = app_audio_engine_close(e);
    if (result != APP_AUDIO_OK) { fail(e, result); return; }
    if (previous == APP_AUDIO_RECORDING) ++e->snapshot.completed_recordings;
    else ++e->snapshot.completed_playbacks;
    e->snapshot.state = APP_AUDIO_IDLE;
    e->snapshot.error = APP_AUDIO_OK;
    e->snapshot.peak_permille = 0U;
}

app_audio_result_t app_audio_engine_command(app_audio_engine_t *e, app_audio_action_t action, uint32_t now)
{
    if (action == APP_AUDIO_STOP || action == APP_AUDIO_CLEAR) {
        if (app_audio_engine_active(e)) ++e->snapshot.cancellations;
        const app_audio_result_t result = app_audio_engine_close(e);
        if (result != APP_AUDIO_OK) { fail(e, result); return result; }
        e->snapshot.state = APP_AUDIO_IDLE;
        e->snapshot.error = APP_AUDIO_OK;
        e->snapshot.peak_permille = 0U;
        e->snapshot.progress_ms = 0U;
        e->chime = false;
        e->snapshot.local_music = false;
        e->music_count=e->music_head=0U;
        e->music_io_count=e->music_io_position=0U;
        e->music_started=false;
        e->music_waiting=false;
        if (action == APP_AUDIO_CLEAR) {
            memset(e->pcm, 0, sizeof(e->pcm));
            e->snapshot.sample_count = 0U;
            e->snapshot.recorded_ms = 0U;
            e->snapshot.ready = false;
        }
        ++e->snapshot.generation;
        return APP_AUDIO_OK;
    }
    if (action != APP_AUDIO_RECORD && action != APP_AUDIO_PLAY && action != APP_AUDIO_PLAY_OPUS &&
        action != APP_AUDIO_CHIME && action != APP_AUDIO_MUSIC) return APP_AUDIO_INVALID_ARGUMENT;
    if (app_audio_engine_active(e) || e->resource_open) return APP_AUDIO_BUSY;
    if ((action == APP_AUDIO_PLAY || action == APP_AUDIO_PLAY_OPUS) && !e->snapshot.ready) return APP_AUDIO_INVALID_STATE;
    if (action == APP_AUDIO_PLAY_OPUS && e->roundtrip.codec == NULL) return APP_AUDIO_INVALID_STATE;
    if (action == APP_AUDIO_RECORD) {
        memset(e->pcm, 0, sizeof(e->pcm));
        e->snapshot.sample_count = 0U;
        e->snapshot.recorded_ms = 0U;
        e->snapshot.ready = false;
        e->snapshot.clipped_samples = 0U;
    }
    e->position = 0U;
    e->track_offset = 0U;
    e->track_skip = 0U;
    e->roundtrip.count = e->roundtrip.position = 0U;
    memset(e->silence,0,sizeof(e->silence));
    e->chime = action == APP_AUDIO_CHIME;
    e->tail_written = 0U;
    e->tail_finished = false;
    e->snapshot.progress_ms = 0U;
    e->snapshot.error = APP_AUDIO_OK;
    e->snapshot.state = action == APP_AUDIO_RECORD ? APP_AUDIO_RECORDING : APP_AUDIO_PLAYING;
    e->snapshot.peak_permille = 0U;
    ++e->snapshot.generation;
    e->snapshot.opus_playback = action == APP_AUDIO_PLAY_OPUS;
    e->snapshot.local_music = action == APP_AUDIO_MUSIC;
    e->sample_rate = e->snapshot.local_music ?
        app_audio_engine_track(e->music_id)->sample_rate : APP_AUDIO_SAMPLE_RATE;
    e->music_count=e->music_head=0U;
    e->music_io_count=e->music_io_position=0U;
    e->music_started=false;
    e->music_waiting=false;
    e->snapshot.music_underruns=0U;
    e->snapshot.music_sample_rate=e->snapshot.local_music ? e->sample_rate : 0U;
    e->snapshot.opus_packets = e->snapshot.opus_bytes = e->snapshot.opus_decoded_packets = 0U;
    e->snapshot.opus_tx_high_water = e->snapshot.opus_rx_high_water = e->snapshot.opus_delay_samples = 0U;
    e->snapshot.opus_drained = false;
    if (e->snapshot.opus_playback) {
        const app_audio_result_t codec = app_audio_roundtrip_begin(&e->roundtrip, e->snapshot.generation);
        if (codec != APP_AUDIO_OK) { fail(e, codec); return codec; }
    }
    if (e->snapshot.local_music) {
        if (!allocate_music_buffers(e)) { fail(e,APP_AUDIO_NO_MEMORY); return APP_AUDIO_NO_MEMORY; }
        const app_opus_format_t format = {e->sample_rate, APP_OPUS_TX_FRAME_MS};
        if (app_opus_begin(e->roundtrip.codec, e->snapshot.generation, format) != APP_OPUS_OK) {
            fail(e, APP_AUDIO_IO_ERROR); return APP_AUDIO_IO_ERROR;
        }
        e->roundtrip.generation = e->snapshot.generation;
        app_opus_snapshot_t codec;
        if (app_opus_read(e->roundtrip.codec, &codec) != APP_OPUS_OK) {
            fail(e, APP_AUDIO_IO_ERROR); return APP_AUDIO_IO_ERROR;
        }
        e->track_skip = app_audio_engine_track(e->music_id)->skip;
        e->snapshot.music_id = (uint8_t)e->music_id;
        e->snapshot.music_duration_ms = (uint32_t)(app_audio_engine_track(e->music_id)->samples * 1000U / e->sample_rate);
    }
    /* begin can fail after partial allocation; end must run in that case too. */
    e->resource_open = true;
    const app_audio_result_t result = e->io.begin_rate ?
        e->io.begin_rate(e->context,action != APP_AUDIO_RECORD,e->sample_rate) :
        e->io.begin(e->context, action != APP_AUDIO_RECORD);
    if (result != APP_AUDIO_OK) { fail(e, result); return result; }
    e->last_progress_ms = now;
    return APP_AUDIO_OK;
}

static bool transfer(app_audio_engine_t *e, app_audio_result_t result, size_t done, size_t requested, uint32_t now)
{
    if (done > requested || (result != APP_AUDIO_OK && result != APP_AUDIO_TIMEOUT)) {
        fail(e, APP_AUDIO_IO_ERROR);
        return false;
    }
    if (done != 0U) e->last_progress_ms = now;
    else if ((uint32_t)(now - e->last_progress_ms) >= NO_PROGRESS_MS) {
        fail(e, APP_AUDIO_TIMEOUT);
        return false;
    }
    return true;
}

static void measure(app_audio_engine_t *e, const int16_t *pcm, size_t count, bool recording)
{
    uint32_t peak = 0U;
    for (size_t i = 0U; i < count; ++i) {
        const int32_t value = pcm[i];
        const uint32_t magnitude = (uint32_t)(value < 0 ? -value : value);
        if (magnitude > peak) peak = magnitude;
        if (recording && magnitude >= 32760U) ++e->snapshot.clipped_samples;
    }
    e->snapshot.peak_permille = (uint16_t)(peak * 1000U / 32768U);
}

/* Reuse the existing decoder and block; the entire song stays in Flash. */
static app_audio_result_t track_next(app_audio_engine_t *e)
{
    app_audio_roundtrip_t *s = &e->roundtrip;
    const app_audio_track_t *track=app_audio_engine_track(e->music_id);
    if (s->position < s->count) return APP_AUDIO_OK;
    s->position = s->count = 0U;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        const app_opus_result_t pulled = app_opus_pull_pcm(s->codec, s->generation,
            s->block, APP_AUDIO_BLOCK_SAMPLES, &s->count);
        if (pulled == APP_OPUS_OK) {
            const size_t skip = e->track_skip < s->count ? e->track_skip : s->count;
            e->track_skip -= skip;
            if (skip) {
                s->count -= skip;
                if (s->count) memmove(s->block, s->block + skip, s->count * sizeof(*s->block));
            }
            if (s->count) return APP_AUDIO_OK;
            continue;
        }
        if (pulled != APP_OPUS_EMPTY || e->track_offset + 2U > track->bytes)
            return APP_AUDIO_IO_ERROR;
        const size_t at = e->track_offset;
        const size_t bytes = track->data[at] | ((size_t)track->data[at + 1U] << 8U);
        if (!bytes || at + 2U + bytes > track->bytes ||
            app_opus_push_packet(s->codec, s->generation, track->data + at + 2U, bytes) != APP_OPUS_OK)
            return APP_AUDIO_IO_ERROR;
        e->track_offset += 2U + bytes;
    }
    return APP_AUDIO_BUSY;
}

static size_t music_buffered(const app_audio_engine_t *e)
{
    return e->music_count + (e->music_io_count - e->music_io_position);
}

static app_audio_result_t music_refill(app_audio_engine_t *e, size_t target,
    unsigned max_blocks, uint32_t now)
{
    const app_audio_track_t *track=app_audio_engine_track(e->music_id);
    app_opus_snapshot_t codec;
    if (app_opus_read(e->roundtrip.codec,&codec)!=APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
    const uint32_t packets_before=codec.decoded_packets;
    const uint32_t frame_samples=e->sample_rate*APP_OPUS_TX_FRAME_MS/1000U;
    if (target>APP_AUDIO_MUSIC_BUFFER_SAMPLES) target=APP_AUDIO_MUSIC_BUFFER_SAMPLES;
    bool progressed=false;
    for (unsigned blocks=0U; music_buffered(e)<target && blocks<max_blocks; ++blocks) {
        const size_t buffered=music_buffered(e);
        const size_t emitted=e->position+buffered;
        if (emitted>=track->samples) break;
        /* Drain a decoded packet, then return to I2S before decoding another.
         * Filling the whole ring in one burst can starve DMA on the S31. */
        if (e->roundtrip.position==e->roundtrip.count &&
            codec.decoded_packets!=packets_before &&
            codec.decoded_samples>=codec.decoded_packets*frame_samples) break;
        const app_audio_result_t result=track_next(e);
        if (result==APP_AUDIO_BUSY) break;
        if (result!=APP_AUDIO_OK) return result;
        const size_t available=e->roundtrip.count-e->roundtrip.position;
        const size_t remaining=track->samples-emitted;
        const size_t room=APP_AUDIO_MUSIC_BUFFER_SAMPLES-buffered;
        size_t count=available;
        if (count>remaining) count=remaining;
        if (count>target-buffered) count=target-buffered;
        if (count>room) count=room;
        if (!count) break;
        const size_t tail=(e->music_head+e->music_count)%APP_AUDIO_MUSIC_BUFFER_SAMPLES;
        size_t first=APP_AUDIO_MUSIC_BUFFER_SAMPLES-tail;
        if (first>count) first=count;
        memcpy(e->music_pcm+tail,e->roundtrip.block+e->roundtrip.position,first*sizeof(int16_t));
        if (first<count)
            memcpy(e->music_pcm,e->roundtrip.block+e->roundtrip.position+first,(count-first)*sizeof(int16_t));
        e->music_count+=count;
        e->roundtrip.position+=count;
        progressed=true;
        if (app_opus_read(e->roundtrip.codec,&codec)!=APP_OPUS_OK) return APP_AUDIO_IO_ERROR;
    }
    if (progressed) e->last_progress_ms=now;
    return APP_AUDIO_OK;
}

static size_t music_read_buffer(app_audio_engine_t *e, int16_t *out, size_t capacity)
{
    size_t count=e->music_count<capacity ? e->music_count : capacity;
    size_t first=APP_AUDIO_MUSIC_BUFFER_SAMPLES-e->music_head;
    if (first>count) first=count;
    memcpy(out,e->music_pcm+e->music_head,first*sizeof(int16_t));
    if (first<count) memcpy(out+first,e->music_pcm,(count-first)*sizeof(int16_t));
    e->music_head=(e->music_head+count)%APP_AUDIO_MUSIC_BUFFER_SAMPLES;
    e->music_count-=count;
    return count;
}

void app_audio_engine_step(app_audio_engine_t *e, uint32_t now)
{
    e->io_paced = false;
    const app_audio_state_t state = e->snapshot.state;
    if (!app_audio_engine_active(e)) return;
    if (state == APP_AUDIO_DRAINING) {
        if ((uint32_t)(now - e->drain_started_ms) >= DRAIN_TIMEOUT_MS) { fail(e, APP_AUDIO_TIMEOUT); return; }
        const size_t tail_samples=(size_t)e->sample_rate*TAIL_MS/1000U;
        if (e->tail_written < tail_samples) {
            size_t done = 0U;
            const size_t remaining = tail_samples - e->tail_written;
            const size_t count = remaining < APP_AUDIO_BLOCK_SAMPLES ? remaining : APP_AUDIO_BLOCK_SAMPLES;
            e->io_paced = true;
            const app_audio_result_t result = e->io.write(e->context, e->silence, count, &done);
            if (!transfer(e, result, done, count, now)) return;
            e->tail_written += done;
        } else if (!e->tail_finished) {
            e->tail_finished = true;
            e->tail_finished_ms = now;
        } else if ((uint32_t)(now - e->tail_finished_ms) >= TAIL_SETTLE_MS) finish(e);
        return;
    }
    const size_t limit = state == APP_AUDIO_RECORDING ? APP_AUDIO_CAPACITY_SAMPLES :
        e->chime ? CHIME_SAMPLES : e->snapshot.local_music ? app_audio_engine_track(e->music_id)->samples : e->snapshot.sample_count;
    const size_t remaining = limit - e->position;
    if (state == APP_AUDIO_PLAYING && e->snapshot.opus_playback && remaining == 0U) {
        const app_audio_result_t drained = app_audio_roundtrip_drain(&e->roundtrip, e->pcm, limit);
        app_audio_roundtrip_snapshot(&e->roundtrip, &e->snapshot);
        if (drained != APP_AUDIO_OK && drained != APP_AUDIO_BUSY) { fail(e, drained); return; }
        if (e->roundtrip.finished) {
            e->snapshot.state = APP_AUDIO_DRAINING;
            e->snapshot.peak_permille = 0U;
            e->drain_started_ms = now;
        } else if ((uint32_t)(now - e->last_progress_ms) >= NO_PROGRESS_MS) fail(e, APP_AUDIO_TIMEOUT);
        return;
    }
    if (state==APP_AUDIO_PLAYING && e->snapshot.local_music) {
        const size_t prefill=limit<APP_AUDIO_MUSIC_PREFILL_SAMPLES ? limit : APP_AUDIO_MUSIC_PREFILL_SAMPLES;
        const size_t target=!e->music_started ? prefill :
            music_buffered(e)<=APP_AUDIO_MUSIC_LOW_WATER_SAMPLES ?
                APP_AUDIO_MUSIC_BUFFER_SAMPLES*4U/5U : music_buffered(e);
        const app_audio_result_t result=music_refill(e,target,15U,now);
        if (result!=APP_AUDIO_OK) { fail(e,result); return; }
        const size_t buffered=music_buffered(e);
        if (!e->music_started) {
            if (buffered<prefill) {
                if ((uint32_t)(now-e->last_progress_ms)>=NO_PROGRESS_MS) fail(e,APP_AUDIO_TIMEOUT);
                return;
            }
            e->music_started=true;
        }
        if (!e->music_io_count) {
            size_t count=remaining<APP_AUDIO_MUSIC_IO_SAMPLES ? remaining : APP_AUDIO_MUSIC_IO_SAMPLES;
            if (count>e->music_count) count=e->music_count;
            if (count<APP_AUDIO_MUSIC_IO_SAMPLES && e->position+buffered<limit) {
                if (!e->music_waiting) ++e->snapshot.music_underruns;
                e->music_waiting=true;
                if ((uint32_t)(now-e->last_progress_ms)>=NO_PROGRESS_MS) fail(e,APP_AUDIO_TIMEOUT);
                return;
            }
            if (!count) {
                if (e->position==limit) {
                    e->snapshot.state=APP_AUDIO_DRAINING;
                    e->snapshot.peak_permille=0U;
                    e->drain_started_ms=now;
                } else if ((uint32_t)(now-e->last_progress_ms)>=NO_PROGRESS_MS) fail(e,APP_AUDIO_TIMEOUT);
                return;
            }
            e->music_io_count=music_read_buffer(e,e->music_io,count);
            e->music_io_position=0U;
        }
        if (music_buffered(e)>=APP_AUDIO_MUSIC_IO_SAMPLES) e->music_waiting=false;
    }
    size_t count = remaining < APP_AUDIO_BLOCK_SAMPLES ? remaining : APP_AUDIO_BLOCK_SAMPLES;
    const int16_t *playback = e->pcm; /* Track position may exceed the recording buffer. */
    if (!e->snapshot.local_music && !e->chime) playback += e->position;
    if (state == APP_AUDIO_PLAYING && e->chime) {
        for (size_t i=0U;i<count;++i) e->silence[i]=chime_sample(e->position+i);
        playback=e->silence;
    }
    if (state == APP_AUDIO_PLAYING && e->snapshot.opus_playback) {
        const app_audio_result_t codec = app_audio_roundtrip_next(&e->roundtrip, e->pcm, limit, remaining);
        app_audio_roundtrip_snapshot(&e->roundtrip, &e->snapshot);
        if (codec == APP_AUDIO_BUSY) {
            if ((uint32_t)(now - e->last_progress_ms) >= NO_PROGRESS_MS) fail(e, APP_AUDIO_TIMEOUT);
            return;
        }
        if (codec != APP_AUDIO_OK) { fail(e, codec); return; }
        playback = e->roundtrip.block + e->roundtrip.position;
        count = e->roundtrip.count - e->roundtrip.position;
        if (count > remaining) count = remaining;
    }
    if (state == APP_AUDIO_PLAYING && e->snapshot.local_music) {
        playback=e->music_io+e->music_io_position;
        count=e->music_io_count-e->music_io_position;
    }
    size_t done = 0U;
    e->io_paced = true;
    const app_audio_result_t result = state == APP_AUDIO_RECORDING ?
        e->io.read(e->context, e->pcm + e->position, count, &done) :
        e->io.write(e->context, playback, count, &done);
    if (!transfer(e, result, done, count, now)) return;
    measure(e, state == APP_AUDIO_RECORDING ? e->pcm + e->position : playback, done, state == APP_AUDIO_RECORDING);
    if (state == APP_AUDIO_PLAYING && e->snapshot.opus_playback)
        e->roundtrip.position += done;
    if (state==APP_AUDIO_PLAYING && e->snapshot.local_music) {
        e->music_io_position+=done;
        if (e->music_io_position==e->music_io_count)
            e->music_io_position=e->music_io_count=0U;
    }
    e->position += done;
    e->snapshot.progress_ms = (uint32_t)(e->position * 1000U / e->sample_rate);
    if (state == APP_AUDIO_RECORDING) {
        e->snapshot.sample_count = (uint32_t)e->position;
        e->snapshot.recorded_ms = e->snapshot.progress_ms;
        e->snapshot.ready = e->position != 0U;
    }
    if (e->position == limit) {
        if (state == APP_AUDIO_RECORDING) finish(e);
        else if (!e->snapshot.opus_playback) {
            if (e->chime) memset(e->silence,0,sizeof(e->silence));
            e->snapshot.state = APP_AUDIO_DRAINING;
            e->snapshot.peak_permille = 0U;
            e->drain_started_ms = now;
        }
    }
}
