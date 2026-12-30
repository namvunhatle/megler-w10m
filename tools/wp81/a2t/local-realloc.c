/* Linux test host only. On a 16 KB host, QEMU's failed mremap of a 4 KB
 * guest allocation can leave the original unreadable. Zig's allocator then
 * faults copying it. Keep the original live until the copy is complete. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

void *__wrap_realloc(void *old, size_t n)
{
    void *p;
    size_t size;
    if (!n) {
        free(old);
        return NULL;
    }
    if (!old) return malloc(n);
    size = malloc_usable_size(old);
    if (size >= n) return old;
    p = malloc(n);
    if (p) {
        memcpy(p, old, size);
        free(old);
    }
    return p;
}
