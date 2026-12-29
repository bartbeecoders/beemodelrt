// Draws a scene: shaded objects, the grid, and an outline around what is selected.
// Meshes share large buffers ("pages"), so a scene of thousands needs few allocations and few draws.
// It keeps no pointer that it is given, and checks every length and index.
#include "pictures.h"
#include "nets.h"
#include "trace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAMES BEE_FRAMES
#define PAGE (64u << 20)
#define PAGES 1024
#define SLOTS (1u << 20)
#define GRAIN 256u // ranges in a page start at multiples of this
#define SAMPLES VK_SAMPLE_COUNT_4_BIT
#define DEPTH VK_FORMAT_D32_SFLOAT
#define VERTEX 16u
#define OBJECT 28u // floats
#define CAMERA 44u // floats
#define VIEWS 32u
#define STEP 256u // from one camera to the next: no GPU asks for more
#define CHUNK 64u // objects that are looked at together, as in cull.comp
#define BINDINGS 10u

typedef struct { uint32_t at, size; } Range;
typedef struct { BeeBuf b, map; Range *free; uint32_t n, room; } Page; // `map`: half as large, made if a mesh needs it; `free` in order, never two that touch
typedef struct { bool used, mapped; uint32_t page, at, size, vertices, indices, lines; } Mesh; // in this order: vertices, triangles, and pairs of vertices for wireframe
typedef struct { uint32_t page, at, size, frame; } Old;
typedef struct { uint32_t page, first, count; } Patch; // copies from `first` on, none over another
typedef struct { uint32_t mesh, first, count, selected; } Run; // selected: 1, drawn as edges: 2
typedef struct { float ball[4]; uint32_t first, count, indices, first_index; int32_t vertex_offset; uint32_t place, spare[2]; } Chunk; // as in cull.comp
enum { SOLID, OUTLINED, WIRE, EDGED, KINDS }; // the last: what is drawn as edges in every view
static float line_width = 1;

static VkDevice dev; static bool open_; static VkPhysicalDeviceLimits limits; static uint64_t most; // bytes in one buffer
static Page page[PAGES]; static uint32_t pages;
static Mesh *mesh; static uint32_t meshes;
static Old *old; static uint32_t old_n, old_room;
static Patch *patch; static uint32_t patch_n, patch_room; static VkBufferCopy *copy; static uint32_t copy_n, copy_room; static uint8_t *patch_data; static size_t patch_size, patch_data_room;
static float *object; static uint32_t object_n; static uint32_t *net; static uint32_t net_n; // as net.glsl reads them
static Run *run; static float *ball; static uint32_t run_n; static uint32_t version = 1;
static float camera[VIEWS][CAMERA]; static uint32_t views;
// What edit mode shows: `words` as edit.glsl reads them, and where in them each kind begins and how many there are.
static struct { uint32_t *words; uint32_t n, room, line, lines, tint, tints, dot, dots, version; float row[12], level, scale; bool through; } edit;
static uint32_t *dirty, dirty_n, dirty_room; // points of `edit` that were moved, which not every frame has yet
static struct { BeeBuf objects, chunks, cmds, seen, camera, patches, edit, nets; uint32_t version, edited, dirt; } frame[FRAMES];
static uint32_t group[KINDS][PAGES + 1]; // where each page's chunks begin, for each kind of drawing
static uint32_t chunk_n, place_n; // in one view
static bool wide; // lines may be wider than a pixel
static BeeImg color, depth, flat_depth, mask, mask_depth; static int iw, ih;
static VkDescriptorSetLayout dsl; static VkDescriptorPool pool; static VkDescriptorSet dset[FRAMES]; static VkPipelineLayout layout;
static bool rays; // meshes are followed by rays too
static bool worn; // something has nodes
static VkPipeline depth_pipe, seen_pipe, mesh_pipe, grid_pipe, mask_pipe, outline_pipe, wire_pipe, cull_pipe, edit_pipe[2][3]; // tints, lines and dots; the first without depth

static void *grown(void *p, uint32_t *room, uint32_t want, size_t each) {
    if (want <= *room) return p;
    uint32_t r = want + want / 2 + 16;
    void *q = realloc(p, r * each);
    if (q) *room = r;
    return q;
}

// ---- ranges of pages
static bool range_new(uint32_t size, uint32_t *pg, uint32_t *at) {
    for (uint32_t i = 0; i < pages; i++) {
        Page *p = &page[i];
        for (uint32_t k = 0; k < p->n; k++) {
            if (p->free[k].size < size) continue;
            *pg = i; *at = p->free[k].at;
            p->free[k].at += size; p->free[k].size -= size;
            if (!p->free[k].size) { p->n--; memmove(&p->free[k], &p->free[k + 1], (p->n - k) * sizeof(Range)); }
            return true;
        }
    }
    if (pages == PAGES) return false;
    Page *p = &page[pages];
    uint32_t whole = size > PAGE ? size : PAGE;
    Range *f = grown(0, &(uint32_t){0}, 1, sizeof(Range));
    if (!f) return false;
    if (!bee_buf_new(&p->b, whole, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | (rays ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR : 0), false)) { free(f); return false; }
    p->free = f; p->room = 1; p->n = 0;
    if (whole > size) { p->free[0] = (Range){size, whole - size}; p->n = 1; }
    *pg = pages++; *at = 0;
    return true;
}
static void range_free(uint32_t pg, uint32_t at, uint32_t size) {
    Page *p = &page[pg];
    uint32_t k = 0; while (k < p->n && p->free[k].at < at) k++;
    bool before = k > 0 && p->free[k - 1].at + p->free[k - 1].size == at, after = k < p->n && at + size == p->free[k].at;
    if (before && after) { p->free[k - 1].size += size + p->free[k].size; p->n--; memmove(&p->free[k], &p->free[k + 1], (p->n - k) * sizeof(Range)); return; }
    if (before) { p->free[k - 1].size += size; return; }
    if (after) { p->free[k].at = at; p->free[k].size += size; return; }
    Range *f = grown(p->free, &p->room, p->n + 1, sizeof(Range));
    if (!f) return; // the range is lost until the program ends, and nothing else is
    p->free = f;
    memmove(&f[k + 1], &f[k], (p->n - k) * sizeof(Range));
    f[k] = (Range){at, size}; p->n++;
}
static void mesh_free(Mesh *m) {
    if (!m->used) return;
    bee_trace_mesh((uint32_t)(m - mesh), true);
    Old *o = grown(old, &old_room, old_n + 1, sizeof(Old));
    if (o) { old = o; old[old_n++] = (Old){m->page, m->at, m->size, bee_frames()}; }
    *m = (Mesh){};
    version++; // the draws that name it are old
}

bool bee_view_shape(uint32_t slot, BeeShape *s) {
    if (slot >= meshes || !mesh[slot].used) return false;
    *s = (BeeShape){page[mesh[slot].page].b.b, mesh[slot].at, mesh[slot].vertices, mesh[slot].indices, mesh[slot].mapped ? page[mesh[slot].page].map.b : VK_NULL_HANDLE};
    return true;
}

// ---- what Rattle calls
// 1 fine; 0 there is no room, or it isn't sound. Four words a vertex: x, y, z, and a packed normal.
// With pairs of vertices for its edges, or none if they aren't needed; and where each is in a picture, or nothing.
int32_t bee_view_mesh(uint32_t slot, const uint32_t *v, size_t vn, const uint32_t *t, size_t tn, const uint32_t *l, size_t ln, const float *m, size_t mn) {
    if (!open_ || slot >= SLOTS || (mn && mn != vn / 2) || vn % 4 || tn % 3 || ln % 2 || ln > 1u << 29 || vn / 4 > 1u << 24 || vn / 4 > limits.maxDrawIndexedIndexValue || tn > 1u << 29) return 0;
    if (slot < meshes) mesh_free(&mesh[slot]);
    uint32_t vertices = (uint32_t)(vn / 4);
    for (size_t i = 0; i < tn; i++) if (t[i] >= vertices) return 0;
    for (size_t i = 0; i < ln; i++) if (l[i] >= vertices) return 0;
    uint64_t need = ((uint64_t)vn * 4 + tn * 4 + ln * 4 + GRAIN - 1) / GRAIN * GRAIN;
    if (need > most) return 0;
    if (slot >= meshes) {
        uint32_t want = slot + 1 > meshes * 2 ? slot + 1 : meshes * 2; if (want > SLOTS) want = SLOTS;
        Mesh *a = realloc(mesh, want * sizeof(Mesh)); if (!a) return 0;
        memset(a + meshes, 0, (want - meshes) * sizeof(Mesh)); mesh = a; meshes = want;
    }
    if (!vertices || !tn) return 1; // nothing to draw
    uint32_t pg, at;
    if (!range_new((uint32_t)need, &pg, &at)) return 0;
    if (mn) {
        BeeBuf *b = &page[pg].map;
        if (!b->b && !bee_buf_new(b, page[pg].b.size / 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | (rays ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0), false)) { range_free(pg, at, (uint32_t)need); return 0; }
        memcpy((uint8_t *)b->p + at / 2, m, mn * 4);
    }
    uint8_t *to = (uint8_t *)page[pg].b.p + at;
    memcpy(to, v, vn * 4); memcpy(to + vn * 4, t, tn * 4); if (ln) memcpy(to + vn * 4 + tn * 4, l, ln * 4);
    mesh[slot] = (Mesh){true, mn > 0, pg, at, (uint32_t)need, vertices, (uint32_t)tn, (uint32_t)ln};
    version++;
    return 1;
}
void bee_view_drop(uint32_t slot) { if (slot < meshes) mesh_free(&mesh[slot]); }
// New words for parts of a mesh, copied by the GPU between two frames. `where`: the first word and how many, none
// over another; its vertices count first, then its triangles.
int32_t bee_view_patch(uint32_t slot, const uint32_t *where, size_t wn, const uint32_t *w, size_t n) {
    if (!open_ || slot >= meshes || !mesh[slot].used || wn % 2 || !wn || wn > 1u << 28 || !n) return 0;
    const Mesh m = mesh[slot]; const uint32_t end = m.vertices * 4, all = end + m.indices;
    size_t sum = 0;
    for (size_t i = 0; i < wn; i += 2) {
        const uint32_t first = where[i], count = where[i + 1];
        if (!count || first >= all || count > all - first || count > n - sum || (first < end && first + count > end)) return 0;
        if (first >= end) for (uint32_t k = 0; k < count; k++) if (w[sum + k] >= m.vertices) return 0;
        sum += count;
    }
    if (sum != n || copy_n > UINT32_MAX / 4 - wn) return 0;
    Patch *p = grown(patch, &patch_room, patch_n + 1, sizeof(Patch)); if (!p) return 0;
    patch = p;
    VkBufferCopy *c = grown(copy, &copy_room, copy_n + (uint32_t)(wn / 2), sizeof(VkBufferCopy)); if (!c) return 0;
    copy = c;
    const size_t size = n * 4;
    if (patch_size + size > patch_data_room) {
        size_t r = (patch_size + size) * 2; uint8_t *d = realloc(patch_data, r); if (!d) return 0;
        patch_data = d; patch_data_room = r;
    }
    memcpy(patch_data + patch_size, w, size);
    bee_trace_mesh(slot, false);
    patch[patch_n++] = (Patch){m.page, copy_n, (uint32_t)(wn / 2)};
    for (size_t i = 0; i < wn; i += 2) { copy[copy_n++] = (VkBufferCopy){patch_size, m.at + (VkDeviceSize)where[i] * 4, (VkDeviceSize)where[i + 1] * 4}; patch_size += (size_t)where[i + 1] * 4; }
    return 1;
}
// Twenty-eight floats an object, of which the 25th says what net it wears; runs of objects with one mesh: mesh, first, count, selected; and a ball around each run's mesh.
int32_t bee_view_scene(const float *o, size_t on, const uint32_t *r, size_t rn, const float *s, size_t sn, const uint32_t *w, size_t wn) {
    if (!open_ || on % OBJECT || rn % 4 || sn != rn || on / OBJECT > 1u << 22 || rn / 4 > 1u << 22) return 0;
    uint32_t n = (uint32_t)(on / OBJECT);
    if ((uint64_t)on * 4 + 64 > limits.maxStorageBufferRange) return 0;
    if ((uint64_t)wn * 4 + 64 > limits.maxStorageBufferRange || !net_sound(w, wn, (const uint32_t *)o + 24, n, OBJECT)) return 0;
    uint32_t sum = 0; // each object is in one run at most
    for (size_t i = 0; i < rn; i += 4) { if (r[i] >= meshes || r[i + 1] > n || r[i + 2] > n - r[i + 1] || r[i + 2] > n - sum) return 0; sum += r[i + 2]; }
    float *a = malloc(on * 4 + 4); Run *b = malloc(rn * 4 + 4); float *e = malloc(sn * 4 + 4); uint32_t *d = malloc(wn * 4);
    if (!a || !b || !e || !d) { free(a); free(b); free(e); free(d); return 0; }
    memcpy(d, w, wn * 4);
    if (on) memcpy(a, o, on * 4);
    if (rn) { memcpy(b, r, rn * 4); memcpy(e, s, sn * 4); }
    free(object); free(run); free(ball); free(net); object = a; run = b; ball = e; net = d; net_n = (uint32_t)wn; object_n = n; run_n = (uint32_t)(rn / 4); version++;
    worn = false;
    for (uint32_t i = 0; i < n && !worn; i++) worn = ((const uint32_t *)object)[(size_t)i * OBJECT + 24] != 0;
    return 1;
}
// One camera for each view, and none for no view.
static bool no_grid;
void bee_view_grid(uint32_t on) { no_grid = !on; }
int32_t bee_view_camera(const float *c, size_t n, float line) { line_width = line; if (n % CAMERA || n / CAMERA > VIEWS) return 0; if (n) memcpy(camera, c, n * 4); views = (uint32_t)(n / CAMERA); return 1; }
// The mesh in edit mode, or nothing: rows of its matrix, whether single vertices are chosen (0) or whole edges, the
// size of a pixel, and whether what is hidden shows; points of four words; pairs of points, those that are chosen
// with the top bit of the second, sharp with the next bit of the first and creased with that of the second; three points a triangle; and dots.
int32_t bee_view_edit(const float *how, size_t hn, const uint32_t *p, size_t pn, const uint32_t *l, size_t ln, const uint32_t *t, size_t tn, const uint32_t *d, size_t dn) {
    edit.lines = edit.tints = edit.dots = 0;
    dirty_n = 0; for (int i = 0; i < FRAMES; i++) frame[i].dirt = 0;
    if (!pn) return 1;
    if (hn != 15 || pn % 4 || ln % 2 || tn % 3 || pn > 1u << 28 || ln > 1u << 28 || tn > 1u << 28 || dn > 1u << 28) return 0;
    const size_t n = pn + ln + tn + dn; const uint32_t points = (uint32_t)(pn / 4);
    if (n * 4 > limits.maxStorageBufferRange) return 0;
    for (size_t i = 0; i < ln; i++) if ((l[i] & 0x3fffffffu) >= points) return 0;
    for (size_t i = 0; i < tn; i++) if (t[i] >= points) return 0;
    for (size_t i = 0; i < dn; i++) if (d[i] >= points) return 0;
    uint32_t *w = grown(edit.words, &edit.room, (uint32_t)n, 4); if (!w) return 0;
    edit.words = w; edit.n = (uint32_t)n;
    memcpy(w, p, pn * 4); w += pn;
    if (ln) memcpy(w, l, ln * 4);
    if (tn) memcpy(w + ln, t, tn * 4);
    if (dn) memcpy(w + ln + tn, d, dn * 4);
    edit.line = (uint32_t)pn; edit.tint = (uint32_t)(pn + ln); edit.dot = (uint32_t)(pn + ln + tn);
    edit.lines = (uint32_t)(ln / 2); edit.tints = (uint32_t)tn; edit.dots = (uint32_t)dn;
    memcpy(edit.row, how, sizeof edit.row); edit.level = how[12]; edit.scale = how[13]; edit.through = how[14] > 0.5f;
    edit.version++;
    return 1;
}
// Points of the mesh in edit mode that are somewhere else now: which, and three words each.
int32_t bee_view_edit_points(const uint32_t *p, size_t pn, const uint32_t *w, size_t wn) {
    if (pn > 1u << 26 || wn != pn * 3) return 0;
    for (size_t i = 0; i < pn; i++) if (p[i] >= edit.line / 4) return 0;
    if (!(edit.lines | edit.tints | edit.dots)) return 0;
    for (size_t i = 0; i < pn; i++) memcpy(edit.words + (size_t)p[i] * 4, w + i * 3, 12);
    uint32_t *d = dirty_n + pn < edit.line / 4 ? grown(dirty, &dirty_room, dirty_n + (uint32_t)pn, 4) : 0;
    if (!d) { edit.version++; dirty_n = 0; for (int i = 0; i < FRAMES; i++) frame[i].dirt = 0; return 1; } // so many that all may go
    dirty = d;
    memcpy(dirty + dirty_n, p, pn * 4); dirty_n += (uint32_t)pn;
    return 1;
}
// A view, kept inside the image whatever it says.
static void clamp_view(float *r) {
    if (!(r[0] >= 0 && r[0] <= (float)iw - 1)) r[0] = 0;
    if (!(r[1] >= 0 && r[1] <= (float)ih - 1)) r[1] = 0;
    if (!(r[2] >= 1 && r[0] + r[2] <= (float)iw)) r[2] = (float)iw - r[0];
    if (!(r[3] >= 1 && r[1] + r[3] <= (float)ih)) r[3] = (float)ih - r[1];
}
void bee_view_memory(uint64_t *out, size_t n) {
    if (n < 2) return;
    out[0] = out[1] = 0;
    for (uint32_t i = 0; i < pages; i++) { out[0] += page[i].b.size + page[i].map.size; for (uint32_t k = 0; k < page[i].n; k++) out[1] += page[i].free[k].size; }
}

// ---- a frame
static bool room(BeeBuf *b, size_t size, VkBufferUsageFlags use) {
    if (b->size >= size && b->b) return true;
    bee_buf_free(b);
    return bee_buf_new(b, size + size / 2 + 256, use, false);
}
static VkDescriptorType kind_of(uint32_t binding) { return binding == 0 || binding >= 5 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : binding == 1 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; }
static bool drawn(int k, const Run *r, bool wired, bool filled) { return mesh[r->mesh].used && (k == WIRE ? wired && mesh[r->mesh].lines : k == EDGED ? filled && (r->selected & 2) && mesh[r->mesh].lines : filled && !(r->selected & 2) && (k == SOLID || r->selected)); }
static bool prepare(int w, int h, unsigned f) {
    for (uint32_t i = 0; i < old_n;) if (bee_frames() - old[i].frame >= FRAMES) { range_free(old[i].page, old[i].at, old[i].size); old[i] = old[--old_n]; } else i++;
    if (iw != w || ih != h) { // the device is idle when the window's size changes
        BeeImg *all[] = {&color, &depth, &flat_depth, &mask, &mask_depth};
        for (int i = 0; i < 5; i++) bee_img_free(all[i]);
        iw = ih = 0;
        const VkImageUsageFlags d = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, s = VK_IMAGE_USAGE_SAMPLED_BIT;
        if (!bee_img_new(&color, w, h, BEE_FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, SAMPLES) || !bee_img_new(&depth, w, h, DEPTH, d, SAMPLES) || !bee_img_new(&flat_depth, w, h, DEPTH, d | s, VK_SAMPLE_COUNT_1_BIT) ||
            !bee_img_new(&mask, w, h, VK_FORMAT_R32_UINT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | s, VK_SAMPLE_COUNT_1_BIT) || !bee_img_new(&mask_depth, w, h, DEPTH, d | s, VK_SAMPLE_COUNT_1_BIT)) return false;
        iw = w; ih = h;
    }
    bool wired = false, filled = false;
    for (uint32_t i = 0; i < views; i++) if (camera[i][43] < 0.5f) wired = true; else filled = true;
    static bool had_wired, had_filled;
    if (wired != had_wired || filled != had_filled) { had_wired = wired; had_filled = filled; version++; }
    // What is drawn, in chunks; ordered by page, so that one call draws all of a page.
    static uint32_t counted;
    if (counted != version) {
        chunk_n = place_n = 0;
        for (int k = 0; k < KINDS; k++) {
            memset(group[k], 0, sizeof group[k]);
            for (uint32_t i = 0; i < run_n; i++) if (drawn(k, &run[i], wired, filled)) { group[k][mesh[run[i].mesh].page + 1] += (run[i].count + CHUNK - 1) / CHUNK; place_n += run[i].count; }
            group[k][0] = chunk_n;
            for (uint32_t p = 0; p < PAGES; p++) group[k][p + 1] += group[k][p];
            chunk_n = group[k][PAGES];
        }
        counted = version;
    }
    const uint64_t each = (uint64_t)place_n * 4, one = (uint64_t)chunk_n * sizeof(VkDrawIndexedIndirectCommand);
    while (views > 1 && (each * views > limits.maxStorageBufferRange / 2 || one * views > limits.maxStorageBufferRange / 2)) views--;
    if (!room(&frame[f].camera, VIEWS * STEP, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) || !room(&frame[f].patches, patch_size + 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) || !room(&frame[f].seen, each * views + 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) ||
        !room(&frame[f].cmds, one * views + 64, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) return false;
    if (!room(&frame[f].objects, (size_t)object_n * OBJECT * 4 + 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) || !room(&frame[f].chunks, (size_t)chunk_n * sizeof(Chunk) + 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) || !room(&frame[f].edit, (size_t)edit.n * 4 + 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) || !room(&frame[f].nets, (size_t)net_n * 4 + 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) { frame[f].version = frame[f].edited = 0; return false; }
    if (edit.n) {
        if (frame[f].edited != edit.version) { memcpy(frame[f].edit.p, edit.words, (size_t)edit.n * 4); frame[f].edited = edit.version; }
        else for (uint32_t i = frame[f].dirt; i < dirty_n; i++) memcpy((uint32_t *)frame[f].edit.p + (size_t)dirty[i] * 4, edit.words + (size_t)dirty[i] * 4, 12);
        frame[f].dirt = dirty_n;
        bool all = true; for (int i = 0; i < FRAMES; i++) all = all && (frame[i].dirt == dirty_n || frame[i].edited != edit.version);
        if (all) { dirty_n = 0; for (int i = 0; i < FRAMES; i++) frame[i].dirt = 0; }
    }
    for (uint32_t i = 0; i < views; i++) { clamp_view(&camera[i][32]); memcpy((uint8_t *)frame[f].camera.p + i * STEP, camera[i], sizeof camera[i]); }
    if (patch_size) memcpy(frame[f].patches.p, patch_data, patch_size);
    if (frame[f].version != version) {
        if (object_n) memcpy(frame[f].objects.p, object, (size_t)object_n * OBJECT * 4);
        if (net_n) memcpy(frame[f].nets.p, net, (size_t)net_n * 4);
        Chunk *out = frame[f].chunks.p;
        uint32_t place = 0;
        for (int k = 0; k < KINDS; k++) {
            static uint32_t next[PAGES]; memcpy(next, group[k], sizeof next);
            for (uint32_t i = 0; i < run_n; i++) {
                if (!drawn(k, &run[i], wired, filled)) continue;
                const Mesh *m = &mesh[run[i].mesh];
                const uint32_t start = m->at / 4 + m->vertices * 4;
                for (uint32_t at = 0; at < run[i].count; at += CHUNK) {
                    const uint32_t n = run[i].count - at < CHUNK ? run[i].count - at : CHUNK;
                    Chunk c = {.first = run[i].first + at, .count = n, .indices = k >= WIRE ? m->lines : m->indices, .first_index = k >= WIRE ? start + m->indices : start, .vertex_offset = (int32_t)(m->at / VERTEX), .place = place};
                    memcpy(c.ball, ball + i * 4, sizeof c.ball);
                    out[next[m->page]++] = c;
                    place += n;
                }
            }
        }
        frame[f].version = version;
    }
    VkDescriptorBufferInfo b[BINDINGS] = {{frame[f].objects.b, 0, VK_WHOLE_SIZE}, {frame[f].camera.b, 0, sizeof camera[0]}, {}, {}, {}, {frame[f].edit.b, 0, (VkDeviceSize)edit.n * 4 + 16 < limits.maxStorageBufferRange ? (VkDeviceSize)edit.n * 4 + 16 : (VkDeviceSize)edit.n * 4}, {frame[f].chunks.b, 0, VK_WHOLE_SIZE}, {frame[f].cmds.b, 0, VK_WHOLE_SIZE}, {frame[f].seen.b, 0, VK_WHOLE_SIZE}, {frame[f].nets.b, 0, VK_WHOLE_SIZE}};
    VkDescriptorImageInfo im[3] = {{0, mask.v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {0, mask_depth.v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {0, flat_depth.v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet ws[BINDINGS];
    for (uint32_t i = 0; i < BINDINGS; i++) ws[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dset[f], .dstBinding = i, .descriptorCount = 1,
        .descriptorType = kind_of(i), .pBufferInfo = i < 2 || i > 4 ? &b[i] : 0, .pImageInfo = i < 2 || i > 4 ? 0 : &im[i - 2]};
    vkUpdateDescriptorSets(dev, BINDINGS, ws, 0, 0);
    return true;
}
static uint32_t chunks_of(int k) { return group[k][PAGES] - group[k][0]; }
// Finds what is in each view, and writes the draws for it.
static void cull(VkCommandBuffer c, unsigned f) {
    if (!chunk_n || !views) return;
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, cull_pipe);
    for (uint32_t v = 0; v < views; v++) {
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &dset[f], 1, &(uint32_t){v * STEP});
        const bool wire = camera[v][43] < 0.5f;
        for (int k = 0; k < KINDS; k++) {
            const uint32_t n = chunks_of(k), wide = 32768;
            if (!n || wire != (k == WIRE)) continue;
            vkCmdPushConstants(c, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, (uint32_t[4]){group[k][0], n, v * chunk_n, v * place_n});
            vkCmdDispatch(c, n < wide ? n : wide, (n + wide - 1) / wide, 1);
        }
    }
    vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &(VkMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, .dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT}});
}
static void objects(VkCommandBuffer c, unsigned f, uint32_t v, int k) {
    const uint32_t each = sizeof(VkDrawIndexedIndirectCommand), most_draws = limits.maxDrawIndirectCount;
    for (uint32_t p = 0; p < pages; p++) {
        const uint32_t from = group[k][p], to = group[k][p + 1];
        if (from == to) continue;
        // Without a map there is something to read all the same, which nothing uses.
        vkCmdBindVertexBuffers(c, 0, 2, (VkBuffer[2]){page[p].b.b, page[p].map.b ? page[p].map.b : page[p].b.b}, (VkDeviceSize[2]){0, 0});
        vkCmdBindIndexBuffer(c, page[p].b.b, 0, VK_INDEX_TYPE_UINT32);
        for (uint32_t i = from; i < to;) { const uint32_t n = to - i < most_draws ? to - i : most_draws; vkCmdDrawIndexedIndirect(c, frame[f].cmds.b, ((VkDeviceSize)v * chunk_n + i) * each, n, each); i += n; }
    }
}
static VkRenderingAttachmentInfo attach(VkImageView v, bool depth_, bool keep) {
    return (VkRenderingAttachmentInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = v, .imageLayout = depth_ ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE};
}
static void look(VkCommandBuffer c, unsigned f, uint32_t i) {
    const float x = camera[i][32], y = camera[i][33], w = camera[i][34], h = camera[i][35];
    vkCmdSetViewport(c, 0, 1, &(VkViewport){x, y + h, w, -h, 0, 1});
    vkCmdSetScissor(c, 0, 1, &(VkRect2D){{(int32_t)x, (int32_t)y}, {(uint32_t)w, (uint32_t)h}});
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 2, (VkDescriptorSet[]){dset[f], bee_pictures_set()}, 1, &(uint32_t){i * STEP});
}
typedef struct { float row[12]; uint32_t at; float size, alpha, level; } Push;
static void edited(VkCommandBuffer c, bool through) {
    const uint32_t at[3] = {edit.tint, edit.line, edit.dot}, n[3] = {edit.tints, edit.lines * 6, edit.dots * 6};
    // The hidden first, and faint.
    for (int seen = !through; seen < 2; seen++) for (int k = 0; k < 3; k++) {
        if (!n[k] || (k == 2 && edit.level > 1.5f && !through)) continue; // the dots of faces are for what is seen through
        Push p = {.at = at[k], .size = edit.scale * (k == 2 ? edit.level > 1.5f ? 5.0f : 8.0f : 1.4f), .alpha = k == 0 ? (seen ? 0.35f : 0.12f) : seen ? 1 : 0.35f, .level = edit.level};
        memcpy(p.row, edit.row, sizeof p.row);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, edit_pipe[seen][k]);
        vkCmdPushConstants(c, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        vkCmdDraw(c, n[k], 1, 0, 0);
    }
}
static void record(VkCommandBuffer c, VkImageView target, const float clear[4], unsigned f) {
    const VkPipelineStageFlags2 cs = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, ds = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    const VkAccessFlags2 cw = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT, dw = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, sr = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    const VkImageAspectFlags ca = VK_IMAGE_ASPECT_COLOR_BIT, da = VK_IMAGE_ASPECT_DEPTH_BIT;
    const VkImageLayout none = VK_IMAGE_LAYOUT_UNDEFINED, cl = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, dl = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, rl = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bee_pictures_record(c);
    if (patch_n) {
        VkMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT};
        VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &b};
        vkCmdPipelineBarrier2(c, &d);
        for (uint32_t i = 0; i < patch_n; i++) {
            // Two of the same place must keep their order.
            if (i) { b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT; vkCmdPipelineBarrier2(c, &d); }
            vkCmdCopyBuffer(c, frame[f].patches.b, page[patch[i].page].b.b, patch[i].count, copy + patch[i].first);
        }
        b = (VkMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT, .dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT};
        vkCmdPipelineBarrier2(c, &d);
        patch_n = copy_n = 0; patch_size = 0;
    }
    bee_trace_record(c, f);
    cull(c, f);
    // The frames in flight share these images, so each waits for what the last one did to them.
    bee_barrier(c, color.i, ca, none, cl, cs, cw, cs, cw);
    bee_barrier(c, depth.i, da, none, dl, ds | cs, dw, ds, dw);
    bee_barrier(c, flat_depth.i, da, none, dl, ds | cs | fs, dw | cw, ds | cs, dw | cw);
    const VkRect2D all = {.extent = {(uint32_t)iw, (uint32_t)ih}};

    VkRenderingAttachmentInfo ka = attach(color.v, false, false), za = attach(depth.v, true, false);
    memcpy(ka.clearValue.color.float32, clear, 16);
    ka.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT; ka.resolveImageView = target; ka.resolveImageLayout = cl;
    za.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT; za.resolveImageView = flat_depth.v; za.resolveImageLayout = dl;
    vkCmdBeginRendering(c, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = all, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ka, .pDepthAttachment = &za});
    for (uint32_t i = 0, traced = 0; i < views; i++) {
        look(c, f, i);
        const bool wire = camera[i][43] < 0.5f, light = camera[i][43] > 2.5f && bee_trace_draw(c, traced++, &camera[i][32]);
        // Over it only what is drawn on top, for which it has to be known how far everything is.
        if (light) look(c, f, i);
        // Nodes are much work for each place: first how far everything is, and then only what is seen.
        const bool twice = worn && !wire && !light && camera[i][43] > 1.5f;
        if (twice) { vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, depth_pipe); objects(c, f, i, SOLID); }
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, wire ? wire_pipe : light ? depth_pipe : twice ? seen_pipe : mesh_pipe);
        const float top = limits.lineWidthRange[1], w = !wide || !(line_width > 1) ? 1 : line_width < top ? line_width : top;
        if (wire) vkCmdSetLineWidth(c, w);
        objects(c, f, i, wire ? WIRE : SOLID);
        if (!wire && chunks_of(EDGED)) { vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, wire_pipe); vkCmdSetLineWidth(c, w); objects(c, f, i, EDGED); }
        if (!no_grid) { vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, grid_pipe); vkCmdDraw(c, 3, 1, 0, 0); }
        edited(c, edit.through || wire);
    }
    vkCmdEndRendering(c);
    if (!chunks_of(OUTLINED) || !views) return;

    bee_barrier(c, mask.i, ca, none, cl, cs | fs, cw, cs, cw);
    bee_barrier(c, mask_depth.i, da, none, dl, ds | fs, dw, ds, dw);
    VkRenderingAttachmentInfo ma = attach(mask.v, false, true), mz = attach(mask_depth.v, true, true);
    vkCmdBeginRendering(c, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = all, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ma, .pDepthAttachment = &mz});
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, mask_pipe);
    for (uint32_t i = 0; i < views; i++) if (camera[i][43] >= 0.5f) { look(c, f, i); objects(c, f, i, OUTLINED); }
    vkCmdEndRendering(c);
    bee_barrier(c, mask.i, ca, cl, rl, cs, cw, fs, sr);
    bee_barrier(c, mask_depth.i, da, dl, rl, ds, dw, fs, sr);
    bee_barrier(c, flat_depth.i, da, dl, rl, ds | cs, dw | cw, fs, sr);
    // `target` was written by the resolve above.
    vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &(VkMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = cs, .srcAccessMask = cw, .dstStageMask = cs, .dstAccessMask = cw}});
    VkRenderingAttachmentInfo ta = attach(target, false, true); ta.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    vkCmdBeginRendering(c, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = all, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ta});
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, outline_pipe);
    for (uint32_t i = 0; i < views; i++) if (camera[i][43] >= 0.5f) { look(c, f, i); vkCmdDraw(c, 3, 1, 0, 0); }
    vkCmdEndRendering(c);
}
static void close_(void) {
    BeeImg *all[] = {&color, &depth, &flat_depth, &mask, &mask_depth};
    for (int i = 0; i < 5; i++) bee_img_free(all[i]);
    for (uint32_t i = 0; i < pages; i++) { bee_buf_free(&page[i].b); bee_buf_free(&page[i].map); free(page[i].free); }
    for (int i = 0; i < FRAMES; i++) { bee_buf_free(&frame[i].objects); bee_buf_free(&frame[i].nets); bee_buf_free(&frame[i].cmds); bee_buf_free(&frame[i].chunks); bee_buf_free(&frame[i].seen); bee_buf_free(&frame[i].camera); bee_buf_free(&frame[i].patches); bee_buf_free(&frame[i].edit); }
    VkPipeline p[] = {seen_pipe, mesh_pipe, grid_pipe, mask_pipe, outline_pipe, wire_pipe, cull_pipe, depth_pipe};
    for (size_t i = 0; i < sizeof p / sizeof p[0]; i++) vkDestroyPipeline(dev, p[i], 0);
    for (int i = 0; i < 6; i++) vkDestroyPipeline(dev, edit_pipe[i / 3][i % 3], 0);
    bee_trace_close();
    bee_pictures_close();
    vkDestroyPipelineLayout(dev, layout, 0); vkDestroyDescriptorPool(dev, pool, 0); vkDestroyDescriptorSetLayout(dev, dsl, 0);
    free(mesh); free(old); free(patch); free(patch_data); free(object); free(run); free(ball); free(copy); free(dirty);
    ball = 0; copy = 0; dirty = 0; copy_n = copy_room = dirty_n = dirty_room = 0; version++;
    mesh = 0; old = 0; patch = 0; patch_data = 0; object = 0; run = 0; pages = meshes = 0; open_ = false;
    old_n = old_room = patch_n = patch_room = object_n = run_n = views = 0; patch_size = patch_data_room = 0; iw = ih = 0;
    depth_pipe = seen_pipe = mesh_pipe = grid_pipe = mask_pipe = outline_pipe = wire_pipe = cull_pipe = 0; layout = 0; pool = 0; dsl = 0;
    free(edit.words); memset(&edit, 0, sizeof edit); memset(edit_pipe, 0, sizeof edit_pipe);
    memset(frame, 0, sizeof frame);
}

// ---- once
static const uint32_t mesh_vs[] = {
#include "view/mesh.vert.inc"
}, mesh_fs[] = {
#include "view/mesh.frag.inc"
}, mask_vs[] = {
#include "view/mask.vert.inc"
}, mask_fs[] = {
#include "view/mask.frag.inc"
}, full_vs[] = {
#include "view/full.vert.inc"
}, grid_vs[] = {
#include "view/grid.vert.inc"
}, grid_fs[] = {
#include "view/grid.frag.inc"
}, outline_fs[] = {
#include "view/outline.frag.inc"
}, tint_vs[] = {
#include "view/tint.vert.inc"
}, line_vs[] = {
#include "view/line.vert.inc"
}, dot_vs[] = {
#include "view/dot.vert.inc"
}, edit_fs[] = {
#include "view/edit.frag.inc"
}, dot_fs[] = {
#include "view/dot.frag.inc"
}, wire_vs[] = {
#include "view/wire.vert.inc"
}, cull_cs[] = {
#include "view/cull.comp.inc"
};
typedef struct { VkFormat color; VkSampleCountFlagBits samples; bool vertices, depth, write, blend, through, lines, blind; } Kind;
static bool pipeline(VkPipeline *out, const uint32_t *vs, size_t vn, const uint32_t *fs, size_t fn, Kind k) {
    VkShaderModule v = bee_shader(vs, vn), f = bee_shader(fs, fn);
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = v, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = f, .pName = "main",
            // The second: every layer of noise however far away, as BEE_ALL_DETAIL=1 asks of pictures too. Only mesh.frag has it.
            .pSpecializationInfo = &(VkSpecializationInfo){2, (VkSpecializationMapEntry[]){{0, 0, 4}, {1, 4, 4}}, 8, (uint32_t[]){k.blind, getenv("BEE_ALL_DETAIL") != NULL}}}};
    VkVertexInputBindingDescription bd[2] = {{0, VERTEX, VK_VERTEX_INPUT_RATE_VERTEX}, {1, 8, VK_VERTEX_INPUT_RATE_VERTEX}};
    VkVertexInputAttributeDescription ad[3] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32_UINT, 12}, {2, 1, VK_FORMAT_R32G32_SFLOAT, 0}};
    VkPipelineVertexInputStateCreateInfo in = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = k.vertices ? 2 : 0, .pVertexBindingDescriptions = bd, .vertexAttributeDescriptionCount = k.vertices ? 3 : 0, .pVertexAttributeDescriptions = ad};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_LINE_WIDTH};
    VkPipelineColorBlendAttachmentState at = {.blendEnable = k.blend, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorWriteMask = k.blind ? 0 : 15};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &k.color, .depthAttachmentFormat = k.depth ? DEPTH : VK_FORMAT_UNDEFINED};
    VkResult r = vkCreateGraphicsPipelines(dev, 0, 1, &(VkGraphicsPipelineCreateInfo){
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2, .pStages = st, .pVertexInputState = &in,
        .pInputAssemblyState = &(VkPipelineInputAssemblyStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = k.lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST},
        .pViewportState = &(VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1},
        .pRasterizationState = &(VkPipelineRasterizationStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1},
        .pMultisampleState = &(VkPipelineMultisampleStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = k.samples},
        .pDepthStencilState = &(VkPipelineDepthStencilStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = k.depth && !k.through, .depthWriteEnable = k.write, .depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL},
        .pColorBlendState = &(VkPipelineColorBlendStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at},
        .pDynamicState = &(VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = k.lines ? 3 : 2, .pDynamicStates = dyn},
        .layout = layout}, 0, out);
    vkDestroyShaderModule(dev, v, 0); vkDestroyShaderModule(dev, f, 0);
    return bee_ok(r, "a pipeline of the view");
}
static bool culling(void) {
    VkShaderModule m = bee_shader(cull_cs, sizeof cull_cs);
    VkResult r = vkCreateComputePipelines(dev, 0, 1, &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = layout,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"}}, 0, &cull_pipe);
    vkDestroyShaderModule(dev, m, 0);
    return bee_ok(r, "a pipeline of the view");
}
static const BeeContent content = {prepare, record, bee_trace_record, close_};
// Needs an open window. 1 fine; 0 it can't.
int32_t bee_view_open(void) {
    if (open_) return 1;
    const BeeGpu *g = bee_gpu();
    if (!g) return 0;
    VkPhysicalDeviceVulkan13Properties p13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES};
    VkPhysicalDeviceVulkan11Properties p11 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES, .pNext = &p13};
    VkPhysicalDeviceProperties2 props = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p11};
    vkGetPhysicalDeviceProperties2(g->phys, &props);
    limits = props.properties.limits;
    most = 0xf0000000u;
    if (p13.maxBufferSize < most) most = p13.maxBufferSize;
    if (p11.maxMemoryAllocationSize < most) most = p11.maxMemoryAllocationSize;
    dev = g->dev; rays = g->rays; wide = g->features.wideLines;
    // Every GPU with Vulkan 1.3 for a desktop has both.
    if (!g->features.multiDrawIndirect || !g->features.drawIndirectFirstInstance) return 0;
    VkDescriptorSetLayoutBinding b[BINDINGS];
    for (uint32_t i = 0; i < BINDINGS; i++) b[i] = (VkDescriptorSetLayoutBinding){i, kind_of(i), 1, i == 7 ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0};
    VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, FRAMES * 6}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, FRAMES}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, FRAMES * 3}};
    bool ok = bee_pictures_open(g) && bee_ok(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = BINDINGS, .pBindings = b}, 0, &dsl), "the view's layout") &&
        bee_ok(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2, .pSetLayouts = (VkDescriptorSetLayout[]){dsl, bee_pictures_layout()}, .pushConstantRangeCount = 1, .pPushConstantRanges = &(VkPushConstantRange){VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)}}, 0, &layout), "the view's layout") &&
        bee_ok(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = FRAMES, .poolSizeCount = 3, .pPoolSizes = sizes}, 0, &pool), "the view's descriptors");
    for (int i = 0; ok && i < FRAMES; i++) ok = bee_ok(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &dsl}, &dset[i]), "the view's descriptors");
    const VkSampleCountFlagBits one = VK_SAMPLE_COUNT_1_BIT;
    ok = ok && pipeline(&mesh_pipe, mesh_vs, sizeof mesh_vs, mesh_fs, sizeof mesh_fs, (Kind){BEE_FORMAT, SAMPLES, true, true, true, false, false, false}) &&
        pipeline(&depth_pipe, mesh_vs, sizeof mesh_vs, mesh_fs, sizeof mesh_fs, (Kind){BEE_FORMAT, SAMPLES, true, true, true, false, false, false, true}) &&
        pipeline(&seen_pipe, mesh_vs, sizeof mesh_vs, mesh_fs, sizeof mesh_fs, (Kind){BEE_FORMAT, SAMPLES, true, true, false, false, false, false}) &&
        pipeline(&grid_pipe, grid_vs, sizeof grid_vs, grid_fs, sizeof grid_fs, (Kind){BEE_FORMAT, SAMPLES, false, true, false, true, false, false}) &&
        pipeline(&mask_pipe, mask_vs, sizeof mask_vs, mask_fs, sizeof mask_fs, (Kind){VK_FORMAT_R32_UINT, one, true, true, true, false, false, false}) &&
        pipeline(&outline_pipe, full_vs, sizeof full_vs, outline_fs, sizeof outline_fs, (Kind){BEE_FORMAT, one, false, false, false, true, false, false}) &&
        pipeline(&wire_pipe, wire_vs, sizeof wire_vs, edit_fs, sizeof edit_fs, (Kind){BEE_FORMAT, SAMPLES, true, true, true, false, false, true}) && culling();
    for (int seen = 0; ok && seen < 2; seen++) {
        const Kind k = {BEE_FORMAT, SAMPLES, false, true, false, true, !seen, false};
        ok = pipeline(&edit_pipe[seen][0], tint_vs, sizeof tint_vs, edit_fs, sizeof edit_fs, k) && pipeline(&edit_pipe[seen][1], line_vs, sizeof line_vs, edit_fs, sizeof edit_fs, k) && pipeline(&edit_pipe[seen][2], dot_vs, sizeof dot_vs, dot_fs, sizeof dot_fs, k);
    }
    if (!ok) { close_(); return 0; }
    open_ = true;
    bee_trace_open(g);
    bee_set_content(&content);
    return 1;
}
