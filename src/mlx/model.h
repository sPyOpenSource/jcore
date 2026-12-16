#ifndef MODEL_H
#define MODEL_H

#include "json.h"
#include "tensor.h"

typedef struct {
    int blockSize;
    int vocabSize;
    int nLayer;
    int nHead;
    int nEmbd;
} GPTConfig;

typedef struct {
    char *name;
    Mat *mat;
} WeightEntry;

typedef struct {
    WeightEntry *entries;
    int count;
    int capacity;
} WeightMap;

typedef struct {
    GPTConfig cfg;
    WeightMap w;
} Model;

/* Load weights from a model.json file. Non-embedding matrices are transposed
   (MLX stores (out,in); we want (in,out)). wte.weight is left as-is. */
int load_weights(const char *path, WeightMap *wm);

/* Look up a matrix by name; returns NULL if missing. */
Mat *wm_get(WeightMap *wm, const char *name);

/* Free all weight matrices and names. */
void wm_free(WeightMap *wm);

/* Read config values from config.json if present, else defaults. */
int load_config(const char *path, GPTConfig *cfg);

/* Forward pass: idx (length T) -> logits (T x vocab) as a new Mat. Caller frees. */
Mat *model_forward(Model *model, const int *idx, int T);

/* Sample next byte from logits (length V) with temperature. Returns byte 0..V-1. */
int model_sample(const float *logits, int V, float temperature, unsigned int *seed);

#endif /* MODEL_H */
