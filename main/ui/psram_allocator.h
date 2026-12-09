#pragma once

#include <cstddef>

#include "esp_heap_caps.h"

#include "mooncake_ui/render/allocator.h"

namespace s86 {

/* Host allocator for MooncakeUI scratch and app-owned surfaces.
 *
 * Everything that is not touched by DMA and not on the per-pixel path goes to
 * PSRAM, so internal SRAM stays available for the scanout strips, DMA
 * descriptors and the Wi-Fi/hosted stacks. kDmaSram is the only domain that
 * asks for internal, DMA-capable memory.
 */
class PsramAllocator final : public mcui::render::IAllocator {
 public:
  void* Allocate(const mcui::render::AllocRequest& request) override {
    using mcui::render::MemoryDomain;
    if (!request.Valid()) {
      return nullptr;
    }
    uint32_t caps = MALLOC_CAP_8BIT;
    if (request.domain == MemoryDomain::kDmaSram) {
      caps |= MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    } else {
      caps |= MALLOC_CAP_SPIRAM;
    }
    void* ptr = heap_caps_aligned_alloc(request.alignment, request.bytes, caps);
    if (ptr == nullptr && request.domain != MemoryDomain::kPsramRequired) {
      ptr = heap_caps_aligned_alloc(request.alignment, request.bytes, MALLOC_CAP_8BIT);
    }
    return ptr;
  }

  void Deallocate(void* ptr, const mcui::render::AllocRequest&) override {
    if (ptr != nullptr) {
      heap_caps_free(ptr);
    }
  }
};

}  // namespace s86
