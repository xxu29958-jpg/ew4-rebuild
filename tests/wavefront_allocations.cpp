// Keep the replacement allocation functions in a separate translation unit.
// The compiler must not inline their CRT implementation into the tested caller.
#include <algorithm>
#include <cstdlib>
#include <new>
#ifdef _WIN32
#include <malloc.h>
#else
#include <stdlib.h>
#endif

namespace heap_probe { thread_local bool count_heap = false; thread_local int allocations = 0; }
void* operator new(std::size_t n) {
    if (heap_probe::count_heap) ++heap_probe::allocations;
    if (void* p = std::malloc(std::max<std::size_t>(n,1))) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void* operator new(std::size_t n, std::align_val_t align) {
    if (heap_probe::count_heap) ++heap_probe::allocations;
    const auto a=static_cast<std::size_t>(align);
#ifdef _WIN32
    void* p=_aligned_malloc(std::max<std::size_t>(1,n),a);
#else
    void* p=nullptr;
    if (::posix_memalign(&p, std::max(a, sizeof(void*)), std::max<std::size_t>(1,n)) != 0) p=nullptr;
#endif
    if (p) return p;
    throw std::bad_alloc();
}
void operator delete(void* p, std::align_val_t) noexcept {
#ifdef _WIN32
    _aligned_free(p);
#else
    std::free(p);
#endif
}
void operator delete(void* p,std::size_t,std::align_val_t a) noexcept { ::operator delete(p,a); }
void* operator new[](std::size_t n,std::align_val_t a) { return ::operator new(n,a); }
void operator delete[](void* p,std::align_val_t a) noexcept { ::operator delete(p,a); }
void operator delete[](void* p,std::size_t,std::align_val_t a) noexcept { ::operator delete(p,a); }
