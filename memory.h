#ifndef clox_memory_h
#define clox_memory_h

#include "common.h"
#include "object.h"

#define ALLOCATE(type, count) \
    (type*)reallocate(NULL, 0, sizeof(type) * (count))

#define FREE(type, pointer) reallocate(pointer, sizeof(type), 0)

#define GROW_CAPACITY(capacity) \
    ((capacity) < 8 ? 8 : (capacity) * 2)

#define GROW_ARRAY(type, pointer, oldCount, newCount) \
    (type*)reallocate(pointer, sizeof(type) * (oldCount), \
        sizeof(type) * (newCount))

#define FREE_ARRAY(type, pointer, oldCount) \
    reallocate(pointer, sizeof(type) * (oldCount), 0)

void* reallocate(void* pointer, size_t oldSize, size_t newSize);

// Reference counting
void retainObject(Obj* object);
void releaseObject(Obj* object);

// Frees an object that was allocated but never stored anywhere (count 0).
void freeIfUnreferenced(Obj* object);

static inline void retainValue(Value value) {
  if (IS_OBJ(value)) retainObject(AS_OBJ(value));
}

static inline void releaseValue(Value value) {
  if (IS_OBJ(value)) releaseObject(AS_OBJ(value));
}

void freeObjects();

#endif