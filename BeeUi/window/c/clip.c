// The clipboard, and the input method (for accents and the scripts of Asia).
// Another program may be slow or never answer, so nothing here waits for one.
#define _GNU_SOURCE
#include "bee.h"
#include "window/text-input-unstable-v3.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { LARGEST = 1 << 20, WRITERS = BEE_CLIP_FDS - 1 }; // bytes of text, either way

// ---- the clipboard
static struct wl_data_device *device;
static struct wl_data_source *source; // while the clipboard is ours
static int crossing; // copies of ours that the compositor hasn't confirmed yet
static char *own; static size_t own_n;
static char *got; static size_t got_n; // what was pasted last
static int reader = -1; static char *in; static size_t in_n;
static struct { int fd; char *text; size_t n, at; unsigned age; } out[WRITERS];
static unsigned ages;
static char marker[48]; // a kind that only our own offers have

// An offer of another program: its data is a number, one bit for each kind of text it has.
static const char *const KINDS[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};
static struct wl_data_offer *offer, *dragged;
static void offer_kind(void *d, struct wl_data_offer *o, const char *kind) {
    uintptr_t has = (uintptr_t)wl_data_offer_get_user_data(o);
    for (int i = 0; i < 3; i++) if (!strcmp(kind, KINDS[i])) has |= 1u << i;
    if (*marker && !strcmp(kind, marker)) has |= 8;
    wl_data_offer_set_user_data(o, (void *)has);
}
static void offer_actions(void *d, struct wl_data_offer *o, uint32_t a) {}
static const struct wl_data_offer_listener offer_l = {offer_kind, offer_actions, offer_actions};
static void forget(struct wl_data_offer **o) { if (*o) { wl_data_offer_destroy(*o); *o = 0; } }
static void dd_offer(void *d, struct wl_data_device *dd, struct wl_data_offer *o) { wl_data_offer_add_listener(o, &offer_l, 0); }
// Nothing can be dropped on us yet, so what is dragged over is only let go.
static void dd_enter(void *d, struct wl_data_device *dd, uint32_t s, struct wl_surface *f, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o) { forget(&dragged); dragged = o; }
static void dd_leave(void *d, struct wl_data_device *dd) { forget(&dragged); }
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void dd_drop(void *d, struct wl_data_device *dd) { forget(&dragged); }
static void dd_selection(void *d, struct wl_data_device *dd, struct wl_data_offer *o) {
    forget(&offer); offer = o;
    // Another's, so ours is over, also if nobody told us. But one from before ours may still be on its way.
    if (o && source && !crossing && !((uintptr_t)wl_data_offer_get_user_data(o) & 8)) { wl_data_source_destroy(source); source = 0; }
}
static const struct wl_data_device_listener dd_l = {dd_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_selection};

static void src_target(void *d, struct wl_data_source *s, const char *m) {}
static void write_on(int i);
static void src_send(void *d, struct wl_data_source *s, const char *m, int32_t fd) {
    // A place for it; if none is free, that of who has been reading the longest and may never end.
    int i = 0;
    for (int k = 0; k < WRITERS; k++) { if (!out[k].text) { i = k; break; } if (ages - out[k].age > ages - out[i].age) i = k; }
    if (out[i].text) { close(out[i].fd); free(out[i].text); out[i].text = 0; }
    // A copy: the clipboard may change before the other has read it all.
    int flags = fcntl(fd, F_GETFL);
    if (s != source || !own_n || flags < 0 || !(out[i].text = malloc(own_n))) { close(fd); return; }
    memcpy(out[i].text, own, own_n);
    out[i].fd = fd; out[i].n = own_n; out[i].at = 0; out[i].age = ages++;
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    write_on(i); // most is gone at once, and then its place is free again
}
static void src_gone(void *d, struct wl_data_source *s) { wl_data_source_destroy(s); if (s == source) source = 0; }
static void src_nothing(void *d, struct wl_data_source *s) {}
static void src_action(void *d, struct wl_data_source *s, uint32_t a) {}
static const struct wl_data_source_listener src_l = {src_target, src_send, src_gone, src_nothing, src_nothing, src_action};

static void crossed(void *d, struct wl_callback *c, uint32_t t) { wl_callback_destroy(c); if (crossing) crossing--; }
static const struct wl_callback_listener crossed_l = {crossed};

static bool keep(char **to, size_t *to_n, const void *text, size_t n) {
    char *m = malloc(n ? n : 1);
    if (!m) return false;
    memcpy(m, text, n);
    free(*to); *to = m; *to_n = n;
    return true;
}
void bee_copy(const uint8_t *text, size_t n) {
    if (!n || n > LARGEST || !keep(&own, &own_n, text, n)) return;
    if (!device || !bee_data) return; // no window: it is only for ourselves
    if (source) { wl_data_source_destroy(source); source = 0; }
    source = wl_data_device_manager_create_data_source(bee_data);
    wl_data_source_add_listener(source, &src_l, 0);
    for (int i = 0; i < 3; i++) wl_data_source_offer(source, KINDS[i]);
    if (!*marker) snprintf(marker, sizeof marker, "application/x-bee-%d", (int)getpid());
    wl_data_source_offer(source, marker);
    wl_data_device_set_selection(device, source, bee_serial);
    struct wl_callback *c = wl_display_sync(bee_display);
    if (c) { crossing++; wl_callback_add_listener(c, &crossed_l, 0); }
}
static void read_end(bool whole) {
    if (reader >= 0) close(reader);
    reader = -1;
    if (whole && in_n && keep(&got, &got_n, in, in_n)) bee_push(EV_PASTE, 0, 0, 0);
    free(in); in = 0; in_n = 0;
}
// EV_PASTE follows when the text is here; it never does if there is none.
void bee_paste(void) {
    if (source || !device) { if (own_n && keep(&got, &got_n, own, own_n)) bee_push(EV_PASTE, 0, 0, 0); return; }
    if (!offer) return;
    uintptr_t has = (uintptr_t)wl_data_offer_get_user_data(offer);
    int kind = has & 1 ? 0 : has & 2 ? 1 : has & 4 ? 2 : -1, p[2];
    if (kind < 0) return;
    read_end(false);
    if (!(in = malloc(LARGEST))) return;
    if (pipe2(p, O_CLOEXEC) < 0) { read_end(false); return; }
    fcntl(p[0], F_SETFL, O_NONBLOCK); // ours only: the other's end stays as it expects it
    wl_data_offer_receive(offer, KINDS[kind], p[1]);
    wl_display_flush(bee_display);
    close(p[1]);
    reader = p[0];
}
size_t bee_pasted(uint8_t *to, size_t n) { if (got_n && n >= got_n) memcpy(to, got, got_n); return got_n; }

static void write_on(int i) {
    while (out[i].text) {
        ssize_t w = write(out[i].fd, out[i].text + out[i].at, out[i].n - out[i].at);
        if (w > 0) out[i].at += (size_t)w;
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && errno == EAGAIN) break;
        if (w <= 0 || out[i].at == out[i].n) { close(out[i].fd); free(out[i].text); out[i].text = 0; }
    }
}
int bee_clip_fds(struct pollfd *f) { // up to BEE_CLIP_FDS
    int n = 0;
    if (reader >= 0) f[n++] = (struct pollfd){reader, POLLIN, 0};
    for (int i = 0; i < WRITERS; i++) if (out[i].text) f[n++] = (struct pollfd){out[i].fd, POLLOUT, 0};
    return n;
}
void bee_clip_run(void) {
    while (reader >= 0) {
        if (in_n == LARGEST) { read_end(true); break; } // the rest is left out
        ssize_t r = read(reader, in + in_n, LARGEST - in_n);
        if (r > 0) { in_n += (size_t)r; continue; }
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 && errno == EAGAIN) break;
        read_end(r == 0);
    }
    for (int i = 0; i < WRITERS; i++) write_on(i);
}

// ---- the input method
static struct zwp_text_input_v3 *input;
static bool entered, enabled;
static int32_t typing; // which field; 0: none
static uint32_t commits, from; // what is of before `from` was meant for another field
static char *given; static size_t given_n; // text that it gave, and nobody took yet
static int32_t box[4];
static char *mark; static size_t mark_n; // what it shows, but hasn't given yet
static char *next_mark, *next_text; // up to its `done`

static void commit(void) { zwp_text_input_v3_commit(input); commits++; }
static void tell(void) {
    if (!input || !entered || (typing != 0) == enabled) return;
    if (typing) {
        zwp_text_input_v3_enable(input);
        zwp_text_input_v3_set_content_type(input, ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE, ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
        zwp_text_input_v3_set_cursor_rectangle(input, box[0], box[1], box[2], box[3]);
    } else zwp_text_input_v3_disable(input);
    enabled = typing != 0;
    commit();
}
static void set_mark(const char *s) {
    size_t n = s ? strnlen(s, 4000) : 0;
    if (!n && !mark_n) return;
    if (keep(&mark, &mark_n, s ? s : "", n)) bee_push(EV_COMPOSE, 0, 0, 0);
}
static void give(const char *s) {
    size_t n = strlen(s);
    if (!n || n > LARGEST || given_n > LARGEST) return;
    char *m = realloc(given, given_n + n);
    if (!m) return;
    memcpy(m + given_n, s, n); given = m;
    if (bee_push(EV_COMPOSE, (int)n, 0, 0)) given_n += n; // or else nobody would ever take it
}
// The first `n` bytes of it, which are then gone.
size_t bee_given(uint8_t *to, size_t n) {
    if (n > given_n) n = given_n;
    if (n) { memcpy(to, given, n); memmove(given, given + n, given_n - n); given_n -= n; }
    return n;
}
static void ti_enter(void *d, struct zwp_text_input_v3 *t, struct wl_surface *s) {
    entered = true; enabled = false;
    // Some compositors still count the field as on from before the leave, and then on again is no news to them.
    if (typing) { zwp_text_input_v3_disable(t); commit(); }
    tell();
}
static void ti_leave(void *d, struct zwp_text_input_v3 *t, struct wl_surface *s) {
    // It takes no requests now.
    entered = enabled = false; set_mark(0);
}
static void ti_mark(void *d, struct zwp_text_input_v3 *t, const char *s, int32_t a, int32_t b) { free(next_mark); next_mark = s ? strdup(s) : 0; }
static void ti_text(void *d, struct zwp_text_input_v3 *t, const char *s) { free(next_text); next_text = s ? strdup(s) : 0; }
static void ti_delete(void *d, struct zwp_text_input_v3 *t, uint32_t a, uint32_t b) {} // only for who tells it the text around the caret
void bee_push_text(const char *s) { // UTF-8 that may be broken: then what is broken is skipped
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
        int more = *p >= 0xf0 && *p < 0xf8 ? 3 : *p >= 0xe0 && *p < 0xf0 ? 2 : *p >= 0xc0 && *p < 0xe0 ? 1 : 0;
        uint32_t c = more == 3 ? *p & 7u : more == 2 ? *p & 15u : more == 1 ? *p & 31u : *p;
        bool good = more || *p < 0x80;
        p++;
        for (; more && (*p & 0xc0) == 0x80; more--) c = c << 6 | (*p++ & 63u);
        if (good && !more && c >= 32 && c != 127) bee_push(EV_TEXT, (int)c, 0, 0);
    }
}
static void ti_done(void *d, struct zwp_text_input_v3 *t, uint32_t serial) {
    if (typing && (int32_t)(serial - from) >= 0) { if (next_text) give(next_text); set_mark(next_mark); }
    free(next_text); free(next_mark); next_text = next_mark = 0;
}
static const struct zwp_text_input_v3_listener ti_l = {.enter = ti_enter, .leave = ti_leave, .preedit_string = ti_mark, .commit_string = ti_text, .delete_surrounding_text = ti_delete, .done = ti_done};

// The field `id` is typed in, and its caret is here, in the window's own measure; 0: none is.
void bee_typing(int32_t id, int32_t x, int32_t y, int32_t w, int32_t h) {
    bool moved = box[0] != x || box[1] != y || box[2] != w || box[3] != h;
    if (id) { box[0] = x; box[1] = y; box[2] = w; box[3] = h; }
    if (typing != id) {
        // Nothing that was begun in one field goes on in another: no accent, no word, no paste.
        bee_uncompose(); read_end(false); set_mark(0);
        typing = 0; tell();
        typing = id; tell();
        from = commits;
    } else if (id && moved && input && enabled) { zwp_text_input_v3_set_cursor_rectangle(input, x, y, w, h); commit(); }
}
bool bee_is_typing(void) { return typing != 0; }
size_t bee_mark(uint8_t *to, size_t n) { if (mark_n && n >= mark_n) memcpy(to, mark, mark_n); return mark_n; }

void bee_clip_seat(struct wl_seat *seat) {
    if (bee_data && !device) { device = wl_data_device_manager_get_data_device(bee_data, seat); wl_data_device_add_listener(device, &dd_l, 0); }
    if (bee_text_inputs && !input) { input = zwp_text_input_manager_v3_get_text_input(bee_text_inputs, seat); zwp_text_input_v3_add_listener(input, &ti_l, 0); }
}
void bee_clip_close(void) {
    read_end(false);
    for (int i = 0; i < WRITERS; i++) if (out[i].text) { close(out[i].fd); free(out[i].text); out[i].text = 0; }
    // The objects go with the connection.
    device = 0; source = 0; crossing = 0; offer = dragged = 0; input = 0;
}
