#pragma once
#include <cstdio>

inline int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #x); failures++; } \
    } while (0)
