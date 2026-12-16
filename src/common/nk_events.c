#include "nk_events.h"

#include <stddef.h>

static SDL_AtomicInt s_event_type;
static SDL_AtomicInt s_push_counts[NK_EVENT_KIND_COUNT];

uint32_t nk_events_init(void) {
    int existing = SDL_GetAtomicInt(&s_event_type);
    if (existing != 0) {
        return (uint32_t)existing;
    }
    if ((SDL_WasInit(SDL_INIT_EVENTS) & SDL_INIT_EVENTS) == 0) {
        return 0;
    }
    Uint32 reg = SDL_RegisterEvents(1);
    if (reg == 0 || reg == (Uint32)-1) {
        return 0;
    }
    if (!SDL_CompareAndSwapAtomicInt(&s_event_type, 0, (int)reg)) {
        return (uint32_t)SDL_GetAtomicInt(&s_event_type);
    }
    return reg;
}

uint32_t nk_events_type(void) {
    return (uint32_t)SDL_GetAtomicInt(&s_event_type);
}

bool nk_events_push(nk_event_kind kind, int32_t code, intptr_t data) {
    if (kind <= NK_EVENT_STATE_NONE || kind >= NK_EVENT_KIND_COUNT) {
        return false;
    }

    (void)SDL_AddAtomicInt(&s_push_counts[kind], 1);

    uint32_t ev_type = nk_events_init();
    if (ev_type == 0) {
        return false;
    }

    SDL_Event ev;
    SDL_zero(ev);
    ev.type = ev_type;
    ev.user.code = (Sint32)kind;
    ev.user.data1 = (void *)(intptr_t)code;
    ev.user.data2 = (void *)data;
    return SDL_PushEvent(&ev);
}

bool nk_events_decode(const SDL_Event *ev, nk_event_kind *out_kind, int32_t *out_code,
                      intptr_t *out_data) {
    uint32_t ev_type = nk_events_type();
    if (ev == NULL || ev_type == 0 || ev->type != ev_type) {
        return false;
    }
    int raw_kind = (int)ev->user.code;
    if (raw_kind <= (int)NK_EVENT_STATE_NONE || raw_kind >= (int)NK_EVENT_KIND_COUNT) {
        return false;
    }
    if (out_kind != NULL) {
        *out_kind = (nk_event_kind)raw_kind;
    }
    if (out_code != NULL) {
        *out_code = (int32_t)(intptr_t)ev->user.data1;
    }
    if (out_data != NULL) {
        *out_data = (intptr_t)ev->user.data2;
    }
    return true;
}

uint32_t nk_events_push_count(nk_event_kind kind) {
    if (kind <= NK_EVENT_STATE_NONE || kind >= NK_EVENT_KIND_COUNT) {
        return 0;
    }
    int val = SDL_GetAtomicInt(&s_push_counts[kind]);
    return val > 0 ? (uint32_t)val : 0U;
}

void nk_events_reset_for_test(void) {
    for (int i = 0; i < NK_EVENT_KIND_COUNT; i++) {
        (void)SDL_SetAtomicInt(&s_push_counts[i], 0);
    }
}
