/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "muse_aec.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "esp_aec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "muse_audio.h"
#include "muse_mem.h"

#define AEC_FRAME 512
#define AEC_FAST_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define AEC_PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define AEC_QUEUE_SLOTS 4
#define AEC_QUEUE_MASK (AEC_QUEUE_SLOTS - 1)
#define AEC_TASK_STACK 8192
#define AEC_TASK_PRIO 6
#define REF_CHUNKS CONFIG_MUSE_VOICE_AEC_REF_DELAY_CHUNKS
#define REF_FRAMES (REF_CHUNKS * MUSE_AUDIO_CHUNK)

_Static_assert((AEC_QUEUE_SLOTS & AEC_QUEUE_MASK) == 0,
               "AEC_QUEUE_SLOTS must be a power of 2");
_Static_assert(MUSE_AUDIO_RATE == 16000, "AEC expects 16 kHz audio");
_Static_assert(MUSE_AUDIO_CHUNK * 1000 == MUSE_AUDIO_RATE * 20,
               "AEC reference delay is calibrated in 20 ms chunks");
_Static_assert(MUSE_AUDIO_CHUNK <= AEC_FRAME,
               "one call-loop pass must produce at most one AEC frame");

static const char *TAG = "muse_aec";

struct muse_aec {
    aec_handle_t *handle;
    int16_t *work_mic;
    int16_t *work_ref;
    int16_t *work_out;
    int16_t *stage_mic;
    int16_t *stage_ref;
    int16_t *out_frame;
    int16_t *ref_delay;
    int16_t *in_mic;
    int16_t *in_ref;
    int16_t *out_ring;
    atomic_uint in_head;
    atomic_uint in_tail;
    atomic_uint out_head;
    atomic_uint out_tail;
    TaskHandle_t worker;
    SemaphoreHandle_t done_sem;
    atomic_bool stop;
    size_t used;
    size_t delay_slot;
    uint32_t frames;
    uint32_t in_drops;
    uint32_t out_drops;
    int64_t total_us;
    int64_t max_us;
};

static int16_t *alloc_aec_buf(void)
{
    int16_t *p = heap_caps_aligned_alloc(16, AEC_FRAME * sizeof(int16_t), AEC_FAST_CAPS);
    return p ? p : heap_caps_aligned_alloc(16, AEC_FRAME * sizeof(int16_t), AEC_PSRAM_CAPS);
}

static void aec_worker(void *arg)
{
    muse_aec_t *a = (muse_aec_t *)arg;
    while (!atomic_load_explicit(&a->stop, memory_order_acquire)) {
        unsigned tail = atomic_load_explicit(&a->in_tail, memory_order_relaxed);
        unsigned head = atomic_load_explicit(&a->in_head, memory_order_acquire);
        if (head == tail) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
            continue;
        }
        size_t off = (size_t)(tail & AEC_QUEUE_MASK) * AEC_FRAME;
        memcpy(a->work_mic, a->in_mic + off, AEC_FRAME * sizeof(int16_t));
        memcpy(a->work_ref, a->in_ref + off, AEC_FRAME * sizeof(int16_t));
        atomic_store_explicit(&a->in_tail, tail + 1, memory_order_release);

        int64_t t0 = esp_timer_get_time();
        aec_process(a->handle, a->work_mic, a->work_ref, a->work_out);
        int64_t dt = esp_timer_get_time() - t0;
        a->frames++;
        a->total_us += dt;
        if (dt > a->max_us) a->max_us = dt;

        unsigned otail = atomic_load_explicit(&a->out_tail, memory_order_acquire);
        unsigned ohead = atomic_load_explicit(&a->out_head, memory_order_relaxed);
        if ((unsigned)(ohead - otail) < AEC_QUEUE_SLOTS) {
            size_t ooff = (size_t)(ohead & AEC_QUEUE_MASK) * AEC_FRAME;
            memcpy(a->out_ring + ooff, a->work_out, AEC_FRAME * sizeof(int16_t));
            atomic_store_explicit(&a->out_head, ohead + 1, memory_order_release);
        } else {
            a->out_drops++;
        }
    }
    xSemaphoreGive(a->done_sem);
    vTaskSuspend(NULL);
}

void muse_aec_stop(muse_aec_t *a)
{
    if (!a) return;
    if (a->worker) {
        atomic_store_explicit(&a->stop, true, memory_order_release);
        xTaskNotifyGive(a->worker);
        xSemaphoreTake(a->done_sem, portMAX_DELAY);
        vTaskDeleteWithCaps(a->worker);
        a->worker = NULL;
    }
    if (a->done_sem) vSemaphoreDelete(a->done_sem);
    if (a->frames) {
        ESP_LOGI(TAG, "software AEC stats: %lu frames, avg %.2f ms, max %.2f ms, drops %lu/%lu",
                 (unsigned long)a->frames, (double)a->total_us / (1000.0 * a->frames),
                 (double)a->max_us / 1000.0,
                 (unsigned long)a->in_drops, (unsigned long)a->out_drops);
    }
    if (a->handle) aec_destroy(a->handle);
    free(a->work_mic);
    free(a->work_ref);
    free(a->work_out);
    free(a->stage_mic);
    free(a->stage_ref);
    free(a->out_frame);
    free(a->ref_delay);
    free(a->in_mic);
    free(a->in_ref);
    free(a->out_ring);
    free(a);
}

muse_aec_t *muse_aec_start(void)
{
    muse_aec_t *a = heap_caps_calloc(1, sizeof(*a), AEC_PSRAM_CAPS);
    if (!a) return NULL;
    aec_config_t cfg = {
        .mic_num = 1, .ref_num = 1, .out_num = 1,
        .filter_length = 4, .sample_rate = MUSE_AUDIO_RATE,
        .caps = AEC_PSRAM_CAPS, .mode = AEC_MODE_FD_LOW_COST,
        .nlp_level = AEC_NLP_LEVEL_NORMAL,
    };
    a->handle = aec_create_from_config(&cfg);
    /* The 20 ms call loop produces at most one 512-sample AEC frame per pass.
     * If the library changes frame size, fail closed to the half-duplex path. */
    if (!a->handle || aec_get_chunksize(a->handle) != AEC_FRAME) goto fail;

    a->work_mic = alloc_aec_buf();
    a->work_ref = alloc_aec_buf();
    a->work_out = alloc_aec_buf();
    a->stage_mic = heap_caps_calloc(AEC_FRAME, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->stage_ref = heap_caps_calloc(AEC_FRAME, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->out_frame = heap_caps_calloc(AEC_FRAME, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->ref_delay = heap_caps_calloc(REF_FRAMES, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->in_mic = heap_caps_calloc(AEC_QUEUE_SLOTS * AEC_FRAME, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->in_ref = heap_caps_calloc(AEC_QUEUE_SLOTS * AEC_FRAME, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->out_ring = heap_caps_calloc(AEC_QUEUE_SLOTS * AEC_FRAME, sizeof(int16_t), AEC_PSRAM_CAPS);
    a->done_sem = xSemaphoreCreateBinary();

    if (!a->work_mic || !a->work_ref || !a->work_out ||
        !a->stage_mic || !a->stage_ref || !a->out_frame || !a->ref_delay ||
        !a->in_mic || !a->in_ref || !a->out_ring || !a->done_sem) {
        goto fail;
    }

    atomic_init(&a->in_head, 0);
    atomic_init(&a->in_tail, 0);
    atomic_init(&a->out_head, 0);
    atomic_init(&a->out_tail, 0);
    atomic_init(&a->stop, false);

    if (xTaskCreatePinnedToCoreWithCaps(aec_worker, "muse_aec", AEC_TASK_STACK, a,
                                        AEC_TASK_PRIO, &a->worker,
                                        MUSE_AUDIO_CORE, MUSE_BIG_CAPS) != pdPASS) {
        a->worker = NULL;
        goto fail;
    }

    ESP_LOGI(TAG, "software AEC ready (psram, low-cost FD, async): reference delay %u ms",
             (unsigned)(REF_CHUNKS * 20));
    return a;
fail:
    ESP_LOGW(TAG, "software AEC unavailable; using half-duplex call audio");
    muse_aec_stop(a);
    return NULL;
}

int16_t *muse_aec_output(muse_aec_t *a)
{
    return a ? a->out_frame : NULL;
}

size_t muse_aec_feed(muse_aec_t *a, const int16_t *mic,
                     const int16_t *played, size_t played_frames)
{
    if (!a || !mic || !played) return 0;
    if (played_frames > MUSE_AUDIO_CHUNK) played_frames = MUSE_AUDIO_CHUNK;
    int16_t *old_ref = a->ref_delay + a->delay_slot * MUSE_AUDIO_CHUNK;
    size_t offset = 0;

    while (offset < MUSE_AUDIO_CHUNK) {
        size_t take = AEC_FRAME - a->used;
        if (take > MUSE_AUDIO_CHUNK - offset) take = MUSE_AUDIO_CHUNK - offset;
        memcpy(a->stage_mic + a->used, mic + offset, take * sizeof(int16_t));
        memcpy(a->stage_ref + a->used, old_ref + offset, take * sizeof(int16_t));
        a->used += take;
        offset += take;
        if (a->used == AEC_FRAME) {
            a->used = 0;
            unsigned tail = atomic_load_explicit(&a->in_tail, memory_order_acquire);
            unsigned head = atomic_load_explicit(&a->in_head, memory_order_relaxed);
            if ((unsigned)(head - tail) < AEC_QUEUE_SLOTS) {
                size_t ioff = (size_t)(head & AEC_QUEUE_MASK) * AEC_FRAME;
                memcpy(a->in_mic + ioff, a->stage_mic, AEC_FRAME * sizeof(int16_t));
                memcpy(a->in_ref + ioff, a->stage_ref, AEC_FRAME * sizeof(int16_t));
                atomic_store_explicit(&a->in_head, head + 1, memory_order_release);
                xTaskNotifyGive(a->worker);
            } else {
                a->in_drops++;
            }
        }
    }

    memset(old_ref, 0, MUSE_AUDIO_CHUNK * sizeof(int16_t));
    memcpy(old_ref, played, played_frames * sizeof(int16_t));
    a->delay_slot = (a->delay_slot + 1) % REF_CHUNKS;

    unsigned otail = atomic_load_explicit(&a->out_tail, memory_order_relaxed);
    unsigned ohead = atomic_load_explicit(&a->out_head, memory_order_acquire);
    if (ohead != otail) {
        size_t ooff = (size_t)(otail & AEC_QUEUE_MASK) * AEC_FRAME;
        memcpy(a->out_frame, a->out_ring + ooff, AEC_FRAME * sizeof(int16_t));
        atomic_store_explicit(&a->out_tail, otail + 1, memory_order_release);
        return AEC_FRAME;
    }
    return 0;
}
