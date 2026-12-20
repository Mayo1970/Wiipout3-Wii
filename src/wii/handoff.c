#include "handoff.h"

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint8_t *data;
    size_t left;
} Offer;

struct Handoff {
    SDL_Mutex *lock;
    SDL_Condition *changed;
    Offer offer[2]; /* to the machine, to the host */
    bool closed;
};

Handoff *handoff_create(void)
{
    Handoff *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->lock = SDL_CreateMutex();
    h->changed = SDL_CreateCondition();
    if (h->lock && h->changed) return h;
    handoff_destroy(h);
    return NULL;
}

/* Called with the lock held. True when the offer has something to read. */
static bool wait_offer(Handoff *h, const Offer *offer)
{
    while (!offer->left && !h->closed) SDL_WaitCondition(h->changed, h->lock);
    return offer->left != 0;
}

static void taken(Handoff *h, Offer *offer, size_t bytes)
{
    offer->data += bytes;
    offer->left -= bytes;
    if (!offer->left) SDL_BroadcastCondition(h->changed);
}

bool handoff_transfer(Handoff *h, bool machine, void *data, size_t bytes, bool writing)
{
    if (!bytes) return true;
    Offer *offer = &h->offer[machine == writing];
    uint8_t *out = data;
    SDL_LockMutex(h->lock);
    if (writing) {
        if (!h->closed) {
            *offer = (Offer){data, bytes};
            SDL_BroadcastCondition(h->changed);
            while (offer->left && !h->closed) SDL_WaitCondition(h->changed, h->lock);
            bytes = offer->left;
            // The buffer is the caller's again, so a close must not leave it on offer.
            offer->left = 0;
        }
    } else {
        while (bytes && wait_offer(h, offer)) {
            const size_t n = SDL_min(bytes, offer->left);
            if (out) {
                memcpy(out, offer->data, n);
                out += n;
            }
            bytes -= n;
            taken(h, offer, n);
        }
    }
    SDL_UnlockMutex(h->lock);
    return bytes == 0;
}

const void *handoff_borrow(Handoff *h, size_t bytes)
{
    Offer *offer = &h->offer[1];
    SDL_LockMutex(h->lock);
    const uint8_t *data = wait_offer(h, offer) && offer->left >= bytes ? offer->data : NULL;
    if (data) taken(h, offer, bytes);
    SDL_UnlockMutex(h->lock);
    return data;
}

void handoff_close(Handoff *h)
{
    SDL_LockMutex(h->lock);
    h->closed = true;
    SDL_BroadcastCondition(h->changed);
    SDL_UnlockMutex(h->lock);
}

void handoff_destroy(Handoff *h)
{
    if (!h) return;
    SDL_DestroyCondition(h->changed);
    SDL_DestroyMutex(h->lock);
    free(h);
}
