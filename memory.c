#include <assert.h>
#include <stdlib.h>

#include "memory.h"
#include "table.h"
#include "vm.h"

#ifdef DEBUG_LOG_GC
#include <stdio.h>
#include "debug.h"
#endif

void* reallocate(void* pointer, size_t oldSize, size_t newSize) {
  vm.bytesAllocated += newSize - oldSize;

  if (newSize == 0) {
    free(pointer);
    return NULL;
  }

  void* result = realloc(pointer, newSize);
  if (result == NULL) exit(1);
  return result;
}

void retainObject(Obj* object) {
  if (object == NULL) return;
  object->refCount++;
}

// Objects whose count hit zero but that haven't been torn down yet.
// Destroying an object releases its children, which can drop *their*
// counts to zero, and so on. Doing that with native recursion would
// overflow the C stack on a long chain of objects (a closure capturing a
// closure capturing a closure ...), so we queue and drain iteratively.
// Like the old gray stack, this array uses the system allocator rather
// than reallocate() so it isn't part of the managed heap.
static Obj** pending = NULL;
static int pendingCount = 0;
static int pendingCapacity = 0;
static bool draining = false;

static void queueDeath(Obj* object) {
  if (pendingCapacity < pendingCount + 1) {
    pendingCapacity = GROW_CAPACITY(pendingCapacity);
    pending = (Obj**)realloc(pending, sizeof(Obj*) * pendingCapacity);
    if (pending == NULL) exit(1);
  }
  pending[pendingCount++] = object;
}

// Drop the references that `object` itself owns.
static void releaseChildren(Obj* object) {
  switch (object->type) {
    case OBJ_CLOSURE: {
      ObjClosure* closure = (ObjClosure*)object;
      releaseObject((Obj*)closure->function);
      for (int i = 0; i < closure->upvalueCount; i++) {
        releaseObject((Obj*)closure->upvalues[i]);  // May be NULL.
      }
      break;
    }
    case OBJ_FUNCTION: {
      ObjFunction* function = (ObjFunction*)object;
      releaseObject((Obj*)function->name);
      ValueArray* constants = &function->chunk.constants;
      for (int i = 0; i < constants->count; i++) {
        releaseValue(constants->values[i]);
      }
      break;
    }
    case OBJ_UPVALUE:
      // If the upvalue were still open it couldn't be dying: the VM's
      // open-upvalue list holds a count. So this is the closed value.
      releaseValue(((ObjUpvalue*)object)->closed);
      break;
    case OBJ_STRING:
      // The intern table holds weak references, so it doesn't own a
      // count. Remove the entry now, before the string disappears.
      tableDelete(&vm.strings, (ObjString*)object);
      break;
    case OBJ_NATIVE:
      break;
  }
}

static void unlinkObject(Obj* object) {
  if (object->prev != NULL) {
    object->prev->next = object->next;
  } else {
    vm.objects = object->next;
  }
  if (object->next != NULL) object->next->prev = object->prev;
}

// Release the object's own memory. Does not touch other objects.
static void freeObjectMemory(Obj* object) {
#ifdef DEBUG_LOG_GC
  printf("%p free type %d\n", (void*)object, object->type);
#endif

  switch (object->type) {
    case OBJ_CLOSURE: {
      ObjClosure* closure = (ObjClosure*)object;
      FREE_ARRAY(ObjUpvalue*, closure->upvalues,
                 closure->upvalueCount);
      FREE(ObjClosure, object);
      break;
    }
    case OBJ_FUNCTION: {
      ObjFunction* function = (ObjFunction*)object;
      freeChunk(&function->chunk);
      FREE(ObjFunction, object);
      break;
    }
    case OBJ_NATIVE:
      FREE(ObjNative, object);
      break;
    case OBJ_STRING: {
      ObjString* string = (ObjString*)object;
      FREE_ARRAY(char, string->chars, string->length + 1);
      FREE(ObjString, object);
      break;
    }
    case OBJ_UPVALUE:
      FREE(ObjUpvalue, object);
      break;
  }
}

void releaseObject(Obj* object) {
  if (object == NULL) return;
  assert(object->refCount > 0);
  if (--object->refCount > 0) return;

  queueDeath(object);
  if (draining) return;  // The outer call's loop will get to it.

  draining = true;
  while (pendingCount > 0) {
    Obj* dead = pending[--pendingCount];
    releaseChildren(dead);
    unlinkObject(dead);
    freeObjectMemory(dead);
  }
  draining = false;
}

void freeIfUnreferenced(Obj* object) {
  if (object != NULL && object->refCount == 0) {
    retainObject(object);
    releaseObject(object);
  }
}

// Called at VM shutdown. Anything still on the object list at this point
// was never freed by reference counting: either it was kept alive by a
// reference cycle, or it was allocated and never stored anywhere. Free
// it all directly, without touching counts, since children may already
// be gone.
void freeObjects() {
#ifdef DEBUG_LOG_GC
  int leaked = 0;
  for (Obj* o = vm.objects; o != NULL; o = o->next) leaked++;
  printf("-- shutdown: %d object(s) not reclaimed by refcounting "
         "(cycles)\n", leaked);
#endif

  Obj* object = vm.objects;
  while (object != NULL) {
    Obj* next = object->next;
    freeObjectMemory(object);
    object = next;
  }
  vm.objects = NULL;

  free(pending);
  pending = NULL;
  pendingCount = 0;
  pendingCapacity = 0;
}