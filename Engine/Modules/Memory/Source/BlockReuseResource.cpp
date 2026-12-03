#include "Memory/BlockReuseResource.h"

#include <new>

namespace GameEngine::Memory
{

BlockReuseResource::~BlockReuseResource()
{
    for (SizeClass& sizeClass : m_Classes)
    {
        for (void* block : sizeClass.FreeBlocks)
            ::operator delete(block, sizeClass.Bytes, std::align_val_t{sizeClass.Alignment});
    }
}

BlockReuseResource::SizeClass* BlockReuseResource::FindClass(std::size_t bytes, std::size_t alignment)
{
    for (SizeClass& sizeClass : m_Classes)
    {
        if (sizeClass.Bytes == bytes && sizeClass.Alignment == alignment)
            return &sizeClass;
    }
    return nullptr;
}

void* BlockReuseResource::do_allocate(std::size_t bytes, std::size_t alignment)
{
    SizeClass* sizeClass = FindClass(bytes, alignment);
    if (sizeClass && !sizeClass->FreeBlocks.empty())
    {
        void* block = sizeClass->FreeBlocks.back();
        sizeClass->FreeBlocks.pop_back();
        return block;
    }
    return ::operator new(bytes, std::align_val_t{alignment});
}

void BlockReuseResource::do_deallocate(void* block, std::size_t bytes, std::size_t alignment)
{
    try
    {
        SizeClass* sizeClass = FindClass(bytes, alignment);
        if (!sizeClass)
            sizeClass = &m_Classes.emplace_back(SizeClass{bytes, alignment, {}});
        sizeClass->FreeBlocks.push_back(block);
    }
    catch (const std::bad_alloc&)
    {
        // A container may return blocks from a noexcept operation.
        ::operator delete(block, bytes, std::align_val_t{alignment});
    }
}

} // namespace GameEngine::Memory
