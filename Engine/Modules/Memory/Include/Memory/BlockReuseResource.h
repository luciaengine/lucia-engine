#pragma once

#include <cstddef>
#include <memory_resource>
#include <vector>

namespace GameEngine::Memory
{

/// A memory resource that keeps every block returned to it and hands it out again for the
/// next request of the same size and alignment. A container that frees and takes blocks of
/// a few fixed sizes (the blocks of a `std::pmr::deque`) then allocates nothing in steady
/// state. New blocks come from `operator new`; the destructor frees the kept blocks, and
/// every block must be back by then. Not thread-safe: the owner serializes its use.
///
/// It replaces `std::pmr::unsynchronized_pool_resource`, which the C++ library of iOS 16
/// does not have.
class BlockReuseResource final : public std::pmr::memory_resource
{
  public:
    BlockReuseResource() = default;
    ~BlockReuseResource() override;
    BlockReuseResource(const BlockReuseResource&) = delete;
    BlockReuseResource& operator=(const BlockReuseResource&) = delete;

  private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override;
    void do_deallocate(void* block, std::size_t bytes, std::size_t alignment) override;
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }

    struct SizeClass
    {
        std::size_t Bytes = 0;
        std::size_t Alignment = 0;
        std::vector<void*> FreeBlocks;
    };

    SizeClass* FindClass(std::size_t bytes, std::size_t alignment);

    std::vector<SizeClass> m_Classes;
};

} // namespace GameEngine::Memory
