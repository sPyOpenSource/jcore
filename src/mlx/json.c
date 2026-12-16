#include "json.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *s;
    size_t i;
    size_t n;
} JsonCtx;

static void ws(JsonCtx *c) {
    while (c->i < c->n && isspace((unsigned char)c->s[c->i])) c->i++;
}

static char peek(JsonCtx *c) { return c->s[c->i]; }
static char nextc(JsonCtx *c) { return c->s[c->i++]; }

static JsonValue *v_new(int type) {
    JsonValue *v = calloc(1, sizeof(JsonValue));
    if (!v) return NULL;
    v->type = type;
    return v;
}

static int obj_put(JsonObject *o, const char *key, JsonValue *val) {
    if (o->count == o->capacity) {
        int nc = o->capacity ? o->capacity * 2 : 8;
        char **nk = realloc(o->keys, nc * sizeof(char *));
        JsonValue **nv = realloc(o->values, nc * sizeof(JsonValue *));
        if (!nk || !nv) return 0;
        o->keys = nk;
        o->values = nv;
        o->capacity = nc;
    }
    o->keys[o->count] = strdup(key);
    o->values[o->count] = val;
    o->count++;
    return 1;
}

static int arr_push(JsonArray *a, JsonValue *val) {
    if (a->count == a->capacity) {
        int nc = a->capacity ? a->capacity * 2 : 8;
        JsonValue **ni = realloc(a->items, nc * sizeof(JsonValue *));
        if (!ni) return 0;
        a->items = ni;
        a->capacity = nc;
    }
    a->items[a->count] = val;
    a->count++;
    return 1;
}

static char *parse_string(JsonCtx *c) {
    /* Assumes c->s[c->i] == '"'; consumes opening quote. */
    nextc(c);
    size_t cap = 64, len = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    while (c->i < c->n) {
        char ch = nextc(c);
        if (ch == '"') break;
        if (ch == '\\') {
            if (c->i >= c->n) break;
            char e = nextc(c);
            switch (e) {
                case '"': ch = '"'; break;
                case '\\': ch = '\\'; break;
                case '/': ch = '/'; break;
                case 'b': ch = '\b'; break;
                case 'f': ch = '\f'; break;
                case 'n': ch = '\n'; break;
                case 'r': ch = '\r'; break;
                case 't': ch = '\t'; break;
                case 'u': {
                    if (c->i + 4 > c->n) break;
                    unsigned int cp = 0;
                    for (int k = 0; k < 4; k++) {
                        char d = c->s[c->i + k];
                        cp <<= 4;
                        if (d >= '0' && d <= '9') cp += d - '0';
                        else if (d >= 'a' && d <= 'f') cp += d - 'a' + 10;
                        else if (d >= 'A' && d <= 'F') cp += d - 'A' + 10;
                    }
                    c->i += 4;
                    /* Only handle BMP directly; surrogate pairs ignored. */
                    ch = (char)(cp & 0xFF);
                    break;
                }
                default: ch = e; break;
            }
        }
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        buf[len++] = ch;
    }
    buf[len] = '\0';
    return buf;
}

static double parse_number(JsonCtx *c) {
    size_t start = c->i;
    if (c->i < c->n && c->s[c->i] == '-') c->i++;
    while (c->i < c->n) {
        char ch = c->s[c->i];
        if (isdigit((unsigned char)ch) || ch == '.' || ch == 'e' || ch == 'E' ||
            ch == '+' || ch == '-') {
            c->i++;
        } else {
            break;
        }
    }
    char *tmp = malloc(c->i - start + 1);
    if (!tmp) return 0.0;
    memcpy(tmp, c->s + start, c->i - start);
    tmp[c->i - start] = '\0';
    double d = strtod(tmp, NULL);
    free(tmp);
    return d;
}

static JsonValue *parse_value(JsonCtx *c);

static JsonValue *parse_object(JsonCtx *c) {
    nextc(c); /* { */
    ws(c);
    JsonValue *v = v_new(JSON_OBJECT);
    if (!v) return NULL;
    v->object = calloc(1, sizeof(JsonObject));
    if (!v->object) { free(v); return NULL; }
    if (peek(c) == '}') { nextc(c); return v; }
    while (1) {
        ws(c);
        if (peek(c) != '"') { /* error */ json_free(v); return NULL; }
        char *key = parse_string(c);
        if (!key) { json_free(v); return NULL; }
        ws(c);
        if (peek(c) != ':') { free(key); json_free(v); return NULL; }
        nextc(c); /* : */
        JsonValue *val = parse_value(c);
        if (!val) { free(key); json_free(v); return NULL; }
        if (!obj_put(v->object, key, val)) { free(key); json_free(v); return NULL; }
        free(key);
        ws(c);
        char cc = nextc(c);
        if (cc == '}') break;
        if (cc != ',') { json_free(v); return NULL; }
    }
    return v;
}

static JsonValue *parse_array(JsonCtx *c) {
    nextc(c); /* [ */
    ws(c);
    JsonValue *v = v_new(JSON_ARRAY);
    if (!v) return NULL;
    v->array = calloc(1, sizeof(JsonArray));
    if (!v->array) { free(v); return NULL; }
    if (peek(c) == ']') { nextc(c); return v; }
    while (1) {
        JsonValue *val = parse_value(c);
        if (!val) { json_free(v); return NULL; }
        if (!arr_push(v->array, val)) { json_free(v); return NULL; }
        ws(c);
        char cc = nextc(c);
        if (cc == ']') break;
        if (cc != ',') { json_free(v); return NULL; }
    }
    return v;
}

static JsonValue *parse_value(JsonCtx *c) {
    ws(c);
    char ch = peek(c);
    if (ch == '{') return parse_object(c);
    if (ch == '[') return parse_array(c);
    if (ch == '"') {
        JsonValue *v = v_new(JSON_STRING);
        if (!v) return NULL;
        char *s = parse_string(c);
        if (!s) { free(v); return NULL; }
        v->string = s;
        return v;
    }
    /* number */
    JsonValue *v = v_new(JSON_NUMBER);
    if (!v) return NULL;
    v->number = parse_number(c);
    return v;
}

JsonValue *json_parse(const char *s) {
    if (!s) return NULL;
    JsonCtx c;
    c.s = s;
    c.i = 0;
    c.n = strlen(s);
    JsonValue *v = parse_value(&c);
    return v;
}

JsonValue *json_object_get(JsonValue *v, const char *key) {
    if (!v || v->type != JSON_OBJECT) return NULL;
    JsonObject *o = v->object;
    for (int i = 0; i < o->count; i++) {
        if (strcmp(o->keys[i], key) == 0) return o->values[i];
    }
    return NULL;
}

double json_number_as_double(JsonValue *v) {
    if (!v || v->type != JSON_NUMBER) return 0.0;
    return v->number;
}

void json_free(JsonValue *v) {
    if (!v) return;
    switch (v->type) {
        case JSON_OBJECT: {
            JsonObject *o = v->object;
            for (int i = 0; i < o->count; i++) {
                free(o->keys[i]);
                json_free(o->values[i]);
            }
            free(o->keys);
            free(o->values);
            free(o);
            break;
        }
        case JSON_ARRAY: {
            JsonArray *a = v->array;
            for (int i = 0; i < a->count; i++) json_free(a->items[i]);
            free(a->items);
            free(a);
            break;
        }
        case JSON_STRING:
            free(v->string);
            break;
        case JSON_NUMBER:
            break;
    }
    free(v);
}
