#ifndef __VOICE_MUSIC_H__
#define __VOICE_MUSIC_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "voice_internal.h"

#define MUSIC_ID_CAP 256

typedef struct {
    bool (*active)(void);
    esp_err_t (*write_frame)(void *ctx, const uint8_t *packet, size_t len);
    void *ctx;
} voice_music_output_t;

// Streams one track from the OTA server into the existing speaker path. An
// empty id uses and advances the sequential cursor; a specified id leaves it alone.
esp_err_t voice_music_play(const char *id, size_t *next, uint8_t packet[VOICE_RX_OPUS_MAX],
                           const voice_music_output_t *output);

#endif
