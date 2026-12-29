#include "biox.h"

#include <stdlib.h>
#include <string.h>

/* Offsets survive relocation of the packed key buffer. Zero hash marks a
   vacant slot, so an empty key needs no special bucket. */
typedef struct bx_map_slot {
    uint64_t hash, value;
    size_t offset, len;
} slot;

static uint64_t hash_key(bx_slice key)
{
    /* FNV-1a, folding high bits down before masking to a slot index. */
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < key.len; ++i) {
        h ^= key.data[i];
        h *= UINT64_C(1099511628211);
    }
    h ^= h >> 32;
    return h ? h : 1;
}

static bx_slice key_at(const bx_map *map, const slot *s)
{
    return (bx_slice){s->len ? map->keys.data + s->offset : NULL, s->len};
}

/* Power-of-two capacity, at most 75% full, and no deletions: the first
   vacant slot ends the probe and is the insertion point for a miss. */
static size_t probe(const bx_map *map, bx_slice key, uint64_t hash)
{
    size_t mask = map->cap - 1;
    size_t i = (size_t)hash & mask;
    while (map->slots[i].hash) {
        const slot *s = &map->slots[i];
        if (s->hash == hash && bx_slice_equal(key_at(map, s), key))
            break;
        i = (i + 1) & mask;
    }
    return i;
}

bx_status bx_map_reserve(bx_map *map, size_t entries)
{
    if (entries <= map->cap - map->cap / 4)
        return BX_OK;
    size_t cap = map->cap ? map->cap : 16;
    while (entries > cap - cap / 4) {
        if (cap > SIZE_MAX / sizeof(slot) / 2)
            return BX_OVERFLOW;
        cap *= 2;
    }
    slot *slots = calloc(cap, sizeof *slots);
    if (!slots)
        return BX_NOMEM;
    for (size_t i = 0; i < map->cap; ++i) {
        slot s = map->slots[i];
        if (!s.hash)
            continue;
        size_t j = (size_t)s.hash & (cap - 1);
        while (slots[j].hash)
            j = (j + 1) & (cap - 1);
        slots[j] = s;
    }
    free(map->slots);
    map->slots = slots;
    map->cap = cap;
    return BX_OK;
}

bx_status bx_map_get(const bx_map *map, bx_slice key, uint64_t *value)
{
    if (key.len && !key.data)
        return BX_INVALID;
    if (!map->len)
        return BX_NOT_FOUND;
    const slot *s = &map->slots[probe(map, key, hash_key(key))];
    if (!s->hash)
        return BX_NOT_FOUND;
    *value = s->value;
    return BX_OK;
}

static bx_status update(bx_map *map, bx_slice key, uint64_t value, int add)
{
    if (key.len && !key.data)
        return BX_INVALID;
    uint64_t hash = hash_key(key);
    size_t i = map->cap ? probe(map, key, hash) : 0;
    if (map->cap && map->slots[i].hash) {
        slot *s = &map->slots[i];
        if (add && value > UINT64_MAX - s->value)
            return BX_OVERFLOW;
        s->value = add ? s->value + value : value;
        return BX_OK;
    }

    if (map->len == map->cap - map->cap / 4) {
        bx_status status = bx_map_reserve(map, map->len + 1);
        if (status != BX_OK)
            return status;
        i = probe(map, key, hash);
    }
    size_t offset = map->keys.len;
    bx_status status = bx_buf_append(&map->keys, key);
    if (status != BX_OK)
        return status;
    map->slots[i] = (slot){hash, value, offset, key.len};
    ++map->len;
    return BX_OK;
}

bx_status bx_map_put(bx_map *map, bx_slice key, uint64_t value)
{
    return update(map, key, value, 0);
}

bx_status bx_map_add(bx_map *map, bx_slice key, uint64_t delta)
{
    return update(map, key, delta, 1);
}

bx_status bx_map_next(const bx_map *map, size_t *cursor, bx_slice *key, uint64_t *value)
{
    while (*cursor < map->cap) {
        const slot *s = &map->slots[(*cursor)++];
        if (s->hash) {
            *key = key_at(map, s);
            *value = s->value;
            return BX_OK;
        }
    }
    return BX_EOF;
}

void bx_map_clear(bx_map *map)
{
    if (map->len)
        memset(map->slots, 0, map->cap * sizeof *map->slots);
    map->len = 0;
    bx_buf_clear(&map->keys);
}

void bx_map_free(bx_map *map)
{
    free(map->slots);
    bx_buf_free(&map->keys);
    *map = (bx_map){0};
}
