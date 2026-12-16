#ifndef JSON_H
#define JSON_H

#include <stddef.h>

/* Minimal JSON value: object, array, string, or number. */
typedef struct JsonValue JsonValue;

typedef struct {
    char **keys;
    JsonValue **values;
    int count;
    int capacity;
} JsonObject;

typedef struct {
    JsonValue **items;
    int count;
    int capacity;
} JsonArray;

enum {
    JSON_OBJECT,
    JSON_ARRAY,
    JSON_STRING,
    JSON_NUMBER
};

struct JsonValue {
    int type;
    union {
        JsonObject *object;
        JsonArray *array;
        char *string;
        double number;
    };
};

/* Parse a JSON string into a JsonValue tree. Returns NULL on error. */
JsonValue *json_parse(const char *s);

/* Lookup a key in an object; returns NULL if not present or not an object. */
JsonValue *json_object_get(JsonValue *v, const char *key);

/* Get a double from a number node. */
double json_number_as_double(JsonValue *v);

/* Free an entire JSON tree. */
void json_free(JsonValue *v);

#endif /* JSON_H */
