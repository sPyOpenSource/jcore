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

/* ---- scratch memory (bump allocator, no malloc) ---- */

#ifdef QEMU
#define RM_SCRATCH_SIZE (2 * 1024 * 1024)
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

/* RoPE: row t rotated by angle = t * base^(-2i/D). base=10000. */
static void rm_mat_rope(const Mat *x, Mat *out) {
    int T = x->rows, D = x->cols;
    const double ln_base = 9.210340371976184; /* ln(10000) */
    for (int t = 0; t < T; t++) {
        for (int i = 0; i < D / 2; i++) {
            float angle = (float)((double)t * expf_(-2.0 * (float)i * (float)ln_base / (double)D));
            float ca = cosf_(angle), sa = sinf_(angle);
            float x0 = x->data[t * D + 2 * i];
            float x1 = x->data[t * D + 2 * i + 1];
            out->data[t * D + 2 * i] = x0 * ca - x1 * sa;
            out->data[t * D + 2 * i + 1] = x0 * sa + x1 * ca;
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
    Mat *x, *normed, *qkv, *qR, *kR, *attnOut, *x2, *normed2, *h, *mlpOut, *x3, *rn, *logits;
    Mat *qH, *kH, *vH, *kT, *scores, *probs, *outH;
} Fwd;

static int fwd_alloc(Fwd *f, int T, int C, int H, int D, int vocab) {
    int fourC = C * 4;
    f->x = rm_mat_create(T, C);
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
    return f->x && f->normed && f->qkv && f->qR && f->kR && f->attnOut &&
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

    Mat cAttn_mat;
    cAttn_mat.data = cAttn->data;
    cAttn_mat.rows = cAttn->rows;
    cAttn_mat.cols = cAttn->cols;
    rm_mat_mul(inp, &cAttn_mat, f->qkv);

    /* qR = rope(q), kR = rope(k); v read from qkv v-slice per head */
    for (int t = 0; t < T; t++) {
        __builtin_memcpy(f->qR->data + t * C, f->qkv->data + t * 3 * C, (size_t)C * 4u);
        __builtin_memcpy(f->kR->data + t * C, f->qkv->data + t * 3 * C + C, (size_t)C * 4u);
    }
    rm_mat_rope(f->qR, f->qR);
    rm_mat_rope(f->kR, f->kR);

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

    Mat cProj_mat;
    cProj_mat.data = cProj->data;
    cProj_mat.rows = cProj->rows;
    cProj_mat.cols = cProj->cols;
    rm_mat_mul(output, &cProj_mat, f->x3);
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

    Mat cFc_mat, cProj_mat;
    cFc_mat.data = cFc->data; cFc_mat.rows = cFc->rows; cFc_mat.cols = cFc->cols;
    cProj_mat.data = cProj->data; cProj_mat.rows = cProj->rows; cProj_mat.cols = cProj->cols;

    Mat h_mat; h_mat.data = f->h->data; h_mat.rows = T; h_mat.cols = fourC;
    rm_mat_mul(inp, &cFc_mat, &h_mat);

    for (int i = 0; i < T * fourC; i++) {
        float val = f->h->data[i];
        if (val < 0.0f) val = 0.0f;
        f->h->data[i] = val * val;
    }

    rm_mat_mul(&h_mat, &cProj_mat, output);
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
    for (int l = 0; l < g->n_layer; l++) model_block(f, g, l, T, C, H, D);
    rm_mat_rmsnorm(f->x, 1e-5f, f->rn);
    __builtin_memcpy(f->x->data, f->rn->data, (size_t)T * C * 4u);

    Tensor *lmHead = wget(g, "lm_head.weight");  /* (C x vocab) after export transpose */
    Mat lm_mat;
    lm_mat.data = lmHead->data;
    lm_mat.rows = lmHead->rows;
    lm_mat.cols = lmHead->cols;
    rm_mat_mul(f->x, &lm_mat, f->logits);

    /* Logit cap: 15 * tanh(logits / 15), in place */
    for (int i = 0; i < T * vocab; i++)
        f->logits->data[i] = 15.0f * tanhf_(f->logits->data[i] / 15.0f);
    return 0;
}

/* Sample next byte from logits (length V), temperature scaling. */
static int model_sample(const float *logits, int V, float temperature, unsigned int *seed) {
    float max = -__builtin_inff();
    for (int j = 0; j < V; j++)
        if (logits[j] > max) max = logits[j];
    float probs[256];  /* vocab_size is 256; stack buffer avoids scratch use */
    if (V > 256) V = 256;
    float sum = 0.0f;
    for (int j = 0; j < V; j++) {
        probs[j] = expf_((logits[j] / temperature) - max);
        sum += probs[j];
    }
    for (int j = 0; j < V; j++) probs[j] /= sum;
    float r = (float)(*seed = *seed * 1103515245u + 12345u) / (float)0x100000000uLL;
    float acc = 0.0f;
    for (int j = 0; j < V; j++) {
        acc += probs[j];
        if (r <= acc) return j;
    }
    return V - 1;
}

/* ---- public API ---- */

#define MAX_NEW 120
#define TEMPERATURE 1.0f
#define SEED 123u

static void print_str(const char *s) {
    while (*s) putchar((unsigned char)*s++);
}

void run_model_from_buf(const void *model_data, unsigned long model_len,
                        const char *prompt) {
    Gmod g;
    if (gmod_parse(&g, model_data, model_len) != 0) {
        print_str("run_model: parse FAIL\n");
        return;
    }
    dprintf("run_model: n_layer=%d n_head=%d n_embd=%d vocab=%d block=%d n_tensors=%d\n",
            g.n_layer, g.n_head, g.n_embd, g.vocab_size, g.block_size, g.n_tensors);

    const char *p = prompt && *prompt ? prompt : "hello";
    size_t plen = __builtin_strlen(p);
    int cap = (int)plen + MAX_NEW + 1;
    int *generated = rm_scratch_alloc((unsigned)cap * sizeof(int));
    if (!generated) { print_str("run_model: alloc FAIL\n"); return; }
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
        int next = model_sample(last, g.vocab_size, TEMPERATURE, &seed);
        generated[n++] = next;
        putchar((unsigned char)next);
    }

    putchar('\n');
    putchar('\n');
}

void run_model_default_prompt(const void *model_data, size_t model_len) {
    run_model_from_buf(model_data, model_len, NULL);
}
