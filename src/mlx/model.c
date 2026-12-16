#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---------- JSON -> Mat ---------- */

/* Convert a JSON array-of-arrays-of-numbers into an m x n Mat (row-major). */
static Mat *json_to_mat(JsonValue *v) {
    if (!v || v->type != JSON_ARRAY) return NULL;
    JsonArray *rows = v->array;
    int m = rows->count;
    if (m == 0) return NULL;
    JsonValue *first = rows->items[0];
    if (!first || first->type != JSON_ARRAY) return NULL;
    int n = first->array->count;
    Mat *M = mat_create(m, n);
    if (!M) return NULL;
    for (int r = 0; r < m; r++) {
        JsonValue *rv = rows->items[r];
        if (!rv || rv->type != JSON_ARRAY) { mat_free(M); return NULL; }
        JsonArray *cols = rv->array;
        if (cols->count != n) { mat_free(M); return NULL; }
        for (int c = 0; c < n; c++) {
            JsonValue *cv = cols->items[c];
            double d = (cv && cv->type == JSON_NUMBER) ? cv->number : 0.0;
            M->data[r][c] = (float)d;
        }
    }
    return M;
}

/* ---------- WeightMap ---------- */

static int wm_put(WeightMap *wm, const char *name, Mat *mat) {
    if (wm->count == wm->capacity) {
        int nc = wm->capacity ? wm->capacity * 2 : 16;
        WeightEntry *ne = realloc(wm->entries, nc * sizeof(WeightEntry));
        if (!ne) return 0;
        wm->entries = ne;
        wm->capacity = nc;
    }
    wm->entries[wm->count].name = strdup(name);
    wm->entries[wm->count].mat = mat;
    wm->count++;
    return 1;
}

Mat *wm_get(WeightMap *wm, const char *name) {
    for (int i = 0; i < wm->count; i++)
        if (strcmp(wm->entries[i].name, name) == 0) return wm->entries[i].mat;
    return NULL;
}

void wm_free(WeightMap *wm) {
    if (!wm) return;
    for (int i = 0; i < wm->count; i++) {
        free(wm->entries[i].name);
        mat_free(wm->entries[i].mat);
    }
    free(wm->entries);
    wm->entries = NULL;
    wm->count = wm->capacity = 0;
}

int load_weights(const char *path, WeightMap *wm) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return -1; }
    size_t rd = fread(buf, 1, sz, f);
    fclose(f);
    buf[rd] = '\0';

    JsonValue *root = json_parse(buf);
    free(buf);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        return -1;
    }

    JsonObject *obj = root->object;
    for (int i = 0; i < obj->count; i++) {
        Mat *m = json_to_mat(obj->values[i]);
        if (!m) { json_free(root); return -1; }
        const char *name = obj->keys[i];
        /* MLX stores linear weights as (out, in) and computes x @ W.T.
           Java matmul(x, W) expects (in, out), so transpose on load.
           wte.weight is an embedding table indexed by token id; leave as-is. */
        if (strcmp(name, "wte.weight") != 0) {
            Mat *t = mat_transpose(m);
            mat_free(m);
            if (!t) { json_free(root); return -1; }
            m = t;
        }
        if (!wm_put(wm, name, m)) { json_free(root); return -1; }
    }
    json_free(root);
    return 0;
}

/* ---------- Config ---------- */

int load_config(const char *path, GPTConfig *cfg) {
    cfg->blockSize = 512;
    cfg->vocabSize = 256;
    cfg->nLayer = 4;
    cfg->nHead = 4;
    cfg->nEmbd = 256;

    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return 0; }
    size_t rd = fread(buf, 1, sz, f);
    fclose(f);
    buf[rd] = '\0';

    JsonValue *root = json_parse(buf);
    free(buf);
    if (!root || root->type != JSON_OBJECT) {
        json_free(root);
        return 0;
    }
    JsonValue *v;
    if ((v = json_object_get(root, "block_size")) && v->type == JSON_NUMBER)
        cfg->blockSize = (int)json_number_as_double(v);
    if ((v = json_object_get(root, "vocab_size")) && v->type == JSON_NUMBER)
        cfg->vocabSize = (int)json_number_as_double(v);
    if ((v = json_object_get(root, "n_layer")) && v->type == JSON_NUMBER)
        cfg->nLayer = (int)json_number_as_double(v);
    if ((v = json_object_get(root, "n_head")) && v->type == JSON_NUMBER)
        cfg->nHead = (int)json_number_as_double(v);
    if ((v = json_object_get(root, "n_embd")) && v->type == JSON_NUMBER)
        cfg->nEmbd = (int)json_number_as_double(v);
    json_free(root);
    return 0;
}

/* ---------- Forward pass ---------- */

/* Embedding lookup: idx (length T) -> Mat (T x nEmbd). Caller frees. */
static Mat *model_embed(Model *model, const int *idx, int T) {
    Mat *wte = wm_get(&model->w, "wte.weight");
    if (!wte) return NULL;
    int C = model->cfg.nEmbd;
    Mat *x = mat_create(T, C);
    if (!x) return NULL;
    for (int t = 0; t < T; t++) {
        int tok = idx[t];
        if (tok < 0 || tok >= wte->rows) tok = 0;
        memcpy(x->data[t], wte->data[tok], (size_t)C * sizeof(float));
    }
    return x;
}

static char *wname(char *buf, size_t sz, int layer, const char *suffix) {
    snprintf(buf, sz, "blocks.%d.%s", layer, suffix);
    return buf;
}

/* Causal self-attention on x (T x C). Returns new Mat (T x C); frees x. */
static Mat *model_attn(Model *model, Mat *x, int layer) {
    int T = x->rows;
    int C = model->cfg.nEmbd;
    int H = model->cfg.nHead;
    int D = C / H;

    char nm[256];
    Mat *cAttn = wm_get(&model->w, wname(nm, sizeof(nm), layer, "attn.c_attn.weight"));
    Mat *cProj = wm_get(&model->w, wname(nm, sizeof(nm), layer, "attn.c_proj.weight"));
    if (!cAttn || !cProj) { mat_free(x); return NULL; }

    Mat *qkv = mat_mul(x, cAttn); /* (T, 3C) */
    mat_free(x);
    if (!qkv) return NULL;

    Mat *q = mat_create(T, C);
    Mat *k = mat_create(T, C);
    Mat *v = mat_create(T, C);
    if (!q || !k || !v) {
        mat_free(qkv); mat_free(q); mat_free(k); mat_free(v);
        return NULL;
    }
    for (int t = 0; t < T; t++) {
        memcpy(q->data[t], qkv->data[t], (size_t)C * sizeof(float));
        memcpy(k->data[t], qkv->data[t] + C, (size_t)C * sizeof(float));
        memcpy(v->data[t], qkv->data[t] + 2 * C, (size_t)C * sizeof(float));
    }
    mat_free(qkv);

    Mat *qR = mat_rope(q, NULL, 10000);
    Mat *kR = mat_rope(k, NULL, 10000);
    mat_free(q);
    mat_free(k);
    if (!qR || !kR) { mat_free(qR); mat_free(kR); return NULL; }

    Mat *attnOut = mat_create(T, C);
    if (!attnOut) { mat_free(qR); mat_free(kR); return NULL; }

    float scale = 1.0f / (float)sqrt((double)D);
    for (int h = 0; h < H; h++) {
        Mat *qH = mat_create(T, D);
        Mat *kH = mat_create(T, D);
        Mat *vH = mat_create(T, D);
        if (!qH || !kH || !vH) {
            mat_free(qH); mat_free(kH); mat_free(vH);
            mat_free(qR); mat_free(kR); mat_free(attnOut);
            return NULL;
        }
        for (int t = 0; t < T; t++) {
            memcpy(qH->data[t], qR->data[t] + h * D, (size_t)D * sizeof(float));
            memcpy(kH->data[t], kR->data[t] + h * D, (size_t)D * sizeof(float));
            memcpy(vH->data[t], kR->data[t] + h * D, (size_t)D * sizeof(float));
        }
        Mat *kT = mat_transpose(kH);
        Mat *scores = mat_mul(qH, kT); /* (T, T) */
        mat_free(qH); mat_free(kH); mat_free(kT);
        if (!scores) { mat_free(vH); mat_free(qR); mat_free(kR); mat_free(attnOut); return NULL; }
        for (int i = 0; i < T; i++)
            for (int j = 0; j < T; j++)
                scores->data[i][j] *= scale;
        mat_apply_causal_mask(scores);
        Mat *probs = mat_softmax(scores);
        mat_free(scores);
        if (!probs) { mat_free(vH); mat_free(qR); mat_free(kR); mat_free(attnOut); return NULL; }
        Mat *outH = mat_mul(probs, vH); /* (T, D) */
        mat_free(probs); mat_free(vH);
        if (!outH) { mat_free(qR); mat_free(kR); mat_free(attnOut); return NULL; }
        for (int t = 0; t < T; t++)
            memcpy(attnOut->data[t] + h * D, outH->data[t], (size_t)D * sizeof(float));
        mat_free(outH);
    }
    mat_free(qR);
    mat_free(kR);

    Mat *res = mat_mul(attnOut, cProj);
    mat_free(attnOut);
    return res;
}

/* MLP: (T,C) -> (T,4C) -> squared relu -> (T,C). Frees x. */
static Mat *model_mlp(Model *model, Mat *x, int layer) {
    char nm[256];
    Mat *cFc = wm_get(&model->w, wname(nm, sizeof(nm), layer, "mlp.c_fc.weight"));
    Mat *cProj = wm_get(&model->w, wname(nm, sizeof(nm), layer, "mlp.c_proj.weight"));
    if (!cFc || !cProj) { mat_free(x); return NULL; }

    Mat *h = mat_mul(x, cFc); /* (T, 4C) */
    mat_free(x);
    if (!h) return NULL;
    int cols4 = h->cols;
    for (int i = 0; i < h->rows; i++) {
        for (int j = 0; j < cols4; j++) {
            float val = h->data[i][j];
            if (val < 0.0f) val = 0.0f;
            h->data[i][j] = val * val;
        }
    }
    Mat *out = mat_mul(h, cProj); /* (T, C) */
    mat_free(h);
    return out;
}

/* Transformer block: x + attn(norm(x)) + mlp(norm(x)). Frees x, returns new. */
static Mat *model_block(Model *model, Mat *x, int layer) {
    float eps = 1e-5f;
    Mat *normed = mat_rmsnorm(x, eps);
    if (!normed) { mat_free(x); return NULL; }
    Mat *attnOut = model_attn(model, normed, layer);
    if (!attnOut) { mat_free(x); return NULL; }
    Mat *x2 = mat_add(x, attnOut);
    mat_free(x);
    mat_free(attnOut);
    if (!x2) return NULL;
    Mat *normed2 = mat_rmsnorm(x2, eps);
    if (!normed2) { mat_free(x2); return NULL; }
    Mat *mlpOut = model_mlp(model, normed2, layer);
    if (!mlpOut) { mat_free(x2); return NULL; }
    Mat *x3 = mat_add(x2, mlpOut);
    mat_free(x2);
    mat_free(mlpOut);
    if (!x3) return NULL;
    return x3;
}

/* Full forward: idx (T) -> logits (T, vocab). Caller frees. */
Mat *model_forward(Model *model, const int *idx, int T) {
    Mat *x = model_embed(model, idx, T);
    if (!x) return NULL;
    for (int l = 0; l < model->cfg.nLayer; l++) {
        Mat *nx = model_block(model, x, l);
        if (!nx) { mat_free(x); return NULL; }
        x = nx;
    }
    Mat *rn = mat_rmsnorm(x, 1e-5f);
    mat_free(x);
    if (!rn) return NULL;
    x = rn;

    Mat *lmHead = wm_get(&model->w, "lm_head.weight");
    if (!lmHead) { mat_free(x); return NULL; }
    Mat *logits = mat_mul(x, lmHead);
    mat_free(x);
    if (!logits) return NULL;

    /* Logit cap: 15 * tanh(logits / 15), in place */
    for (int i = 0; i < logits->rows; i++)
        for (int j = 0; j < logits->cols; j++)
            logits->data[i][j] = 15.0f * (float)tanh((double)(logits->data[i][j] / 15.0f));
    return logits;
}

/* Sample next byte from logits (length V), temperature scaling. */
int model_sample(const float *logits, int V, float temperature, unsigned int *seed) {
    float max = -INFINITY;
    for (int j = 0; j < V; j++)
        if (logits[j] > max) max = logits[j];
    float *probs = malloc(V * sizeof(float));
    if (!probs) return V - 1;
    float sum = 0.0f;
    for (int j = 0; j < V; j++) {
        probs[j] = (float)exp((double)((logits[j] / temperature) - max));
        sum += probs[j];
    }
    for (int j = 0; j < V; j++) probs[j] /= sum;
    float r = (float)rand_r(seed) / (float)((unsigned)RAND_MAX + 1u);
    float acc = 0.0f;
    for (int j = 0; j < V; j++) {
        acc += probs[j];
        if (r <= acc) { free(probs); return j; }
    }
    free(probs);
    return V - 1;
}
