#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
// Nets of nodes, as worn.rt makes them and net.glsl reads them. Shaders look at no length: so all that they will read is looked at here.
#define NET_WEAR 11u // six numbers of a box, whether there is a map, where the tape is, and how long the box is
#define NET_HEAD 6u  // how many words of orders, where the numbers are, and four arguments
#define NET_RAMP 12u
#define NET_PICTURE 22u
static inline bool net_arg(const uint32_t *w, size_t n, uint32_t numbers, uint32_t a) { (void)w; return !(a & 1u << 16) || a & 1u << 17 || (uint64_t)numbers + (uint64_t)(a & 0xffffu) * 3 + 3 <= n; }
static inline bool net_tape(const uint32_t *w, size_t n, uint32_t t) {
    if ((uint64_t)t + NET_HEAD > n) return false;
    const uint32_t many = w[t], numbers = w[t + 1], first = t + NET_HEAD;
    if ((uint64_t)first + many > n) return false;
    for (uint32_t k = 2; k < NET_HEAD; k++) if (!net_arg(w, n, numbers, w[t + k])) return false;
    for (uint32_t i = 0; i + 1 < many;) {
        const uint32_t head = w[first + i], args = head >> 24;
        if (args > 14 || i + 2 + args > many) return false;
        const uint32_t *a = w + first + i + 2;
        if ((head & 63) == NET_PICTURE) { if (args != 2 || !net_arg(w, n, numbers, a[0]) || a[1] > 256) return false; }
        else if ((head & 63) == NET_RAMP) { if (args != 3 || !net_arg(w, n, numbers, a[0]) || a[2] > 4096 || (uint64_t)numbers + ((uint64_t)(a[1] & 0xffffu) + a[2] * 2) * 3 > n) return false; }
        else for (uint32_t k = 0; k < args; k++) if (!net_arg(w, n, numbers, a[k])) return false;
        i += 2 + args;
    }
    return true;
}
// All that `count` things wear: one word in each, `each` words apart. 0 is nothing.
static inline bool net_sound(const uint32_t *w, size_t n, const uint32_t *wear, size_t count, size_t each) {
    if (!n || n > 1u << 28) return false;
    uint8_t *seen = 0; bool good = true;
    for (size_t i = 0; good && i < count; i++) {
        const uint32_t k = wear[i * each];
        if (!k) continue;
        if (!seen && !(seen = calloc(n, 1))) return false;
        if (k >= n || (uint64_t)k + NET_WEAR > n) { good = false; break; }
        const uint32_t t = w[k + 7];
        if (t >= n) { good = false; break; }
        if (!seen[t]) { good = net_tape(w, n, t); seen[t] = 1; }
    }
    free(seen);
    return good;
}
