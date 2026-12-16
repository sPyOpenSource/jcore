#include "tensor.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <float.h>

Mat *mat_create(int m, int n) {
    if (m <= 0 || n <= 0) return NULL;
    Mat *M = calloc(1, sizeof(Mat));
    if (!M) return NULL;
    M->rows = m;
    M->cols = n;
    M->data = calloc(m, sizeof(float *));
    if (!M->data) { free(M); return NULL; }
    for (int i = 0; i < m; i++) {
        M->data[i] = calloc(n, sizeof(float));
        if (!M->data[i]) {
            for (int j = 0; j < i; j++) free(M->data[j]);
            free(M->data);
            free(M);
            return NULL;
        }
    }
    return M;
}

void mat_free(Mat *m) {
    if (!m) return;
    if (m->data) {
        for (int i = 0; i < m->rows; i++) free(m->data[i]);
        free(m->data);
    }
    free(m);
}

Mat *mat_mul(const Mat *A, const Mat *B) {
    if (!A || !B || A->cols != B->rows) return NULL;
    int m = A->rows, k = A->cols, n = B->cols;
    Mat *C = mat_create(m, n);
    if (!C) return NULL;
    for (int i = 0; i < m; i++) {
        for (int j = 0; j < n; j++) {
            float sum = 0.0f;
            for (int p = 0; p < k; p++) sum += A->data[i][p] * B->data[p][j];
            C->data[i][j] = sum;
        }
    }
    return C;
}

Mat *mat_add(const Mat *A, const Mat *B) {
    if (!A || !B || A->rows != B->rows || A->cols != B->cols) return NULL;
    int m = A->rows, n = A->cols;
    Mat *C = mat_create(m, n);
    if (!C) return NULL;
    for (int i = 0; i < m; i++)
        for (int j = 0; j < n; j++)
            C->data[i][j] = A->data[i][j] + B->data[i][j];
    return C;
}

Mat *mat_transpose(const Mat *m) {
    if (!m) return NULL;
    int r = m->rows, c = m->cols;
    Mat *t = mat_create(c, r);
    if (!t) return NULL;
    for (int i = 0; i < r; i++)
        for (int j = 0; j < c; j++)
            t->data[j][i] = m->data[i][j];
    return t;
}

Mat *mat_rmsnorm(const Mat *x, float eps) {
    if (!x) return NULL;
    int m = x->rows, n = x->cols;
    Mat *out = mat_create(m, n);
    if (!out) return NULL;
    for (int i = 0; i < m; i++) {
        float sq = 0.0f;
        for (int j = 0; j < n; j++) sq += x->data[i][j] * x->data[i][j];
        float scale = 1.0f / (float)sqrt((double)(sq / (float)n + eps));
        for (int j = 0; j < n; j++) out->data[i][j] = x->data[i][j] * scale;
    }
    return out;
}

Mat *mat_rope(const Mat *x, const int *pos, int base) {
    if (!x) return NULL;
    int T = x->rows, D = x->cols;
    Mat *out = mat_create(T, D);
    if (!out) return NULL;
    for (int t = 0; t < T; t++) {
        int p = pos ? pos[t] : t;
        for (int i = 0; i < D / 2; i++) {
            double angle = (double)p * pow((double)base, -2.0 * i / (double)D);
            double ca = cos(angle), sa = sin(angle);
            float x0 = x->data[t][2 * i];
            float x1 = x->data[t][2 * i + 1];
            out->data[t][2 * i] = (float)(x0 * ca - x1 * sa);
            out->data[t][2 * i + 1] = (float)(x0 * sa + x1 * ca);
        }
    }
    return out;
}

Mat *mat_softmax(const Mat *x) {
    if (!x) return NULL;
    int m = x->rows, n = x->cols;
    Mat *out = mat_create(m, n);
    if (!out) return NULL;
    for (int i = 0; i < m; i++) {
        float max = -FLT_MAX;
        for (int j = 0; j < n; j++)
            if (x->data[i][j] > max) max = x->data[i][j];
        float sum = 0.0f;
        for (int j = 0; j < n; j++) {
            out->data[i][j] = (float)exp((double)(x->data[i][j] - max));
            sum += out->data[i][j];
        }
        for (int j = 0; j < n; j++) out->data[i][j] /= sum;
    }
    return out;
}

void mat_apply_causal_mask(Mat *scores) {
    if (!scores) return;
    int T = scores->rows;
    for (int i = 0; i < T; i++)
        for (int j = i + 1; j < T; j++)
            scores->data[i][j] = -FLT_MAX;
}
