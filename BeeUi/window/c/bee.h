// The boundary between Rattle and C. Every call takes plain numbers or a slice (address, length),
// keeps no pointer that it is given, and checks every length and index itself.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <wayland-client.h>

enum { EV_NONE, EV_CLOSE, EV_RESIZE, EV_MOVE, EV_BUTTON, EV_SCROLL, EV_KEY, EV_TEXT, EV_LEAVE, EV_PASTE, EV_COMPOSE, EV_WAKE }; // EV_COMPOSE: how many bytes of `bee_given` are its own

// window.c
extern struct wl_display *bee_display;
extern struct wl_surface *bee_surface;
extern int bee_w, bee_h;   // the window, in the measure of the compositor
extern int bee_pw, bee_ph; // the same in pixels
extern bool bee_headless;
extern uint32_t bee_serial; // of the last key or button, which the clipboard asks for
extern struct wl_data_device_manager *bee_data;
extern struct zwp_text_input_manager_v3 *bee_text_inputs;
bool bee_push(int kind, int a, int b, int c); // false: there was no room
void bee_uncompose(void);
void bee_frame_requested(void);
void bee_frame_dropped(void); // the present after it failed, so its callback never comes

// clip.c
struct pollfd;
enum { BEE_CLIP_FDS = 17 };
int bee_clip_fds(struct pollfd *f);
void bee_clip_run(void);
void bee_clip_seat(struct wl_seat *seat);
void bee_clip_close(void);
bool bee_is_typing(void);
void bee_push_text(const char *s);

// gpu.c
bool gpu_open(void);
void gpu_close(void);
