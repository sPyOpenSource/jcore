#include "misc.h"

#include <stdint.h>

#include "run_model.h"

extern void putchar(int ch);
extern void puts(const char *s);

/* ---- bare-metal math (no libm) ---- */

static float sqrtf_(float x) {
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}

static float expf_(float x) {
    if (x < -20.0f) return 0.0f;
    if (x > 20.0f) return 4.85e8f;
    const float ln2 = 0.69314718056f;
    const float inv_ln2 = 1.44269504089f;
    float n = (float)(int)(x * inv_ln2);
    float t = x - n * ln2;
    float y = 1.0f + t * (0.99999994f + t * (0.49999870f + t * (0.16666728f
        + t * (0.04166540f + t * 0.00832981f))));
    union { float f; int i; } u;
    u.i = ((int)n + 127) << 23;
    return y * u.f;
}

static float sinf_(float x) {
    const float pi = 3.141592653589793f;
    const float pi2 = 6.283185307179586f;
    x = x - (float)(int)(x / pi2) * pi2;
    if (x < 0) x += pi2;
    int sign = 1;
    if (x > pi) { x -= pi; sign = -1; }
    if (x > pi * 0.5f) x = pi - x;
    float x2 = x * x;
    float y = x + x * x2 * (-1.0f/6.0f + x2 * (1.0f/120.0f
        + x2 * (-1.0f/5040.0f + x2 * (1.0f/3628800.0f))));
    return sign * y;
}

static float cosf_(float x) { return sinf_(x + 1.5707963267948966f); }

static float tanhf_(float x) {
    if (x < -6.0f) return -1.0f;
    if (x > 6.0f) return 1.0f;
    float e2x = expf_(2.0f * x);
    return (e2x - 1.0f) / (e2x + 1.0f);
}

/* ---- GMOD binary blob parsing (direct pointers into linked RAM blob) ---- */

#define GMOD_MAX_TENSORS 64

typedef struct {
    const char *name;
    int name_len;
    float *data;  /* row-major, rows*cols floats (read-only weights) */
    int rows;
    int cols;
    int wt;       /* 1: stored (out,in) as MLX/PyTorch save it; y = x @ W^T */
} Tensor;

typedef struct {
    int n_layer;
    int n_head;
    int n_embd;
    int vocab_size;
    int block_size;
    int n_tensors;
    Tensor tensors[GMOD_MAX_TENSORS];
} Gmod;

/* Read a little-endian int32 from possibly-unaligned p. */
static int32_t rd32(const unsigned char *p) {
    int32_t v;
    const unsigned char *src = p;
    unsigned char *dst = (unsigned char *)&v;
    dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
    return v;
}

/* Return 0 on success, -1 on error. */
static int gmod_parse(Gmod *g, const void *model_data, size_t model_len) {
    const unsigned char *p = (const unsigned char *)model_data;
    if (model_len < 28) return -1;
    g->n_layer = 0; g->n_head = 0; g->n_embd = 0;
    g->vocab_size = 0; g->block_size = 0; g->n_tensors = 0;

    int magic = rd32(p + 0);
    if (magic != GMOD_MAGIC) return -1;
    g->n_layer = rd32(p + 4);
    g->n_head = rd32(p + 8);
    g->n_embd = rd32(p + 12);
    g->vocab_size = rd32(p + 16);
    g->block_size = rd32(p + 20);
    g->n_tensors = rd32(p + 24);
    if (g->n_tensors < 0 || g->n_tensors > GMOD_MAX_TENSORS) return -1;

    size_t off = 28; /* start of tensor table */
    for (int i = 0; i < g->n_tensors; i++) {
        if (off + 4 > model_len) return -1;
        int name_len = rd32(p + off);
        off += 4;
        if (name_len < 0 || name_len > 64) return -1;
        if (off + name_len > model_len) return -1;
        const char *name = (const char *)(p + off);
        off += name_len;
        off += (-name_len) & 3; /* pad to 4 */
        if (off + 8 > model_len) return -1;
        int rows = rd32(p + off);
        int cols = rd32(p + off + 4);
        off += 8;
        if (rows < 0 || cols < 0) return -1;
        size_t data_bytes = (size_t)rows * (size_t)cols * 4u;
        if (off + data_bytes > model_len) return -1;
        Tensor *t = &g->tensors[i];
        t->name = name;
        t->name_len = name_len;
        t->data = (float *)(p + off);
        t->rows = rows;
        t->cols = cols;
        t->wt = 0;   /* export_model.py already transposed linears */
        off += data_bytes;
    }
    return 0;
}

static Tensor *gmod_find(Gmod *g, const char *name, int name_len) {
    for (int i = 0; i < g->n_tensors; i++) {
        Tensor *t = &g->tensors[i];
        int match = 1;
        if (t->name_len != name_len) match = 0;
        else {
            for (int k = 0; k < name_len; k++)
                if (t->name[k] != name[k]) { match = 0; break; }
        }
        if (match) return t;
    }
    return NULL;
}

static Tensor *wget(Gmod *g, const char *name) {
    return gmod_find(g, name, (int)__builtin_strlen(name));
}

/* Build "blocks.<layer>.<suffix>" without snprintf (no libc under -nostdlib). */
static void wname(char *buf, int bufsz, int layer, const char *suffix) {
    int i = 0;
    const char *pre = "blocks.";
    while (*pre && i + 1 < bufsz) buf[i++] = *pre++;
    if (layer == 0) {
        if (i + 1 < bufsz) buf[i++] = '0';
    } else {
        char digits[4]; int dn = 0, v = layer;
        while (v) { digits[dn++] = (char)('0' + v % 10); v /= 10; }
        while (dn > 0) { if (i + 1 < bufsz) buf[i++] = digits[--dn]; }
    }
    while (*suffix && i + 1 < bufsz) buf[i++] = *suffix++;
    buf[i] = '\0';
}

/* ---- safetensors (https://huggingface.co/docs/safetensors) ----
 *
 *   u64  N                 little-endian header length
 *   u8   header[N]         JSON: { "__metadata__": {"k": "v", ...},
 *                                  "name": {"dtype": "F32", "shape": [r, c],
 *                                           "data_offsets": [begin, end]}, ... }
 *   u8   data[]            offsets are relative to byte 8 + N
 *
 * Tensors keep the layout MLX/PyTorch save: linear weights are (out, in),
 * the embedding is (vocab, n_embd). Only F32 is supported.  Config comes
 * from __metadata__ (n_layer, n_head, n_embd, vocab_size, block_size) or,
 * where missing, from the tensor shapes.
 */

typedef struct {
    const char *p, *end;
    int err;
} Js;

static void js_ws(Js *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r'))
        j->p++;
}

static int js_eat(Js *j, char c) {
    js_ws(j);
    if (j->p < j->end && *j->p == c) { j->p++; return 1; }
    return 0;
}

static void js_need(Js *j, char c) {
    if (!js_eat(j, c)) j->err = 1;
}

/* String: returns start and length of the raw bytes between the quotes
   (escapes are skipped over, not decoded; tensor names have none). */
static int js_str(Js *j, const char **s) {
    js_ws(j);
    if (j->p >= j->end || *j->p != '"') { j->err = 1; return 0; }
    const char *b = ++j->p;
    while (j->p < j->end && *j->p != '"') {
        if (*j->p == '\\') j->p++;
        j->p++;
    }
    if (j->p >= j->end) { j->err = 1; return 0; }
    *s = b;
    return (int)(j->p++ - b);
}

static long long js_int(Js *j) {
    js_ws(j);
    long long v = 0;
    int neg = 0, any = 0;
    if (j->p < j->end && *j->p == '-') { neg = 1; j->p++; }
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9') { v = v * 10 + (*j->p++ - '0'); any = 1; }
    if (!any) j->err = 1;
    return neg ? -v : v;
}

static void js_skip(Js *j) {
    js_ws(j);
    if (j->p >= j->end) { j->err = 1; return; }
    char c = *j->p;
    if (c == '"') { const char *s; js_str(j, &s); return; }
    if (c == '{' || c == '[') {
        char close = c == '{' ? '}' : ']';
        j->p++;
        if (js_eat(j, close)) return;
        do {
            if (c == '{') { const char *s; js_str(j, &s); js_need(j, ':'); }
            js_skip(j);
        } while (!j->err && js_eat(j, ','));
        js_need(j, close);
        return;
    }
    while (j->p < j->end && *j->p != ',' && *j->p != '}' && *j->p != ']') j->p++;
}

static int js_is(const char *s, int n, const char *lit) {
    int i = 0;
    for (; i < n; i++) if (lit[i] != s[i]) return 0;
    return lit[i] == '\0';
}

/* __metadata__ values are strings by spec; accept bare numbers too. */
static void st_metadata(Js *j, Gmod *g) {
    js_ws(j);
    if (j->end - j->p >= 4 && js_is(j->p, 4, "null")) { j->p += 4; return; }  /* MLX, no metadata */
    js_need(j, '{');
    if (js_eat(j, '}')) return;
    do {
        const char *k; int kn = js_str(j, &k);
        js_need(j, ':');
        int v = 0;
        js_ws(j);
        if (j->p < j->end && *j->p == '"') {
            const char *s; int sn = js_str(j, &s);
            Js num = { s, s + sn, 0 };
            v = (int)js_int(&num);
            if (num.err) v = 0;
        } else if (j->p < j->end && (*j->p == '-' || (*j->p >= '0' && *j->p <= '9'))) {
            v = (int)js_int(j);
        } else {
            js_skip(j);
        }
        if (js_is(k, kn, "n_layer")) g->n_layer = v;
        else if (js_is(k, kn, "n_head")) g->n_head = v;
        else if (js_is(k, kn, "n_embd")) g->n_embd = v;
        else if (js_is(k, kn, "vocab_size")) g->vocab_size = v;
        else if (js_is(k, kn, "block_size")) g->block_size = v;
    } while (!j->err && js_eat(j, ','));
    js_need(j, '}');
}

static int st_parse(Gmod *g, void *model_data, size_t model_len) {
    unsigned char *p = (unsigned char *)model_data;
    g->n_layer = 0; g->n_head = 0; g->n_embd = 0;
    g->vocab_size = 0; g->block_size = 0; g->n_tensors = 0;

    if (model_len < 10 || rd32(p + 4) != 0) return -1;
    size_t hlen = (uint32_t)rd32(p);
    if (hlen < 2 || 8 + hlen > model_len || p[8] != '{') return -1;
    size_t data_off = 8 + hlen;
    size_t data_len = model_len - data_off;

    /* Byte offsets of each tensor are read first; pointers are set after
       the data block has been made 4-byte aligned (MLX does not pad the
       header, and VFP loads fault on unaligned floats). */
    long long begin[GMOD_MAX_TENSORS];
    Js j = { (const char *)p + 8, (const char *)p + data_off, 0 };
    js_need(&j, '{');
    if (!js_eat(&j, '}')) do {
        const char *name; int nlen = js_str(&j, &name);
        js_need(&j, ':');
        if (j.err) break;
        if (js_is(name, nlen, "__metadata__")) { st_metadata(&j, g); continue; }

        if (g->n_tensors >= GMOD_MAX_TENSORS) {
            dprintf("safetensors: more than %d tensors\n", GMOD_MAX_TENSORS);
            return -1;
        }
        int ndim = 0, f32 = 0;
        long long shape[2] = { 1, 1 }, off[2] = { -1, -1 };
        js_need(&j, '{');
        if (!js_eat(&j, '}')) do {
            const char *k; int kn = js_str(&j, &k);
            js_need(&j, ':');
            if (js_is(k, kn, "dtype")) {
                const char *d; int dn = js_str(&j, &d);
                f32 = js_is(d, dn, "F32");
                if (!f32) dprintf("safetensors: %.*s is %.*s, only F32 is supported\n",
                                  nlen, name, dn, d);
            } else if (js_is(k, kn, "shape")) {
                js_need(&j, '[');
                if (!js_eat(&j, ']')) {
                    do {
                        long long v = js_int(&j);
                        if (ndim < 2) shape[ndim] = v;
                        ndim++;
                    } while (!j.err && js_eat(&j, ','));
                    js_need(&j, ']');
                }
            } else if (js_is(k, kn, "data_offsets")) {
                js_need(&j, '[');
                off[0] = js_int(&j);
                js_need(&j, ',');
                off[1] = js_int(&j);
                js_need(&j, ']');
            } else {
                js_skip(&j);
            }
        } while (!j.err && js_eat(&j, ','));
        js_need(&j, '}');
        if (j.err) break;
        if (!f32) return -1;
        if (ndim > 2) {
            dprintf("safetensors: %.*s has %d dims\n", nlen, name, ndim);
            return -1;
        }
        if (ndim == 1) { shape[1] = shape[0]; shape[0] = 1; }
        if (shape[0] < 0 || shape[1] < 0 || off[0] < 0 || off[1] < off[0] ||
            (size_t)off[1] > data_len || off[1] - off[0] != shape[0] * shape[1] * 4) {
            dprintf("safetensors: bad shape/offsets for %.*s\n", nlen, name);
            return -1;
        }
        Tensor *t = &g->tensors[g->n_tensors];
        t->name = name;
        t->name_len = nlen;
        t->rows = (int)shape[0];
        t->cols = (int)shape[1];
        t->wt = !js_is(name, nlen, "wte.weight");
        begin[g->n_tensors++] = off[0];
    } while (!j.err && js_eat(&j, ','));
    if (!j.err) js_need(&j, '}');
    if (j.err) {
        dprintf("safetensors: bad header near byte %d\n", (int)(j.p - (const char *)p));
        return -1;
    }

    /* Slide the data down onto a 4-byte boundary. This only overwrites the
       last 1-3 bytes of the header (its closing braces), already parsed. */
    unsigned mis = (unsigned)((uintptr_t)(p + data_off) & 3u);
    if (mis) {
        __builtin_memmove(p + data_off - mis, p + data_off, data_len);
        data_off -= mis;
    }
    for (int i = 0; i < g->n_tensors; i++)
        g->tensors[i].data = (float *)(p + data_off + begin[i]);

    /* Config not in __metadata__: take it from the shapes. */
    Tensor *wte = gmod_find(g, "wte.weight", 10);
    if (wte) {
        if (!g->vocab_size) g->vocab_size = wte->rows;
        if (!g->n_embd) g->n_embd = wte->cols;
    }
    if (!g->n_layer) {
        for (int i = 0; i < g->n_tensors; i++) {
            const char *n = g->tensors[i].name;
            int nl = g->tensors[i].name_len, l = 0, k = 7;
            if (nl <= 7 || !js_is(n, 7, "blocks.")) continue;
            while (k < nl && n[k] >= '0' && n[k] <= '9') l = l * 10 + (n[k++] - '0');
            if (l + 1 > g->n_layer) g->n_layer = l + 1;
        }
    }
    if (!g->n_head) {
        g->n_head = 4;
        dprintf("safetensors: no n_head in __metadata__, using %d\n", g->n_head);
    }
    if (!g->block_size) g->block_size = 512;
    return 0;
}

/* Logical (in, out) size of a linear weight, whatever its stored layout. */
static int lin_in(const Tensor *t)  { return t->wt ? t->cols : t->rows; }
static int lin_out(const Tensor *t) { return t->wt ? t->rows : t->cols; }

static int need_lin(Gmod *g, const char *nm, int in, int out) {
    Tensor *t = wget(g, nm);
    if (!t) { dprintf("run_model: missing %s\n", nm); return -1; }
    if (lin_in(t) != in || lin_out(t) != out) {
        dprintf("run_model: %s is %dx%d, want in=%d out=%d\n", nm, t->rows, t->cols, in, out);
        return -1;
    }
    return 0;
}

/* Check every weight the forward pass uses, so a bad file fails here
   instead of faulting mid-inference. */
static int model_check(Gmod *g) {
    int C = g->n_embd, V = g->vocab_size;
    if (g->n_layer <= 0 || C <= 0 || g->n_head <= 0 || C % g->n_head ||
        V <= 0 || V > 256 || g->block_size <= 0) {
        dprintf("run_model: bad config\n");
        return -1;
    }
    Tensor *wte = wget(g, "wte.weight");
    if (!wte || wte->rows != V || wte->cols != C) {
        dprintf("run_model: wte.weight missing or not %dx%d\n", V, C);
        return -1;
    }
    char nm[128];
    for (int l = 0; l < g->n_layer; l++) {
        wname(nm, sizeof(nm), l, ".attn.c_attn.weight");
        if (need_lin(g, nm, C, 3 * C)) return -1;
        wname(nm, sizeof(nm), l, ".attn.c_proj.weight");
        if (need_lin(g, nm, C, C)) return -1;
        wname(nm, sizeof(nm), l, ".mlp.c_fc.weight");
        if (need_lin(g, nm, C, 4 * C)) return -1;
        wname(nm, sizeof(nm), l, ".mlp.c_proj.weight");
        if (need_lin(g, nm, 4 * C, C)) return -1;
    }
    Tensor *x0s = wget(g, "x0_scale");
    if (x0s && x0s->rows * x0s->cols != g->n_layer) {
        dprintf("run_model: x0_scale has %d values, want %d\n", x0s->rows * x0s->cols, g->n_layer);
        return -1;
    }
    return need_lin(g, "lm_head.weight", C, V);
}

/* ---- scratch memory (bump allocator, no malloc) ---- */

/* One forward pass over T tokens needs about T * 20.7 KB + 8 * T^2 bytes:
   4.1 MB at the longest window run_model makes (MAX_PROMPT + MAX_NEW). */
#ifdef QEMU
#define RM_SCRATCH_SIZE (6 * 1024 * 1024)
#else
#define RM_SCRATCH_SIZE (6 * 1024 * 1024)
#endif
static char rm_scratch[RM_SCRATCH_SIZE];
static unsigned rm_scratch_off;

static void rm_scratch_reset(void) { rm_scratch_off = 0; }

static void *rm_scratch_alloc(unsigned sz) {
    unsigned a = (rm_scratch_off + 15) & ~15u;
    if (a + sz > RM_SCRATCH_SIZE) return NULL;
    void *p = rm_scratch + a;
    __builtin_memset(p, 0, sz);
    rm_scratch_off = a + sz;
    return p;
}

/* ---- 2D matrix (row-major) backed by scratch ---- */

typedef struct {
    float *data;
    int rows;
    int cols;
} Mat;

static Mat *rm_mat_create(int rows, int cols) {
    size_t sz = (size_t)rows * (size_t)cols * 4u;
    float *d = rm_scratch_alloc(sz);
    if (!d) return NULL;
    Mat *m = rm_scratch_alloc(sizeof(Mat));
    if (!m) return NULL;
    m->data = d;
    m->rows = rows;
    m->cols = cols;
    return m;
}

static void rm_mat_mul(const Mat *A, const Mat *B, Mat *C) {
    /* C (m x n) = A (m x k) @ B (k x n) */
    int m = A->rows, k = A->cols, n = B->cols;
    for (int i = 0; i < m; i++) {
        for (int j = 0; j < n; j++) {
            float sum = 0.0f;
            for (int p = 0; p < k; p++) sum += A->data[i * k + p] * B->data[p * n + j];
            C->data[i * n + j] = sum;
        }
    }
}

/* C (m x out) = A (m x in) @ W, W given in either stored layout. */
static void rm_linear(const Mat *A, const Tensor *W, Mat *C) {
    if (!W->wt) {
        Mat B;
        B.data = W->data; B.rows = W->rows; B.cols = W->cols;
        rm_mat_mul(A, &B, C);
        return;
    }
    /* W is (out x in): every output is a dot product of two contiguous rows. */
    int m = A->rows, k = W->cols, n = W->rows;
    for (int i = 0; i < m; i++) {
        const float *a = A->data + (size_t)i * k;
        for (int j = 0; j < n; j++) {
            const float *w = W->data + (size_t)j * k;
            float sum = 0.0f;
            for (int p = 0; p < k; p++) sum += a[p] * w[p];
            C->data[(size_t)i * n + j] = sum;
        }
    }
}

static void rm_mat_add(const Mat *A, const Mat *B, Mat *C) {
    int n = A->rows * A->cols;
    for (int i = 0; i < n; i++) C->data[i] = A->data[i] + B->data[i];
}

static void rm_mat_transpose(const Mat *m, Mat *t) {
    int r = m->rows, c = m->cols;
    for (int i = 0; i < r; i++)
        for (int j = 0; j < c; j++)
            t->data[j * r + i] = m->data[i * c + j];
}

static void rm_mat_rmsnorm(const Mat *x, float eps, Mat *out) {
    int m = x->rows, n = x->cols;
    for (int i = 0; i < m; i++) {
        float sq = 0.0f;
        for (int j = 0; j < n; j++) sq += x->data[i * n + j] * x->data[i * n + j];
        float scale = 1.0f / sqrtf_(sq / (float)n + eps);
        for (int j = 0; j < n; j++) out->data[i * n + j] = x->data[i * n + j] * scale;
    }
}

/* Per head, as MLX nn.RoPE(head_dim, traditional=True, base=10000) and
   then norm() in train.py: pairs (2i, 2i+1) of each D-wide head slice of
   row t are rotated by t * 10000^(-2i/D), then the slice is RMS-normed. */
static void rm_rope_norm_heads(Mat *x, int H) {
    int T = x->rows, C = x->cols, D = C / H;
    const float ln_base = 9.210340371976184f; /* ln(10000) */
    for (int t = 0; t < T; t++) {
        for (int h = 0; h < H; h++) {
            float *v = x->data + (size_t)t * C + h * D;
            for (int i = 0; i < D / 2; i++) {
                float angle = (float)t * expf_(-2.0f * (float)i * ln_base / (float)D);
                float ca = cosf_(angle), sa = sinf_(angle);
                float x0 = v[2 * i], x1 = v[2 * i + 1];
                v[2 * i] = x0 * ca - x1 * sa;
                v[2 * i + 1] = x0 * sa + x1 * ca;
            }
            float sq = 0.0f;
            for (int j = 0; j < D; j++) sq += v[j] * v[j];
            float scale = 1.0f / sqrtf_(sq / (float)D + 1e-5f);
            for (int j = 0; j < D; j++) v[j] *= scale;
        }
    }
}

/* Row-wise softmax. */
static void rm_mat_softmax(const Mat *x, Mat *out) {
    int m = x->rows, n = x->cols;
    for (int i = 0; i < m; i++) {
        float max = x->data[i * n];
        for (int j = 1; j < n; j++)
            if (x->data[i * n + j] > max) max = x->data[i * n + j];
        float sum = 0.0f;
        for (int j = 0; j < n; j++) {
            out->data[i * n + j] = expf_(x->data[i * n + j] - max);
            sum += out->data[i * n + j];
        }
        for (int j = 0; j < n; j++) out->data[i * n + j] /= sum;
    }
}

/* In-place causal mask: scores[i*n+j] = -inf for j > i. */
static void rm_mat_apply_causal_mask(Mat *scores) {
    int T = scores->rows;
    for (int i = 0; i < T; i++)
        for (int j = i + 1; j < T; j++)
            scores->data[i * T + j] = -__builtin_inff();
}

/* ---- forward pass ---- */

typedef struct {
    Gmod *g;
    Mat *x, *x0, *normed, *qkv, *qR, *kR, *attnOut, *x2, *normed2, *h, *mlpOut, *x3, *rn, *logits;
    Mat *qH, *kH, *vH, *kT, *scores, *probs, *outH;
} Fwd;

static int fwd_alloc(Fwd *f, int T, int C, int H, int D, int vocab) {
    int fourC = C * 4;
    f->x = rm_mat_create(T, C);
    f->x0 = rm_mat_create(T, C);
    f->normed = rm_mat_create(T, C);
    f->qkv = rm_mat_create(T, 3 * C);
    f->qR = rm_mat_create(T, C);
    f->kR = rm_mat_create(T, C);
    f->attnOut = rm_mat_create(T, C);
    f->x2 = rm_mat_create(T, C);
    f->normed2 = rm_mat_create(T, C);
    f->h = rm_mat_create(T, fourC);
    f->mlpOut = rm_mat_create(T, C);
    f->x3 = rm_mat_create(T, C);
    f->rn = rm_mat_create(T, C);
    f->logits = rm_mat_create(T, vocab);
    f->qH = rm_mat_create(T, D);
    f->kH = rm_mat_create(T, D);
    f->vH = rm_mat_create(T, D);
    f->kT = rm_mat_create(D, T);
    f->scores = rm_mat_create(T, T);
    f->probs = rm_mat_create(T, T);
    f->outH = rm_mat_create(T, D);
    return f->x && f->x0 && f->normed && f->qkv && f->qR && f->kR && f->attnOut &&
           f->x2 && f->normed2 && f->h && f->mlpOut && f->x3 && f->rn &&
           f->logits && f->qH && f->kH && f->vH && f->kT && f->scores &&
           f->probs && f->outH;
}

static void model_embed(Fwd *f, Gmod *g, const int *idx, int T) {
    int C = f->x->cols;
    Tensor *wte = wget(g, "wte.weight");
    for (int t = 0; t < T; t++) {
        int tok = idx[t];
        if (tok < 0 || tok >= wte->rows) tok = 0;
        __builtin_memcpy(f->x->data + t * C, wte->data + tok * (size_t)wte->cols, (size_t)C * 4u);
    }
}

/* Causal self-attention: input `inp` (T x C), writes `output` (T x C). */
static void model_attn(Fwd *f, Gmod *g, int layer, int T, int C, int H, int D,
                       const Mat *inp, Mat *output) {
    char nm[128];
    wname(nm, sizeof(nm), layer, ".attn.c_attn.weight");
    Tensor *cAttn = wget(g, nm);
    wname(nm, sizeof(nm), layer, ".attn.c_proj.weight");
    Tensor *cProj = wget(g, nm);
    if (!cAttn || !cProj) return;

    rm_linear(inp, cAttn, f->qkv);

    /* qR = rope(q), kR = rope(k); v read from qkv v-slice per head */
    for (int t = 0; t < T; t++) {
        __builtin_memcpy(f->qR->data + t * C, f->qkv->data + t * 3 * C, (size_t)C * 4u);
        __builtin_memcpy(f->kR->data + t * C, f->qkv->data + t * 3 * C + C, (size_t)C * 4u);
    }
    rm_rope_norm_heads(f->qR, H);
    rm_rope_norm_heads(f->kR, H);

    __builtin_memset(output->data, 0, (size_t)T * C * 4u);

    float scale = 1.0f / sqrtf_((float)D);
    for (int h = 0; h < H; h++) {
        for (int t = 0; t < T; t++) {
            __builtin_memcpy(f->qH->data + t * D, f->qR->data + t * C + h * D, (size_t)D * 4u);
            __builtin_memcpy(f->kH->data + t * D, f->kR->data + t * C + h * D, (size_t)D * 4u);
            __builtin_memcpy(f->vH->data + t * D, f->qkv->data + t * 3 * C + 2 * C + h * D, (size_t)D * 4u);
        }
        Mat kH_mat, kT_mat;
        kH_mat.data = f->kH->data; kH_mat.rows = T; kH_mat.cols = D;
        kT_mat.data = f->kT->data; kT_mat.rows = D; kT_mat.cols = T;
        rm_mat_transpose(&kH_mat, &kT_mat);

        Mat qH_mat, scores_mat;
        qH_mat.data = f->qH->data; qH_mat.rows = T; qH_mat.cols = D;
        scores_mat.data = f->scores->data; scores_mat.rows = T; scores_mat.cols = T;
        rm_mat_mul(&qH_mat, &kT_mat, &scores_mat);
        for (int i = 0; i < T; i++)
            for (int j = 0; j < T; j++)
                f->scores->data[i * T + j] *= scale;
        rm_mat_apply_causal_mask(f->scores);

        Mat probs_mat;
        probs_mat.data = f->probs->data; probs_mat.rows = T; probs_mat.cols = T;
        rm_mat_softmax(f->scores, &probs_mat);

        Mat vH_mat, outH_mat;
        vH_mat.data = f->vH->data; vH_mat.rows = T; vH_mat.cols = D;
        outH_mat.data = f->outH->data; outH_mat.rows = T; outH_mat.cols = D;
        rm_mat_mul(&probs_mat, &vH_mat, &outH_mat);

        for (int t = 0; t < T; t++)
            __builtin_memcpy(output->data + t * C + h * D, f->outH->data + t * D, (size_t)D * 4u);
    }

    rm_linear(output, cProj, f->x3);
    __builtin_memcpy(output->data, f->x3->data, (size_t)T * C * 4u);
}

/* MLP: input `inp` (T x C), writes `output` (T x C). cFc is (C x 4C), cProj is (4C x C). */
static void model_mlp(Fwd *f, Gmod *g, int layer, int T, int C,
                      const Mat *inp, Mat *output) {
    char nm[128];
    wname(nm, sizeof(nm), layer, ".mlp.c_fc.weight");
    Tensor *cFc = wget(g, nm);
    wname(nm, sizeof(nm), layer, ".mlp.c_proj.weight");
    Tensor *cProj = wget(g, nm);
    if (!cFc || !cProj) return;
    int fourC = C * 4;

    Mat h_mat; h_mat.data = f->h->data; h_mat.rows = T; h_mat.cols = fourC;
    rm_linear(inp, cFc, &h_mat);

    for (int i = 0; i < T * fourC; i++) {
        float val = f->h->data[i];
        if (val < 0.0f) val = 0.0f;
        f->h->data[i] = val * val;
    }

    rm_linear(&h_mat, cProj, output);
}

/* Transformer block: x -> x + attn(norm(x)) + mlp(norm(x)). Result in f->x. */
static void model_block(Fwd *f, Gmod *g, int layer, int T, int C, int H, int D) {
    float eps = 1e-5f;
    rm_mat_rmsnorm(f->x, eps, f->normed);            /* normed = rmsnorm(x) */
    model_attn(f, g, layer, T, C, H, D, f->normed, f->attnOut);
    rm_mat_add(f->x, f->attnOut, f->x2);             /* x2 = x + attnOut */
    rm_mat_rmsnorm(f->x2, eps, f->normed2);          /* normed2 = rmsnorm(x2) */
    model_mlp(f, g, layer, T, C, f->normed2, f->mlpOut);
    rm_mat_add(f->x2, f->mlpOut, f->x3);             /* x3 = x2 + mlpOut */
    __builtin_memcpy(f->x->data, f->x3->data, (size_t)T * C * 4u);  /* x = x3 */
}

/* Full forward: idx (T) -> logits (T x vocab) in f->logits. Returns 0 on success. */
static int model_forward(Fwd *f, Gmod *g, const int *idx, int T) {
    int C = g->n_embd, H = g->n_head, D = C / H, vocab = g->vocab_size;
    rm_scratch_reset();
    if (!fwd_alloc(f, T, C, H, D, vocab)) return -1;

    model_embed(f, g, idx, T);
    /* x0_scale (train.py): block i sees x + x0_scale[i] * x0, x0 = embedding.
       Optional: older exports (model.json) do not have it. */
    Tensor *x0s = wget(g, "x0_scale");
    if (x0s) __builtin_memcpy(f->x0->data, f->x->data, (size_t)T * C * 4u);
    for (int l = 0; l < g->n_layer; l++) {
        if (x0s) {
            float sc = x0s->data[l];
            for (int i = 0; i < T * C; i++) f->x->data[i] += sc * f->x0->data[i];
        }
        model_block(f, g, l, T, C, H, D);
    }
    rm_mat_rmsnorm(f->x, 1e-5f, f->rn);
    __builtin_memcpy(f->x->data, f->rn->data, (size_t)T * C * 4u);

    rm_linear(f->x, wget(g, "lm_head.weight"), f->logits);

    /* Logit cap: 15 * tanh(logits / 15), in place */
    for (int i = 0; i < T * vocab; i++)
        f->logits->data[i] = 15.0f * tanhf_(f->logits->data[i] / 15.0f);
    return 0;
}

/* Sampling settings. TOP_K 0 or TOP_P 1.0 turns that filter off. */
#define TEMPERATURE 0.8f
#define TOP_K 50
#define TOP_P 0.95f
#define REP_PENALTY 1.1f

/* Sample the next byte from logits (length V <= 256), in the order of
   test_generation() in the Python test script:
   1. temperature,
   2. repetition penalty, once per distinct byte already in the context
      (CTRL / Hugging Face style: positive logits divided, negative multiplied),
   3. top-k: keep the TOP_K most likely bytes,
   4. top-p: of those, keep the smallest set whose probability reaches TOP_P,
   5. draw from what is left, renormalised. */
static int model_sample(const float *logits, int V, const int *ctx, int n_ctx,
                        unsigned int *seed) {
    float l[256];
    int idx[256];
    float prob[256];
    unsigned char seen[256];
    if (V > 256) V = 256;

    __builtin_memset(seen, 0, sizeof(seen));
    for (int i = 0; i < n_ctx; i++)
        if (ctx[i] >= 0 && ctx[i] < V) seen[ctx[i]] = 1;
    for (int j = 0; j < V; j++) {
        float x = logits[j] / TEMPERATURE;
        if (seen[j]) x = x > 0.0f ? x / REP_PENALTY : x * REP_PENALTY;
        l[j] = x;
        idx[j] = j;
    }

    /* Partial selection sort: idx[0..k-1] become the k largest, descending. */
    int k = (TOP_K > 0 && TOP_K < V) ? TOP_K : V;
    for (int i = 0; i < k; i++) {
        int best = i;
        for (int j = i + 1; j < V; j++)
            if (l[idx[j]] > l[idx[best]]) best = j;
        int t = idx[i]; idx[i] = idx[best]; idx[best] = t;
    }

    float max = l[idx[0]], sum = 0.0f;
    for (int i = 0; i < k; i++) {
        prob[i] = expf_(l[idx[i]] - max);
        sum += prob[i];
    }

    /* Top-p over the top-k, most likely first: keep bytes up to and
       including the one that takes the total past TOP_P. */
    int keep = k;
    float cum = 0.0f;
    for (int i = 0; i < k; i++) {
        cum += prob[i] / sum;
        if (cum > TOP_P) { keep = i + 1; break; }
    }
    float kept = 0.0f;
    for (int i = 0; i < keep; i++) kept += prob[i];

    /* Top 24 bits of the LCG state; its low bits are poor. */
    *seed = *seed * 1103515245u + 12345u;
    float r = (float)(*seed >> 8) * (1.0f / 16777216.0f) * kept;
    float acc = 0.0f;
    for (int i = 0; i < keep; i++) {
        acc += prob[i];
        if (r < acc) return idx[i];
    }
    return idx[keep - 1];
}

/* ---- public API ---- */

#define MAX_NEW 120
#define MAX_PROMPT 64
#define SEED 123u

static void print_str(const char *s) {
    while (*s) putchar((unsigned char)*s++);
}

void run_model_from_buf(const void *model_data, unsigned long model_len,
                        const char *prompt) {
    static Gmod g;   /* ~1.5 KB: keep it off the thread stack */
    const char *fmt;
    int rc;
    if (model_len >= 4 && rd32(model_data) == (int32_t)GMOD_MAGIC) {
        fmt = "GMOD";
        rc = gmod_parse(&g, model_data, model_len);
    } else {
        fmt = "safetensors";
        rc = st_parse(&g, (void *)model_data, model_len);
    }
    if (rc == 0) rc = model_check(&g);
    if (rc != 0) {
        dprintf("run_model: %s parse FAIL\n", fmt);
        return;
    }
    dprintf("run_model: %s n_layer=%d n_head=%d n_embd=%d vocab=%d block=%d n_tensors=%d\n",
            fmt, g.n_layer, g.n_head, g.n_embd, g.vocab_size, g.block_size, g.n_tensors);

    const char *p = prompt && *prompt ? prompt : "hello";
    size_t plen = __builtin_strlen(p);
    /* Not in scratch: every forward pass resets and clears scratch. */
    static int generated[MAX_PROMPT + MAX_NEW];
    if (plen > MAX_PROMPT) plen = MAX_PROMPT;
    int n = 0;
    for (size_t i = 0; i < plen; i++) generated[n++] = (unsigned char)p[i];

    print_str("model> ");
    /* echo the prompt bytes as they are "generated" */
    for (int i = 0; i < n; i++) putchar((unsigned char)generated[i]);

    unsigned int seed = SEED;
    Fwd f;

    for (int step = 0; step < MAX_NEW; step++) {
        int windowStart = n - g.block_size;
        if (windowStart < 0) windowStart = 0;
        int wlen = n - windowStart;
        const int *window = generated + windowStart;

        if (model_forward(&f, &g, window, wlen) != 0) {
            print_str("run_model: forward FAIL\n");
            break;
        }
        const float *last = f.logits->data + (size_t)(wlen - 1) * g.vocab_size;
        int next = model_sample(last, g.vocab_size, window, wlen, &seed);
        generated[n++] = next;
        putchar((unsigned char)next);
        /* Stop at a blank line (stop_at=b"\n\n"), once both are generated. */
        if (n - (int)plen >= 2 && generated[n - 1] == '\n' && generated[n - 2] == '\n')
            break;
    }

    putchar('\n');
    putchar('\n');
}

void run_model_default_prompt(const void *model_data, size_t model_len) {
    run_model_from_buf(model_data, model_len, NULL);
}
