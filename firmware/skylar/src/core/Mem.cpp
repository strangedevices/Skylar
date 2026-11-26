#include "Mem.h"
#include "mbedtls/platform.h"
#include "esp_heap_caps.h"

namespace {
volatile int32_t tlsExt = 0;

// The TLS library asks for two 16 KB record buffers per connection, plus the
// certificate chain while it shakes hands. The core is built to take all of
// it from internal RAM. Anything of 1 KB or more goes to PSRAM instead; the
// many small, short-lived allocations stay internal, where they are faster.
void* tlsCalloc(size_t n, size_t size) {
  size_t bytes = n * size;
  if (bytes >= 1024) {
    void* p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) { tlsExt = tlsExt + (int32_t)heap_caps_get_allocated_size(p); return p; }
  }
  void* p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p;
}
void tlsFree(void* p) {
  if (!p) return;
  if (esp_ptr_external_ram(p)) tlsExt = tlsExt - (int32_t)heap_caps_get_allocated_size(p);
  heap_caps_free(p);
}
}  // namespace

void Mem::begin() { mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree); }
uint32_t Mem::internalFree() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }
uint32_t Mem::internalLargest() { return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL); }
uint32_t Mem::tlsInPsram() { return tlsExt > 0 ? (uint32_t)tlsExt : 0; }