#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_NEW 120
#define TEMPERATURE 1.0f
#define SEED 123u
#define READ_BUF 4096

static void trim_newline(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = '\0';
}

int main(int argc, char **argv) {
    const char *modelDir = (argc > 1) ? argv[1] : "models";

    GPTConfig cfg;
    char cfgPath[1024];
    snprintf(cfgPath, sizeof(cfgPath), "%s/config.json", modelDir);
    load_config(cfgPath, &cfg);

    char wPath[1024];
    snprintf(wPath, sizeof(wPath), "%s/model.json", modelDir);

    Model model;
    model.cfg = cfg;
    model.w.entries = NULL;
    model.w.count = 0;
    model.w.capacity = 0;

    if (load_weights(wPath, &model.w) != 0) {
        fprintf(stderr, "Failed to load weights from %s\n", wPath);
        wm_free(&model.w);
        return 1;
    }

    unsigned int seed = SEED;

    printf("=== MLX Model C Inference ===\n");
    printf("Config: n_layer=%d n_head=%d n_embd=%d vocab=%d block=%d\n",
           cfg.nLayer, cfg.nHead, cfg.nEmbd, cfg.vocabSize, cfg.blockSize);
    printf("Type a prompt (or 'quit' to exit):\n");

    char line[READ_BUF];
    while (1) {
        printf("prompt> ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        trim_newline(line);
        /* trim leading/trailing spaces */
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') continue;
        if (strcmp(p, "quit") == 0 || strcmp(p, "exit") == 0 ||
            strcmp(p, "QUIT") == 0 || strcmp(p, "EXIT") == 0) break;

        /* prompt bytes -> int tokens 0..255 */
        size_t plen = strlen(p);
        int capacity = (int)plen + MAX_NEW + 1;
        int *generated = malloc((size_t)capacity * sizeof(int));
        if (!generated) { fprintf(stderr, "alloc fail\n"); break; }
        int n = 0;
        for (size_t i = 0; i < plen; i++) generated[n++] = (unsigned char)p[i];

        for (int step = 0; step < MAX_NEW; step++) {
            int windowStart = n - cfg.blockSize;
            if (windowStart < 0) windowStart = 0;
            int wlen = n - windowStart;
            const int *window = generated + windowStart;

            Mat *logits = model_forward(&model, window, wlen);
            if (!logits) { fprintf(stderr, "forward failed\n"); break; }

            int next = model_sample(logits->data[logits->rows - 1],
                                    cfg.vocabSize, TEMPERATURE, &seed);
            mat_free(logits);

            generated[n++] = next;
        }

        /* emit bytes */
        fwrite("model> ", 1, 7, stdout);
        for (int i = 0; i < n; i++) {
            unsigned char b = (unsigned char)generated[i];
            putchar((char)b);
        }
        putchar('\n');
        putchar('\n');
        fflush(stdout);

        free(generated);
    }

    printf("Goodbye.\n");
    wm_free(&model.w);
    return 0;
}
