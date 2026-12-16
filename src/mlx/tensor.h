#ifndef TENSOR_H
#define TENSOR_H

#include <stddef.h>

/* Row-major 2D matrix of floats. */
typedef struct {
    float **data;   /* rows x cols */
    int rows;
    int cols;
} Mat;

/* Create an m x n matrix (zeroed). Returns NULL on alloc failure. */
Mat *mat_create(int m, int n);

/* Free a matrix (and its rows). Safe to call with NULL. */
void mat_free(Mat *m);

/* Helper: pointer to row r (no copy). */
static inline float *mat_row(Mat *m, int r) { return m->data[r]; }

/* C = A (m x k) @ B (k x n). Returns NULL on failure. */
Mat *mat_mul(const Mat *A, const Mat *B);

/* C = A + B (elementwise, same shape). Returns NULL on failure. */
Mat *mat_add(const Mat *A, const Mat *B);

/* Transpose. Returns NULL on failure. */
Mat *mat_transpose(const Mat *m);

/* Row-wise RMSNorm: out[i] = A[i] / sqrt(mean(A[i]^2) + eps). */
Mat *mat_rmsnorm(const Mat *x, float eps);

/* RoPE (traditional): rotate pairs (2i, 2i+1). If pos is non-NULL, pos[t] is
   the position for row t; otherwise row index t is used. Angle = pos * base^(-2i/D). */
Mat *mat_rope(const Mat *x, const int *pos, int base);

/* Row-wise softmax. */
Mat *mat_softmax(const Mat *x);

/* In-place causal mask: set scores[i][j] = -inf for j > i. */
void mat_apply_causal_mask(Mat *scores);

#endif /* TENSOR_H */
