// Follows light on the GPU's ray hardware, a little in each frame, so that the window never waits for it.
// It keeps no pointer that it is given, and checks every length and index: shaders get addresses, and nothing stops them.
#include "nets.h"
#include "trace.h"
#include "pictures.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAMES BEE_FRAMES
#define THING 44u // words, as in plan.rt and trace.glsl
#define MATTER 16u
#define LAMP 24u
#define CAMERA 20u
#define JOBS 8u
#define LEVELS 5u // the coarsest first: one ray for 16 by 16 pixels
#define GRAIN 32u // bytes for a pixel
#define TABLES (257u + 1024u + 32u + 1024u) // numbers that are always there
#define BATCH 3000000u // triangles in one frame

typedef struct { VkBuffer b; VkDeviceMemory m; VkDeviceSize size; VkDeviceAddress at; } Room; // on the GPU alone
typedef struct { VkAccelerationStructureKHR as; Room room; VkDeviceAddress at; bool built; } Tree;
typedef struct { Tree t; Room r; BeeBuf b; uint32_t frame; } Gone;
typedef struct { uint32_t w, h, step; VkDeviceSize at; } Level; // each pixel of it is step by step of the view; `at`: in the room, in bytes
typedef struct {
    float camera[CAMERA]; uint32_t w, h; Room room, clean; Level level[LEVELS]; uint32_t levels;
    uint32_t now, row, done, shown; // the level that is worked at, how far; samples of each pixel at the finest; the best that is complete, + 1
    uint32_t cleaned, cleaned_at; // the level without its grain, + 1; and with how many samples it had
    bool fresh; // it has to begin anew
    uint64_t tried; // the frame in which there was no room for it
} Job;
typedef struct { uint64_t tree, things, matters, lamps, numbers, sky, parts, rows, nets, spare; float eye[4], right[4], up[4], back[4], plain[4], turn[4]; uint32_t size[4], grid[4], flags[4]; } Said; // as in trace.glsl
typedef struct { uint64_t job, grains; uint32_t first, count, row, rows, step, wide, high, fresh; uint64_t calm; } Go;

static VkDevice dev; static VkPhysicalDevice phys; static bool rays, fast;
static PFN_vkCreateAccelerationStructureKHR create_as; static PFN_vkDestroyAccelerationStructureKHR destroy_as; static PFN_vkCmdBuildAccelerationStructuresKHR build_as;
static PFN_vkGetAccelerationStructureBuildSizesKHR sizes_as; static PFN_vkGetAccelerationStructureDeviceAddressKHR address_as;
static uint32_t scratch_step; static float ns_per_tick; static uint64_t tick_mask;
static VkPipelineLayout layout, show_layout; static VkPipeline trace_pipe, show_pipe, clean_pipe; static bool denoise; static VkQueryPool queries;
// On some GPUs the tracer is faster as the one shader of a ray tracing pipeline, which still asks by itself what each ray meets: `piped`.
static bool piped; static VkPipeline ray_pipe; static BeeBuf ray_table; static VkStridedDeviceAddressRegionKHR ray_gen; static PFN_vkCmdTraceRaysKHR trace_rays;
static VkPipelineStageFlags2 cs_stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; static VkShaderStageFlags push_stages = VK_SHADER_STAGE_COMPUTE_BIT;
static Tree *blas; static uint32_t blas_n; static Room scratch;
static Gone *gone; static uint32_t gone_n, gone_room;
// The scene, as it was given.
typedef struct {
    uint32_t *things, *nets; float *matters, *lamps, *numbers; uint32_t nets_n, things_n, matters_n, lamps_n, numbers_n, version, built, full /* the version there was no room for */; float plain[3], turn[4]; bool thin; uint32_t bounces, samples;
    struct { BeeBuf dots, tables; uint32_t grid[4]; bool light, there; } sky;
    struct { BeeBuf things, matters, lamps, numbers, nets, instances, jobs; uint32_t version; } frame[FRAMES];
    Tree tree;
} Scene;
static Scene live, still_life; // what the views show; and what a picture is made of, which stays as it was
static double paths_of[FRAMES];
static Job job[JOBS], shot; static uint32_t jobs; static BeeBuf bath; // how light becomes a picture, as bath.rt has it in numbers
#define BATH (8u + 4u * 65u + 13u + 6u + 4u * (5u + 1025u))
static uint32_t rounds, done_a, done_b; // of the picture: passes over it; and samples in each of its halves
static struct { BeeBuf b; bool asked, there; uint32_t frame, a, b_, form /* 0 all of both halves; 1 the light alone, and that without its grain; 2 the light alone */; } back; // on its way to the processor
// The grain goes out of a picture on the GPU too, where that can do it: tidy.comp and fit.comp, which do what clean.rt does.
// What they need, and how far they are. `out`: for each pixel the light of both halves together, then that without its grain.
static struct { bool asked, want; Room sheet, spare, out; uint32_t across, down, stage /* 0 nothing yet; 1 it is at the first half, 2 at the second; 3 done */, row; } neat;
static bool neat_can, doubles; static VkPipeline tidy_pipe, fit_pipe, calm_pipe;
// Tiles of the picture that have little grain left get no more rays, as the processor has it (film.rt): a mark for each tile
// of 32 by 32 pixels, which calm.comp sets after every pass; and how little that is. The marks are read here too, to know
// how much there is to do in a frame: a little late, which only means that a frame may do less than it could.
static struct { BeeBuf marks; VkDeviceAddress at; float noise; } calm;
#define IDLE 0.1 // what a pixel of such a tile takes for each time it is asked, in rays
// Pictures follow each other, as the frames of a film do: the room of one is kept for the next of that size.
static bool keeps;
// What the picture before had, for the next one of that size, while `keeps` says so: making so much room takes long.
static struct { Room room, sheet, spare, out; BeeBuf back; uint32_t w, h; bool whole; } kept;
#define TILE 16u // pixels on a side of what a group of threads in fit.comp takes
#define GROUP 8u // and how many places it looks at between two waits: both as in fit.comp
static double fit_cost = 3e-3, fits_of[FRAMES]; static bool fit_more[FRAMES]; // such a frame did other things too: it says nothing of what a tile takes // milliseconds for such a tile; and how many of those a frame did
static double cost = 2e-5; // milliseconds for one ray and all that comes of it
static double idle_of[FRAMES]; // how much of what a frame did was tiles that get no more rays: such a frame says little of what a ray takes
static bool timed; // it was measured once: the first guess is for a slow GPU
static uint32_t still; // frames since something changed

static void room_free(Room *r) { vkDestroyBuffer(dev, r->b, 0); vkFreeMemory(dev, r->m, 0); *r = (Room){}; }
static VkDeviceAddress address(VkBuffer b) { return vkGetBufferDeviceAddress(dev, &(VkBufferDeviceAddressInfo){.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b}); }
static bool room_new(Room *r, VkDeviceSize size, VkBufferUsageFlags use) {
    *r = (Room){.size = size};
    if (vkCreateBuffer(dev, &(VkBufferCreateInfo){.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = use | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT}, 0, &r->b) != VK_SUCCESS) { *r = (Room){}; return false; }
    VkMemoryRequirements q; vkGetBufferMemoryRequirements(dev, r->b, &q);
    VkPhysicalDeviceMemoryProperties mem; vkGetPhysicalDeviceMemoryProperties(phys, &mem);
    for (uint32_t t = 0; t < mem.memoryTypeCount && !r->m; t++) if (q.memoryTypeBits >> t & 1 && mem.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
        if (vkAllocateMemory(dev, &(VkMemoryAllocateInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &(VkMemoryAllocateFlagsInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT}, .allocationSize = q.size, .memoryTypeIndex = t}, 0, &r->m) != VK_SUCCESS) r->m = 0;
    if (!r->m || vkBindBufferMemory(dev, r->b, r->m, 0) != VK_SUCCESS) { room_free(r); return false; }
    r->at = address(r->b);
    return true;
}
// The GPU may still use it.
static void later(Tree t, Room r, BeeBuf b) {
    if (!t.as && !r.b && !b.b) return;
    if (gone_n == gone_room) {
        Gone *g = realloc(gone, (gone_room * 2 + 16) * sizeof(Gone));
        if (!g) { vkDeviceWaitIdle(dev); destroy_as(dev, t.as, 0); room_free(&t.room); room_free(&r); bee_buf_free(&b); return; }
        gone = g; gone_room = gone_room * 2 + 16;
    }
    gone[gone_n++] = (Gone){t, r, b, bee_frames()};
}
static bool room(BeeBuf *b, size_t size, VkBufferUsageFlags use) {
    if (b->b && b->size >= size) return true;
    bee_buf_free(b);
    return bee_buf_new(b, size + size / 2 + 256, use | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
}
// The picture goes, and all that was made for it, once the GPU is done with it.
static void scrap(void) {
    later((Tree){}, shot.room, back.b); later((Tree){}, neat.sheet, (BeeBuf){}); later((Tree){}, neat.spare, (BeeBuf){}); later((Tree){}, neat.out, (BeeBuf){}); later((Tree){}, (Room){}, calm.marks);
    shot = (Job){}; back.b = (BeeBuf){}; memset(&neat, 0, sizeof neat); memset(&calm, 0, sizeof calm);
}
static void forget(void) { later((Tree){}, kept.room, kept.back); later((Tree){}, kept.sheet, (BeeBuf){}); later((Tree){}, kept.spare, (BeeBuf){}); later((Tree){}, kept.out, (BeeBuf){}); memset(&kept, 0, sizeof kept); }
static void again(const Scene *s) { if (s != &live) return; for (uint32_t i = 0; i < JOBS; i++) job[i].fresh = true; still = 0; }
static Scene *which(uint32_t k) { return k ? &still_life : &live; }
static void *copied(const void *p, size_t bytes) { void *q = malloc(bytes + 4); if (q && bytes) memcpy(q, p, bytes); return q; }

// ---- what Rattle calls
// 0 no; 1 yes; 2 faster than the processor would.
int32_t bee_trace_can(void) { return rays ? 1 + fast : 0; }
// The scene in numbers. `how`: plain sky, sine, cosine, strength and mean of the photograph, whether light can pass
// something, bounces, samples. 1 fine; 0 it isn't sound, or there is no room.
int32_t bee_trace_scene(uint32_t k, const uint32_t *t, size_t tn, const float *m, size_t mn, const float *l, size_t ln, const float *n, size_t nn, const uint32_t *w, size_t wn, const float *how, size_t hn) {
    Scene *x = which(k);
    if (!rays || tn % THING || mn % MATTER || ln % LAMP || hn != 10 || tn / THING > 1u << 22 || mn > 1u << 28 || ln > 1u << 28 || nn > 1u << 29 || nn < TABLES || !net_sound(w, wn, t + 42, tn / THING, THING)) return 0;
    for (size_t i = 0; i < tn; i += THING) {
        BeeShape s;
        if (!bee_view_shape(t[i + 24], &s) || t[i + 28] >= mn / MATTER || (t[i + 29] != UINT32_MAX && t[i + 29] >= ln / LAMP) || (t[i + 36] & 0xffffu) > BEE_PICTURES || (t[i + 36] >> 16 == 3 && !s.map)) return 0;
    }
    for (size_t i = 0; i < mn; i += MATTER) for (int k = 13; k < 16; k++) if (!(m[i + k] >= 0 && (double)m[i + k] + 1024 <= (double)nn)) return 0;
    for (size_t i = 0; i < ln; i += LAMP) {
        uint32_t first, many; memcpy(&first, l + i + 19, 4); memcpy(&many, l + i + 22, 4);
        if (!(l[i + 3] >= 0 && l[i + 3] <= 5) || (l[i + 3] == 4 && (!many || first > nn || (uint64_t)many * 10 > nn - first)) || (l[i + 3] == 5 && !x->sky.there)) return 0;
    }
    uint32_t *a = copied(t, tn * 4); float *b = copied(m, mn * 4), *c = copied(l, ln * 4), *d = copied(n, nn * 4); uint32_t *e = copied(w, wn * 4);
    if (!a || !b || !c || !d || !e) { free(a); free(b); free(c); free(d); free(e); return 0; }
    free(x->nets); x->nets = e; x->nets_n = (uint32_t)wn;
    free(x->things); free(x->matters); free(x->lamps); free(x->numbers);
    x->things = a; x->matters = b; x->lamps = c; x->numbers = d;
    x->things_n = (uint32_t)(tn / THING); x->matters_n = (uint32_t)mn; x->lamps_n = (uint32_t)(ln / LAMP); x->numbers_n = (uint32_t)nn;
    memcpy(x->plain, how, 12); memcpy(x->turn, how + 3, 16);
    x->thin = how[7] > 0.5f; x->bounces = how[8] < 64 ? (uint32_t)how[8] : 64; x->samples = how[9] >= 1 && how[9] < 1e6f ? (uint32_t)how[9] : 1;
    x->version++; again(x);
    return 1;
}
// A photograph all around, four bytes a pixel, with its tables; or none.
int32_t bee_trace_sky(uint32_t k, const uint8_t *d, size_t dn, uint32_t w, uint32_t h, int32_t light, const float *parts, size_t pn, const float *rows, size_t rn) {
    if (!rays) return 0;
    Scene *x = which(k);
    later((Tree){}, (Room){}, x->sky.dots); later((Tree){}, (Room){}, x->sky.tables);
    memset(&x->sky, 0, sizeof x->sky);
    free(x->things); free(x->lamps); x->things = 0; x->lamps = 0; x->things_n = x->lamps_n = 0; x->version++; again(x); // it may ask for the old one
    if (!dn) return 1;
    if (!w || !h || w > 1u << 16 || h > 1u << 16 || dn != (size_t)w * h * 4 || !rn || pn % rn || !pn || pn > 1u << 24) return 0;
    if (!bee_buf_new(&x->sky.dots, dn, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false)) return 0;
    if (!bee_buf_new(&x->sky.tables, (pn + rn) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false)) { bee_buf_free(&x->sky.dots); return 0; }
    memcpy(x->sky.dots.p, d, dn); memcpy(x->sky.tables.p, parts, pn * 4); memcpy((float *)x->sky.tables.p + pn, rows, rn * 4);
    x->sky.grid[0] = w; x->sky.grid[1] = h; x->sky.grid[2] = (uint32_t)(pn / rn); x->sky.grid[3] = (uint32_t)rn; x->sky.light = light != 0; x->sky.there = true;
    return 1;
}
// What each traced view shows: from where (20 numbers), then how wide and high it is; and with which film, or nothing if that is as before.
int32_t bee_trace_views(const float *v, size_t n, const float *tone, size_t tn, uint32_t denoise_) {
    if (denoise != (denoise_ != 0)) { denoise = denoise_ != 0; for (uint32_t i = 0; i < JOBS; i++) job[i].cleaned = 0; }
    if (n % (CAMERA + 2) || (tn && tn != BATH)) return 0;
    int32_t fine = 1;
    if (tn && rays) {
        BeeBuf b = {};
        if (bee_buf_new(&b, BATH * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false)) { memcpy(b.p, tone, BATH * 4); later((Tree){}, (Room){}, bath); bath = b; } else fine = 0;
    }
    jobs = (uint32_t)(n / (CAMERA + 2)) < JOBS ? (uint32_t)(n / (CAMERA + 2)) : JOBS;
    for (uint32_t i = 0; i < jobs; i++, v += CAMERA + 2) {
        Job *j = &job[i];
        const uint32_t w = v[CAMERA] >= 1 && v[CAMERA] < 16384 ? (uint32_t)v[CAMERA] : 1, h = v[CAMERA + 1] >= 1 && v[CAMERA + 1] < 16384 ? (uint32_t)v[CAMERA + 1] : 1;
        if (j->room.b && j->w == w && j->h == h && !memcmp(j->camera, v, sizeof j->camera)) continue;
        if (rays && !j->room.b && j->tried && j->w == w && j->h == h && bee_frames() - j->tried < 120) continue;
        memcpy(j->camera, v, sizeof j->camera);
        if (!j->room.b || j->w != w || j->h != h) {
            later((Tree){}, j->room, (BeeBuf){}); later((Tree){}, j->clean, (BeeBuf){}); j->room = j->clean = (Room){}; j->cleaned = 0;
            VkDeviceSize at = 0;
            j->levels = LEVELS; j->w = w; j->h = h; j->shown = 0;
            for (uint32_t k = 0; k < LEVELS; k++) { const uint32_t s = 1u << (LEVELS - 1 - k); j->level[k] = (Level){(w + s - 1) / s, (h + s - 1) / s, s, at}; at += (VkDeviceSize)j->level[k].w * j->level[k].h * GRAIN; at = (at + 255) / 256 * 256; }
            // Without room for its light it is shown as Material does.
            if (rays && !room_new(&j->room, at, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) { j->room = (Room){}; j->fresh = false; j->tried = bee_frames() + 1; continue; }
            // Without room for it the grain is shown.
            if (rays) room_new(&j->clean, (VkDeviceSize)w * h * 24 + 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        }
        j->fresh = true; still = 0;
    }
    for (uint32_t i = jobs; i < JOBS; i++) if (job[i].room.b) { later((Tree){}, job[i].room, (BeeBuf){}); later((Tree){}, job[i].clean, (BeeBuf){}); job[i] = (Job){}; }
    return fine;
}
// Whether there is more to do; the least samples that a view has; and what one ray takes, in a thousandth of a nanosecond.
void bee_trace_state(uint32_t *out, size_t n) {
    if (n < 3) return;
    out[0] = 0; out[1] = UINT32_MAX; out[2] = (uint32_t)(cost * 1e9); if (n > 3) out[3] = 0;
    if (!rays) return;
    if (n > 3) { if (live.full && live.full == live.version) out[3] = UINT32_MAX; else for (uint32_t i = 0; i < jobs; i++) if (!job[i].room.b) out[3] |= 1u << i; }
    if (live.full && live.full == live.version) return;
    for (uint32_t i = 0; i < jobs; i++) if (job[i].room.b) { if (job[i].fresh || job[i].done < live.samples) out[0] = live.things != 0; if (job[i].done < out[1]) out[1] = job[i].fresh ? 0 : job[i].done; }
}

// A picture of the second scene: from where, how large; or none. 1 fine; 0 there is no room.
// `clean_`: its grain is to go out at the end; `noise`: how little grain a tile has that gets no more rays, or 0.
int32_t bee_trace_picture(const float *v, size_t n, uint32_t w, uint32_t h, uint32_t clean_, float noise) {
    // The GPU may still be at the last one: but what it does, it does in the order in which it was told.
    if (shot.room.b && keeps) { forget(); kept.room = shot.room; kept.back = back.b; kept.sheet = neat.sheet; kept.spare = neat.spare; kept.out = neat.out; kept.w = shot.w; kept.h = shot.h; kept.whole = neat.want; shot.room = (Room){}; back.b = (BeeBuf){}; memset(&neat, 0, sizeof neat); }
    scrap();
    back.asked = back.there = false; back.form = 0; rounds = done_a = done_b = 0;
    if (!n) return 1;
    if (!rays || n != CAMERA || !w || !h || w > 32768 || h > 32768) return 0;
    const VkDeviceSize half = (VkDeviceSize)w * h * GRAIN;
    const bool again_ = kept.room.b && kept.w == w && kept.h == h;
    if (again_) { shot.room = kept.room; back.b = kept.back; kept.room = (Room){}; kept.back = (BeeBuf){}; }
    else if (!room_new(&shot.room, half * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) { shot.room = (Room){}; return 0; }
    else if (!bee_buf_new(&back.b, half * 2, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) { room_free(&shot.room); back.b = (BeeBuf){}; return 0; }
    memcpy(shot.camera, v, sizeof shot.camera); shot.w = w; shot.h = h; shot.levels = 2;
    shot.level[0] = (Level){w, h, 1, 0}; shot.level[1] = (Level){w, h, 1, half};
    // Its grain goes out here too, if there is room for that: or the processor does it. A shader counts in 32 bits.
    const uint64_t across = (w + TILE - 1) / TILE * TILE + 24, down = (h + TILE - 1) / TILE * TILE + 24;
    neat.asked = clean_ != 0;
    if (clean_ && neat_can && across * down <= 700000000u) {
        neat.across = (uint32_t)across; neat.down = (uint32_t)down;
        if (again_ && kept.whole) { neat.sheet = kept.sheet; neat.spare = kept.spare; neat.out = kept.out; kept.sheet = kept.spare = kept.out = (Room){}; neat.want = true; }
        else neat.want = room_new(&neat.sheet, across * down * 96, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) && room_new(&neat.spare, (VkDeviceSize)w * h * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) && room_new(&neat.out, (VkDeviceSize)w * h * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        if (!neat.want) { room_free(&neat.sheet); room_free(&neat.spare); room_free(&neat.out); }
    }
    // What the processor is shown of it needs a little room of its own: without that it gets all there is, as much as that is.
    if (!neat.want && tidy_pipe && (uint64_t)w * h <= 800000000u) {
        if (again_ && kept.out.b && !kept.whole) { neat.out = kept.out; kept.out = (Room){}; }
        else if (!room_new(&neat.out, (VkDeviceSize)w * h * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) neat.out = (Room){};
    }
    forget();
    // No tile is calm yet. The marks are new for each picture: the GPU may still be writing those of the last one.
    if (noise > 0 && calm_pipe && bee_buf_new(&calm.marks, (VkDeviceSize)((w + 31) / 32) * ((h + 31) / 32) * 4 + 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true)) { memset(calm.marks.p, 0, calm.marks.size); calm.at = address(calm.marks.b); calm.noise = noise; } else calm.marks = (BeeBuf){};
    return 1;
}
// How many samples are done, and of how many; whether it can't go on.
// Whether something waits to be given back, which happens a few frames after the GPU is done with it: so some more frames
// should follow, or it would stay until something else makes one.
uint32_t bee_trace_owes(void) { return rays && gone_n > 0; }
// `on`: pictures of one size follow each other from now on, as in a film, and each takes over the room of the one before it.
void bee_trace_keep(uint32_t on) { keeps = on != 0; if (!keeps) forget(); }
// And whether what was asked for is there; and how many numbers a pixel that is: see bee_trace_read.
void bee_trace_goes(uint32_t *out, size_t n) { if (n < 3) return; out[0] = shot.done; out[1] = still_life.samples; out[2] = !shot.room.b; if (n > 3) out[3] = back.there && bee_frames() - back.frame > FRAMES; if (n > 4) out[4] = back.form == 1 ? 8 : back.form == 2 ? 4 : 16; }
void bee_trace_ask(void) { if (shot.room.b && !back.there) back.asked = true; }
// Fetches a piece of what was asked for, beginning at the number `from`, and how many passes each half has had. It comes in
// one of three forms. 4 numbers a pixel: the light of both halves together, and how many rays that was. 8 numbers, of a
// picture that is complete and whose grain was taken out here: the same, then for each pixel four for the light without
// its grain. 16 numbers, of a complete picture whose grain the processor has to take out: eight a pixel for each half, as
// trace.glsl has them. After the last piece the next may be asked for. 1 it is there.
int32_t bee_trace_read(float *out, size_t n, uint64_t from, uint32_t *samples, size_t sn) {
    const size_t all = shot.room.b ? (size_t)shot.w * shot.h * (back.form == 1 ? 8 : back.form == 2 ? 4 : 16) : 0;
    if (!all || sn < 2 || from > all || n > all - from) return 0;
    if (!back.there || bee_frames() - back.frame <= FRAMES) return 0;
    memcpy(out, (const float *)back.b.p + from, n * 4); samples[0] = back.a; samples[1] = back.b_;
    if (from + n == all) back.there = false;
    return 1;
}

// ---- trees
void bee_trace_mesh(uint32_t slot, bool gone_) {
    if (slot >= blas_n || !blas[slot].as) return;
    if (gone_) { later(blas[slot], (Room){}, (BeeBuf){}); blas[slot] = (Tree){}; } else blas[slot].built = false;
    live.version++; again(&live); still_life.version++;
}
static bool tree_new(Tree *t, VkDeviceSize size, VkAccelerationStructureTypeKHR kind) {
    if (t->as && t->room.size >= size) return true;
    later(*t, (Room){}, (BeeBuf){}); *t = (Tree){};
    if (!room_new(&t->room, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR)) return false;
    if (create_as(dev, &(VkAccelerationStructureCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR, .buffer = t->room.b, .size = size, .type = kind}, 0, &t->as) != VK_SUCCESS) { room_free(&t->room); *t = (Tree){}; return false; }
    t->at = address_as(dev, &(VkAccelerationStructureDeviceAddressInfoKHR){.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, .accelerationStructure = t->as});
    return true;
}
static bool scratch_new(VkDeviceSize size) {
    if (scratch.b && scratch.size >= size + scratch_step) return true;
    later((Tree){}, scratch, (BeeBuf){}); scratch = (Room){};
    return room_new(&scratch, size + size / 4 + scratch_step, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
}
static VkDeviceAddress stepped(VkDeviceAddress a) { return (a + scratch_step - 1) / scratch_step * scratch_step; }
static void wait_for(VkCommandBuffer c, VkPipelineStageFlags2 s0, VkAccessFlags2 a0, VkPipelineStageFlags2 s1, VkAccessFlags2 a1) {
    vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &(VkMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = s0, .srcAccessMask = a0, .dstStageMask = s1, .dstAccessMask = a1}});
}
#define AS_STAGE VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR
#define CS_STAGE cs_stage
#define AS_READ VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR
#define AS_WRITE VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR
// Trees for the meshes that have none: 1 all have one, 0 more to come, -1 there is no room.
static int meshes(VkCommandBuffer c, const Scene *x) {
    enum { MANY = 256 };
    static VkAccelerationStructureGeometryKHR geo[MANY]; static VkAccelerationStructureBuildGeometryInfoKHR info[MANY]; static VkAccelerationStructureBuildRangeInfoKHR range[MANY]; static const VkAccelerationStructureBuildRangeInfoKHR *ranges[MANY]; static VkDeviceSize at[MANY]; static uint32_t slots[MANY];
    uint32_t n = 0, tris = 0; VkDeviceSize need = 0;
    bool all = true;
    for (uint32_t i = 0; i < x->things_n; i++) {
        const uint32_t s = x->things[i * THING + 24]; BeeShape m;
        if (!bee_view_shape(s, &m)) return -1;
        if (s >= blas_n) { const uint32_t want = s + 1 > blas_n * 2 ? s + 1 : blas_n * 2; Tree *t = realloc(blas, want * sizeof(Tree)); if (!t) return -1; memset(t + blas_n, 0, (want - blas_n) * sizeof(Tree)); blas = t; blas_n = want; }
        if (blas[s].built) continue;
        const uint32_t k = m.indices / 3;
        if (n == MANY || (n && tris + k > BATCH)) { all = false; break; }
        const VkDeviceAddress a = address(m.b) + m.at;
        geo[n] = (VkAccelerationStructureGeometryKHR){.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR, .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .flags = VK_GEOMETRY_OPAQUE_BIT_KHR,
            .geometry.triangles = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR, .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexData.deviceAddress = a, .vertexStride = 16, .maxVertex = m.vertices - 1, .indexType = VK_INDEX_TYPE_UINT32, .indexData.deviceAddress = a + (VkDeviceSize)m.vertices * 16}};
        info[n] = (VkAccelerationStructureBuildGeometryInfoKHR){.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR, .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
            .flags = blas[s].as ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = 1, .pGeometries = &geo[n]};
        VkAccelerationStructureBuildSizesInfoKHR z = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        sizes_as(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info[n], &k, &z);
        if (!tree_new(&blas[s], z.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR)) { for (uint32_t i = 0; i < n; i++) blas[slots[i]].built = false; return -1; }
        info[n].dstAccelerationStructure = blas[s].as;
        range[n] = (VkAccelerationStructureBuildRangeInfoKHR){.primitiveCount = k}; ranges[n] = &range[n];
        at[n] = need; need += (z.buildScratchSize + scratch_step - 1) / scratch_step * scratch_step;
        slots[n++] = s; tris += k;
        blas[s].built = true; // or a mesh that many things share would be built for each
    }
    if (!n) return 1;
    if (!scratch_new(need)) { for (uint32_t i = 0; i < n; i++) blas[slots[i]].built = false; return -1; }
    for (uint32_t i = 0; i < n; i++) info[i].scratchData.deviceAddress = stepped(scratch.at) + at[i];
    wait_for(c, AS_STAGE | CS_STAGE | VK_PIPELINE_STAGE_2_COPY_BIT, AS_WRITE | AS_READ | VK_ACCESS_2_TRANSFER_WRITE_BIT, AS_STAGE, AS_WRITE | AS_READ | VK_ACCESS_2_SHADER_READ_BIT);
    build_as(c, n, info, ranges);
    return all;
}
static bool everything(VkCommandBuffer c, unsigned f, Scene *x) {
    const uint32_t n = x->things_n;
    const VkAccelerationStructureGeometryKHR geo = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR, .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR, .geometry.instances = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR, .data.deviceAddress = address(x->frame[f].instances.b)}};
    VkAccelerationStructureBuildGeometryInfoKHR info = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR, .type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = 1, .pGeometries = &geo};
    VkAccelerationStructureBuildSizesInfoKHR z = {.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    sizes_as(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &n, &z);
    if (!tree_new(&x->tree, z.accelerationStructureSize, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR) || !scratch_new(z.buildScratchSize)) return false;
    info.dstAccelerationStructure = x->tree.as; info.scratchData.deviceAddress = stepped(scratch.at);
    wait_for(c, AS_STAGE | CS_STAGE, AS_WRITE | AS_READ, AS_STAGE, AS_WRITE | AS_READ | VK_ACCESS_2_SHADER_READ_BIT);
    build_as(c, 1, &info, (const VkAccelerationStructureBuildRangeInfoKHR *[]){&(VkAccelerationStructureBuildRangeInfoKHR){.primitiveCount = n}});
    return true;
}
// What the frame reads, if it hasn't got that yet.
static bool filled(unsigned f, Scene *x) {
    const VkBufferUsageFlags s = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (!room(&x->frame[f].jobs, JOBS * 512, s)) return false;
    if (x->frame[f].version == x->version) return true;
    x->frame[f].version = 0;
    const size_t n = x->things_n;
    if (!room(&x->frame[f].things, n * THING * 4 + 16, s) || !room(&x->frame[f].matters, x->matters_n * 4ull + 16, s) || !room(&x->frame[f].lamps, x->lamps_n * LAMP * 4ull + 16, s) || !room(&x->frame[f].numbers, x->numbers_n * 4ull + 16, s) || !room(&x->frame[f].nets, x->nets_n * 4ull + 16, s) ||
        !room(&x->frame[f].instances, n * sizeof(VkAccelerationStructureInstanceKHR) + 16, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR)) return false;
    memcpy(x->frame[f].matters.p, x->matters, x->matters_n * 4ull); memcpy(x->frame[f].lamps.p, x->lamps, x->lamps_n * LAMP * 4ull); memcpy(x->frame[f].numbers.p, x->numbers, x->numbers_n * 4ull); memcpy(x->frame[f].nets.p, x->nets, x->nets_n * 4ull);
    uint32_t *t = x->frame[f].things.p; VkAccelerationStructureInstanceKHR *in = x->frame[f].instances.p;
    for (size_t i = 0; i < n; i++) {
        uint32_t w[THING]; memcpy(w, x->things + i * THING, sizeof w);
        BeeShape m; const uint32_t slot = w[24];
        if (!bee_view_shape(slot, &m)) return false;
        const uint64_t a = address(m.b) + m.at, b = a + (uint64_t)m.vertices * 16;
        memcpy(w + 24, &a, 8); memcpy(w + 26, &b, 8);
        if (w[36] >> 16 == 3) { if (!m.map) return false; const uint64_t p = address(m.map) + m.at / 2; memcpy(w + 37, &p, 8); }
        w[40] = w[41] = 0; if (w[42] && m.map) { const uint64_t p = address(m.map) + m.at / 2; memcpy(w + 40, &p, 8); }
        memcpy(t + i * THING, w, sizeof w);
        VkAccelerationStructureInstanceKHR k = {.instanceCustomIndex = (uint32_t)i & 0xffffffu, .mask = w[31] & 0xffu, .flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR, .accelerationStructureReference = blas[slot].at};
        memcpy(&k.transform, w, 48);
        in[i] = k;
    }
    x->frame[f].version = x->version;
    return true;
}
// 1: every layer of noise everywhere, however far away: BEE_ALL_DETAIL=1. See `wide` in trace.comp.
static uint64_t fine;
static void told(unsigned f, uint32_t i, const Scene *x, const Job *j) {
    const float *v = j->camera;
    Said s = {x->tree.at, address(x->frame[f].things.b), address(x->frame[f].matters.b), address(x->frame[f].lamps.b), address(x->frame[f].numbers.b), x->sky.there ? address(x->sky.dots.b) : 0, x->sky.there ? address(x->sky.tables.b) : 0, x->sky.there ? address(x->sky.tables.b) + (uint64_t)x->sky.grid[2] * x->sky.grid[3] * 4 : 0, address(x->frame[f].nets.b), fine,
        .size = {j->w, j->h, x->bounces, x->lamps_n}, .flags = {x->sky.there, x->sky.light, x->thin}};
    memcpy(s.eye, v, 64); memcpy(s.plain, x->plain, 12); s.plain[3] = v[16]; memcpy(&s.flags[3], v + 17, 4); memcpy(s.turn, x->turn, 16); memcpy(s.grid, x->sky.grid, 16);
    memcpy((uint8_t *)x->frame[f].jobs.p + i * 512, &s, sizeof s);
}
// Rays for so many pixels across and down, by the pipeline that is bound.
static void follow(VkCommandBuffer c, uint32_t wide, uint32_t rows) {
    const VkStridedDeviceAddressRegionKHR none = {};
    if (piped) trace_rays(c, &ray_gen, &none, &none, &none, wide, rows, 1); else vkCmdDispatch(c, (wide + 7) / 8, (rows + 7) / 8, 1);
}
static void work(VkCommandBuffer c, unsigned f, uint32_t i, double *paths) {
    Scene *x = &live; Job *j = &job[i];
    if (!j->room.b) return;
    if (j->fresh) {
        // The finest that surely gets done now; from there on it gets finer.
        j->now = 0; while (j->now + 1 < j->levels && (double)j->level[j->now + 1].w * j->level[j->now + 1].h <= *paths) j->now++;
        j->row = j->done = j->shown = j->cleaned = 0; j->fresh = false;
    }
    bool must = !j->shown; // there has to be something to see
    told(f, i, x, j);
    while ((*paths > 0 || must) && j->done < x->samples) {
        const Level *l = &j->level[j->now]; const bool finest = j->now + 1 == j->levels;
        uint32_t rows = l->h - j->row, count = 1;
        if (!must) {
            const double can = *paths / l->w;
            if (can < rows) rows = can < 8 ? 8 : (uint32_t)can / 8 * 8; else if (finest && !j->row) { const double k = *paths / ((double)l->w * l->h); count = k < 2 ? 1 : k > 16 ? 16 : (uint32_t)k; }
            if (count > x->samples - j->done) count = x->samples - j->done;
        }
        if (rows > l->h - j->row) rows = l->h - j->row;
        const Go go = {address(x->frame[f].jobs.b) + i * 512, j->room.at + l->at, finest ? j->done : 0, count, j->row, rows, l->step, l->w, l->h, !finest || !j->done, 0};
        vkCmdPushConstants(c, layout, push_stages, 0, sizeof go, &go);
        follow(c, l->w, rows);
        const double did = (double)l->w * rows * count;
        *paths -= did; paths_of[f] += did;
        j->row += rows;
        if (j->row >= l->h) { j->row = 0; j->shown = j->now + 1; if (finest) j->done += count; else j->now++; must = false; }
        wait_for(c, CS_STAGE, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS_STAGE | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    }
}
// Takes the grain out of what is shown, whenever that has twice the samples.
static void clean(VkCommandBuffer c, uint32_t i) {
    Job *j = &job[i];
    if (!denoise || !j->clean.b || !j->shown) return;
    const bool finest = j->shown == j->levels;
    if (j->cleaned == j->shown && (!finest || (j->done < j->cleaned_at * 2 && !(j->done >= live.samples && j->cleaned_at < j->done)))) return;
    const Level *l = &j->level[j->shown - 1];
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, clean_pipe);
    for (uint32_t r = 0; r < 6; r++) {
        const struct { uint64_t grains, clean; uint32_t wide, high, round; } go = {j->room.at + l->at, j->clean.at, l->w, l->h, r};
        vkCmdPushConstants(c, layout, push_stages, 0, sizeof go, &go);
        vkCmdDispatch(c, (l->w + 7) / 8, (l->h + 7) / 8, 1);
        wait_for(c, CS_STAGE, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS_STAGE | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    }
    j->cleaned = j->shown; j->cleaned_at = finest ? j->done : 1;
}
// Takes the grain out of the picture, as much of it as there is time for: first all that fit.comp needs, then that for
// rows of 16 by 16 pixels, one half of the rays after the other.
static void neaten(VkCommandBuffer c, unsigned f, double ms) {
    const Job *j = &shot; const uint32_t w = j->w, h = j->h, across = (w + TILE - 1) / TILE, down = (h + TILE - 1) / TILE;
    const VkAccessFlags2 read = VK_ACCESS_2_SHADER_STORAGE_READ_BIT, write = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    if (!neat.stage) {
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, tidy_pipe);
        for (uint32_t r = 0; r < 5; r++) {
            const struct { uint64_t grains, sheet, spare; uint32_t wide, high, round, across, down, halves; } go = {j->room.at, neat.sheet.at, r == 4 ? neat.out.at : neat.spare.at, w, h, r, neat.across, neat.down, 3};
            vkCmdPushConstants(c, layout, push_stages, 0, sizeof go, &go);
            if (r == 3) vkCmdDispatch(c, (neat.across + 7) / 8, (neat.down + 7) / 8, 1); else vkCmdDispatch(c, (w + 7) / 8, (h + 7) / 8, 1);
            wait_for(c, CS_STAGE, write, CS_STAGE, read | write);
        }
        neat.stage = 1; neat.row = 0; fit_more[f] = true;
    }
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, fit_pipe);
    double tiles = ms / fit_cost;
    while (neat.stage < 3 && tiles > 0) {
        uint32_t rows = down - neat.row; const double can = tiles / across;
        if (can < rows) { if (can < 1 && fits_of[f] > 0) break; rows = can < 1 ? 1 : (uint32_t)can; }
        const struct { uint64_t grains, sheet, spare, clean; uint32_t wide, high, across, down, half, row; } go = {j->room.at, neat.sheet.at, neat.spare.at, neat.out.at + (uint64_t)w * h * 16, w, h, neat.across, neat.down, neat.stage - 1, neat.row};
        vkCmdPushConstants(c, layout, push_stages, 0, sizeof go, &go);
        vkCmdDispatch(c, across, rows, 1);
        wait_for(c, CS_STAGE, write, CS_STAGE | VK_PIPELINE_STAGE_2_COPY_BIT, read | write | VK_ACCESS_2_TRANSFER_READ_BIT);
        tiles -= (double)across * rows; fits_of[f] += (double)across * rows;
        neat.row += rows; if (neat.row >= down) { neat.row = 0; neat.stage++; }
    }
}
// The picture: its passes are always the same ones, however fast it goes, and so is the picture.
static void develop(VkCommandBuffer c, unsigned f, double *paths) {
    Scene *x = &still_life; Job *j = &shot;
    told(f, 0, x, j);
    // How many pixels of each row of tiles still get rays, as far as is known here: `paths` is for those. The others are left
    // out by the shader, which takes little.
    static uint32_t live[1024];
    const uint32_t across = (j->w + 31) / 32, down = (j->h + 31) / 32;
    const bool marked = calm.noise > 0 && j->done >= 32 && down <= 1024;
    if (marked) { const uint32_t *m = calm.marks.p; for (uint32_t ty = 0; ty < down; ty++) { uint32_t n = 0; for (uint32_t tx = 0; tx < across; tx++) if (!m[ty * across + tx]) n += tx * 32 + 32 <= j->w ? 32 : j->w - tx * 32; live[ty] = n; } }
    // No tile gets more rays: the picture is as clear as it was asked to be, and counts as complete. Who takes it sees from
    // how many rays its tiles have had that these weren't all.
    uint32_t left = 0; if (marked) for (uint32_t ty = 0; ty < down; ty++) left += live[ty];
    if (marked && !left && !j->row && done_a && done_b && j->done < x->samples) { const uint32_t rest = x->samples - j->done; j->done += rest; done_a += rest / 2; done_b += rest - rest / 2; }
    while (*paths > 0 && j->done < x->samples) {
        uint32_t count = j->done < 1 ? 1 : j->done > 16 ? 16 : j->done; if (count > x->samples - j->done) count = x->samples - j->done;
        const uint32_t half = rounds & 1; const Level *l = &j->level[half];
        // As many rows as there is time for, eight at a time, and eight at least.
        uint32_t rows = 0; double did = 0, idle = 0;
        while (j->row + rows < l->h) {
            const uint32_t y = j->row + rows, more = l->h - y < 8 ? l->h - y : 8, lit = marked ? live[y >> 5] : l->w;
            const double none = (double)(l->w - lit) * IDLE * more, all = (double)lit * count * more + none;
            if (rows && did + all > *paths) break;
            did += all; idle += none; rows += more;
        }
        const Go go = {address(x->frame[f].jobs.b), j->room.at + l->at, j->done, count, j->row, rows, 1, l->w, l->h, half ? !done_b : !done_a, calm.noise > 0 ? calm.at : 0};
        vkCmdPushConstants(c, layout, push_stages, 0, sizeof go, &go);
        follow(c, l->w, rows);
        *paths -= did; paths_of[f] += did; idle_of[f] += idle; j->row += rows;
        const bool pass = j->row >= l->h;
        if (pass) { j->row = 0; j->done += count; *(half ? &done_b : &done_a) += count; rounds++; }
        wait_for(c, CS_STAGE, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS_STAGE | VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT);
        // Which tiles are calm now: asked after every pass, as film.rt does it, so that it is the same picture however fast it goes.
        if (pass && calm.noise > 0 && done_a && done_b && j->done >= 32 && j->done < x->samples) {
            const struct { uint64_t grains, marks; uint32_t wide, high, across; float noise; } say = {j->room.at, calm.at, j->w, j->h, across, calm.noise};
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, calm_pipe);
            vkCmdPushConstants(c, layout, push_stages, 0, sizeof say, &say);
            vkCmdDispatch(c, across, down, 1);
            wait_for(c, CS_STAGE, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS_STAGE, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
            if (!piped) vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, trace_pipe);
        }
        // Only whole passes are of use to who asked.
        if (back.asked && !j->row) break;
    }
    // All of it is there: its grain goes out, in frames that follow no rays, so that it is known what each of the two takes.
    const bool whole = j->done >= x->samples, clean_ = whole && neat.want && done_a && done_b;
    if (clean_ && neat.stage < 3 && paths_of[f] == 0) neaten(c, f, *paths * cost);
    if (back.asked && !j->row && j->done && !(clean_ && neat.stage < 3)) {
        // What the processor gets: the light without its grain too; or all there is, if it has to take the grain out itself; or else no more than it shows.
        const uint32_t form = clean_ ? 1 : (whole && neat.asked) || !neat.out.b ? 0 : 2;
        if (form == 2) {
            const struct { uint64_t grains, sheet, spare; uint32_t wide, high, round, across, down, halves; } go = {j->room.at, 0, neat.out.at, j->w, j->h, 4, 0, 0, (done_a ? 1 : 0) | (done_b ? 2 : 0)};
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, tidy_pipe);
            vkCmdPushConstants(c, layout, push_stages, 0, sizeof go, &go);
            vkCmdDispatch(c, (j->w + 7) / 8, (j->h + 7) / 8, 1);
        }
        wait_for(c, CS_STAGE | VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
        if (form) vkCmdCopyBuffer(c, neat.out.b, back.b.b, 1, &(VkBufferCopy){.size = (VkDeviceSize)j->w * j->h * (form == 1 ? 32 : 16)});
        else vkCmdCopyBuffer(c, j->room.b, back.b.b, 1, &(VkBufferCopy){.size = j->room.size});
        wait_for(c, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_HOST_BIT | CS_STAGE, VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        back.asked = false; back.there = true; back.frame = bee_frames(); back.a = done_a; back.b_ = done_b; back.form = form;
    }
}
// Its trees and all that shaders read of it. False: not in this frame.
static bool made(VkCommandBuffer c, unsigned f, Scene *x, bool *full) {
    if (x->built == x->version) return filled(f, x);
    const int r = meshes(c, x);
    if (r < 0) { *full = true; return false; }
    if (!r || !filled(f, x) || !everything(c, f, x)) return false;
    x->built = x->version;
    wait_for(c, AS_STAGE, AS_WRITE, CS_STAGE, AS_READ | VK_ACCESS_2_SHADER_READ_BIT);
    return true;
}
void bee_trace_record(VkCommandBuffer c, unsigned f) {
    if (!rays) return;
    for (uint32_t i = 0; i < gone_n;) if (bee_frames() - gone[i].frame > FRAMES) { destroy_as(dev, gone[i].t.as, 0); room_free(&gone[i].t.room); room_free(&gone[i].r); bee_buf_free(&gone[i].b); gone[i] = gone[--gone_n]; } else i++;
    if (paths_of[f] > 0 || fits_of[f] > 0) {
        uint64_t t[2];
        if (tick_mask && vkGetQueryPoolResults(dev, queries, f * 2, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            const double ms = (double)((t[1] - t[0]) & tick_mask) * ns_per_tick * 1e-6, now = ms / (paths_of[f] > 0 ? paths_of[f] : fits_of[f]);
            // What gets dearer counts at once, what gets cheaper by and by. But for the very first time: the first guess is for a
            // slow GPU, and a fast one would do little for many frames.
            if (now > 0 && paths_of[f] > 0 && idle_of[f] * 2 < paths_of[f]) { cost = now > cost ? now : timed ? (cost + now) / 2 : now * 2 < cost ? now * 2 : (cost + now) / 2; timed = true; }
            if (now > 0 && !(paths_of[f] > 0) && !fit_more[f]) fit_cost = now > fit_cost ? now : (fit_cost + now) / 2;
        }
        paths_of[f] = fits_of[f] = idle_of[f] = 0; fit_more[f] = false;
    }
    // A picture first: the views wait for it.
    const bool picture = shot.room.b && still_life.things && (shot.done < still_life.samples || back.asked || (neat.want && neat.stage < 3 && done_a && done_b));
    const bool can = !live.full || live.full != live.version;
    bool more = false; for (uint32_t i = 0; i < jobs && can; i++) more = more || (job[i].room.b && (job[i].fresh || job[i].done < live.samples));
    // But for one that has nothing to show yet, which gets every other frame then: both go on while something moves.
    static bool turn = false; turn = !turn;
    bool blank = false; for (uint32_t i = 0; i < jobs; i++) blank = blank || (job[i].room.b && (job[i].fresh || !job[i].shown));
    if (!picture && !(more && jobs && live.things)) return;
    const bool views = more && jobs && live.things && (!picture || (blank && turn));
    Scene *x = views ? &live : &still_life;
    bool full = false;
    if (!made(c, f, x, &full)) {
        if (full) { fprintf(stderr, "BeeModel: no room on the GPU to trace this scene\n"); if (views) live.full = live.version; else scrap(); }
        return;
    }
    const VkPipelineBindPoint point = piped ? VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR : VK_PIPELINE_BIND_POINT_COMPUTE;
    vkCmdBindPipeline(c, point, piped ? ray_pipe : trace_pipe);
    vkCmdBindDescriptorSets(c, point, layout, 0, 1, &(VkDescriptorSet){bee_pictures_set()}, 0, 0);
    if (tick_mask) { vkCmdResetQueryPool(c, queries, f * 2, 2); vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, f * 2); }
    // While something moves the next frame mustn't be late; later there is time.
    const double paths = (still < 10 && views ? 5.0 : 13.0) / cost / (views ? jobs : 1);
    if (views) still++;
    // The last ones of the frame before.
    wait_for(c, CS_STAGE | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS_STAGE, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    if (views) for (uint32_t i = 0; i < jobs; i++) { double p = paths; work(c, f, i, &p); } else { double p = paths; develop(c, f, &p); }
    if (tick_mask) vkCmdWriteTimestamp2(c, piped ? VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, queries, f * 2 + 1); else paths_of[f] = fits_of[f] = idle_of[f] = 0;
    if (views) for (uint32_t i = 0; i < jobs; i++) clean(c, i);
}
bool bee_trace_draw(VkCommandBuffer c, uint32_t view, const float r[4]) {
    if (!rays || view >= jobs || !job[view].shown || !job[view].room.b || !bath.b) return false;
    const Job *j = &job[view]; const bool smooth = denoise && j->cleaned == j->shown; const Level *l = &j->level[j->shown - 1];
    const struct { uint64_t grains; float corner[2]; uint32_t wide, high, step, cleaned; uint64_t bath; } go = {smooth ? j->clean.at + (uint64_t)l->w * l->h * 8 : j->room.at + l->at, {r[0], r[1]}, l->w, l->h, l->step, smooth, address(bath.b)};
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, show_pipe);
    vkCmdPushConstants(c, show_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof go, &go);
    vkCmdDraw(c, 3, 1, 0, 0);
    return true;
}

// ---- once
static const uint32_t trace_cs[] = {
#include "view/trace.comp.inc"
}, trace_gen[] = {
#include "view/trace.rgen.inc"
}, clean_cs[] = {
#include "view/clean.comp.inc"
}, tidy_cs[] = {
#include "view/tidy.comp.inc"
}, fit_cs[] = {
#include "view/fit.comp.inc"
}, calm_cs[] = {
#include "view/calm.comp.inc"
}, full_vs[] = {
#include "view/full.vert.inc"
}, traced_fs[] = {
#include "view/traced.frag.inc"
};
static bool pipes(void) {
    VkShaderModule m = bee_shader(trace_cs, sizeof trace_cs), k = bee_shader(clean_cs, sizeof clean_cs), v = bee_shader(full_vs, sizeof full_vs), s = bee_shader(traced_fs, sizeof traced_fs);
    bool ok = bee_ok(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &(VkDescriptorSetLayout){bee_pictures_layout()}, .pushConstantRangeCount = 1, .pPushConstantRanges = &(VkPushConstantRange){push_stages, 0, 64}}, 0, &layout), "the tracer") &&
        bee_ok(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &(VkPushConstantRange){VK_SHADER_STAGE_FRAGMENT_BIT, 0, 64}}, 0, &show_layout), "the tracer") &&
        bee_ok(vkCreateComputePipelines(dev, 0, 1, &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"}}, 0, &trace_pipe), "the tracer") &&
        bee_ok(vkCreateComputePipelines(dev, 0, 1, &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = k, .pName = "main"}}, 0, &clean_pipe), "the tracer");
    const VkFormat color = BEE_FORMAT;
    ok = ok && bee_ok(vkCreateGraphicsPipelines(dev, 0, 1, &(VkGraphicsPipelineCreateInfo){
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &(VkPipelineRenderingCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &color, .depthAttachmentFormat = VK_FORMAT_D32_SFLOAT},
        .stageCount = 2, .pStages = (VkPipelineShaderStageCreateInfo[]){{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = v, .pName = "main"}, {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = s, .pName = "main"}},
        .pVertexInputState = &(VkPipelineVertexInputStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO},
        .pInputAssemblyState = &(VkPipelineInputAssemblyStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST},
        .pViewportState = &(VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1},
        .pRasterizationState = &(VkPipelineRasterizationStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1},
        .pMultisampleState = &(VkPipelineMultisampleStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_4_BIT},
        .pDepthStencilState = &(VkPipelineDepthStencilStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthCompareOp = VK_COMPARE_OP_ALWAYS},
        .pColorBlendState = &(VkPipelineColorBlendStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &(VkPipelineColorBlendAttachmentState){.colorWriteMask = 15}},
        .pDynamicState = &(VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = (VkDynamicState[]){VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}},
        .layout = show_layout}, 0, &show_pipe), "the tracer");
    vkDestroyShaderModule(dev, m, 0); vkDestroyShaderModule(dev, k, 0); vkDestroyShaderModule(dev, v, 0); vkDestroyShaderModule(dev, s, 0);
    // What a picture needs besides: none of it has to be there. Its grain goes out here only where there are numbers of 64 bits, and
    // where 256 threads may share what fit.comp keeps.
    VkPhysicalDeviceProperties q; vkGetPhysicalDeviceProperties(phys, &q);
    // BEE_NO_NEAT=1: none of it, as it was before all this; BEE_NO_FIT=1: the grain alone is left to the processor.
    if (ok && !getenv("BEE_NO_NEAT")) {
        // A shader with numbers of 64 bits may not even be handed to a GPU that has none.
        VkShaderModule t = bee_shader(tidy_cs, sizeof tidy_cs), u = doubles && !getenv("BEE_NO_FIT") ? bee_shader(fit_cs, sizeof fit_cs) : 0, w = bee_shader(calm_cs, sizeof calm_cs);
        if (!t || vkCreateComputePipelines(dev, 0, 1, &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = t, .pName = "main"}}, 0, &tidy_pipe) != VK_SUCCESS) tidy_pipe = 0;
        if (!w || vkCreateComputePipelines(dev, 0, 1, &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = w, .pName = "main"}}, 0, &calm_pipe) != VK_SUCCESS) calm_pipe = 0;
        neat_can = tidy_pipe && u && q.limits.maxComputeSharedMemorySize >= GROUP * ((TILE + 6) * (TILE + 6) * 4 + TILE * (TILE + 6) * 4) && q.limits.maxComputeWorkGroupInvocations >= TILE * TILE && q.limits.maxComputeWorkGroupSize[0] >= TILE && q.limits.maxComputeWorkGroupSize[1] >= TILE &&
            vkCreateComputePipelines(dev, 0, 1, &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = u, .pName = "main"}}, 0, &fit_pipe) == VK_SUCCESS;
        vkDestroyShaderModule(dev, t, 0); vkDestroyShaderModule(dev, u, 0); vkDestroyShaderModule(dev, w, 0);
    }
    return ok;
}
// The same tracer as one shader of a ray tracing pipeline. False: then it stays a compute shader.
static bool pipeline(void) {
    const PFN_vkCreateRayTracingPipelinesKHR create = (PFN_vkCreateRayTracingPipelinesKHR)vkGetDeviceProcAddr(dev, "vkCreateRayTracingPipelinesKHR");
    const PFN_vkGetRayTracingShaderGroupHandlesKHR handles = (PFN_vkGetRayTracingShaderGroupHandlesKHR)vkGetDeviceProcAddr(dev, "vkGetRayTracingShaderGroupHandlesKHR");
    trace_rays = (PFN_vkCmdTraceRaysKHR)vkGetDeviceProcAddr(dev, "vkCmdTraceRaysKHR");
    if (!create || !handles || !trace_rays) return false;
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR r = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 p = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &r}; vkGetPhysicalDeviceProperties2(phys, &p);
    const uint32_t size = r.shaderGroupHandleSize, step = r.shaderGroupBaseAlignment ? r.shaderGroupBaseAlignment : 64;
    uint8_t handle[256];
    if (!size || size > sizeof handle || step > 4096) return false;
    VkShaderModule m = bee_shader(trace_gen, sizeof trace_gen);
    bool ok = m && create(dev, 0, 0, 1, &(VkRayTracingPipelineCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR, .stageCount = 1, .pStages = &(VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR, .module = m, .pName = "main"},
        .groupCount = 1, .pGroups = &(VkRayTracingShaderGroupCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR, .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, .generalShader = 0, .closestHitShader = VK_SHADER_UNUSED_KHR, .anyHitShader = VK_SHADER_UNUSED_KHR, .intersectionShader = VK_SHADER_UNUSED_KHR},
        .maxPipelineRayRecursionDepth = 1, .layout = layout}, 0, &ray_pipe) == VK_SUCCESS;
    vkDestroyShaderModule(dev, m, 0);
    ok = ok && handles(dev, ray_pipe, 0, 1, size, handle) == VK_SUCCESS && bee_buf_new(&ray_table, (VkDeviceSize)size + step * 2, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
    if (!ok) { vkDestroyPipeline(dev, ray_pipe, 0); ray_pipe = 0; bee_buf_free(&ray_table); return false; }
    const VkDeviceAddress a = address(ray_table.b), at = (a + step - 1) / step * step;
    memcpy((uint8_t *)ray_table.p + (at - a), handle, size);
    ray_gen = (VkStridedDeviceAddressRegionKHR){at, size, size};
    return true;
}
// Without ray hardware everything else works. The pictures have to be open.
void bee_trace_open(const BeeGpu *g) {
    if (!g->rays || rays) return;
    dev = g->dev; phys = g->phys; fast = g->card; doubles = g->features.shaderFloat64;
    create_as = (PFN_vkCreateAccelerationStructureKHR)vkGetDeviceProcAddr(dev, "vkCreateAccelerationStructureKHR"); destroy_as = (PFN_vkDestroyAccelerationStructureKHR)vkGetDeviceProcAddr(dev, "vkDestroyAccelerationStructureKHR");
    build_as = (PFN_vkCmdBuildAccelerationStructuresKHR)vkGetDeviceProcAddr(dev, "vkCmdBuildAccelerationStructuresKHR"); sizes_as = (PFN_vkGetAccelerationStructureBuildSizesKHR)vkGetDeviceProcAddr(dev, "vkGetAccelerationStructureBuildSizesKHR");
    address_as = (PFN_vkGetAccelerationStructureDeviceAddressKHR)vkGetDeviceProcAddr(dev, "vkGetAccelerationStructureDeviceAddressKHR");
    if (!create_as || !destroy_as || !build_as || !sizes_as || !address_as) return;
    VkPhysicalDeviceAccelerationStructurePropertiesKHR a = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 p = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &a}; vkGetPhysicalDeviceProperties2(phys, &p);
    scratch_step = a.minAccelerationStructureScratchOffsetAlignment ? a.minAccelerationStructureScratchOffsetAlignment : 256; ns_per_tick = p.properties.limits.timestampPeriod;
    tick_mask = p.properties.limits.timestampComputeAndGraphics && ns_per_tick > 0 ? UINT64_MAX : 0;
    if (g->ray_pipes) { cs_stage |= VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR; push_stages |= VK_SHADER_STAGE_RAYGEN_BIT_KHR; }
    rays = pipes() && bee_ok(vkCreateQueryPool(dev, &(VkQueryPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = FRAMES * 2}, 0, &queries), "the tracer");
    if (!rays) { rays = true; bee_trace_close(); return; }
    // Measured on NVIDIA's cards alone, where it is 5 to 37 % faster: elsewhere it stays a compute shader, unless BEE_TRACE_PIPE=1 says otherwise (0: never).
    fine = getenv("BEE_ALL_DETAIL") ? 1 : 0;
    const char *e = getenv("BEE_TRACE_PIPE");
    VkPhysicalDeviceProperties q; vkGetPhysicalDeviceProperties(phys, &q);
    if (g->ray_pipes && (e ? e[0] == '1' : q.vendorID == 0x10de)) piped = pipeline();
}
void bee_trace_close(void) {
    if (!rays) return;
    for (uint32_t i = 0; i < gone_n; i++) { destroy_as(dev, gone[i].t.as, 0); room_free(&gone[i].t.room); room_free(&gone[i].r); bee_buf_free(&gone[i].b); }
    for (uint32_t i = 0; i < blas_n; i++) { destroy_as(dev, blas[i].as, 0); room_free(&blas[i].room); }
    room_free(&scratch); room_free(&shot.room); bee_buf_free(&back.b); bee_buf_free(&bath); room_free(&neat.sheet); room_free(&neat.spare); room_free(&neat.out);
    bee_buf_free(&calm.marks); memset(&calm, 0, sizeof calm); keeps = false; vkDestroyPipeline(dev, calm_pipe, 0); calm_pipe = 0;
    room_free(&kept.room); bee_buf_free(&kept.back); room_free(&kept.sheet); room_free(&kept.spare); room_free(&kept.out); memset(&kept, 0, sizeof kept);
    for (uint32_t i = 0; i < JOBS; i++) { room_free(&job[i].room); room_free(&job[i].clean); }
    for (uint32_t k = 0; k < 2; k++) {
        Scene *x = which(k);
        destroy_as(dev, x->tree.as, 0); room_free(&x->tree.room); bee_buf_free(&x->sky.dots); bee_buf_free(&x->sky.tables);
        for (int i = 0; i < FRAMES; i++) { bee_buf_free(&x->frame[i].things); bee_buf_free(&x->frame[i].matters); bee_buf_free(&x->frame[i].lamps); bee_buf_free(&x->frame[i].numbers); bee_buf_free(&x->frame[i].nets); bee_buf_free(&x->frame[i].instances); bee_buf_free(&x->frame[i].jobs); }
        free(x->things); free(x->matters); free(x->lamps); free(x->numbers); free(x->nets); *x = (Scene){};
    }
    vkDestroyPipeline(dev, ray_pipe, 0); bee_buf_free(&ray_table); ray_pipe = 0; piped = false; cs_stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT; push_stages = VK_SHADER_STAGE_COMPUTE_BIT;
    vkDestroyPipeline(dev, tidy_pipe, 0); vkDestroyPipeline(dev, fit_pipe, 0); tidy_pipe = fit_pipe = 0; neat_can = false; memset(&neat, 0, sizeof neat); memset(fits_of, 0, sizeof fits_of); memset(fit_more, 0, sizeof fit_more); memset(idle_of, 0, sizeof idle_of);
    vkDestroyPipeline(dev, trace_pipe, 0); vkDestroyPipeline(dev, clean_pipe, 0); vkDestroyPipeline(dev, show_pipe, 0); vkDestroyPipelineLayout(dev, layout, 0); vkDestroyPipelineLayout(dev, show_layout, 0); vkDestroyQueryPool(dev, queries, 0);
    free(gone); free(blas);
    gone = 0; blas = 0; gone_n = gone_room = blas_n = jobs = 0; scratch = (Room){}; memset(job, 0, sizeof job); shot = (Job){}; memset(&back, 0, sizeof back); memset(paths_of, 0, sizeof paths_of);
    trace_pipe = show_pipe = clean_pipe = 0; layout = show_layout = 0; queries = 0; rays = false; dev = 0;
}
