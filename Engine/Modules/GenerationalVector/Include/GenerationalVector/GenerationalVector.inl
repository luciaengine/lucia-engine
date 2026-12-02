#pragma once

namespace GenerationalVector {

template<typename T>
template<typename... Args>
Handle GenerationalVector<T>::Create(Args&&... args) {
    const auto index = m_Manager.PrepareSlot();
    if (index >= m_Data.size()) {
        const size_t size = static_cast<size_t>(index) + 1;
        if constexpr (!std::is_trivially_copyable_v<T>) {
            if (size > m_Data.capacity())
                ReserveStorage(std::max(size, m_Data.capacity() * 2));
        }
        m_Data.resize(size);
    }
    new (GetStorage(index)) T(std::forward<Args>(args)...);
    return m_Manager.PublishSlot(index);
}

template<typename T>
Handle GenerationalVector<T>::Create(T&& data) {
    return Create<T>(std::move(data));
}

template<typename T>
Handle GenerationalVector<T>::Create(const T& data) {
    return Create<const T&>(data);
}

template<typename T>
void GenerationalVector<T>::Destroy(Handle handle) {
    assert(IsValid(handle) && "Attempting to destroy invalid handle");

    // Destroy the element
    GetStorage(handle.Index())->~T();

    // Mark the handle as destroyed
    m_Manager.Destroy(handle);
}

template<typename T>
T& GenerationalVector<T>::operator[](Handle handle) {
    assert(IsValid(handle) && "Invalid handle access");
    return *GetStorage(handle.Index());
}

template<typename T>
const T& GenerationalVector<T>::operator[](Handle handle) const {
    assert(IsValid(handle) && "Invalid handle access");
    return *GetStorage(handle.Index());
}

template<typename T>
T* GenerationalVector<T>::Get(Handle handle) {
    if (!IsValid(handle)) {
        return nullptr;
    }
    return GetStorage(handle.Index());
}

template<typename T>
const T* GenerationalVector<T>::Get(Handle handle) const {
    if (!IsValid(handle)) {
        return nullptr;
    }
    return GetStorage(handle.Index());
}

template<typename T>
bool GenerationalVector<T>::IsValid(Handle handle) const {
    return m_Manager.IsAlive(handle);
}

template<typename T>
void GenerationalVector<T>::Reserve(size_t capacity) {
    m_Manager.Reserve(capacity);
    ReserveStorage(capacity);
}

template<typename T>
void GenerationalVector<T>::Clear() {
    // Destroy all elements
    ForEach([this](Handle handle, [[maybe_unused]] T& element) {
        GetStorage(handle.Index())->~T();
    });

    m_Manager.Clear();
    m_Data.clear();
}

template<typename T>
template<typename Func>
void GenerationalVector<T>::ForEach(Func&& func) {
    const auto size = static_cast<Handle::IndexType>(m_Manager.Size());
    for (Handle::IndexType i = 0; i < size; ++i) {
        // The manager owns the slot's current generation; a recycled slot is
        // alive at generation >= 2, so the handle must be read, not guessed.
        const Handle handle = m_Manager.HandleAt(i);
        if (handle.IsValid()) {
            func(handle, *GetStorage(i));
        }
    }
}

template<typename T>
template<typename Func>
void GenerationalVector<T>::ForEach(Func&& func) const {
    const auto size = static_cast<Handle::IndexType>(m_Manager.Size());
    for (Handle::IndexType i = 0; i < size; ++i) {
        const Handle handle = m_Manager.HandleAt(i);
        if (handle.IsValid()) {
            func(handle, *GetStorage(i));
        }
    }
}

template<typename T>
void GenerationalVector<T>::ReserveStorage(size_t capacity) {
    if (capacity <= m_Data.capacity())
        return;

    if constexpr (std::is_trivially_copyable_v<T>) {
        m_Data.reserve(capacity);
    } else {
        static_assert(std::is_nothrow_move_constructible_v<T> ||
                          std::is_nothrow_copy_constructible_v<T>,
                      "GenerationalVector relocation must not throw: a throwing "
                      "relocation mid-growth leaks the constructed prefix and desyncs "
                      "the manager from storage.");
        decltype(m_Data) grown;
        grown.reserve(capacity);
        grown.resize(m_Data.size());
        const auto oldCount = static_cast<Handle::IndexType>(m_Data.size());
        for (Handle::IndexType i = 0; i < oldCount; ++i) {
            if (!m_Manager.HandleAt(i).IsValid()) {
                continue;
            }
            T* element = GetStorage(i);
            new (reinterpret_cast<T*>(&grown[i])) T(std::move_if_noexcept(*element));
            element->~T();
        }
        m_Data.swap(grown);
    }
}

} // namespace GenerationalVector
