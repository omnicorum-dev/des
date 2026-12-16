# des

A small data format with expressions,
and a single-header C11 library to read and write it.

```
difficulty = 2,

player = { hp = 100 / $.difficulty, pos = [4, 10] },
boss   = { hp = ^.player.hp * 10 },
```

## Getting started

Copy `des.h` into your project. There's nothing else to install or link.

```c
#include <stdio.h>

#define DES_IMPLEMENTATION // in exactly one .c file
#include "des.h"

int main(void) {
    const char *text = "difficulty = 2, hp = 100 / difficulty";

    Des_Heap  heap = {0};
    Des_Error err  = {0};
    Des_Node *root = des_parse(text, des_heap_allocator(&heap), &err);

    int64_t hp = 0;
    if (root && des_get_long(root, &hp, "hp", &err))
        printf("hp: %lld\n", (long long)hp);
    else
        printf("%d:%d: %s\n", err.line, err.column, err.message);

    des_heap_free(&heap);
    return 0;
}
```

## The format

```
# Comments start with a hash
name   = "Ada",                  # string
lives  = 3,                      # long
color  = 0xFF8800,               # also a long
speed  = 4.5,                    # double
alive  = true,                   # boolean
window = { width = 1280 },       # object
scores = [10, 20, 30],           # array

const tile = 32,                 # only visible inside this file
area = window.width * tile,      # expression
```

Items are separated by commas. Expressions can use `+ - * / %` and parentheses,
and `+` also joins strings. They can refer to any key, even one further down.

| Name        | Where it looks                    |
| ----------- | --------------------------------- |
| `hp`        | The object the expression is in   |
| `player.hp` | Inside `player`                   |
| `scores.0`  | The first item of an array        |
| `^.hp`      | Up one level                      |
| `$.hp`      | The root of the file              |

The same paths work in C: `des_get_long(root, &hp, "player.hp", &err)`.

## Learning more

- [`main.c`](main.c) and [`example.des`](example.des) show every main feature. Run them with `cc -o example main.c && ./example`.
- The comment at the top of [`des.h`](des.h) has the full details, including the grammar, memory, and writing files.
