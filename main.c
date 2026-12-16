// A tour of des.h. Build and run it next to example.des:
//
//     cc -o example main.c && ./example

#include <stdio.h>

#define DES_IMPLEMENTATION // in exactly one .c file
#include "des.h"

static bool write_to_file(void *ctx, const char *data, size_t len) {
    return fwrite(data, 1, len, (FILE *)ctx) == len;
}

int main(void) {
    // des parses a string, so load the file however you like.
    static char text[4096];
    FILE       *file = fopen("example.des", "rb");
    if (!file) {
        printf("can't open example.des\n");
        return 1;
    }
    size_t len = fread(text, 1, sizeof text - 1, file);
    text[len]  = '\0';
    fclose(file);

    // ---- Parsing ----
    // Everything is allocated from the heap, and freed all at once at the end.

    Des_Heap  heap = {0};
    Des_Error err  = {0};
    Des_Node *root = des_parse(text, des_heap_allocator(&heap), &err);
    if (!root) {
        printf("example.des:%d:%d: %s\n", err.line, err.column, err.message);
        des_heap_free(&heap);
        return 1;
    }

    // ---- Getting values ----
    // Expressions are already worked out, so they're the same as other values.

    const char *title      = "";
    int64_t     difficulty = 0;
    double      gravity    = 0;
    bool        debug      = false;
    int64_t     hp         = 0;
    int64_t     x          = 0;

    des_get_string(root, &title, "full_title", &err);
    des_get_long(root, &difficulty, "difficulty", &err);
    des_get_double(root, &gravity, "gravity", &err);
    des_get_bool(root, &debug, "debug", &err);
    des_get_long(root, &hp, "player.hp", &err);   // inside an object
    des_get_long(root, &x, "player.pos.0", &err); // inside an array

    // err is only touched when something fails, so one check covers them all.
    if (err.type) {
        printf("%s\n", err.message);
        des_heap_free(&heap);
        return 1;
    }

    printf("title:      %s\n", title);
    printf("difficulty: %lld\n", (long long)difficulty);
    printf("gravity:    %g\n", gravity);
    printf("debug:      %s\n", debug ? "true" : "false");
    printf("player:     hp %lld, x %lld\n", (long long)hp, (long long)x);

    // ---- Optional values ----
    // Pass NULL to ignore the error. The variable keeps its old value.

    int64_t volume = 50;
    des_get_long(root, &volume, "volume", NULL);
    printf("volume:     %lld (the default)\n", (long long)volume);

    // ---- Looping ----
    // This works on arrays and objects. In an object, e->key is the name.

    const Des_Node *enemies = des_find(root, "enemies", NULL);
    if (enemies) {
        for (const Des_Node *e = enemies->first_child; e; e = e->next) {
            const char *name = "?";
            des_get_string(e, &name, "name", NULL); // paths start from e
            des_get_long(e, &hp, "hp", NULL);
            printf("enemy:      %s, hp %lld\n", name, (long long)hp);
        }
    }

    // ---- Overrides ----
    // Parse again with a different difficulty. Everything that uses it changes.

    Des_Override harder = {"difficulty", DES_LONG, {.integer = 5}};
    Des_Node    *new_root =
        des_parse_with(text, &harder, 1, des_heap_allocator(&heap), &err);
    if (new_root && des_get_long(new_root, &hp, "enemies.1.hp", &err))
        printf("boss hp on difficulty 5: %lld\n", (long long)hp);
    else
        printf("%s\n", err.message);

    // ---- Writing ----
    // Things in objects need a key. Things in arrays have NULL instead.

    printf("\n");
    Des_Writer w = des_writer(write_to_file, stdout);
    des_push_string(&w, "name", "Ada");
    des_push_bool(&w, "alive", true);
    des_push_hex(&w, "color", 0xFF8800);
    des_begin_object(&w, "window");
    des_push_long(&w, "width", 1280);
    des_push_double(&w, "scale", 1.5);
    des_end_object(&w);
    des_begin_array(&w, "scores");
    des_push_long(&w, NULL, 10);
    des_push_long(&w, NULL, 20);
    des_end_array(&w);

    // Parts of a parsed tree can be written too.
    des_write_node(&w, des_find(root, "player", NULL));

    if (!des_finish(&w)) printf("%s\n", w.error.message);

    des_heap_free(&heap); // frees both trees, and all their strings
    return 0;
}
