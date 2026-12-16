#ifndef RUN_MODEL_H
#define RUN_MODEL_H

#define GMOD_MAGIC 0x444f4d47u  /* "GMOD" little-endian */

/* Run inference on a GMOD binary model blob held in RAM.
   model_data: pointer to the full GMOD binary (must remain valid for the call)
   model_len:  size of the blob in bytes
   prompt:     UTF-8 prompt (NULL => default "hello")
   Generates tokens and prints them via UART/console. */
void run_model_from_buf(const void *model_data, unsigned long model_len,
                        const char *prompt);

/* Convenience: run with the default prompt using a model blob the caller
   has arranged to be resident (e.g. linked via incbin or loaded via VFS). */
void run_model_default_prompt(const void *model_data, unsigned long model_len);

#endif /* RUN_MODEL_H */
