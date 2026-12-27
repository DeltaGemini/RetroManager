/* A small JSON reader: parse a whole document into a tree, look things up, free it. */
#ifndef RM_JSON_H
#define RM_JSON_H
#include <stddef.h>

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;

typedef struct JVal {
    JType type;
    double num;             /* J_NUM; J_BOOL is 0 or 1 */
    char *str;              /* J_STR */
    int count;              /* J_ARR, J_OBJ: how many items */
    struct JVal *items;     /* J_ARR, J_OBJ: the values */
    char **keys;            /* J_OBJ: the names, one per value */
} JVal;

/* Returns NULL (and writes why to err, if given) when text isn't JSON. Free with json_free. */
JVal *json_parse(const char *text, size_t len, char *err, size_t err_size);
void json_free(JVal *v);

/* Lookups never fail: a missing key is NULL, and the typed getters give a default. */
const JVal *json_get(const JVal *obj, const char *key);
const char *json_str(const JVal *obj, const char *key);   /* "" if absent or not a string */
double json_num(const JVal *obj, const char *key, double fallback);
int json_bool(const JVal *obj, const char *key);          /* true for true, or a non-zero number */
int json_len(const JVal *arr);                            /* 0 if not an array */
const JVal *json_at(const JVal *arr, int i);

#endif
