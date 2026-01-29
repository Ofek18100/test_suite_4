#include <unistd.h>

void* smalloc(size_t size) {
    if (size < 1 || size > 100000000) {
        return NULL;
    }
    void* ptr = sbrk(size);
    if (ptr == (void*)-1) {
        return NULL;
    }
    return ptr;
}